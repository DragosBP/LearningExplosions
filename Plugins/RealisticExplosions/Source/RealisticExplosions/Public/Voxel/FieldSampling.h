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
	/** grad p (Pa/m) at cell (i,j,k) via central differences (one-sided -> 0 at the grid boundary);
	 *  zero if out of bounds / mismatched. Backs SampleFieldForce. */
	FVector CellPressureGradient(const FExplosionVoxelGrid& Grid, const TArray<float>& Pressure,
		int32 i, int32 j, int32 k);

	/** F = -grad p * ForceGain at WorldPos (central differences); zero outside the grid. */
	FVector SampleFieldForce(const FExplosionVoxelGrid& Grid, const TArray<float>& Pressure,
		const FVector& WorldPos, double ForceGain);

	/** Pressure (Pa) at WorldPos's cell; zero outside the grid. */
	float SamplePressureAt(const FExplosionVoxelGrid& Grid, const TArray<float>& Pressure,
		const FVector& WorldPos);

	/**
	 * Phase 3 (Step 8) -- analyse a probe pressure time-series for an emergent SECONDARY shock.
	 * OutDirectPeak/Idx = the first significant |p| peak (direct arrival). OutSecondaryPeak/Idx = the
	 * largest later SAME-SIGN rebound after the direct pulse settles (a rigid-surface reflection
	 * preserves polarity), or 0 / -1 if none. The same-sign rule rejects the direct arrival's OWN
	 * (opposite-sign) rarefaction lobe, so a lone free-field pulse correctly reports no secondary; only
	 * a genuinely confined / reverberant scene yields one. Pure.
	 */
	void AnalyzeReverberation(const TArray<float>& Pressure, float& OutDirectPeak, int32& OutDirectIdx,
		float& OutSecondaryPeak, int32& OutSecondaryIdx);

	/**
	 * Map a cell pressure to a debug colour, normalized to RefMaxAbs (the slice's max |p|).
	 * bSigned (instantaneous field): a DIVERGING map -- positive (compression) -> red, negative
	 * (rarefaction/suction) -> blue, ~zero -> dim. !bSigned (peak-hold): Pressure is a magnitude,
	 * low -> blue, high -> red. Pure. Used by DrawPressureSliceDebug.
	 */
	FColor PressureToDebugColor(float Pressure, float RefMaxAbs, bool bSigned);
}
