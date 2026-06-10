#include "Voxel/FieldSampling.h"

namespace UE::RealisticExplosions::Voxel
{
float SamplePressureAt(const FExplosionVoxelGrid& Grid, const TArray<float>& Pressure, const FVector& WorldPos)
{
	int32 i, j, k;
	if (Pressure.Num() != Grid.NumCells() || !Grid.WorldToCell(WorldPos, i, j, k))
	{
		return 0.0f;
	}
	return Pressure[Grid.Index(i, j, k)];
}

FVector CellPressureGradient(const FExplosionVoxelGrid& Grid, const TArray<float>& Pressure,
	int32 i, int32 j, int32 k)
{
	if (Pressure.Num() != Grid.NumCells() || !Grid.InBounds(i, j, k))
	{
		return FVector::ZeroVector;
	}

	const double dxm = Grid.CellSize_cm * 0.01;   // cell size in metres
	const double PHere = Pressure[Grid.Index(i, j, k)];

	// Central differences; fall back to the centre cell at the grid boundary (one-sided -> 0 there).
	auto P = [&](int32 a, int32 b, int32 c) -> double
	{
		return Grid.InBounds(a, b, c) ? static_cast<double>(Pressure[Grid.Index(a, b, c)]) : PHere;
	};

	const double Gx = (P(i + 1, j, k) - P(i - 1, j, k)) / (2.0 * dxm);
	const double Gy = (P(i, j + 1, k) - P(i, j - 1, k)) / (2.0 * dxm);
	const double Gz = (P(i, j, k + 1) - P(i, j, k - 1)) / (2.0 * dxm);
	return FVector(Gx, Gy, Gz);
}

FVector SampleFieldForce(const FExplosionVoxelGrid& Grid, const TArray<float>& Pressure,
	const FVector& WorldPos, double ForceGain)
{
	int32 i, j, k;
	if (Pressure.Num() != Grid.NumCells() || !Grid.WorldToCell(WorldPos, i, j, k))
	{
		return FVector::ZeroVector;
	}

	// F = -grad p * gain (net pressure force on a small body).
	return -CellPressureGradient(Grid, Pressure, i, j, k) * ForceGain;
}

void AnalyzeReverberation(const TArray<float>& Pressure, float& OutDirectPeak, int32& OutDirectIdx,
	float& OutSecondaryPeak, int32& OutSecondaryIdx)
{
	OutDirectPeak = 0.0f; OutDirectIdx = INDEX_NONE;
	OutSecondaryPeak = 0.0f; OutSecondaryIdx = INDEX_NONE;

	const int32 N = Pressure.Num();
	if (N == 0)
	{
		return;
	}
	float GlobalMax = 0.0f;
	for (const float P : Pressure)
	{
		GlobalMax = FMath::Max(GlobalMax, FMath::Abs(P));
	}
	if (GlobalMax <= 0.0f)
	{
		return;
	}
	const float Thr = 0.3f * GlobalMax;   // "significant" threshold

	// Direct arrival: first run of |p| >= Thr; its peak is the direct peak.
	int32 i = 0;
	while (i < N && FMath::Abs(Pressure[i]) < Thr) { ++i; }
	if (i >= N)
	{
		return;
	}
	int32 j = i;
	while (j < N && FMath::Abs(Pressure[j]) >= Thr)
	{
		if (FMath::Abs(Pressure[j]) > OutDirectPeak)
		{
			OutDirectPeak = FMath::Abs(Pressure[j]);
			OutDirectIdx  = j;
		}
		++j;
	}

	// Secondary (reverberation): the direct arrival is BIPOLAR -- a compression immediately followed by
	// its OWN (opposite-sign) rarefaction. A reflection off a rigid surface preserves polarity, so a
	// genuine rebound returns with the SAME sign as the direct compression. So: advance past the direct
	// pulse until the field first settles (drops below QuietThr), then take the largest later SAME-SIGN
	// excursion. This rejects (a) the direct pulse's own suction lobe (opposite sign) and (b) a lone
	// free-field pulse (no later same-sign peak) -- both of which the old "largest |p| after the dip"
	// wrongly reported as reverberation in an open scene.
	const float QuietThr     = 0.15f * GlobalMax;
	const float DirectSigned = Pressure[OutDirectIdx];
	int32 k = OutDirectIdx;
	while (k < N && FMath::Abs(Pressure[k]) >= QuietThr) { ++k; }   // skip the rest of the direct pulse
	for (; k < N; ++k)
	{
		const float Pk = Pressure[k];
		if (Pk * DirectSigned <= 0.0f)
		{
			continue;   // opposite sign -> the direct's own rarefaction (not a same-polarity reflection)
		}
		const float A = FMath::Abs(Pk);
		if (A > OutSecondaryPeak)
		{
			OutSecondaryPeak = A;
			OutSecondaryIdx  = k;
		}
	}
	if (OutSecondaryPeak < Thr)   // no significant same-sign rebound after the direct pulse settled
	{
		OutSecondaryPeak = 0.0f;
		OutSecondaryIdx  = INDEX_NONE;
	}
}

FColor PressureToDebugColor(float Pressure, float RefMaxAbs, bool bSigned)
{
	const float Ref = FMath::Max(RefMaxAbs, KINDA_SMALL_NUMBER);
	if (bSigned)
	{
		// Diverging: + (compression) -> red, - (suction) -> blue, ~0 -> dim. The 0.03 baseline keeps
		// undisturbed cells faintly visible (so the slice extent shows) rather than pure black.
		const float t = FMath::Clamp(Pressure / Ref, -1.0f, 1.0f);
		return FLinearColor(FMath::Max(t, 0.0f) + 0.03f, 0.03f, FMath::Max(-t, 0.0f) + 0.03f).ToFColor(true);
	}
	// Peak-hold (Pressure is a magnitude): low -> blue, high -> red.
	const float u = FMath::Clamp(Pressure / Ref, 0.0f, 1.0f);
	return FLinearColor(u, 0.0f, 1.0f - u).ToFColor(true);
}
}
