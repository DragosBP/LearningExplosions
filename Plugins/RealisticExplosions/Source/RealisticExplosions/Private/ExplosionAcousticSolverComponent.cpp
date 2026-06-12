#include "ExplosionAcousticSolverComponent.h"
#include "Voxel/VoxelizeScene.h"
#include "Voxel/BlastFDTDDriver.h"
#include "Voxel/FieldSampling.h"
#include "ExplosionEpicenter.h"
#include "ExplosionProfile.h"
#include "ExplosionSolverComponent.h"     // ComputeOverpressureDamageFractionFromPressure (static)
#include "ExplosionLabDeveloperSettings.h" // Phase 4 Step 3: voxel-cell ceiling + debug master gate
#include "ExplosionLabSubsystem.h"         // Phase 4 Step 6: report voxel-step time to the perf monitor
#include "ExplosionDamageTypes.h"         // UExplosionBlastDamageType (default)
#include "Kismet/GameplayStatics.h"       // ApplyDamage
#include "Engine/World.h"
#include "Engine/OverlapResult.h"
#include "GameFramework/Actor.h"
#include "Components/PrimitiveComponent.h"
#include "GeometryCollection/GeometryCollectionComponent.h"
#include "CollisionShape.h"
#include "DrawDebugHelpers.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"
#include <atomic>

// ---------------------------------------------------------------------------
// Worker thread -- evolves the FDTD field in sim-time slices (kept in step with the game thread's
// elapsed-time target) and publishes pressure snapshots under a lock. Touches only the pure C++
// solver (no UObjects / world); the solver + grid are voxelized on the game thread BEFORE launch and
// the grid geometry is const during the run.
// ---------------------------------------------------------------------------
class FAcousticFDTDWorker : public FRunnable
{
public:
	FAcousticFDTDWorker(FAcousticFDTDSolver* InSolver,
		const TArray<UE::RealisticExplosions::Voxel::FBlastSource>& InSources, double InMaxDuration_s,
		const FIntVector& InProbeCell, bool bInAccumulateImpulse)
		: Solver(InSolver)
		, Sources(InSources)
		, MaxDuration_s(InMaxDuration_s)
		, ProbeCell(InProbeCell)
		, bAccumulateImpulse(bInAccumulateImpulse)
	{}

	virtual uint32 Run() override
	{
		if (!Solver || Solver->dt_s <= 0.0)
		{
			return 0;
		}
		// Phase 2D -- allocate the per-cell impulse integral up front (zeroed) so AdvanceBlast can
		// accumulate (-grad p) * dt into it at FDTD resolution; only when forces are driven.
		if (bAccumulateImpulse)
		{
			ImpulseAccum.Init(FVector3f::ZeroVector, Solver->Grid.NumCells());
		}
		while (!bStop.load() && Solver->StepCount * Solver->dt_s < MaxDuration_s)
		{
			const double SimT   = Solver->StepCount * Solver->dt_s;
			const double Target = FMath::Min(ElapsedTarget.load(), MaxDuration_s);
			if (SimT < Target)
			{
				// Advance a bounded slice (<= 5 ms sim) then publish, so the game thread sees progress.
				const double SliceTarget = FMath::Min(Target, SimT + 0.005);
				const double ComputeT0 = FPlatformTime::Seconds();   // Step 6 -- voxel-FDTD timing
				UE::RealisticExplosions::Voxel::AdvanceBlast(*Solver, Sources, SliceTarget, ProbeCell,
					&ProbeHistory, bAccumulateImpulse ? &ImpulseAccum : nullptr);
				TotalComputeSeconds += FPlatformTime::Seconds() - ComputeT0;
				Publish();
			}
			else
			{
				FPlatformProcess::Sleep(0.0005f);   // caught up to real time -- wait for the clock
			}
		}
		Publish();
		// Phase 2D -- publish the completed impulse integral once (we apply it once at blast end).
		if (bAccumulateImpulse)
		{
			FScopeLock Lock(&PublishLock);
			PublishedImpulse = ImpulseAccum;
		}
		bFinished.store(true);   // full duration simulated -> the probe/damage/impulse report may read it
		return 0;
	}

	virtual void Stop() override { bStop.store(true); }

	/** True once Run() has stepped the solver to the full blast duration (or been stopped). */
	bool IsFinished() const { return bFinished.load(); }

	void SetElapsedTarget(double T) { ElapsedTarget.store(T); }

	bool FetchSnapshot(TArray<float>& Out)
	{
		FScopeLock Lock(&PublishLock);
		if (Snapshot.Num() == 0)
		{
			return false;
		}
		Out = Snapshot;
		return true;
	}

	// Step 8b -- the fine-resolution probe history (one sample per solver step), published copy.
	bool FetchProbeHistory(TArray<float>& Out)
	{
		FScopeLock Lock(&PublishLock);
		if (PublishedProbe.Num() == 0)
		{
			return false;
		}
		Out = PublishedProbe;
		return true;
	}

	// Phase 2D -- the completed per-cell impulse integral (published once at blast end).
	bool FetchImpulseField(TArray<FVector3f>& Out)
	{
		FScopeLock Lock(&PublishLock);
		if (PublishedImpulse.Num() == 0)
		{
			return false;
		}
		Out = PublishedImpulse;
		return true;
	}

	// Phase 4 Step 6 -- average wall-ms per FDTD step (published under the lock for the perf monitor).
	double FetchAvgStepMs()
	{
		FScopeLock Lock(&PublishLock);
		return PublishedAvgStepMs;
	}

private:
	void Publish()
	{
		FScopeLock Lock(&PublishLock);
		Snapshot = Solver->Pressure;
		PublishedProbe = ProbeHistory;   // Step 8b -- publish the fine probe history under the lock
		// Step 6 -- average wall-ms per FDTD step so far (worker compute time / steps taken).
		PublishedAvgStepMs = (Solver->StepCount > 0)
			? TotalComputeSeconds * 1000.0 / static_cast<double>(Solver->StepCount)
			: 0.0;
	}

	FAcousticFDTDSolver* Solver = nullptr;
	// Phase 5 Step 5a -- one or MANY injected sources (the shared grid superposes them); single-blast = 1.
	TArray<UE::RealisticExplosions::Voxel::FBlastSource> Sources;
	double MaxDuration_s = 0.5;

	FIntVector          ProbeCell{ -1, -1, -1 };   // Step 8b -- probe cell (out of bounds = no recording)
	TArray<float>       ProbeHistory;              // worker-thread accumulator (dt resolution)

	bool                bAccumulateImpulse = false;   // Phase 2D -- integrate the per-cell impulse field
	TArray<FVector3f>   ImpulseAccum;                 // worker-thread accumulator: integral (p*v)/c dt

	double              TotalComputeSeconds = 0.0;    // Step 6 -- worker-thread FDTD compute time accumulator

	std::atomic<double> ElapsedTarget{ 0.0 };
	std::atomic<bool>   bStop{ false };
	std::atomic<bool>   bFinished{ false };   // set when Run() has simulated the full duration
	FCriticalSection    PublishLock;
	TArray<float>       Snapshot;
	TArray<float>       PublishedProbe;            // Step 8b -- published copy (under PublishLock)
	TArray<FVector3f>   PublishedImpulse;          // Phase 2D -- published impulse integral (under lock)
	double              PublishedAvgStepMs = 0.0;  // Step 6 -- avg wall-ms per FDTD step (under lock)
};

// ---------------------------------------------------------------------------
// Component
// ---------------------------------------------------------------------------
UExplosionAcousticSolverComponent::UExplosionAcousticSolverComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
}

void UExplosionAcousticSolverComponent::BeginPlay()
{
	Super::BeginPlay();
	if (bRunOnBeginPlay)
	{
		if (const AActor* Owner = GetOwner())
		{
			StartSolverWorker(Owner->GetActorLocation());
		}
	}
}

void UExplosionAcousticSolverComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	StopSolverWorker();   // abort + join before the solver/buffers are destroyed
	if (UExplosionLabSubsystem* Lab = UExplosionLabSubsystem::Get(this))   // Step 5b -- drop our lead slot
	{
		Lab->UnregisterAcousticLead(this);
	}
	Super::EndPlay(EndPlayReason);
}

void UExplosionAcousticSolverComponent::BuildAndVoxelize(const FVector& Center, double HalfExtent_cm)
{
	const double Extent_cm = (HalfExtent_cm > 0.0) ? HalfExtent_cm : (GridExtent_m * 100.0);
	double      dx         = FMath::Max(CellSize_cm, 1.0);
	int32       N          = FMath::Max(1, FMath::RoundToInt((2.0 * Extent_cm) / dx));

	// Step 9 -- real-time cell budget: cells grow as N^3, so a fine cell-size on a big extent can blow
	// past what the CPU can step in real time. Cap N to the budget by COARSENING dx (extent preserved).
	// Phase 4 Step 3 -- clamp the per-component budget by the project-wide ceiling (Project Settings ->
	// Plugins -> Real Explosion) so no detonation can exceed the global CPU cap.
	// Phase 5 Step 8 -- a far blast carries a reduced LOD budget (LODCellBudget > 0); near/no-view -> full.
	const int32 BaseBudget = (LODCellBudget > 0) ? LODCellBudget : MaxVoxelCells;
	const int64 Budget = FMath::Max<int64>(1,
		FMath::Min<int64>(BaseBudget, UExplosionLabDeveloperSettings::Get()->MaxVoxelCellsCeiling));
	if ((int64)N * N * N > Budget)
	{
		const int32 NBudget = FMath::Max(1, (int32)FMath::Pow((double)Budget, 1.0 / 3.0));
		const double dxBudget = (2.0 * Extent_cm) / NBudget;
		UE_LOG(LogTemp, Warning,
			TEXT("RX Acoustic: requested %dx%dx%d (dx=%.1f cm, %lld cells) exceeds MaxVoxelCells=%lld; "
			     "coarsening to %dx%dx%d (dx=%.1f cm, %lld cells)."),
			N, N, N, dx, (int64)N * N * N, Budget,
			NBudget, NBudget, NBudget, dxBudget, (int64)NBudget * NBudget * NBudget);
		N  = NBudget;
		dx = dxBudget;
	}

	const FVector Origin = Center - FVector(Extent_cm);
	FExplosionVoxelGrid Grid;
	Grid.Init(Origin, dx, N, N, N);
	Solver.Init(Grid,
		UE::RealisticExplosions::Atmosphere::RhoAir_kgm3,
		UE::RealisticExplosions::Atmosphere::c0_mps,
		0.5);

	// Step 9b -- open-domain truncation: the artificial outer grid box absorbs outgoing waves (Mur ABC)
	// so an open-scene blast does not echo off the invisible grid edge and ring. Internal reflectors
	// (the ground plane below + voxelized walls) still reflect via the Solid mask -- only the box absorbs.
	Solver.SetAbsorbingBoundaries(bOpenBoundaries);

	// Phase 5 Step 6 -- weakly-nonlinear shock-on-shock (opt-in via Project Settings). Only MATTERS where
	// pressures are high -- i.e. overlapping simultaneous blasts in the shared grid; default off = linear.
	{
		const UExplosionLabDeveloperSettings* Settings = UExplosionLabDeveloperSettings::Get();
		Solver.SetNonlinear(Settings->bNonlinearShockOnShock, Settings->NonlinearStrength);
	}

	// Exclude non-structural actors from voxelization so they don't become walls: the epicenter itself
	// and the Probe Actor marker (a WorldStatic mesh would otherwise voxelize its own cells solid,
	// making the probe sample a solid cell -> always 0).
	TArray<AActor*> IgnoreActors;
	if (AActor* OwnerActor = GetOwner()) { IgnoreActors.Add(OwnerActor); }
	if (ProbeActor) { IgnoreActors.Add(ProbeActor); }

	// Also exclude SIMULATING physics bodies (the throwables). A body that blocks the WorldStatic
	// channel (e.g. the PhysicsActor preset) would otherwise voxelize ITS OWN cell solid -> it would
	// sit inside a wall and feel zero field (no throw, no damage). Only STATIC scene geometry should be
	// solid; the things we push must stay air. (Same rationale as ignoring the probe marker above.)
	if (UWorld* World = GetWorld())
	{
		const FBox Bounds = Solver.Grid.WorldBounds();
		FCollisionObjectQueryParams DynParams;
		DynParams.AddObjectTypesToQuery(ECC_PhysicsBody);
		DynParams.AddObjectTypesToQuery(ECC_WorldDynamic);
		TArray<FOverlapResult> DynOverlaps;
		World->OverlapMultiByObjectType(DynOverlaps, Bounds.GetCenter(), FQuat::Identity, DynParams,
			FCollisionShape::MakeBox(Bounds.GetExtent()));
		for (const FOverlapResult& R : DynOverlaps)
		{
			const UPrimitiveComponent* Prim = R.GetComponent();
			if (Prim && Prim->IsSimulatingPhysics())
			{
				if (AActor* Body = R.GetActor())
				{
					IgnoreActors.AddUnique(Body);
				}
			}
		}
	}

	const double VoxelT0 = FPlatformTime::Seconds();
	UE::RealisticExplosions::Voxel::VoxelizeSceneIntoMask(GetWorld(), Solver.Grid, Solver.Solid,
		ECC_WorldStatic, IgnoreActors);
	const double Voxel_ms = (FPlatformTime::Seconds() - VoxelT0) * 1000.0;

	// Step 9 -- rigid ground plane so surface bursts reflect off the ground (no-op if ground is below
	// the grid). Done before bVoxelized so GetSolidCellCount() reflects the final mask in the log.
	if (bReflectGround)
	{
		StampGroundPlane(Center, Extent_cm);
	}
	bVoxelized = true;

	UE_LOG(LogTemp, Display,
		TEXT("RX Acoustic: voxelized %dx%dx%d grid (dx=%.1f cm) in %.1f ms, %d solid cells."),
		N, N, N, dx, Voxel_ms, GetSolidCellCount());
}

void UExplosionAcousticSolverComponent::StampGroundPlane(const FVector& Center, double Extent_cm)
{
	UWorld* World = GetWorld();
	const FExplosionVoxelGrid& G = Solver.Grid;
	if (!World || !G.IsValid())
	{
		return;
	}

	// Find the ground directly below the epicenter (ignore the owner + probe marker, like voxelization).
	FCollisionQueryParams Params(FName(TEXT("RXGroundTrace")), /*bTraceComplex*/ false);
	if (AActor* OwnerActor = GetOwner()) { Params.AddIgnoredActor(OwnerActor); }
	if (ProbeActor) { Params.AddIgnoredActor(ProbeActor); }

	FHitResult Hit;
	const FVector Start = Center;
	const FVector End   = Center - FVector(0.0, 0.0, Extent_cm);   // trace down to the grid's bottom
	if (!World->LineTraceSingleByChannel(Hit, Start, End, ECC_WorldStatic, Params))
	{
		return;   // no ground within the grid (e.g. high air burst) -> no plane
	}
	const double GroundZ = Hit.ImpactPoint.Z;

	// Mark every cell layer whose centre sits below the ground as solid (a rigid sub-ground half-space;
	// its top face is the reflecting ground). One Z-pass; cheap vs voxelization.
	for (int32 k = 0; k < G.Nz; ++k)
	{
		const double CenterZ = G.Origin.Z + (k + 0.5) * G.CellSize_cm;
		if (CenterZ >= GroundZ)
		{
			continue;
		}
		for (int32 j = 0; j < G.Ny; ++j)
		for (int32 i = 0; i < G.Nx; ++i)
		{
			Solver.SetSolid(i, j, k, true);
		}
	}
}

void UExplosionAcousticSolverComponent::StartSolverWorker(const FVector& Center)
{
	if (!bEnableAcousticSolver)
	{
		return;   // master switch off -> no voxelization / worker on this epicenter
	}

	// Step 7 / 7b -- charge + damage params come from the epicenter's Profile (single source of truth);
	// fall back to defaults if this component lives on a non-epicenter actor / no profile is set. Cached
	// here BEFORE the lead/join decision so we can form THIS detonation's source either way.
	EffectiveCharge_kgTNT = 1.0;
	bProfileWantsDamage   = true;
	CachedBaseBlastDamage = 100.0;
	CachedBlastDamageType = nullptr;
	CachedChargeShape     = FChargeGeometry();   // Phase 5 Step 2 -- default Sphere -> isotropic source
	if (const AExplosionEpicenter* Epi = Cast<AExplosionEpicenter>(GetOwner()))
	{
		if (Epi->Profile)
		{
			EffectiveCharge_kgTNT = Epi->Profile->GetEffectiveTNTMass_kg();
			bProfileWantsDamage   = Epi->Profile->bApplyExplosionDamage;
			CachedBaseBlastDamage = Epi->Profile->BaseBlastDamage;
			CachedBlastDamageType = Epi->Profile->BlastDamageType;
			CachedChargeShape     = Epi->Profile->Geometry;   // Phase 5 Step 2 -- directional acoustic source
		}
	}

	// Phase 5 Step 5b -- if a recent, nearby acoustic LEAD already has a grid, JOIN it: hand it our source
	// and let it grow its grid to span us (its field then covers us). We run NO worker of our own, so the
	// fields don't double-apply. No neighbour -> we become the lead and build exactly as before (the
	// single-blast path is unchanged: a 1-source cluster).
	LODCellBudget = 0;   // Phase 5 Step 8 -- default (full MaxVoxelCells) unless the LOD gate lowers it below
	if (UExplosionLabSubsystem* Lab = UExplosionLabSubsystem::Get(this))
	{
		if (UExplosionAcousticSolverComponent* Lead = Lab->FindJoinableLead(Center))
		{
			StopSolverWorker();   // drop any prior worker of ours; the lead's shared grid covers us now
			Lead->JoinCluster(Center, EffectiveCharge_kgTNT, CachedChargeShape);
			return;
		}

		// Phase 5 Step 8 -- LOD/budget gate (we are about to become a NEW lead). Over the concurrent-grid
		// cap -> analytical-only fallback (the epicenter's Path B + GC throw still run; just no voxel field);
		// otherwise take the distance-scaled cell budget so far blasts voxelize coarser.
		const UExplosionLabSubsystem::FAcousticLODDecision LOD =
			Lab->ResolveAcousticLODForBlast(Center, MaxVoxelCells);
		if (!LOD.bAllowGrid)
		{
			StopSolverWorker();
			Lab->UnregisterAcousticLead(this);
			UE_LOG(LogTemp, Display,
				TEXT("RX Acoustic: over grid budget (%d active) -> analytical-only for this blast."),
				Lab->GetActiveAcousticGridCount());
			return;
		}
		LODCellBudget = LOD.CellBudget;
	}

	ClusterSources.Reset();
	ClusterSources.Add(FAcousticSourceSpec{ Center, EffectiveCharge_kgTNT, CachedChargeShape });
	RebuildSharedGrid();
}

void UExplosionAcousticSolverComponent::RebuildSharedGrid()
{
	if (ClusterSources.Num() == 0)
	{
		return;
	}
	StopSolverWorker();   // stop + join any running worker BEFORE re-initialising the solver below

	// Span all cluster sources: the bounding box centre + half-extent, padded by the per-blast GridExtent
	// so each source keeps its normal grid around it (single source -> centre=source, normal extent). The
	// coarsen-to-budget logic in BuildAndVoxelize handles the bigger extent.
	TArray<FVector, TInlineAllocator<8>> Positions;
	for (const FAcousticSourceSpec& Spec : ClusterSources) { Positions.Add(Spec.Pos); }
	FVector Center        = FVector::ZeroVector;
	double  HalfExtent_cm = 0.0;
	ComputeSharedGridBounds(Positions, GridExtent_m * 100.0, Center, HalfExtent_cm);

	// Re-voxelize (Solver.Init resets StepCount=0 + zeroes the fields, so the blast re-runs from t=0 with
	// ALL sources) and re-centre the grid + re-exclude the (now-moved) simulating bodies.
	BuildAndVoxelize(Center, HalfExtent_cm);

	// Step 7b/8 -- reset geometry-aware damage tracking + probe recording for this run.
	PeakOverpressure_Pa.Reset();
	ProbeHistory.Reset();
	PeakField.Reset();
	bBlastEndHandled = false;
	BlastElapsed_s   = 0.0;

	// Step 8b -- resolve the probe CELL once from the Probe Actor (fixed for this run).
	FIntVector ProbeCell(-1, -1, -1);
	if (bRecordProbe && ProbeActor)
	{
		int32 pi, pj, pk;
		if (Solver.Grid.WorldToCell(ProbeActor->GetActorLocation(), pi, pj, pk))
		{
			ProbeCell = FIntVector(pi, pj, pk);
		}
		else
		{
			UE_LOG(LogTemp, Warning,
				TEXT("RX Acoustic: Probe Actor is outside the voxel grid; no probe recorded."));
		}
	}

	// Build the per-source FBlastSource list (each cell from its world position in the shared grid) and
	// launch the 5a multi-source worker -- the sources superpose in the one field.
	TArray<UE::RealisticExplosions::Voxel::FBlastSource> Sources;
	Sources.Reserve(ClusterSources.Num());
	for (const FAcousticSourceSpec& Spec : ClusterSources)
	{
		UE::RealisticExplosions::Voxel::FBlastSource Src;
		Src.Cell             = Solver.Grid.WorldToCellClamped(Spec.Pos);
		Src.ChargeMass_kgTNT = Spec.Charge_kgTNT;
		Src.Geometry         = EBlastGeometry::FreeAir;
		Src.Shape            = Spec.Shape;
		Sources.Add(Src);
	}
	SourceCell = Sources[0].Cell;   // representative cell for the debug draws

	Worker = new FAcousticFDTDWorker(&Solver, Sources, BlastDuration_s, ProbeCell,
		/*bAccumulateImpulse*/ bDriveForces);
	WorkerThread = FRunnableThread::Create(Worker, TEXT("RXAcousticFDTD"));

	// Register/refresh as an active acoustic lead at the cluster centre (for the join + Path B queries).
	if (UExplosionLabSubsystem* Lab = UExplosionLabSubsystem::Get(this))
	{
		Lab->RegisterAcousticLead(this, Center);
	}
}

void UExplosionAcousticSolverComponent::JoinCluster(const FVector& Pos, double Charge_kgTNT,
	const FChargeGeometry& Shape)
{
	ClusterSources.Add(FAcousticSourceSpec{ Pos, Charge_kgTNT, Shape });
	RebuildSharedGrid();   // grow the grid to span the new source + re-run with all of them
	UE_LOG(LogTemp, Display, TEXT("RX Acoustic: joined cluster -> %d source(s) in one shared grid."),
		ClusterSources.Num());
}

void UExplosionAcousticSolverComponent::ComputeSharedGridBounds(TArrayView<const FVector> SourcePositions,
	double Margin_cm, FVector& OutCenter, double& OutHalfExtent_cm)
{
	if (SourcePositions.Num() == 0)
	{
		OutCenter        = FVector::ZeroVector;
		OutHalfExtent_cm = Margin_cm;
		return;
	}
	FVector Min = SourcePositions[0];
	FVector Max = SourcePositions[0];
	for (const FVector& P : SourcePositions)
	{
		Min = Min.ComponentMin(P);
		Max = Max.ComponentMax(P);
	}
	OutCenter = 0.5 * (Min + Max);
	const FVector Half = 0.5 * (Max - Min);
	OutHalfExtent_cm = FMath::Max3(Half.X, Half.Y, Half.Z) + Margin_cm;
}

void UExplosionAcousticSolverComponent::StopSolverWorker()
{
	if (WorkerThread)
	{
		if (Worker)
		{
			Worker->Stop();
		}
		WorkerThread->WaitForCompletion();
		delete WorkerThread;
		WorkerThread = nullptr;
	}
	if (Worker)
	{
		delete Worker;
		Worker = nullptr;
	}
}

int32 UExplosionAcousticSolverComponent::GetSolidCellCount() const
{
	int32 Count = 0;
	for (const uint8 S : Solver.Solid)
	{
		Count += (S != 0) ? 1 : 0;
	}
	return Count;
}

void UExplosionAcousticSolverComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	if (Worker)
	{
		BlastElapsed_s += DeltaTime;
		Worker->SetElapsedTarget(BlastElapsed_s);

		// Phase 4 Step 6 -- report the worker's average voxel-FDTD step time to the Lab subsystem; the
		// solver's per-frame perf sample folds it in (PushPerfSample), so the monitor shows voxel cost.
		if (UExplosionLabSubsystem* Lab = UExplosionLabSubsystem::Get(this))
		{
			Lab->SetLatestVoxelStepMs(static_cast<float>(Worker->FetchAvgStepMs()));
		}
	}
	if (bDrawVoxelization && bVoxelized)
	{
		DrawVoxelizationDebug();
	}

	// Fetch the latest published field once, then use it for damage / probe / the debug slice. Forces
	// are NOT applied per-tick anymore: the wave's impulse is integrated at FDTD resolution on the
	// worker and applied once at blast end (ApplyFieldImpulses), so the throw is frame-rate-independent.
	if (Worker && (bApplyFieldDamage || bRecordProbe || bDrawPressureField)
		&& Worker->FetchSnapshot(FieldSnapshot))
	{
		if (bApplyFieldDamage)  { AccumulatePeakOverpressure(); }
		if (bRecordProbe)       { RecordProbeSample(); }
		if (bDrawPressureField)
		{
			// Accumulate the per-cell peak |p| for the peak-hold reach map, then draw the slice.
			if (PeakField.Num() != FieldSnapshot.Num())
			{
				PeakField.Init(0.0f, FieldSnapshot.Num());
			}
			for (int32 c = 0; c < FieldSnapshot.Num(); ++c)
			{
				PeakField[c] = FMath::Max(PeakField[c], FMath::Abs(FieldSnapshot[c]));
			}
			DrawPressureSliceDebug();
		}
	}

	// Apply geometry-aware damage + report the probe ONCE the worker has simulated the FULL blast
	// duration (not merely when wall-clock BlastElapsed elapses). At normal speed a large grid lags
	// real time, so gating on the worker's completion gives the complete, frame-rate-independent
	// probe history + peak overpressure (otherwise the report grabs a truncated early-time history).
	if (Worker && !bBlastEndHandled && Worker->IsFinished())
	{
		if (bDriveForces)      { ApplyFieldImpulses(); }
		if (bApplyFieldDamage) { ApplyFieldDamage(); }
		if (bRecordProbe)      { ReportProbe(); }
		bBlastEndHandled = true;
		// Phase 5 Step 5b -- blast over: free our acoustic-lead slot so later detonations don't join a
		// finished grid (and Path B stops deferring in-grid bodies to it).
		if (UExplosionLabSubsystem* Lab = UExplosionLabSubsystem::Get(this))
		{
			Lab->UnregisterAcousticLead(this);
		}
	}
}

void UExplosionAcousticSolverComponent::ApplyFieldImpulses()
{
	UWorld* World = GetWorld();
	const FExplosionVoxelGrid& G = Solver.Grid;
	if (!World || !Worker)
	{
		return;
	}

	// Fetch the worker's completed per-cell momentum-flux impulse J(c) = integral (p*v)/c dt (FDTD
	// resolution -> frame-rate-independent). One AddImpulse per in-grid rigid body at its cell.
	TArray<FVector3f> Impulse;
	if (!Worker->FetchImpulseField(Impulse) || Impulse.Num() != G.NumCells())
	{
		return;
	}
	const FBox Bounds = G.WorldBounds();

	FCollisionObjectQueryParams ObjParams;
	ObjParams.AddObjectTypesToQuery(ECC_PhysicsBody);
	ObjParams.AddObjectTypesToQuery(ECC_WorldDynamic);
	const FCollisionQueryParams QParams(FName(TEXT("RXAcousticImpulse")), /*bTraceComplex*/ false);

	TArray<FOverlapResult> Overlaps;
	World->OverlapMultiByObjectType(Overlaps, Bounds.GetCenter(), FQuat::Identity, ObjParams,
		FCollisionShape::MakeBox(Bounds.GetExtent()), QParams);

	TSet<UPrimitiveComponent*> Done;
	int32 Hit = 0;
	for (const FOverlapResult& R : Overlaps)
	{
		UPrimitiveComponent* Prim = R.GetComponent();
		if (!Prim || !Prim->IsSimulatingPhysics() || Prim->IsA<UGeometryCollectionComponent>())
		{
			continue;   // GCs are owned by the crumble path (Path A2)
		}
		if (Done.Contains(Prim))
		{
			continue;
		}
		Done.Add(Prim);

		int32 i, j, k;
		if (!G.WorldToCell(Prim->GetComponentLocation(), i, j, k))
		{
			continue;   // body not inside the grid this frame
		}
		// J = integral(p*v)/c dt * gain (gain = lumped effective area; units (Pa.s)*m^2 -> N.s impulse).
		const FVector J = FVector(Impulse[G.Index(i, j, k)]) * AcousticForceGain;
		if (!J.IsNearlyZero())
		{
			Prim->AddImpulse(J, NAME_None, /*bVelChange*/ false);
			++Hit;
		}
	}
	UE_LOG(LogTemp, Display, TEXT("RX Acoustic: integrated field impulse -> %d body(ies)."), Hit);
}

bool UExplosionAcousticSolverComponent::IsActiveAndContains(const FVector& WorldPos) const
{
	return (Worker != nullptr) && bVoxelized && Solver.Grid.WorldBounds().IsInside(WorldPos);
}

void UExplosionAcousticSolverComponent::AccumulatePeakOverpressure()
{
	UWorld* World = GetWorld();
	const FExplosionVoxelGrid& G = Solver.Grid;
	if (!World || FieldSnapshot.Num() != G.NumCells())
	{
		return;
	}
	const FBox Bounds = G.WorldBounds();

	FCollisionObjectQueryParams ObjParams;
	ObjParams.AddObjectTypesToQuery(ECC_Pawn);
	ObjParams.AddObjectTypesToQuery(ECC_PhysicsBody);
	ObjParams.AddObjectTypesToQuery(ECC_WorldDynamic);
	ObjParams.AddObjectTypesToQuery(ECC_Vehicle);
	const FCollisionQueryParams QParams(FName(TEXT("RXAcousticDamage")), /*bTraceComplex*/ false);

	TArray<FOverlapResult> Overlaps;
	World->OverlapMultiByObjectType(Overlaps, Bounds.GetCenter(), FQuat::Identity, ObjParams,
		FCollisionShape::MakeBox(Bounds.GetExtent()), QParams);

	for (const FOverlapResult& R : Overlaps)
	{
		const UPrimitiveComponent* Prim = R.GetComponent();
		if (Prim && Prim->IsA<UGeometryCollectionComponent>())
		{
			continue;   // GCs are handled by the crumble path, not HP damage
		}
		AActor* A = R.GetActor();
		if (!A || A == GetOwner())
		{
			continue;
		}
		const float P = FMath::Abs(UE::RealisticExplosions::Voxel::SamplePressureAt(
			G, FieldSnapshot, A->GetActorLocation()));
		float& Peak = PeakOverpressure_Pa.FindOrAdd(A);
		Peak = FMath::Max(Peak, P);
	}
}

void UExplosionAcousticSolverComponent::ApplyFieldDamage()
{
	if (!bProfileWantsDamage || CachedBaseBlastDamage <= 0.0)
	{
		return;
	}
	AActor* Causer = GetOwner();
	TSubclassOf<UDamageType> DT = CachedBlastDamageType;
	if (!DT.Get())
	{
		DT = UExplosionBlastDamageType::StaticClass();
	}

	int32 Hit = 0;
	for (const TPair<TWeakObjectPtr<AActor>, float>& Pair : PeakOverpressure_Pa)
	{
		AActor* A = Pair.Key.Get();
		if (!A)
		{
			continue;
		}
		const double Frac = UExplosionSolverComponent::ComputeOverpressureDamageFractionFromPressure(
			Pair.Value,
			UE::RealisticExplosions::BlastInjury::Pso_InjuryThreshold_Pa,
			UE::RealisticExplosions::BlastInjury::Pso_Lethal_Pa);
		if (Frac > 0.0)
		{
			UGameplayStatics::ApplyDamage(A, static_cast<float>(CachedBaseBlastDamage * Frac),
				nullptr, Causer, DT);
			++Hit;
		}
	}
	UE_LOG(LogTemp, Display, TEXT("RX Acoustic: geometry-aware overpressure damage -> %d actor(s)."), Hit);
}

void UExplosionAcousticSolverComponent::RecordProbeSample()
{
	// Step 8b -- the pressure history is now recorded by the worker at dt resolution (see ReportProbe);
	// the game-thread tick only draws the probe marker so you can see where it is measuring.
	if (!ProbeActor)
	{
		return;
	}
	if (UWorld* World = GetWorld())
	{
		DrawDebugSphere(World, ProbeActor->GetActorLocation(), 15.0f, 8, FColor::Yellow,
			/*bPersistent*/ false, /*LifeTime*/ -1.0f);
	}
}

void UExplosionAcousticSolverComponent::ReportProbe()
{
	// Step 8b -- fetch the worker's fine-resolution (per-step) probe history and analyze it. Times are
	// reconstructed from the solver timestep (one sample per dt), giving sub-ms resolution -- enough to
	// resolve the direct pulse from the secondary (wall-reflection) peak.
	TArray<float> Fine;
	if (!Worker || !Worker->FetchProbeHistory(Fine) || Fine.Num() == 0)
	{
		if (bRecordProbe)
		{
			UE_LOG(LogTemp, Display,
				TEXT("RX Acoustic probe: no samples (probe unset or outside the voxel grid)."));
		}
		return;
	}
	float DirectP = 0.0f, SecondaryP = 0.0f;
	int32 DirectIdx = INDEX_NONE, SecondaryIdx = INDEX_NONE;
	UE::RealisticExplosions::Voxel::AnalyzeReverberation(Fine, DirectP, DirectIdx, SecondaryP, SecondaryIdx);

	const double dt_ms = Solver.dt_s * 1000.0;
	const float T1 = (DirectIdx    != INDEX_NONE) ? static_cast<float>(DirectIdx    * dt_ms) : 0.0f;
	const float T2 = (SecondaryIdx != INDEX_NONE) ? static_cast<float>(SecondaryIdx * dt_ms) : 0.0f;
	if (SecondaryIdx != INDEX_NONE)
	{
		UE_LOG(LogTemp, Display,
			TEXT("RX Acoustic probe: direct |p|=%.1f Pa @ %.1f ms; SECONDARY |p|=%.1f Pa @ %.1f ms (reverberation delay %.1f ms)."),
			DirectP, T1, SecondaryP, T2, T2 - T1);
	}
	else
	{
		UE_LOG(LogTemp, Display,
			TEXT("RX Acoustic probe: direct |p|=%.1f Pa @ %.1f ms; no secondary peak detected (open / weakly reverberant)."),
			DirectP, T1);
	}
}

void UExplosionAcousticSolverComponent::DrawVoxelizationDebug() const
{
	if (!UExplosionLabDeveloperSettings::Get()->bMasterDebugEnable) { return; }   // Step 3 master gate
	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const FExplosionVoxelGrid& G = Solver.Grid;
	const FVector BoxExtent(static_cast<float>(G.CellSize_cm * 0.5));

	static const int32 DI[6] = { 1, -1, 0, 0, 0, 0 };
	static const int32 DJ[6] = { 0, 0, 1, -1, 0, 0 };
	static const int32 DK[6] = { 0, 0, 0, 0, 1, -1 };

	// SURFACE solid cell = a solid cell with >= 1 air / out-of-bounds neighbour (traces the wall
	// surface, not the filled volume).
	auto IsSurface = [&](int32 i, int32 j, int32 k) -> bool
	{
		if (Solver.Solid[G.Index(i, j, k)] == 0)
		{
			return false;
		}
		for (int32 n = 0; n < 6; ++n)
		{
			const int32 ni = i + DI[n], nj = j + DJ[n], nk = k + DK[n];
			if (!G.InBounds(ni, nj, nk) || Solver.Solid[G.Index(ni, nj, nk)] == 0)
			{
				return true;
			}
		}
		return false;
	};

	// Pass 1: count surface cells so the fixed draw budget spreads across ALL surfaces (floor + walls
	// + ceiling) -- iterating bottom-up with a hard cap would otherwise spend it all on the floor.
	int32 SurfCount = 0;
	for (int32 k = 0; k < G.Nz; ++k)
	for (int32 j = 0; j < G.Ny; ++j)
	for (int32 i = 0; i < G.Nx; ++i)
	{
		if (IsSurface(i, j, k)) { ++SurfCount; }
	}
	if (SurfCount == 0)
	{
		return;
	}
	const int32 MaxDraw = 3000;
	const int32 Stride  = FMath::Max(1, SurfCount / MaxDraw);

	// Pass 2: draw every Stride-th surface cell (uniformly distributed over the whole shell).
	int32 Seen = 0;
	for (int32 k = 0; k < G.Nz; ++k)
	for (int32 j = 0; j < G.Ny; ++j)
	for (int32 i = 0; i < G.Nx; ++i)
	{
		if (!IsSurface(i, j, k))
		{
			continue;
		}
		if ((Seen++ % Stride) != 0)
		{
			continue;
		}
		DrawDebugBox(World, G.CellCenterToWorld(i, j, k), BoxExtent, FColor::Cyan,
			/*bPersistent*/ false, /*LifeTime*/ -1.0f, /*DepthPriority*/ 0, /*Thickness*/ 1.0f);
	}
}

void UExplosionAcousticSolverComponent::DrawPressureSliceDebug()
{
	if (!UExplosionLabDeveloperSettings::Get()->bMasterDebugEnable) { return; }   // Step 3 master gate
	const UWorld* World = GetWorld();
	const FExplosionVoxelGrid& G = Solver.Grid;
	if (!World || FieldSnapshot.Num() != G.NumCells())
	{
		return;
	}
	// Peak-hold (persistent reach map) uses PeakField; otherwise the instantaneous (signed) snapshot.
	const bool bPeak = bDrawPressurePeakHold && PeakField.Num() == G.NumCells();
	const TArray<float>& Src = bPeak ? PeakField : FieldSnapshot;
	if (Src.Num() != G.NumCells())
	{
		return;
	}
	const int32 k = FMath::Clamp(SourceCell.Z, 0, G.Nz - 1);

	// Normalize colour to the slice's max |p|.
	float MaxAbs = 1.0e-3f;
	for (int32 j = 0; j < G.Ny; ++j)
	for (int32 i = 0; i < G.Nx; ++i)
	{
		MaxAbs = FMath::Max(MaxAbs, FMath::Abs(Src[G.Index(i, j, k)]));
	}

	// Draw the WHOLE air slice (no |p| threshold removal) coloured by pressure, so the compression
	// front / suction tail / undisturbed region are all visible. Cost-capped by a stride over the
	// drawable cells; DrawDebugPoint (cell-sized) is far cheaper than per-cell wireframe boxes.
	// Instantaneous: draw ALL air cells (no cutoff -- a continuous coloured sheet, no flicker).
	// Peak-hold: drop numerical dust so the reach map shows only where the wave MEANINGFULLY reached.
	const float DrawCut = bPeak ? 0.02f * MaxAbs : 0.0f;
	int32 Drawable = 0;
	for (int32 j = 0; j < G.Ny; ++j)
	for (int32 i = 0; i < G.Nx; ++i)
	{
		if (Solver.IsSolid(i, j, k)) { continue; }
		const float A = FMath::Abs(Src[G.Index(i, j, k)]);
		if (A < DrawCut) { continue; }
		++Drawable;
	}
	if (Drawable == 0)
	{
		return;
	}
	const int32 MaxDraw = 6000;
	const int32 Stride  = FMath::Max(1, Drawable / MaxDraw);
	const float PointSize = static_cast<float>(G.CellSize_cm);

	int32 Seen = 0;
	for (int32 j = 0; j < G.Ny; ++j)
	for (int32 i = 0; i < G.Nx; ++i)
	{
		if (Solver.IsSolid(i, j, k)) { continue; }
		const float P = Src[G.Index(i, j, k)];
		if (FMath::Abs(P) < DrawCut) { continue; }
		if ((Seen++ % Stride) != 0) { continue; }
		const FColor Col = UE::RealisticExplosions::Voxel::PressureToDebugColor(P, MaxAbs, /*bSigned*/ !bPeak);
		DrawDebugPoint(World, G.CellCenterToWorld(i, j, k), PointSize, Col,
			/*bPersistent*/ false, /*LifeTime*/ -1.0f);
	}
}
