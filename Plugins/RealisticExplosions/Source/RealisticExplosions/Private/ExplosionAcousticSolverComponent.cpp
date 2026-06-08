#include "ExplosionAcousticSolverComponent.h"
#include "Voxel/VoxelizeScene.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "DrawDebugHelpers.h"

UExplosionAcousticSolverComponent::UExplosionAcousticSolverComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
}

void UExplosionAcousticSolverComponent::BeginPlay()
{
	Super::BeginPlay();
	if (const AActor* Owner = GetOwner())
	{
		BuildAndVoxelize(Owner->GetActorLocation());
	}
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
	if (bDrawVoxelization && bVoxelized)
	{
		DrawVoxelizationDebug();
	}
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
