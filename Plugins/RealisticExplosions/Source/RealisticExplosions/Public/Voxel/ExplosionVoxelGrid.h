#pragma once

#include "CoreMinimal.h"

/**
 * Phase 3 (Step 1) -- a uniform, dimension-generic voxel grid for the acoustic FDTD solver.
 *
 * Plain C++ value type (NO UObject) so the solver core can be unit-tested without a world, mirroring
 * the pure-function style of UExplosionMathLibrary. Later Phase 3 steps add the staggered velocity /
 * pressure fields and the leapfrog FDTD update on top of this grid; Step 1 is just the geometry +
 * indexing every later step builds on.
 *
 * Conventions:
 *   - World units are centimetres (UE default).
 *   - Origin is the MIN corner of cell (0,0,0); a cell's sample point is its CENTRE.
 *   - Flat index runs i (X) fastest, then j (Y), then k (Z):  idx = i + Nx*(j + Ny*k).
 *   - Set Nz = 1 for a 2D (XY) slice; Z then collapses to a single layer.
 */
struct FExplosionVoxelGrid
{
	FVector Origin      = FVector::ZeroVector;  // world cm, min corner of cell (0,0,0)
	double  CellSize_cm = 10.0;                 // uniform cubic cell edge (dx)
	int32   Nx          = 0;
	int32   Ny          = 0;
	int32   Nz          = 0;

	FExplosionVoxelGrid() = default;

	/** Set up the grid; negative counts are clamped to 0 (-> empty / invalid). */
	void Init(const FVector& InOrigin, double InCellSize_cm, int32 InNx, int32 InNy, int32 InNz);

	int32 NumCells() const { return Nx * Ny * Nz; }
	bool  IsValid()  const { return Nx > 0 && Ny > 0 && Nz > 0 && CellSize_cm > 0.0; }

	bool InBounds(int32 i, int32 j, int32 k) const
	{
		return i >= 0 && i < Nx && j >= 0 && j < Ny && k >= 0 && k < Nz;
	}

	/** Flat index (i fastest). Caller guarantees in-bounds (use IndexChecked otherwise). */
	int32 Index(int32 i, int32 j, int32 k) const { return i + Nx * (j + Ny * k); }

	/** Flat index, or INDEX_NONE if (i,j,k) is out of bounds. */
	int32 IndexChecked(int32 i, int32 j, int32 k) const
	{
		return InBounds(i, j, k) ? Index(i, j, k) : INDEX_NONE;
	}

	/** Decode a flat index back to (i,j,k). */
	void Deindex(int32 Flat, int32& OutI, int32& OutJ, int32& OutK) const
	{
		OutI = Flat % Nx;
		OutJ = (Flat / Nx) % Ny;
		OutK = Flat / (Nx * Ny);
	}

	/** World position of cell (i,j,k)'s centre. */
	FVector CellCenterToWorld(int32 i, int32 j, int32 k) const;

	/** World -> cell indices. Returns false (and still writes the raw indices) if World is outside. */
	bool WorldToCell(const FVector& World, int32& OutI, int32& OutJ, int32& OutK) const;

	/** World -> cell indices, clamped into the grid (always valid for a non-empty grid). */
	FIntVector WorldToCellClamped(const FVector& World) const;

	/** Full world-space axis-aligned bounds of the grid. */
	FBox WorldBounds() const;

	/** Size a scalar field to one float per cell, zeroed. */
	void AllocateScalar(TArray<float>& Field) const;

	/** Scalar-cell access (caller guarantees in-bounds). */
	float& At(TArray<float>& Field, int32 i, int32 j, int32 k) const       { return Field[Index(i, j, k)]; }
	float  At(const TArray<float>& Field, int32 i, int32 j, int32 k) const { return Field[Index(i, j, k)]; }
};
