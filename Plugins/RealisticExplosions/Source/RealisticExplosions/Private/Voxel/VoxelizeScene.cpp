#include "Voxel/VoxelizeScene.h"
#include "Engine/World.h"
#include "Engine/OverlapResult.h"           // Phase 5 Step 7f -- FOverlapResult (bounded gather)
#include "Components/PrimitiveComponent.h"  // Phase 5 Step 7f -- UPrimitiveComponent::Bounds
#include "CollisionShape.h"
#include "CollisionQueryParams.h"
#include "GameFramework/Actor.h"

namespace UE::RealisticExplosions::Voxel
{
void RasterizeSolidMask(const FExplosionVoxelGrid& Grid, TArray<uint8>& OutSolid,
	TFunctionRef<bool(const FVector& WorldCenter)> IsSolidAtWorld)
{
	OutSolid.Reset();
	OutSolid.SetNumZeroed(Grid.NumCells());
	for (int32 k = 0; k < Grid.Nz; ++k)
	for (int32 j = 0; j < Grid.Ny; ++j)
	for (int32 i = 0; i < Grid.Nx; ++i)
	{
		if (IsSolidAtWorld(Grid.CellCenterToWorld(i, j, k)))
		{
			OutSolid[Grid.Index(i, j, k)] = 1;
		}
	}
}

bool IsWorldPointSolid(const UWorld* World, const FVector& P, ECollisionChannel Channel,
	float HalfExtent_cm, const FCollisionQueryParams& QueryParams)
{
	if (!World)
	{
		return false;
	}
	const FCollisionShape Box = FCollisionShape::MakeBox(FVector(HalfExtent_cm));
	return World->OverlapBlockingTestByChannel(P, FQuat::Identity, Channel, Box, QueryParams);
}

void VoxelizeSceneIntoMask(const UWorld* World, const FExplosionVoxelGrid& Grid,
	TArray<uint8>& OutSolid, ECollisionChannel Channel, const TArray<AActor*>& IgnoreActors)
{
	OutSolid.Reset();
	OutSolid.SetNumZeroed(Grid.NumCells());
	if (!World || !Grid.IsValid())
	{
		return;
	}

	const float Half = static_cast<float>(Grid.CellSize_cm * 0.5);
	// Ignore list -- the probe marker + the epicenter (and simulating bodies, added by the caller) must NOT
	// be voxelized as walls; a WorldStatic marker would otherwise mark its own cells solid.
	FCollisionQueryParams Params(FName(TEXT("RXVoxelize")), /*bTraceComplex*/ false);
	Params.AddIgnoredActors(IgnoreActors);

	// Phase 5 Step 7f -- a cell can only be SOLID where a collider is, i.e. inside some in-grid collider's
	// bounds; the (mostly air) rest always tests 0. So gather the in-grid colliders with ONE broadphase
	// query, then run the per-cell overlap test ONLY over each collider's cell-AABB (padded by a cell so
	// boundary cells aren't missed). Identical mask to a full-grid walk, with queries proportional to the
	// near-geometry cell count -- 10-100x fewer for air-dominated blast scenes (kills the voxelization hitch).
	// Including non-blocking touches is harmless: their cells just test 0 (IsWorldPointSolid is a blocking test).
	const FBox GridBox = Grid.WorldBounds();
	TArray<FOverlapResult> Overlaps;
	World->OverlapMultiByChannel(Overlaps, GridBox.GetCenter(), FQuat::Identity, Channel,
		FCollisionShape::MakeBox(GridBox.GetExtent()), Params);

	for (const FOverlapResult& R : Overlaps)
	{
		const UPrimitiveComponent* Prim = R.GetComponent();
		if (!Prim)
		{
			continue;
		}
		const FBox AABB = Prim->Bounds.GetBox().ExpandBy(Grid.CellSize_cm);   // pad: don't miss boundary cells
		const FIntVector CMin = Grid.WorldToCellClamped(AABB.Min);
		const FIntVector CMax = Grid.WorldToCellClamped(AABB.Max);
		const int32 iMin = FMath::Max(0, CMin.X), iMax = FMath::Min(Grid.Nx - 1, CMax.X);
		const int32 jMin = FMath::Max(0, CMin.Y), jMax = FMath::Min(Grid.Ny - 1, CMax.Y);
		const int32 kMin = FMath::Max(0, CMin.Z), kMax = FMath::Min(Grid.Nz - 1, CMax.Z);
		for (int32 k = kMin; k <= kMax; ++k)
		for (int32 j = jMin; j <= jMax; ++j)
		for (int32 i = iMin; i <= iMax; ++i)
		{
			const int32 Idx = Grid.Index(i, j, k);
			if (OutSolid[Idx])
			{
				continue;   // already marked by an earlier collider's AABB
			}
			if (IsWorldPointSolid(World, Grid.CellCenterToWorld(i, j, k), Channel, Half, Params))
			{
				OutSolid[Idx] = 1;
			}
		}
	}
}
}
