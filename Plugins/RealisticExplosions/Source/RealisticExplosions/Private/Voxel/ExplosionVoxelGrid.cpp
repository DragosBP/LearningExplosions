#include "Voxel/ExplosionVoxelGrid.h"

void FExplosionVoxelGrid::Init(const FVector& InOrigin, double InCellSize_cm, int32 InNx, int32 InNy, int32 InNz)
{
	Origin      = InOrigin;
	CellSize_cm = InCellSize_cm;
	Nx          = FMath::Max(InNx, 0);
	Ny          = FMath::Max(InNy, 0);
	Nz          = FMath::Max(InNz, 0);
}

FVector FExplosionVoxelGrid::CellCenterToWorld(int32 i, int32 j, int32 k) const
{
	return Origin + FVector(
		(static_cast<double>(i) + 0.5) * CellSize_cm,
		(static_cast<double>(j) + 0.5) * CellSize_cm,
		(static_cast<double>(k) + 0.5) * CellSize_cm);
}

bool FExplosionVoxelGrid::WorldToCell(const FVector& World, int32& OutI, int32& OutJ, int32& OutK) const
{
	const FVector Local = (World - Origin) / CellSize_cm;
	OutI = static_cast<int32>(FMath::FloorToDouble(Local.X));
	OutJ = static_cast<int32>(FMath::FloorToDouble(Local.Y));
	OutK = static_cast<int32>(FMath::FloorToDouble(Local.Z));
	return InBounds(OutI, OutJ, OutK);
}

FIntVector FExplosionVoxelGrid::WorldToCellClamped(const FVector& World) const
{
	const FVector Local = (World - Origin) / CellSize_cm;
	return FIntVector(
		FMath::Clamp(static_cast<int32>(FMath::FloorToDouble(Local.X)), 0, Nx - 1),
		FMath::Clamp(static_cast<int32>(FMath::FloorToDouble(Local.Y)), 0, Ny - 1),
		FMath::Clamp(static_cast<int32>(FMath::FloorToDouble(Local.Z)), 0, Nz - 1));
}

FBox FExplosionVoxelGrid::WorldBounds() const
{
	return FBox(Origin, Origin + FVector(Nx * CellSize_cm, Ny * CellSize_cm, Nz * CellSize_cm));
}

void FExplosionVoxelGrid::AllocateScalar(TArray<float>& Field) const
{
	Field.Reset();
	Field.SetNumZeroed(NumCells());
}
