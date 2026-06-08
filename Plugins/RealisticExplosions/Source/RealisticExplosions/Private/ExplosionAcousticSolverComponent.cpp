#include "ExplosionAcousticSolverComponent.h"
#include "Voxel/VoxelizeScene.h"
#include "Voxel/BlastFDTDDriver.h"
#include "Voxel/FieldSampling.h"
#include "ExplosionEpicenter.h"
#include "ExplosionProfile.h"
#include "ExplosionSolverComponent.h"     // ComputeOverpressureDamageFractionFromPressure (static)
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
	FAcousticFDTDWorker(FAcousticFDTDSolver* InSolver, const FIntVector& InSourceCell,
		double InChargeMass_kgTNT, EBlastGeometry InGeometry, double InMaxDuration_s)
		: Solver(InSolver)
		, SourceCell(InSourceCell)
		, ChargeMass_kgTNT(InChargeMass_kgTNT)
		, Geometry(InGeometry)
		, MaxDuration_s(InMaxDuration_s)
	{}

	virtual uint32 Run() override
	{
		if (!Solver || Solver->dt_s <= 0.0)
		{
			return 0;
		}
		while (!bStop.load() && Solver->StepCount * Solver->dt_s < MaxDuration_s)
		{
			const double SimT   = Solver->StepCount * Solver->dt_s;
			const double Target = FMath::Min(ElapsedTarget.load(), MaxDuration_s);
			if (SimT < Target)
			{
				// Advance a bounded slice (<= 5 ms sim) then publish, so the game thread sees progress.
				const double SliceTarget = FMath::Min(Target, SimT + 0.005);
				UE::RealisticExplosions::Voxel::AdvanceBlast(*Solver, SourceCell, ChargeMass_kgTNT, Geometry, SliceTarget);
				Publish();
			}
			else
			{
				FPlatformProcess::Sleep(0.0005f);   // caught up to real time -- wait for the clock
			}
		}
		Publish();
		return 0;
	}

	virtual void Stop() override { bStop.store(true); }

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

private:
	void Publish()
	{
		FScopeLock Lock(&PublishLock);
		Snapshot = Solver->Pressure;
	}

	FAcousticFDTDSolver* Solver = nullptr;
	FIntVector SourceCell;
	double ChargeMass_kgTNT = 1.0;
	EBlastGeometry Geometry = EBlastGeometry::FreeAir;
	double MaxDuration_s = 0.5;

	std::atomic<double> ElapsedTarget{ 0.0 };
	std::atomic<bool>   bStop{ false };
	FCriticalSection    PublishLock;
	TArray<float>       Snapshot;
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
	Super::EndPlay(EndPlayReason);
}

void UExplosionAcousticSolverComponent::BuildAndVoxelize(const FVector& Center)
{
	const double Extent_cm = GridExtent_m * 100.0;
	const double dx        = FMath::Max(CellSize_cm, 1.0);
	const int32  N         = FMath::Max(1, FMath::RoundToInt((2.0 * Extent_cm) / dx));
	const FVector Origin   = Center - FVector(Extent_cm);

	FExplosionVoxelGrid Grid;
	Grid.Init(Origin, dx, N, N, N);
	Solver.Init(Grid,
		UE::RealisticExplosions::Atmosphere::RhoAir_kgm3,
		UE::RealisticExplosions::Atmosphere::c0_mps,
		0.5);

	UE::RealisticExplosions::Voxel::VoxelizeSceneIntoMask(GetWorld(), Solver.Grid, Solver.Solid, ECC_WorldStatic);
	bVoxelized = true;

	UE_LOG(LogTemp, Display, TEXT("RX Acoustic: voxelized %dx%dx%d grid (dx=%.1f cm), %d solid cells."),
		N, N, N, dx, GetSolidCellCount());
}

void UExplosionAcousticSolverComponent::StartSolverWorker(const FVector& Center)
{
	if (!bEnableAcousticSolver)
	{
		return;   // master switch off -> no voxelization / worker on this epicenter
	}
	if (!bVoxelized)
	{
		BuildAndVoxelize(Center);
	}
	StopSolverWorker();   // safety: never leak a prior worker

	// Step 7 / 7b -- charge + damage params come from the epicenter's Profile (single source of truth);
	// fall back to defaults if this component lives on a non-epicenter actor / no profile is set.
	EffectiveCharge_kgTNT = 1.0;
	bProfileWantsDamage   = true;
	CachedBaseBlastDamage = 100.0;
	CachedBlastDamageType = nullptr;
	if (const AExplosionEpicenter* Epi = Cast<AExplosionEpicenter>(GetOwner()))
	{
		if (Epi->Profile)
		{
			EffectiveCharge_kgTNT = Epi->Profile->GetEffectiveTNTMass_kg();
			bProfileWantsDamage   = Epi->Profile->bApplyExplosionDamage;
			CachedBaseBlastDamage = Epi->Profile->BaseBlastDamage;
			CachedBlastDamageType = Epi->Profile->BlastDamageType;
		}
	}

	// Step 7b -- reset geometry-aware damage tracking for this run.
	PeakOverpressure_Pa.Reset();
	bDamageApplied = false;

	SourceCell     = Solver.Grid.WorldToCellClamped(Center);
	BlastElapsed_s = 0.0;

	Worker = new FAcousticFDTDWorker(&Solver, SourceCell, EffectiveCharge_kgTNT,
		EBlastGeometry::FreeAir, BlastDuration_s);
	WorkerThread = FRunnableThread::Create(Worker, TEXT("RXAcousticFDTD"));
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
	}
	if (bDrawVoxelization && bVoxelized)
	{
		DrawVoxelizationDebug();
	}

	// Fetch the latest published field once, then use it for forces / damage tracking / the debug slice.
	if (Worker && (bDriveForces || bApplyFieldDamage || bDrawPressureField) && Worker->FetchSnapshot(FieldSnapshot))
	{
		if (bDriveForces)       { ApplyFieldForces(); }
		if (bApplyFieldDamage)  { AccumulatePeakOverpressure(); }
		if (bDrawPressureField) { DrawPressureSliceDebug(); }
	}

	// Apply the geometry-aware overpressure damage once, after the blast window has elapsed.
	if (Worker && bApplyFieldDamage && !bDamageApplied && BlastElapsed_s >= BlastDuration_s)
	{
		ApplyFieldDamage();
		bDamageApplied = true;
	}
}

void UExplosionAcousticSolverComponent::ApplyFieldForces()
{
	UWorld* World = GetWorld();
	const FExplosionVoxelGrid& G = Solver.Grid;
	if (!World || FieldSnapshot.Num() != G.NumCells())
	{
		return;
	}
	const FBox Bounds = G.WorldBounds();

	FCollisionObjectQueryParams ObjParams;
	ObjParams.AddObjectTypesToQuery(ECC_PhysicsBody);
	ObjParams.AddObjectTypesToQuery(ECC_WorldDynamic);
	const FCollisionQueryParams QParams(FName(TEXT("RXAcousticForces")), /*bTraceComplex*/ false);

	TArray<FOverlapResult> Overlaps;
	World->OverlapMultiByObjectType(Overlaps, Bounds.GetCenter(), FQuat::Identity, ObjParams,
		FCollisionShape::MakeBox(Bounds.GetExtent()), QParams);

	TSet<UPrimitiveComponent*> Done;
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

		const FVector F = UE::RealisticExplosions::Voxel::SampleFieldForce(
			G, FieldSnapshot, Prim->GetComponentLocation(), AcousticForceGain);
		if (!F.IsNearlyZero())
		{
			Prim->AddForce(F);
		}
	}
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

void UExplosionAcousticSolverComponent::DrawVoxelizationDebug() const
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const FExplosionVoxelGrid& G = Solver.Grid;
	const FVector BoxExtent(static_cast<float>(G.CellSize_cm * 0.5));

	// Draw only SURFACE solid cells (a solid cell with >= 1 air / out-of-bounds neighbour) so we trace
	// the wall surface, not the filled volume -- and cap the count (avoid the persistent-draw crash).
	static const int32 DI[6] = { 1, -1, 0, 0, 0, 0 };
	static const int32 DJ[6] = { 0, 0, 1, -1, 0, 0 };
	static const int32 DK[6] = { 0, 0, 0, 0, 1, -1 };
	const int32 MaxDraw = 3000;
	int32 Drawn = 0;

	for (int32 k = 0; k < G.Nz && Drawn < MaxDraw; ++k)
	for (int32 j = 0; j < G.Ny && Drawn < MaxDraw; ++j)
	for (int32 i = 0; i < G.Nx && Drawn < MaxDraw; ++i)
	{
		if (Solver.Solid[G.Index(i, j, k)] == 0)
		{
			continue;
		}
		bool bSurface = false;
		for (int32 n = 0; n < 6; ++n)
		{
			const int32 ni = i + DI[n], nj = j + DJ[n], nk = k + DK[n];
			if (!G.InBounds(ni, nj, nk) || Solver.Solid[G.Index(ni, nj, nk)] == 0)
			{
				bSurface = true;
				break;
			}
		}
		if (!bSurface)
		{
			continue;
		}
		DrawDebugBox(World, G.CellCenterToWorld(i, j, k), BoxExtent, FColor::Cyan,
			/*bPersistent*/ false, /*LifeTime*/ -1.0f, /*DepthPriority*/ 0, /*Thickness*/ 1.0f);
		++Drawn;
	}
}

void UExplosionAcousticSolverComponent::DrawPressureSliceDebug()
{
	const UWorld* World = GetWorld();
	const FExplosionVoxelGrid& G = Solver.Grid;
	if (!World || FieldSnapshot.Num() != G.NumCells())
	{
		return;
	}
	const int32 k = FMath::Clamp(SourceCell.Z, 0, G.Nz - 1);

	float MaxAbs = 1.0e-3f;
	for (const float P : FieldSnapshot)
	{
		MaxAbs = FMath::Max(MaxAbs, FMath::Abs(P));
	}
	const float Thresh = 0.03f * MaxAbs;
	const FVector BoxExtent(static_cast<float>(G.CellSize_cm * 0.5));
	const int32 MaxDraw = 3000;
	int32 Drawn = 0;

	for (int32 j = 0; j < G.Ny && Drawn < MaxDraw; ++j)
	for (int32 i = 0; i < G.Nx && Drawn < MaxDraw; ++i)
	{
		const float P = FieldSnapshot[G.Index(i, j, k)];
		if (FMath::Abs(P) < Thresh)
		{
			continue;
		}
		const float T   = FMath::Clamp(FMath::Abs(P) / MaxAbs, 0.0f, 1.0f);
		const FColor Col = FLinearColor(T, 0.0f, 1.0f - T).ToFColor(true);   // blue (low) -> red (high)
		DrawDebugBox(World, G.CellCenterToWorld(i, j, k), BoxExtent, Col,
			/*bPersistent*/ false, /*LifeTime*/ -1.0f, /*DepthPriority*/ 0, /*Thickness*/ 1.0f);
		++Drawn;
	}
}
