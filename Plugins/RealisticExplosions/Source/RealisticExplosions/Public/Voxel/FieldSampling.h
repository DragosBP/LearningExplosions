#pragma once

#include "CoreMinimal.h"
#include "Voxel/ExplosionVoxelGrid.h"

/**
 * Sampling helpers over the live voxel pressure field: point-sample the pressure at a world location,
 * analyse a probe time-series for an emergent secondary (reflected) shock, and map a cell pressure to a
 * debug colour. Pure / headless-testable.
 *
 * Sources: Isaac/Rigby et al. (2022) "Blast wave interaction with structures" (reflection / reverberation
 * in a confined blast).
 */
namespace UE::RealisticExplosions::Voxel
{
	/** Pressure (Pa) at WorldPos's cell; zero outside the grid. */
	float SamplePressureAt(const FExplosionVoxelGrid& Grid, const TArray<float>& Pressure,
		const FVector& WorldPos);

	/**
	 * analyse a probe pressure time-series for an emergent SECONDARY shock.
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
