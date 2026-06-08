#pragma once

#include "CoreMinimal.h"
#include "Voxel/ExplosionVoxelGrid.h"

/**
 * Phase 3 (Step 7) -- sample the live voxel pressure field to drive geometry-aware forces.
 *
 * The net pressure force on a small body is F = -integral(grad p) dV = -grad p * V_eff (divergence
 * theorem). We sample -grad p (central differences) at the body's cell and scale by a gain (the
 * lumped effective volume/area). Direction follows the local gradient -> the diffracted wave, so a
 * body behind a wall (low, flat p) feels little force (shielded) and a corner (amplified p) feels
 * more. Pure / headless-testable.
 *
 * Sources (Google Scholar): net pressure force = -integral grad p dV (continuum mechanics; cf.
 * arXiv:1407.7562); Isaac/Rigby et al. (2022) "Blast wave interaction with structures" (diffraction /
 * barrier shielding); UFC 3-340-02 (target loading = overpressure x area).
 */
namespace UE::RealisticExplosions::Voxel
{
	/** F = -grad p * ForceGain at WorldPos (central differences); zero outside the grid. */
	FVector SampleFieldForce(const FExplosionVoxelGrid& Grid, const TArray<float>& Pressure,
		const FVector& WorldPos, double ForceGain);

	/** Pressure (Pa) at WorldPos's cell; zero outside the grid. */
	float SamplePressureAt(const FExplosionVoxelGrid& Grid, const TArray<float>& Pressure,
		const FVector& WorldPos);
}
