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

FVector SampleFieldForce(const FExplosionVoxelGrid& Grid, const TArray<float>& Pressure,
	const FVector& WorldPos, double ForceGain)
{
	int32 i, j, k;
	if (Pressure.Num() != Grid.NumCells() || !Grid.WorldToCell(WorldPos, i, j, k))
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

	// F = -grad p * gain (net pressure force on a small body).
	return FVector(-Gx, -Gy, -Gz) * ForceGain;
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

	// Secondary: the largest |p| AFTER the field has dipped below Thr (a rebound / reflection).
	for (int32 k = j; k < N; ++k)
	{
		const float A = FMath::Abs(Pressure[k]);
		if (A > OutSecondaryPeak)
		{
			OutSecondaryPeak = A;
			OutSecondaryIdx  = k;
		}
	}
}
}
