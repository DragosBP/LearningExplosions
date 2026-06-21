// Performance benchmark harness (console commands, PIE). Spawns the scaling scenarios, samples FPS /
// memory / solver+voxel timings each frame, and writes one CSV per run to <Project>/Evaluation/data/.
// CPU vs GPU is the bUseGPUAcousticSolver Project Setting (read-only at runtime) -> run each command once
// per config (toggle + restart); the harness stamps the config into the rows + filename.
//
//   RX.Bench.Objects    [Mmax=80] [step=10]     1 explosion, sweep object count
//   RX.Bench.Explosions [Nmax=12] [step=2]      sweep explosion count, fixed objects
//   RX.Bench.Both       [Nmax=8]  [Mmax=80]     grid of (explosions, objects)
//   RX.Bench.Grid                               sweep acoustic cell size x grid extent
//   RX.Bench.Hybrid                             doar-analitic vs analitic+acustic
#include "CoreMinimal.h"

#if !UE_BUILD_SHIPPING

#include "ExplosionEpicenter.h"
#include "ExplosionProfile.h"
#include "ExplosionAcousticSolverComponent.h"
#include "ExplosionLabSubsystem.h"
#include "ExplosionLabDeveloperSettings.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/StaticMesh.h"
#include "Components/StaticMeshComponent.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Containers/Ticker.h"
#include "HAL/PlatformMemory.h"
#include "UObject/UObjectGlobals.h"

namespace
{
	struct FBenchLevel
	{
		int32   NumExplosions = 1;
		int32   NumObjects    = 30;
		double  CellCm        = 25.0;
		double  ExtentM       = 5.0;
		FString Variant;          // "" | "analytic_only" | "full"
	};

	// One benchmark run: a per-frame state machine driven by FTSTicker. Held alive by the ticker lambda.
	struct FBenchRun
	{
		TWeakObjectPtr<UWorld> World;
		FString Scenario;
		FString Config;
		TArray<FBenchLevel> Levels;
		int32 LevelIdx = -1;
		int32 FrameInLevel = 0;
		const int32 WarmupFrames = 8;     // let the blast + physics settle before sampling
		const int32 SampleFrames = 24;    // rows recorded per level
		TArray<TWeakObjectPtr<AActor>> Spawned;
		FString Csv;
		int32 CooldownLeft = 0;   // inter-level teardown delay (frames) so grids don't cluster across levels

		// dev-setting overrides active for THIS run only (restored at Finish). The explosion-count sweep
		// disables blast clustering + raises the concurrent-grid cap so each blast gets its OWN grid -> the
		// curve measures RAW concurrent-solver scaling instead of one shared (clustered) grid.
		bool   bDevOverridden = false;
		int32  SavedMaxConcurrentGrids = 0;
		double SavedClusterRadius_m = 0.0;

		void ApplyDevOverridesForScenario()
		{
			if (Scenario != TEXT("explosions") || bDevOverridden) { return; }
			UExplosionLabDeveloperSettings* DS = GetMutableDefault<UExplosionLabDeveloperSettings>();
			if (!DS) { return; }
			SavedMaxConcurrentGrids = DS->MaxConcurrentAcousticGrids;
			SavedClusterRadius_m    = DS->AcousticClusterRadius_m;
			DS->MaxConcurrentAcousticGrids = 64;    // > any swept explosion count -> no concurrency fallback
			DS->AcousticClusterRadius_m    = 0.0;   // do not merge nearby blasts -> N separate concurrent grids
			bDevOverridden = true;
		}

		void RestoreDevOverrides()
		{
			if (!bDevOverridden) { return; }
			if (UExplosionLabDeveloperSettings* DS = GetMutableDefault<UExplosionLabDeveloperSettings>())
			{
				DS->MaxConcurrentAcousticGrids = SavedMaxConcurrentGrids;
				DS->AcousticClusterRadius_m    = SavedClusterRadius_m;
			}
			bDevOverridden = false;
		}

		void BeginLevel()
		{
			UWorld* W = World.Get();
			if (!W) { return; }
			const FBenchLevel& L = Levels[LevelIdx];

			// --- objects: simple physics cubes in a square grid around the origin ---
			UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
			const int32 Side = FMath::Max(1, FMath::CeilToInt(FMath::Sqrt(static_cast<double>(FMath::Max(1, L.NumObjects)))));
			int32 Placed = 0;
			for (int32 gx = 0; gx < Side && Placed < L.NumObjects; ++gx)
			for (int32 gy = 0; gy < Side && Placed < L.NumObjects; ++gy, ++Placed)
			{
				const FVector Loc((gx - Side / 2) * 150.0, (gy - Side / 2) * 150.0, 60.0);
				AStaticMeshActor* A = W->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform(Loc));
				if (!A) { continue; }
				A->SetMobility(EComponentMobility::Movable);
				if (UStaticMeshComponent* SMC = A->GetStaticMeshComponent())
				{
					if (Cube) { SMC->SetStaticMesh(Cube); }
					SMC->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
					SMC->SetSimulatePhysics(true);
				}
				A->SetActorScale3D(FVector(0.5));
				Spawned.Add(A);
			}

			// --- explosions: epicenters detonated at level start ---
			UExplosionProfile* Prof = LoadObject<UExplosionProfile>(
				nullptr, TEXT("/RealisticExplosions/Profiles/DA_TNT_1kg.DA_TNT_1kg"));
			for (int32 e = 0; e < L.NumExplosions; ++e)
			{
				const FVector Loc((e - L.NumExplosions / 2) * 120.0, 0.0, 100.0);
				// DEFERRED spawn: set bRunOnBeginPlay=false + the level's grid params BEFORE BeginPlay runs, so
				// the component does NOT auto-detonate a default-config (25 cm / 5 m) grid on spawn. That phantom
				// grid used to cluster with the intended one (every level logged "joined cluster -> 2 sources"),
				// contaminating the sweep. Now exactly ONE grid per blast, at the level's settings.
				AExplosionEpicenter* E = W->SpawnActorDeferred<AExplosionEpicenter>(
					AExplosionEpicenter::StaticClass(), FTransform(Loc));
				if (!E) { continue; }
				if (Prof) { E->Profile = Prof; }
				if (E->AcousticSolver)
				{
					E->AcousticSolver->bRunOnBeginPlay = false;   // no phantom default grid on spawn
					E->AcousticSolver->CellSize_cm   = L.CellCm;
					E->AcousticSolver->GridExtent_m  = L.ExtentM;
					E->AcousticSolver->MaxVoxelCells = 2000000;   // do not pre-clamp the sweep (dev-setting ceiling still applies)
					if (L.Variant == TEXT("analytic_only")) { E->AcousticSolver->bEnableAcousticSolver = false; }
					else if (L.Variant == TEXT("full"))     { E->AcousticSolver->bEnableAcousticSolver = true; }
				}
				E->FinishSpawning(FTransform(Loc));   // runs BeginPlay (bRunOnBeginPlay now false -> no detonation)
				E->Detonate();                         // the one intended detonation, at the level's grid settings
				Spawned.Add(E);
			}
			FrameInLevel = 0;
		}

		void EndLevel()
		{
			for (TWeakObjectPtr<AActor>& A : Spawned) { if (A.IsValid()) { A->Destroy(); } }
			Spawned.Reset();
		}

		void Finish()
		{
			RestoreDevOverrides();   // put MaxConcurrentAcousticGrids / cluster radius back
			const FString File = FString::Printf(TEXT("bench_%s_%s.csv"), *Scenario, *Config);
			const FString Path = FPaths::ProjectDir() / TEXT("Evaluation/data") / File;
			const bool bOk = FFileHelper::SaveStringToFile(Csv, *Path);
			UE_LOG(LogTemp, Display, TEXT("RX Bench: %s %s"),
				bOk ? TEXT("wrote") : TEXT("FAILED to write"), *FPaths::ConvertRelativePathToFull(Path));
		}

		bool Tick(float Dt)
		{
			UWorld* W = World.Get();
			if (!W) { EndLevel(); RestoreDevOverrides(); return false; }

			if (LevelIdx < 0)
			{
				Csv = TEXT("config,scenario,variant,n_explosions,n_objects,grid_cells,cell_cm,")
				      TEXT("fps,frame_ms,mem_mb,solver_ms,voxel_ms,break_events,active_explosions\n");
				ApplyDevOverridesForScenario();
				LevelIdx = 0;
				BeginLevel();
				return true;
			}

			// inter-level teardown delay: wait for the prior level's actors to finish EndPlay
			// (StopSolverWorker + UnregisterAcousticLead) before the next level detonates, so a new blast
			// cannot cluster with / contend against a leftover grid from the level just ended.
			if (CooldownLeft > 0)
			{
				if (--CooldownLeft == 0) { BeginLevel(); }
				return true;
			}

			if (FrameInLevel >= WarmupFrames)
			{
				float SolverMs = 0.0f, VoxelMs = 0.0f; int32 Breaks = 0, Active = 0;
				if (UGameInstance* GI = W->GetGameInstance())
				{
					if (UExplosionLabSubsystem* Lab = GI->GetSubsystem<UExplosionLabSubsystem>())
					{
						const FExplosionPerfSample S = Lab->GetLatestPerfSample();
						SolverMs = S.SolverTickMs; VoxelMs = S.VoxelStepMs;
						Breaks = S.BreakEvents; Active = S.ActiveExplosions;
					}
				}
				const double Fps     = (Dt > 0.0f) ? 1.0 / Dt : 0.0;
				const double FrameMs = Dt * 1000.0;
				const double MemMb   = static_cast<double>(FPlatformMemory::GetStats().UsedPhysical) / (1024.0 * 1024.0);
				const FBenchLevel& L = Levels[LevelIdx];
				const int32 Cpa   = FMath::Max(1, FMath::RoundToInt(L.ExtentM * 2.0 * 100.0 / L.CellCm));
				const int32 Cells = Cpa * Cpa * Cpa;
				Csv += FString::Printf(
					TEXT("%s,%s,%s,%d,%d,%d,%.4g,%.4g,%.4g,%.4g,%.4g,%.4g,%d,%d\n"),
					*Config, *Scenario, *L.Variant, L.NumExplosions, L.NumObjects, Cells, L.CellCm,
					Fps, FrameMs, MemMb, SolverMs, VoxelMs, Breaks, Active);
			}

			if (++FrameInLevel >= WarmupFrames + SampleFrames)
			{
				EndLevel();
				if (++LevelIdx >= Levels.Num()) { Finish(); return false; }
				CooldownLeft = 4;   // teardown frames before the next level detonates (see cooldown above)
			}
			return true;
		}
	};

	void StartRun(UWorld* World, const FString& Scenario, TArray<FBenchLevel> Levels)
	{
		if (!World) { UE_LOG(LogTemp, Warning, TEXT("RX Bench: no world (run in PIE).")); return; }
		if (Levels.Num() == 0) { return; }
		TSharedPtr<FBenchRun> Run = MakeShared<FBenchRun>();
		Run->World = World;
		Run->Scenario = Scenario;
		Run->Levels = MoveTemp(Levels);
		const UExplosionLabDeveloperSettings* DS = UExplosionLabDeveloperSettings::Get();
		Run->Config = (DS && DS->bUseGPUAcousticSolver) ? TEXT("gpu") : TEXT("cpu");
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[Run](float Dt) { return Run->Tick(Dt); }));
		UE_LOG(LogTemp, Display, TEXT("RX Bench: started '%s' (%s), %d levels."),
			*Scenario, *Run->Config, Run->Levels.Num());
	}

	void CmdObjects(const TArray<FString>& Args, UWorld* World)
	{
		const int32 Mmax = (Args.Num() > 0) ? FCString::Atoi(*Args[0]) : 80;
		const int32 Step = FMath::Max(1, (Args.Num() > 1) ? FCString::Atoi(*Args[1]) : 10);
		TArray<FBenchLevel> Levels;
		for (int32 m = 0; m <= Mmax; m += Step) { FBenchLevel L; L.NumExplosions = 1; L.NumObjects = m; Levels.Add(L); }
		StartRun(World, TEXT("objects"), MoveTemp(Levels));
	}

	void CmdExplosions(const TArray<FString>& Args, UWorld* World)
	{
		const int32 Nmax = (Args.Num() > 0) ? FCString::Atoi(*Args[0]) : 12;
		const int32 Step = FMath::Max(1, (Args.Num() > 1) ? FCString::Atoi(*Args[1]) : 2);
		TArray<FBenchLevel> Levels;
		for (int32 n = 1; n <= Nmax; n += Step) { FBenchLevel L; L.NumExplosions = n; L.NumObjects = 30; Levels.Add(L); }
		StartRun(World, TEXT("explosions"), MoveTemp(Levels));
	}

	void CmdBoth(const TArray<FString>& Args, UWorld* World)
	{
		const int32 Nmax = (Args.Num() > 0) ? FCString::Atoi(*Args[0]) : 8;
		const int32 Mmax = (Args.Num() > 1) ? FCString::Atoi(*Args[1]) : 80;
		TArray<FBenchLevel> Levels;
		for (int32 n = 1; n <= Nmax; n = (n == 1 ? 4 : n + 4))
		for (int32 m = 0; m <= Mmax; m += FMath::Max(1, Mmax / 2))
		{
			FBenchLevel L; L.NumExplosions = n; L.NumObjects = m; Levels.Add(L);
		}
		StartRun(World, TEXT("both"), MoveTemp(Levels));
	}

	void CmdGrid(const TArray<FString>& /*Args*/, UWorld* World)
	{
		const double CellsCm[] = { 50.0, 35.0, 25.0, 15.0 };
		const double ExtsM[]   = { 4.0, 8.0 };
		TArray<FBenchLevel> Levels;
		for (double c : CellsCm) for (double e : ExtsM)
		{
			FBenchLevel L; L.NumExplosions = 1; L.NumObjects = 20; L.CellCm = c; L.ExtentM = e; Levels.Add(L);
		}
		StartRun(World, TEXT("grid"), MoveTemp(Levels));
	}

	void CmdHybrid(const TArray<FString>& /*Args*/, UWorld* World)
	{
		TArray<FBenchLevel> Levels;
		FBenchLevel A; A.NumExplosions = 2; A.NumObjects = 40; A.Variant = TEXT("analytic_only"); Levels.Add(A);
		FBenchLevel B; B.NumExplosions = 2; B.NumObjects = 40; B.Variant = TEXT("full");          Levels.Add(B);
		StartRun(World, TEXT("hybrid"), MoveTemp(Levels));
	}

	FAutoConsoleCommandWithWorldAndArgs GRXBenchObjects(TEXT("RX.Bench.Objects"),
		TEXT("Benchmark FPS/memory vs object count (1 explosion). Args: [Mmax=80] [step=10]."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CmdObjects));
	FAutoConsoleCommandWithWorldAndArgs GRXBenchExplosions(TEXT("RX.Bench.Explosions"),
		TEXT("Benchmark FPS/memory vs explosion count (fixed objects). Args: [Nmax=12] [step=2]."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CmdExplosions));
	FAutoConsoleCommandWithWorldAndArgs GRXBenchBoth(TEXT("RX.Bench.Both"),
		TEXT("Benchmark over a grid of (explosions, objects). Args: [Nmax=8] [Mmax=80]."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CmdBoth));
	FAutoConsoleCommandWithWorldAndArgs GRXBenchGrid(TEXT("RX.Bench.Grid"),
		TEXT("Benchmark over acoustic cell size x grid extent (one explosion)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CmdGrid));
	FAutoConsoleCommandWithWorldAndArgs GRXBenchHybrid(TEXT("RX.Bench.Hybrid"),
		TEXT("Benchmark cost of the acoustic method: analytic-only vs analytic+acoustic."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CmdHybrid));
}

#endif // !UE_BUILD_SHIPPING
