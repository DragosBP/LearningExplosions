#include "Voxel/VoxelizeScene.h"
#include "Engine/World.h"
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
	const float Half = static_cast<float>(Grid.CellSize_cm * 0.5);
	// Build the ignore list once -- the probe marker + the epicenter must NOT be voxelized as walls
	// (a WorldStatic marker would otherwise mark its own cells solid, e.g. the probe sphere).
	FCollisionQueryParams Params(FName(TEXT("RXVoxelize")), /*bTraceComplex*/ false);
	Params.AddIgnoredActors(IgnoreActors);
	RasterizeSolidMask(Grid, OutSolid, [World, Channel, Half, &Params](const FVector& Center) -> bool
	{
		return IsWorldPointSolid(World, Center, Channel, Half, Params);
	});
}
}
