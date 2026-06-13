// Voxel acoustic hybrid: grid, FDTD core/boundaries, hybrid source, field, reverberation.
#include "ExplosionTestsCommon.h"

#if WITH_DEV_AUTOMATION_TESTS


// ===========================================================================
// voxel grid data structure
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Voxel_IndexRoundTrip,
	"RealisticExplosions.Voxel.IndexRoundTrip", RX_TEST_FLAGS)
bool FRX_Voxel_IndexRoundTrip::RunTest(const FString&)
{
	// Index(i,j,k) must be unique, dense in [0, NumCells), and round-trip via Deindex -- in 3D and
	// in a 2D slice (Nz==1). Foundation for every later FDTD step.
	auto CheckGrid = [this](int32 Nx, int32 Ny, int32 Nz)
	{
		FExplosionVoxelGrid G;
		G.Init(FVector::ZeroVector, 10.0, Nx, Ny, Nz);
		TestTrue(TEXT("NumCells == Nx*Ny*Nz"), G.NumCells() == Nx * Ny * Nz);

		TArray<bool> Seen;
		Seen.SetNumZeroed(G.NumCells());
		bool bAllOk = true;
		for (int32 k = 0; k < Nz; ++k)
		for (int32 j = 0; j < Ny; ++j)
		for (int32 i = 0; i < Nx; ++i)
		{
			const int32 Flat = G.Index(i, j, k);
			if (Flat < 0 || Flat >= G.NumCells() || Seen[Flat]) { bAllOk = false; continue; }
			Seen[Flat] = true;
			int32 di, dj, dk;
			G.Deindex(Flat, di, dj, dk);
			if (di != i || dj != j || dk != k) { bAllOk = false; }
		}
		for (bool b : Seen) { bAllOk &= b; }
		TestTrue(*FString::Printf(TEXT("unique+dense+roundtrip %dx%dx%d"), Nx, Ny, Nz), bAllOk);
	};
	CheckGrid(8, 6, 4);    // 3D
	CheckGrid(10, 10, 1);  // 2D slice

	FExplosionVoxelGrid G;
	G.Init(FVector::ZeroVector, 10.0, 4, 4, 4);
	TestTrue(TEXT("OOB -> INDEX_NONE"), G.IndexChecked(4, 0, 0) == INDEX_NONE);
	TestFalse(TEXT("InBounds rejects negative"), G.InBounds(-1, 0, 0));
	TestTrue(TEXT("InBounds accepts corner"), G.InBounds(3, 3, 3));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Voxel_WorldCellMapping,
	"RealisticExplosions.Voxel.WorldCellMapping", RX_TEST_FLAGS)
bool FRX_Voxel_WorldCellMapping::RunTest(const FString&)
{
	// World <-> cell mapping, with a non-zero origin, plus clamping, the 2D-slice case, and bounds.
	const FVector Origin(100.0, 200.0, 300.0);
	const double dx = 10.0;
	FExplosionVoxelGrid G;
	G.Init(Origin, dx, 8, 6, 4);

	// A point inside cell (2,3,1) but NOT at its centre.
	const FVector P = Origin + FVector(22.0, 38.0, 11.0);
	int32 i, j, k;
	TestTrue(TEXT("inside -> true"), G.WorldToCell(P, i, j, k));
	TestTrue(TEXT("maps to (2,3,1)"), i == 2 && j == 3 && k == 1);

	// Cell centre is exact, and within half a diagonal of any point in the cell.
	const FVector C = G.CellCenterToWorld(2, 3, 1);
	TestTrue(TEXT("centre exact"), C.Equals(Origin + FVector(25.0, 35.0, 15.0), 1e-3));
	TestTrue(TEXT("centre within dx/2*sqrt3 of P"), FVector::Dist(C, P) <= dx * 0.5 * FMath::Sqrt(3.0) + 1e-3);

	// Centre round-trips to the same cell.
	int32 ci, cj, ck;
	TestTrue(TEXT("centre maps back inside"), G.WorldToCell(C, ci, cj, ck));
	TestTrue(TEXT("centre round-trips to (2,3,1)"), ci == 2 && cj == 3 && ck == 1);

	// Outside the grid -> false.
	int32 oi, oj, ok;
	TestFalse(TEXT("below origin -> outside"), G.WorldToCell(Origin - FVector(1, 1, 1), oi, oj, ok));
	TestFalse(TEXT("beyond max X -> outside"), G.WorldToCell(Origin + FVector(8 * dx + 1, 0, 0), oi, oj, ok));

	// Clamp keeps indices valid and saturates to the extremes.
	const FIntVector Cl = G.WorldToCellClamped(Origin + FVector(1000.0, -50.0, 1000.0));
	TestTrue(TEXT("clamped in range"), Cl.X >= 0 && Cl.X < 8 && Cl.Y >= 0 && Cl.Y < 6 && Cl.Z >= 0 && Cl.Z < 4);
	TestTrue(TEXT("clamped to (7,0,3)"), Cl.X == 7 && Cl.Y == 0 && Cl.Z == 3);

	// 2D slice (Nz==1): Z collapses to a single layer.
	FExplosionVoxelGrid G2;
	G2.Init(FVector::ZeroVector, dx, 10, 10, 1);
	int32 si, sj, sk;
	TestTrue(TEXT("2D slice inside -> true"), G2.WorldToCell(FVector(5, 5, 5), si, sj, sk));
	TestTrue(TEXT("2D slice k == 0"), sk == 0);
	TestFalse(TEXT("2D slice Z >= dx -> outside"), G2.WorldToCell(FVector(5, 5, 15), si, sj, sk));

	// World bounds.
	const FBox B = G.WorldBounds();
	TestTrue(TEXT("bounds min == origin"), B.Min.Equals(Origin, 1e-3));
	TestTrue(TEXT("bounds max"), B.Max.Equals(Origin + FVector(80, 60, 40), 1e-3));
	return true;
}

// ===========================================================================
// acoustic FDTD core
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_FDTD_PlaneWaveSpeed,
	"RealisticExplosions.Voxel.FDTD_PlaneWaveSpeed", RX_TEST_FLAGS)
bool FRX_FDTD_PlaneWaveSpeed::RunTest(const FString&)
{
	// A pulse must reach a probe d metres away at time ~ d/c -- i.e. the scheme propagates at c.
	const double c = 343.0, rho = 1.225;
	FExplosionVoxelGrid G;
	G.Init(FVector::ZeroVector, 10.0, 200, 1, 1);   // dx = 10 cm = 0.1 m, 1D row
	FAcousticFDTDSolver S;
	S.Init(G, rho, c, 0.5);                          // D=1 -> Courant 0.5

	// Broad Gaussian source (sigma 6 cells) -> dominant wavelength >> dx, so numerical dispersion is
	// negligible and the pulse PEAK travels at ~c. (A sharp few-cell pulse disperses: its high-k
	// content lags, so its peak arrives late -- the dx <= lambda/10 guidance, arXiv 2507.09376 Eq.6.)
	const int32 i0 = 30, Probe = 130;               // d = 100 cells = 10 m
	const double Sigma = 6.0;
	for (int32 i = i0 - 18; i <= i0 + 18; ++i)
	{
		S.AddPressure(i, 0, 0, static_cast<float>(FMath::Exp(-0.5 * FMath::Square((i - i0) / Sigma))));
	}

	float Peak = 0.0f;
	int64 PeakStep = 0;
	for (int64 n = 1; n <= 400; ++n)
	{
		S.Step();
		const float P = FMath::Abs(S.SamplePressure(Probe, 0, 0));
		if (P > Peak) { Peak = P; PeakStep = n; }
	}
	TestTrue(TEXT("probe registered the wave"), Peak > 1.0e-3f);

	const double d_m       = (Probe - i0) * 0.1;
	const double ExpectedT = d_m / c;
	const double MeasuredT = static_cast<double>(PeakStep) * S.dt_s;
	TestTrue(*FString::Printf(TEXT("peak arrival ~ d/c (meas %.4g s, exp %.4g s)"), MeasuredT, ExpectedT),
		FMath::Abs(MeasuredT - ExpectedT) <= 0.15 * ExpectedT);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_FDTD_Stability,
	"RealisticExplosions.Voxel.FDTD_Stability", RX_TEST_FLAGS)
bool FRX_FDTD_Stability::RunTest(const FString&)
{
	// At/below the CFL limit the leapfrog is bounded; above it, it blows up.
	const double c = 343.0, rho = 1.225;

	// Stable: Courant safety 0.5 -> S = 0.5/sqrt(2) < 1/sqrt(2).
	{
		FExplosionVoxelGrid G; G.Init(FVector::ZeroVector, 10.0, 64, 64, 1);
		FAcousticFDTDSolver S; S.Init(G, rho, c, 0.5);
		S.AddPressure(32, 32, 0, 1.0f);
		for (int64 n = 0; n < 500; ++n) { S.Step(); }
		const float M = S.MaxAbsPressure();
		TestTrue(TEXT("stable: finite"), FMath::IsFinite(M));
		TestTrue(*FString::Printf(TEXT("stable: bounded (M=%.4g, init 1.0)"), M), M < 10.0f);
	}

	// Unstable: Courant safety 1.2 -> S = 1.2/sqrt(2) > 1/sqrt(2) (CFL violated).
	{
		FExplosionVoxelGrid G; G.Init(FVector::ZeroVector, 10.0, 64, 64, 1);
		FAcousticFDTDSolver S; S.Init(G, rho, c, 1.2);
		S.AddPressure(32, 32, 0, 1.0f);
		for (int64 n = 0; n < 500; ++n) { S.Step(); }
		const float M = S.MaxAbsPressure();
		TestTrue(*FString::Printf(TEXT("unstable: blows up (M=%.4g)"), M), !FMath::IsFinite(M) || M > 100.0f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_FDTD_PointSourceSymmetry,
	"RealisticExplosions.Voxel.FDTD_PointSourceSymmetry", RX_TEST_FLAGS)
bool FRX_FDTD_PointSourceSymmetry::RunTest(const FString&)
{
	// A centred point source must stay 4-fold (axial) symmetric -- the scheme is isotropic under
	// 90-degree rotation; any asymmetry would mean a directional bug.
	const double c = 343.0, rho = 1.225;
	const int32 N = 81, Cidx = 40;
	FExplosionVoxelGrid G; G.Init(FVector::ZeroVector, 10.0, N, N, 1);
	FAcousticFDTDSolver S; S.Init(G, rho, c, 0.5);
	S.AddPressure(Cidx, Cidx, 0, 1.0f);
	for (int64 n = 0; n < 30; ++n) { S.Step(); }

	bool bSymmetric = true;
	for (int32 r = 1; r <= 20; ++r)
	{
		const float Px = S.SamplePressure(Cidx + r, Cidx, 0);
		const float Mx = S.SamplePressure(Cidx - r, Cidx, 0);
		const float Py = S.SamplePressure(Cidx, Cidx + r, 0);
		const float My = S.SamplePressure(Cidx, Cidx - r, 0);
		const float MaxA = FMath::Max(FMath::Max(FMath::Abs(Px), FMath::Abs(Mx)),
		                              FMath::Max(FMath::Abs(Py), FMath::Abs(My)));
		const float Tol = 1.0e-5f + 1.0e-3f * MaxA;
		if (FMath::Abs(Px - Mx) > Tol || FMath::Abs(Px - Py) > Tol || FMath::Abs(Px - My) > Tol)
		{
			bSymmetric = false;
		}
	}
	TestTrue(TEXT("point source axially 4-fold symmetric"), bSymmetric);
	return true;
}

// ===========================================================================
// boundaries (rigid walls + open-domain Mur ABC)
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_FDTD_RigidWallReflects,
	"RealisticExplosions.Voxel.FDTD_RigidWallReflects", RX_TEST_FLAGS)
bool FRX_FDTD_RigidWallReflects::RunTest(const FString&)
{
	// A solid slab (rigid wall) must (a) block transmission, (b) reflect IN PHASE, and the rigid
	// domain must (c) conserve energy (lossless).
	const double c = 343.0, rho = 1.225;
	FExplosionVoxelGrid G; G.Init(FVector::ZeroVector, 10.0, 200, 1, 1);
	FAcousticFDTDSolver S; S.Init(G, rho, c, 0.5);

	for (int32 i = 100; i <= 110; ++i) { S.SetSolid(i, 0, 0, true); }   // solid slab

	const int32 i0 = 50;
	const double Sigma = 6.0;
	for (int32 i = i0 - 18; i <= i0 + 18; ++i)
	{
		S.AddPressure(i, 0, 0, static_cast<float>(FMath::Exp(-0.5 * FMath::Square((i - i0) / Sigma))));
	}
	const double E0 = S.AcousticEnergy();

	float FrontMaxPos = 0.0f;
	for (int64 n = 0; n < 260; ++n)
	{
		S.Step();
		FrontMaxPos = FMath::Max(FrontMaxPos, S.SamplePressure(99, 0, 0));   // air cell in front of slab
	}

	double EnergyBeyond = 0.0;   // raw sum p^2 on the far side of the slab (should never be excited)
	for (int32 i = 111; i < 200; ++i)
	{
		const float P = S.SamplePressure(i, 0, 0);
		EnergyBeyond += static_cast<double>(P) * static_cast<double>(P);
	}
	TestTrue(*FString::Printf(TEXT("solid blocks transmission (sum p^2 beyond = %.3g)"), EnergyBeyond),
		EnergyBeyond < 1.0e-3);
	TestTrue(*FString::Printf(TEXT("in-phase rigid reflection antinode (%.3g > 0.4)"), FrontMaxPos),
		FrontMaxPos > 0.4f);
	const double E1 = S.AcousticEnergy();
	TestTrue(*FString::Printf(TEXT("rigid domain lossless (E1/E0 = %.3g)"), E1 / E0), E1 > 0.8 * E0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_FDTD_AbsorbingBoundary,
	"RealisticExplosions.Voxel.FDTD_AbsorbingBoundary", RX_TEST_FLAGS)
bool FRX_FDTD_AbsorbingBoundary::RunTest(const FString&)
{
	// The Mur ABC must let an outgoing wave LEAVE (energy -> ~0), whereas the rigid edge RETAINS it.
	const double c = 343.0, rho = 1.225;
	auto RunRetained = [&](bool bAbsorb) -> double
	{
		FExplosionVoxelGrid G; G.Init(FVector::ZeroVector, 10.0, 200, 1, 1);
		FAcousticFDTDSolver S; S.Init(G, rho, c, 0.99);   // S ~ 0.99 -> Mur near-exact
		S.SetAbsorbingBoundaries(bAbsorb);
		const int32 i0 = 100;
		const double Sigma = 6.0;
		for (int32 i = i0 - 18; i <= i0 + 18; ++i)
		{
			S.AddPressure(i, 0, 0, static_cast<float>(FMath::Exp(-0.5 * FMath::Square((i - i0) / Sigma))));
		}
		const double E0 = S.AcousticEnergy();
		for (int64 n = 0; n < 260; ++n) { S.Step(); }
		return S.AcousticEnergy() / E0;
	};

	const double Rigid    = RunRetained(false);
	const double Absorbing = RunRetained(true);
	TestTrue(*FString::Printf(TEXT("rigid retains energy (%.3g > 0.7)"), Rigid), Rigid > 0.7);
	TestTrue(*FString::Printf(TEXT("absorbing dissipates (%.3g < 0.2)"), Absorbing), Absorbing < 0.2);
	TestTrue(*FString::Printf(TEXT("absorbing << rigid (%.3g < 0.3*%.3g)"), Absorbing, Rigid),
		Absorbing < 0.3 * Rigid);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_FDTD_OpenBoundaryDrainsEnergy3D,
	"RealisticExplosions.Voxel.FDTD_OpenBoundaryDrainsEnergy3D", RX_TEST_FLAGS)
bool FRX_FDTD_OpenBoundaryDrainsEnergy3D::RunTest(const FString&)
{
	// at the RUNTIME Courant (CourantSafety 0.5 -> S ~ 0.29, where Mur is a poorer absorber
	// than the near-exact 1D FDTD_AbsorbingBoundary case) a full-3D open box must still DRAIN an outgoing
	// blast (no rigid-edge ringing), whereas a rigid box RETAINS it. This is the artifact the runtime
	// open-domain truncation fixes (otherwise the grid box rings and inflates probe/damage/impulse).
	const double c = 343.0, rho = 1.225;
	auto RunRetained = [&](bool bAbsorb) -> double
	{
		FExplosionVoxelGrid G; G.Init(FVector::ZeroVector, 25.0, 32, 32, 32);
		FAcousticFDTDSolver S; S.Init(G, rho, c, 0.5);   // runtime Courant safety
		S.SetAbsorbingBoundaries(bAbsorb);
		S.AddSoftSource(FIntVector(16, 16, 16), 2.0, 1.0f);   // single Gaussian pressure blob at centre
		const double E0 = S.AcousticEnergy();
		for (int64 n = 0; n < 300; ++n) { S.Step(); }         // long enough to hit all 6 faces repeatedly
		return (E0 > 0.0) ? S.AcousticEnergy() / E0 : 0.0;
	};

	const double Rigid     = RunRetained(false);
	const double Absorbing = RunRetained(true);
	TestTrue(*FString::Printf(TEXT("rigid box retains energy (%.3g > 0.7)"), Rigid), Rigid > 0.7);
	TestTrue(*FString::Printf(TEXT("open box drains energy (%.3g < 0.5)"), Absorbing), Absorbing < 0.5);
	TestTrue(*FString::Printf(TEXT("open << rigid (%.3g < 0.6*%.3g)"), Absorbing, Rigid),
		Absorbing < 0.6 * Rigid);
	return true;
}

// ===========================================================================
// hybrid source coupling (analytical wave -> voxel grid)
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Hybrid_AnalyticalSourceArrival,
	"RealisticExplosions.Voxel.Hybrid_AnalyticalSourceArrival", RX_TEST_FLAGS)
bool FRX_Hybrid_AnalyticalSourceArrival::RunTest(const FString&)
{
	// Drive a soft source with the analytical incident Friedlander positive lobe; the wave must
	// propagate at the acoustic speed -> a probe at radius R registers a POSITIVE front at ~R/c.
	const double c = 343.0, rho = 1.225;
	FExplosionVoxelGrid G; G.Init(FVector::ZeroVector, 10.0, 64, 64, 64);
	FAcousticFDTDSolver S; S.Init(G, rho, c, 0.5);

	const FIntVector Center(32, 32, 32);
	const int32 Rcells = 20;                 // probe at d = 2 m
	const FIntVector Probe(32 + Rcells, 32, 32);

	const double W = 1.0, Rref = 1.0;
	const double Z     = UExplosionMathLibrary::ScaledDistance(Rref, W);
	const double Pso   = UExplosionMathLibrary::PeakOverpressure(Z);
	const double Tplus = UExplosionMathLibrary::PositiveDuration(Z, W);
	const double b     = UExplosionMathLibrary::DecayCoefficient(Z, EBlastGeometry::FreeAir, EWaveTarget::Incident);

	const int32 NSteps = 110;
	TArray<float> Rec; Rec.Reserve(NSteps);
	for (int32 n = 0; n < NSteps; ++n)
	{
		const double t = n * S.dt_s;
		const double s = (t <= Tplus) ? UExplosionMathLibrary::FriedlanderPressure(t, Pso, Tplus, b) : 0.0;
		S.AddSoftSource(Center, 1.5, static_cast<float>(s));
		S.Step();
		Rec.Add(S.SamplePressure(Probe.X, Probe.Y, Probe.Z));
	}

	float Pmax = 0.0f;
	for (const float V : Rec) { Pmax = FMath::Max(Pmax, FMath::Abs(V)); }
	TestTrue(*FString::Printf(TEXT("probe registered a signal (Pmax=%.3g)"), Pmax), Pmax > 1.0e-3f);

	int32 Arrival = -1;
	for (int32 n = 0; n < NSteps; ++n) { if (Rec[n] > 0.2f * Pmax) { Arrival = n; break; } }
	TestTrue(TEXT("positive Friedlander front detected"), Arrival >= 0);
	if (Arrival >= 0)
	{
		const double ArrivalT  = (Arrival + 1) * S.dt_s;
		const double ExpectedT = (Rcells * 0.1) / c;     // d / c (acoustic propagation)
		TestTrue(*FString::Printf(TEXT("arrival ~ R/c (meas %.4g s, exp %.4g s)"), ArrivalT, ExpectedT),
			FMath::Abs(ArrivalT - ExpectedT) <= 0.25 * ExpectedT);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Hybrid_SphericalDecay,
	"RealisticExplosions.Voxel.Hybrid_SphericalDecay", RX_TEST_FLAGS)
bool FRX_Hybrid_SphericalDecay::RunTest(const FString&)
{
	// A 3D monopole's first-pass peak must follow the acoustic far-field 1/r law (peak * r ~ const) --
	// the regime where the hybrid matches the blast far-field.
	const double c = 343.0, rho = 1.225;
	FExplosionVoxelGrid G; G.Init(FVector::ZeroVector, 10.0, 64, 64, 64);
	FAcousticFDTDSolver S; S.Init(G, rho, c, 0.5);

	const FIntVector Center(32, 32, 32);
	const int32 R1 = 12, R2 = 24;
	float Peak1 = 0.0f, Peak2 = 0.0f;
	for (int32 n = 0; n < 120; ++n)
	{
		const double Tg = FMath::Exp(-0.5 * FMath::Square((n - 8) / 3.0));   // brief temporal pulse
		S.AddSoftSource(Center, 2.0, static_cast<float>(Tg));
		S.Step();
		Peak1 = FMath::Max(Peak1, FMath::Abs(S.SamplePressure(32 + R1, 32, 32)));
		Peak2 = FMath::Max(Peak2, FMath::Abs(S.SamplePressure(32 + R2, 32, 32)));
	}
	TestTrue(*FString::Printf(TEXT("both probes got signal (%.3g, %.3g)"), Peak1, Peak2),
		Peak1 > 1.0e-4f && Peak2 > 1.0e-4f);

	const double E1 = static_cast<double>(Peak1) * R1;   // peak * r ~ const for 1/r decay
	const double E2 = static_cast<double>(Peak2) * R2;
	TestTrue(*FString::Printf(TEXT("1/r far-field decay (peak*r: %.3g vs %.3g)"), E1, E2),
		FMath::Abs(E1 - E2) <= 0.35 * E1);
	return true;
}

// ===========================================================================
// scene voxelization (rasterize geometry into the solid mask)
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Voxel_RasterizeSolidMask,
	"RealisticExplosions.Voxel.RasterizeSolidMask", RX_TEST_FLAGS)
bool FRX_Voxel_RasterizeSolidMask::RunTest(const FString&)
{
	using namespace UE::RealisticExplosions::Voxel;

	// 10^3 grid, dx = 10 cm -> cell centres at (i+0.5)*10 = 5,15,...,95.
	FExplosionVoxelGrid G;
	G.Init(FVector::ZeroVector, 10.0, 10, 10, 10);

	// AABB [22,58] catches centres 25,35,45,55 -> i in {2,3,4,5} per axis -> 4^3 = 64 solid cells.
	const FBox Box(FVector(22.0), FVector(58.0));
	TArray<uint8> Solid;
	RasterizeSolidMask(G, Solid, [&Box](const FVector& C) { return Box.IsInside(C); });

	int32 Count = 0;
	for (const uint8 S : Solid) { Count += (S != 0) ? 1 : 0; }
	TestEqual(TEXT("AABB solid count == 4^3"), Count, 64);

	TestTrue(TEXT("centre cell solid (3,3,3)"), Solid[G.Index(3, 3, 3)] != 0);
	TestTrue(TEXT("edge-of-box cell solid (2,3,5)"), Solid[G.Index(2, 3, 5)] != 0);
	TestTrue(TEXT("outside cell air (0,0,0)"), Solid[G.Index(0, 0, 0)] == 0);
	TestTrue(TEXT("outside cell air (9,9,9)"), Solid[G.Index(9, 9, 9)] == 0);
	TestTrue(TEXT("just-outside cell air (1,3,3)"), Solid[G.Index(1, 3, 3)] == 0);

	// Empty / full predicates.
	TArray<uint8> AllAir;
	RasterizeSolidMask(G, AllAir, [](const FVector&) { return false; });
	int32 AirCount = 0; for (const uint8 S : AllAir) { AirCount += (S != 0) ? 1 : 0; }
	TestEqual(TEXT("empty predicate -> 0 solid"), AirCount, 0);

	TArray<uint8> AllSolid;
	RasterizeSolidMask(G, AllSolid, [](const FVector&) { return true; });
	int32 SolidCount = 0; for (const uint8 S : AllSolid) { SolidCount += (S != 0) ? 1 : 0; }
	TestEqual(TEXT("full predicate -> all cells solid"), SolidCount, G.NumCells());
	return true;
}

// ===========================================================================
// blast evolution driver (the synchronous core the worker runs)
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_FDTD_BlastEvolutionStable,
	"RealisticExplosions.Voxel.FDTD_BlastEvolutionStable", RX_TEST_FLAGS)
bool FRX_FDTD_BlastEvolutionStable::RunTest(const FString&)
{
	// AdvanceBlast injects the analytical source + steps the FDTD. Over the whole evolution the field
	// must stay finite + bounded (stable), and a probe away from the source must register the wave.
	using namespace UE::RealisticExplosions::Voxel;
	const double c = 343.0, rho = 1.225, W = 1.0;

	FExplosionVoxelGrid G; G.Init(FVector::ZeroVector, 25.0, 32, 32, 32);   // dx = 25 cm
	FAcousticFDTDSolver S; S.Init(G, rho, c, 0.5);
	const FIntVector Src(16, 16, 16);
	const int32 ProbeI = 26;                                                // 10 cells = 2.5 m from source

	float ProbeMax = 0.0f;
	for (double T = 0.005; T <= 0.05 + 1e-9; T += 0.005)
	{
		AdvanceBlast(S, Src, W, EBlastGeometry::FreeAir, T);               // resumes from current step
		ProbeMax = FMath::Max(ProbeMax, FMath::Abs(S.SamplePressure(ProbeI, 16, 16)));
		const float M = S.MaxAbsPressure();
		TestTrue(*FString::Printf(TEXT("field finite+bounded at T=%.3f (M=%.3g)"), T, M),
			FMath::IsFinite(M) && M < 1.0e8f);
	}
	TestTrue(*FString::Printf(TEXT("probe registered the wave (max=%.3g)"), ProbeMax), ProbeMax > 1.0e-3f);
	TestTrue(TEXT("solver advanced"), S.StepCount > 0);
	return true;
}

// ===========================================================================
// multi-source superposition (the multi-blast shared-grid core)
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_FDTD_MultiSourceSuperposition,
	"RealisticExplosions.Voxel.FDTD_MultiSourceSuperposition", RX_TEST_FLAGS)
bool FRX_FDTD_MultiSourceSuperposition::RunTest(const FString&)
{
	// Two EQUAL sources symmetric about a midpoint probe, injected into ONE grid. The soft source is
	// additive (linear acoustics), so the two waves reach the midpoint together and SUM: the peak there
	// is ~2x a single source. This is the linear superposition the multi-blast shared grid needs.
	using namespace UE::RealisticExplosions::Voxel;
	const double c = 343.0, rho = 1.225, W = 1.0;

	// 1D grid (101 cells, dx = 25 cm). Sources at i=25 and i=75; probe the MIDPOINT i=50 (equidistant).
	// T=0.035 s is long enough for the direct waves to reach + crest at the midpoint (~step 50) but short
	// of any edge reflection returning there (~step 150), so the peak is the clean direct superposition.
	auto PeakAtMidpoint = [&](bool bSecondSource) -> float
	{
		FExplosionVoxelGrid G; G.Init(FVector::ZeroVector, 25.0, 101, 1, 1);
		FAcousticFDTDSolver S; S.Init(G, rho, c, 0.5);
		TArray<FBlastSource> Sources;
		Sources.Add(FBlastSource{ FIntVector(25, 0, 0), W, EBlastGeometry::FreeAir, FChargeGeometry() });
		if (bSecondSource)
		{
			Sources.Add(FBlastSource{ FIntVector(75, 0, 0), W, EBlastGeometry::FreeAir, FChargeGeometry() });
		}
		TArray<float> Probe;
		AdvanceBlast(S, Sources, 0.035, FIntVector(50, 0, 0), &Probe);
		float Peak = 0.0f;
		for (const float P : Probe) { Peak = FMath::Max(Peak, FMath::Abs(P)); }
		return Peak;
	};

	const float PeakOne = PeakAtMidpoint(false);
	const float PeakTwo = PeakAtMidpoint(true);
	TestTrue(*FString::Printf(TEXT("single source reaches the midpoint (%.3g)"), PeakOne), PeakOne > 1.0e-3f);
	// Symmetric equal sources -> the midpoint sees ~2x (clean linear superposition).
	const float Ratio = (PeakOne > 0.0f) ? PeakTwo / PeakOne : 0.0f;
	TestTrue(*FString::Printf(TEXT("two sources superpose ~2x at the midpoint (ratio %.3f)"), Ratio),
		Ratio > 1.8f && Ratio < 2.2f);
	return true;
}

// ===========================================================================
// nonlinear shock-on-shock (overlapping shocks amplify)
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_FDTD_NonlinearAmplification,
	"RealisticExplosions.Voxel.FDTD_NonlinearAmplification", RX_TEST_FLAGS)
bool FRX_FDTD_NonlinearAmplification::RunTest(const FString&)
{
	// With the weakly-nonlinear term ON, two overlapping STRONG shocks AMPLIFY beyond the linear 2x sum:
	// the high-pressure overlap stiffens -> propagates faster -> steepens + reinforces (Mach-stem
	// behaviour). With it OFF the solver is linear (the 5a result). Also checks the field stays finite.
	using namespace UE::RealisticExplosions::Voxel;
	const double c = 343.0, rho = 1.225, W = 50.0;   // big charge -> overpressure ~ P0, so nonlinearity bites

	auto PeakAtMidpoint = [&](bool bNonlinear) -> float
	{
		FExplosionVoxelGrid G; G.Init(FVector::ZeroVector, 25.0, 101, 1, 1);
		FAcousticFDTDSolver S; S.Init(G, rho, c, 0.5);
		S.SetNonlinear(bNonlinear, 0.8);   // MODERATE: too strong over-steepens into a grid-scale shock that
		                                   // the FDTD dissipates, so the peak REDUCES (non-monotonic).
		TArray<FBlastSource> Sources;
		Sources.Add(FBlastSource{ FIntVector(25, 0, 0), W, EBlastGeometry::FreeAir, FChargeGeometry() });
		Sources.Add(FBlastSource{ FIntVector(75, 0, 0), W, EBlastGeometry::FreeAir, FChargeGeometry() });
		TArray<float> Probe;
		AdvanceBlast(S, Sources, 0.035, FIntVector(50, 0, 0), &Probe);
		float Peak = 0.0f;
		for (const float P : Probe) { Peak = FMath::Max(Peak, FMath::Abs(P)); }
		return Peak;
	};

	const float LinPeak = PeakAtMidpoint(false);
	const float NlPeak  = PeakAtMidpoint(true);
	TestTrue(*FString::Printf(TEXT("linear overlap finite + non-zero (%.3g)"), LinPeak),
		FMath::IsFinite(LinPeak) && LinPeak > 0.0f);
	// The overlap AMPLIFIES beyond linear -- the shock-on-shock TENDENCY (the payoff of the shared grid).
	// A clamped, weakly-nonlinear acoustic FDTD on a coarse grid gives a MODEST margin (numerical
	// dissipation caps it; full Mach-stem magnitude needs a shock-capturing scheme). The printed ratio
	// shows the actual amplification.
	TestTrue(*FString::Printf(TEXT("nonlinear amplifies the overlap (%.5g > %.5g, ratio %.4f)"),
		NlPeak, LinPeak, (LinPeak > 0.0f ? NlPeak / LinPeak : 0.0f)),
		NlPeak > LinPeak * 1.003f);
	// Clamped stiffness -> the field stays finite (CFL-stable), no blow-up.
	TestTrue(*FString::Printf(TEXT("nonlinear field stays finite/stable (%.3g)"), NlPeak),
		FMath::IsFinite(NlPeak) && NlPeak < 1.0e12f);
	return true;
}

// ===========================================================================
// shared-grid spanning bounds (multi-blast clustering)
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_SharedGrid_ClusterBounds,
	"RealisticExplosions.Voxel.SharedGrid_ClusterBounds", RX_TEST_FLAGS)
bool FRX_SharedGrid_ClusterBounds::RunTest(const FString&)
{
	// The shared acoustic grid must span ALL clustered source positions, padded by the per-blast margin.
	using S = UExplosionAcousticSolverComponent;
	const double Margin = 500.0;   // cm

	// Single source -> centre = the source, half-extent = the margin (a normal single-blast grid).
	{
		const FVector P[] = { FVector(123.0, -45.0, 7.0) };
		FVector C = FVector::ZeroVector; double H = 0.0;
		S::ComputeSharedGridBounds(MakeArrayView(P), Margin, C, H);
		TestTrue(TEXT("1 src centre==src"),   C.Equals(P[0], 1e-6));
		TestEqual(TEXT("1 src half==margin"), H, Margin, 1e-6);
	}
	// Two sources on X -> centre at the midpoint, half-extent = half-separation + margin; box covers both.
	{
		const FVector P[] = { FVector(-300.0, 0.0, 0.0), FVector(300.0, 0.0, 0.0) };
		FVector C = FVector::ZeroVector; double H = 0.0;
		S::ComputeSharedGridBounds(MakeArrayView(P), Margin, C, H);
		TestTrue(TEXT("2 src centre==midpoint"),    C.Equals(FVector::ZeroVector, 1e-6));
		TestEqual(TEXT("2 src half==sep/2+margin"), H, 300.0 + Margin, 1e-6);
		TestTrue(TEXT("2 src box covers both"),     (C.X - H) <= -300.0 && (C.X + H) >= 300.0);
	}
	// A spread set -> the box covers every source.
	{
		const FVector P[] = { FVector(0,0,0), FVector(800,0,0), FVector(0,600,0), FVector(0,0,-400) };
		FVector C = FVector::ZeroVector; double H = 0.0;
		S::ComputeSharedGridBounds(MakeArrayView(P), Margin, C, H);
		for (const FVector& Q : P)
		{
			TestTrue(*FString::Printf(TEXT("spread covers (%.0f,%.0f,%.0f)"), Q.X, Q.Y, Q.Z),
				FMath::Abs(Q.X - C.X) <= H + 1e-6 &&
				FMath::Abs(Q.Y - C.Y) <= H + 1e-6 &&
				FMath::Abs(Q.Z - C.Z) <= H + 1e-6);
		}
	}
	// Empty -> origin + margin (no crash).
	{
		FVector C(9, 9, 9); double H = -1.0;
		S::ComputeSharedGridBounds(TArrayView<const FVector>(), Margin, C, H);
		TestTrue(TEXT("empty centre==0"),    C.Equals(FVector::ZeroVector, 1e-6));
		TestEqual(TEXT("empty half==margin"), H, Margin, 1e-6);
	}
	return true;
}

// ===========================================================================
// confined reverberation (secondary shock) + doorway channelling
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_FDTD_SecondaryShockEmerges,
	"RealisticExplosions.Voxel.FDTD_SecondaryShockEmerges", RX_TEST_FLAGS)
bool FRX_FDTD_SecondaryShockEmerges::RunTest(const FString&)
{
	using namespace UE::RealisticExplosions::Voxel;
	const double c = 343.0, rho = 1.225, W = 1.0;

	// Rigid (confined) box. The probe sees the DIRECT pulse, then a SECONDARY pulse -- the wave
	// rebounding off a wall. The secondary must arrive at the GEOMETRIC reflection time, proving it is
	// a wall echo (emergent reverberation), not the source. (Note: the absorbing boundary is a poor
	// "open" control here -- Mur 1st-order reflects strongly at low Courant -- so we tie the secondary
	// to the reflection PATH instead.)
	FExplosionVoxelGrid G; G.Init(FVector::ZeroVector, 10.0, 48, 48, 1);   // 2D, dx = 10 cm, rigid edges
	FAcousticFDTDSolver S; S.Init(G, rho, c, 0.5);
	const FIntVector Src(12, 24, 0);
	const FVector ProbePos = G.CellCenterToWorld(36, 24, 0);   // direct path = 24 cells

	TArray<float> Rec;
	for (int32 n = 1; n <= 300; ++n)
	{
		AdvanceBlast(S, Src, W, EBlastGeometry::FreeAir, n * S.dt_s);
		Rec.Add(SamplePressureAt(S.Grid, S.Pressure, ProbePos));
	}

	float DirectP, SecondaryP; int32 DirectIdx, SecondaryIdx;
	AnalyzeReverberation(Rec, DirectP, DirectIdx, SecondaryP, SecondaryIdx);

	TestTrue(TEXT("direct peak detected"), DirectIdx != INDEX_NONE && DirectP > 0.0f);
	TestTrue(*FString::Printf(TEXT("secondary (reflection) peak present (%.1f%% of direct)"),
		(DirectP > 0.0f ? 100.0f * SecondaryP / DirectP : 0.0f)),
		SecondaryIdx != INDEX_NONE && SecondaryP > 0.2f * DirectP);

	// The secondary must be clearly SEPARATED in time from the direct (t2 >> t1). In a rigid box the
	// source has stopped by T+ (~17 steps) and the direct passes by ~step 90, so ANY strong peak this
	// much later is necessarily a wall reflection -- emergent reverberation. (Which multi-bounce
	// reflection is largest is geometry-dependent, so we bound separation, not an exact path.)
	const double Ratio = (DirectIdx > 0) ? static_cast<double>(SecondaryIdx) / static_cast<double>(DirectIdx) : 0.0;
	TestTrue(*FString::Printf(TEXT("secondary clearly later than direct (t2/t1 = %.2f)"), Ratio),
		Ratio > 1.3 && Ratio < 4.5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_FDTD_DoorwayDiffraction,
	"RealisticExplosions.Voxel.FDTD_DoorwayDiffraction", RX_TEST_FLAGS)
bool FRX_FDTD_DoorwayDiffraction::RunTest(const FString&)
{
	using namespace UE::RealisticExplosions::Voxel;
	const double c = 343.0, rho = 1.225, W = 1.0;

	// A full solid wall splits the grid; the far side gets the blast ONLY through a doorway gap.
	auto RunFarSide = [&](bool bDoorway) -> float
	{
		FExplosionVoxelGrid G; G.Init(FVector::ZeroVector, 10.0, 64, 48, 1);
		FAcousticFDTDSolver S; S.Init(G, rho, c, 0.5);
		S.SetAbsorbingBoundaries(true);   // open box so only the wall matters (no reverberation confound)
		for (int32 j = 0; j < 48; ++j)
		{
			const bool bGap = bDoorway && (j >= 20 && j < 28);   // doorway opening
			if (!bGap) { S.SetSolid(32, j, 0, true); }
		}
		const FIntVector Src(10, 24, 0);
		const FVector FarPos = G.CellCenterToWorld(50, 24, 0);   // behind the wall / doorway
		float Peak = 0.0f;
		for (int32 n = 1; n <= 300; ++n)
		{
			AdvanceBlast(S, Src, W, EBlastGeometry::FreeAir, n * S.dt_s);
			Peak = FMath::Max(Peak, FMath::Abs(SamplePressureAt(S.Grid, S.Pressure, FarPos)));
		}
		return Peak;
	};

	const float PeakDoor   = RunFarSide(true);
	const float PeakNoDoor = RunFarSide(false);
	TestTrue(*FString::Printf(TEXT("doorway delivers signal to the far side (%.3g)"), PeakDoor), PeakDoor > 1.0e-2f);
	TestTrue(*FString::Printf(TEXT("solid wall blocks the far side (%.3g)"), PeakNoDoor), PeakNoDoor < 0.25f * PeakDoor);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_FDTD_ProbeRecordsFineHistory,
	"RealisticExplosions.Voxel.FDTD_ProbeRecordsFineHistory", RX_TEST_FLAGS)
bool FRX_FDTD_ProbeRecordsFineHistory::RunTest(const FString&)
{
	using namespace UE::RealisticExplosions::Voxel;
	const double c = 343.0, rho = 1.225, W = 1.0;

	// AdvanceBlast's built-in probe records the probe cell EVERY solver step (dt resolution),
	// not once per game frame. In a rigid box that fine history must (a) hold ~one sample per step and
	// (b) let AnalyzeReverberation resolve the direct pulse + the secondary (wall-reflection) peak.
	FExplosionVoxelGrid G; G.Init(FVector::ZeroVector, 10.0, 48, 48, 1);   // rigid box, dx = 10 cm
	FAcousticFDTDSolver S; S.Init(G, rho, c, 0.5);
	const FIntVector Src(12, 24, 0);
	const FIntVector ProbeCell(36, 24, 0);

	const int32 Steps = 300;
	TArray<float> Probe;
	AdvanceBlast(S, Src, W, EBlastGeometry::FreeAir, Steps * S.dt_s, ProbeCell, &Probe);

	TestTrue(*FString::Printf(TEXT("fine history has ~one sample/step (got %d, expected ~%d)"),
		Probe.Num(), Steps), Probe.Num() >= 250);

	float DirectP, SecondaryP; int32 DirectIdx, SecondaryIdx;
	AnalyzeReverberation(Probe, DirectP, DirectIdx, SecondaryP, SecondaryIdx);
	TestTrue(TEXT("direct peak detected in the fine history"), DirectIdx != INDEX_NONE && DirectP > 0.0f);
	TestTrue(*FString::Printf(TEXT("secondary peak resolved (%.1f%% of direct, idx %d > %d)"),
		(DirectP > 0.0f ? 100.0f * SecondaryP / DirectP : 0.0f), SecondaryIdx, DirectIdx),
		SecondaryIdx != INDEX_NONE && SecondaryP > 0.2f * DirectP && SecondaryIdx > DirectIdx);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_FDTD_FieldImpulseOutward,
	"RealisticExplosions.Voxel.FDTD_FieldImpulseOutward", RX_TEST_FLAGS)
bool FRX_FDTD_FieldImpulseOutward::RunTest(const FString&)
{
	using namespace UE::RealisticExplosions::Voxel;
	const double c = 343.0, rho = 1.225, W = 1.0;

	// AdvanceBlast accumulates the per-cell momentum-flux impulse J(c) = sum (p*v)/c dt at
	// FDTD resolution (acoustic intensity along propagation; non-cancelling, unlike integral(-grad p)dt
	// which returns to ~0 once a linear pulse passes). In a free-field (open) box that net impulse must
	// point OUTWARD (away from the source) and FALL OFF with distance -- the basis of the
	// frame-rate-independent in-grid throw (applied once via AddImpulse at blast end, not per-frame).
	FExplosionVoxelGrid G; G.Init(FVector::ZeroVector, 10.0, 48, 48, 1);   // dx = 10 cm
	FAcousticFDTDSolver S; S.Init(G, rho, c, 0.5);
	S.SetAbsorbingBoundaries(true);   // open domain -- no wall reflections to pull the impulse back in
	const FIntVector Src(24, 24, 0);

	TArray<FVector3f> Impulse;
	Impulse.Init(FVector3f::ZeroVector, G.NumCells());
	const int32 Steps = 300;
	AdvanceBlast(S, Src, W, EBlastGeometry::FreeAir, Steps * S.dt_s,
		FIntVector(-1, -1, -1), /*OutProbe*/ nullptr, &Impulse);

	const FVector3f Near = Impulse[G.Index(30, 24, 0)];   // +X side of the source, near
	const FVector3f Far  = Impulse[G.Index(40, 24, 0)];   // +X side of the source, far

	TestTrue(*FString::Printf(TEXT("near-cell impulse points OUTWARD (+X): Jx=%.4g"), Near.X),
		Near.X > 0.0f);
	TestTrue(*FString::Printf(TEXT("impulse falls off with distance (|near|=%.4g > |far|=%.4g)"),
		Near.Size(), Far.Size()), Near.Size() > Far.Size());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_FDTD_SphericalSymmetry3D,
	"RealisticExplosions.Voxel.FDTD_SphericalSymmetry3D", RX_TEST_FLAGS)
bool FRX_FDTD_SphericalSymmetry3D::RunTest(const FString&)
{
	// the solver is genuinely full-3D (not 2D layers): a centred monopole in a cubic grid must
	// be ISOTROPIC, i.e. the peak |p| at equal radius along +X, +Y and +Z is the same (the stencil
	// treats all three axes identically). This is the 3D validation the suite was missing.
	const double c = 343.0, rho = 1.225;
	FExplosionVoxelGrid G; G.Init(FVector::ZeroVector, 10.0, 64, 64, 64);
	FAcousticFDTDSolver S; S.Init(G, rho, c, 0.5);

	const FIntVector Center(32, 32, 32);
	const int32 R = 16;
	float Px = 0.0f, Py = 0.0f, Pz = 0.0f;
	for (int32 n = 0; n < 120; ++n)
	{
		const double Tg = FMath::Exp(-0.5 * FMath::Square((n - 8) / 3.0));   // brief temporal pulse
		S.AddSoftSource(Center, 2.0, static_cast<float>(Tg));
		S.Step();
		Px = FMath::Max(Px, FMath::Abs(S.SamplePressure(32 + R, 32, 32)));
		Py = FMath::Max(Py, FMath::Abs(S.SamplePressure(32, 32 + R, 32)));
		Pz = FMath::Max(Pz, FMath::Abs(S.SamplePressure(32, 32, 32 + R)));
	}
	TestTrue(*FString::Printf(TEXT("all 3 axial probes got signal (%.3g, %.3g, %.3g)"), Px, Py, Pz),
		Px > 1.0e-4f && Py > 1.0e-4f && Pz > 1.0e-4f);

	const float Mean = (Px + Py + Pz) / 3.0f;
	const float Dev  = FMath::Max3(FMath::Abs(Px - Mean), FMath::Abs(Py - Mean), FMath::Abs(Pz - Mean));
	TestTrue(*FString::Printf(TEXT("isotropic: max axial deviation %.2f%% (X=%.4g Y=%.4g Z=%.4g)"),
		(Mean > 0.0f ? 100.0f * Dev / Mean : 0.0f), Px, Py, Pz), Dev <= 0.05f * Mean);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_FDTD_DirectionalSource,
	"RealisticExplosions.Voxel.FDTD_DirectionalSource", RX_TEST_FLAGS)
bool FRX_FDTD_DirectionalSource::RunTest(const FString&)
{
	// a DIRECTIONAL acoustic source (a LINE/DISC ellipsoidal blob per the charge
	// geometry) radiates ANISOTROPICALLY: a rod cylinder (L/D=3, axis +X) injected as a LINE along +X
	// radiates BROADSIDE-strong -- the +Y probe sees MORE pressure than the end-on +X probe at equal
	// radius; a Sphere stays ISOTROPIC (control). 2D slice (cheap; large R for a clean far field). Drives
	// the full production path: AdvanceBlast -> ChargeShape -> GetChargeSourceElongation -> AddSoftSourceEllipsoid.
	using namespace UE::RealisticExplosions::Voxel;
	const double c = 343.0, rho = 1.225, W = 1.0;
	const FIntVector Center(64, 64, 0);
	const int32 R = 40;          // far field: R >> the ~9-cell source half-extent -> clean directivity
	const int32 Steps = 160;     // wave reaches R (~4 m, ~139 steps) before any edge reflection returns

	auto BroadsideVsAxial = [&](const FChargeGeometry& Shape, float& OutBroad, float& OutAxial)
	{
		FExplosionVoxelGrid G; G.Init(FVector::ZeroVector, 10.0, 128, 128, 1);
		FAcousticFDTDSolver S; S.Init(G, rho, c, 0.5);
		OutBroad = 0.0f; OutAxial = 0.0f;
		for (int32 n = 1; n <= Steps; ++n)
		{
			AdvanceBlast(S, Center, W, EBlastGeometry::FreeAir, n * S.dt_s,
				FIntVector(-1, -1, -1), nullptr, nullptr, Shape);
			OutBroad = FMath::Max(OutBroad, FMath::Abs(S.SamplePressure(64, 64 + R, 0)));  // +Y broadside
			OutAxial = FMath::Max(OutAxial, FMath::Abs(S.SamplePressure(64 + R, 64, 0)));  // +X end-on
		}
	};

	FChargeGeometry Rod;  Rod.Shape = EChargeShape::Cylinder; Rod.AspectRatio = 3.0; Rod.AxisDirection = FVector(1, 0, 0);
	FChargeGeometry Ball; // default Sphere
	float RodB, RodA, BallB, BallA;
	BroadsideVsAxial(Rod,  RodB,  RodA);
	BroadsideVsAxial(Ball, BallB, BallA);

	const float RodRatio  = (RodA  > 0.0f) ? RodB  / RodA  : 0.0f;
	const float BallRatio = (BallA > 0.0f) ? BallB / BallA : 0.0f;
	AddInfo(FString::Printf(TEXT("rod broadside/axial = %.3f (B=%.3g A=%.3g); sphere = %.3f (B=%.3g A=%.3g)"),
		RodRatio, RodB, RodA, BallRatio, BallB, BallA));

	TestTrue(*FString::Printf(TEXT("all probes got signal (rod %.3g/%.3g, ball %.3g/%.3g)"),
		RodB, RodA, BallB, BallA), RodB > 1.0e-4f && RodA > 1.0e-4f && BallB > 1.0e-4f && BallA > 1.0e-4f);

	// Rod cylinder: the LINE source radiates broadside-strong -> +Y exceeds +X.
	TestTrue(*FString::Printf(TEXT("rod broadside > axial (ratio %.3f)"), RodRatio), RodB > 1.15f * RodA);

	// Sphere control: isotropic source -> broadside ~ axial.
	TestTrue(*FString::Printf(TEXT("sphere isotropic (ratio %.3f)"), BallRatio),
		FMath::Abs(BallB - BallA) <= 0.1f * BallB);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_FDTD_GroundPlaneReflects,
	"RealisticExplosions.Voxel.FDTD_GroundPlaneReflects", RX_TEST_FLAGS)
bool FRX_FDTD_GroundPlaneReflects::RunTest(const FString&)
{
	// a rigid ground plane (sub-ground cells marked solid) must REINFORCE the field near the
	// ground vs the same blast in free air (pressure ~doubles at a rigid wall -> ground reflection /
	// near-ground Mach-stem-like reinforcement). Two identical 3D solvers, one with a ground plane.
	const double c = 343.0, rho = 1.225;
	const int32 KGround = 8;                 // cells k < KGround are solid in the plane case
	const FIntVector Src(24, 24, 20);        // source well above the plane
	const FIntVector Probe(24, 24, KGround); // first AIR cell directly above the rigid ground

	auto RunCase = [&](bool bGround) -> float
	{
		FExplosionVoxelGrid G; G.Init(FVector::ZeroVector, 10.0, 48, 48, 48);
		FAcousticFDTDSolver S; S.Init(G, rho, c, 0.5);
		if (bGround)
		{
			for (int32 k = 0; k < KGround; ++k)
			for (int32 j = 0; j < G.Ny; ++j)
			for (int32 i = 0; i < G.Nx; ++i)
			{
				S.SetSolid(i, j, k, true);
			}
		}
		float Peak = 0.0f;
		for (int32 n = 0; n < 160; ++n)
		{
			const double Tg = FMath::Exp(-0.5 * FMath::Square((n - 8) / 3.0));
			S.AddSoftSource(Src, 2.0, static_cast<float>(Tg));
			S.Step();
			Peak = FMath::Max(Peak, FMath::Abs(S.SamplePressure(Probe.X, Probe.Y, Probe.Z)));
		}
		return Peak;
	};

	const float PeakFree   = RunCase(/*bGround*/ false);
	const float PeakGround = RunCase(/*bGround*/ true);

	TestTrue(*FString::Printf(TEXT("free-air probe got signal (%.4g)"), PeakFree), PeakFree > 1.0e-4f);
	TestTrue(*FString::Printf(TEXT("ground plane reinforces near-ground peak (%.4g > %.4g)"),
		PeakGround, PeakFree), PeakGround > 1.3f * PeakFree);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Field_ReverberationRejectsDirectRarefaction,
	"RealisticExplosions.Voxel.Field_ReverberationRejectsDirectRarefaction", RX_TEST_FLAGS)
bool FRX_Field_ReverberationRejectsDirectRarefaction::RunTest(const FString&)
{
	using namespace UE::RealisticExplosions::Voxel;

	// A blast pulse is BIPOLAR: a compression then its own (often comparable / larger) rarefaction.
	// In an OPEN scene that suction lobe must NOT be reported as a "secondary" reflection -- the old
	// heuristic did (it took the largest |p| after the dip), which is what produced a phantom secondary
	// in a reflector-free field. A genuine reflection preserves polarity (same sign as the direct).
	auto Bipolar = [](int32 N) -> TArray<float>
	{
		TArray<float> R; R.Init(0.0f, N);
		for (int32 t = 0; t < N; ++t)
		{
			const float Comp =  100.0f * FMath::Exp(-0.5f * FMath::Square((t - 50) / 5.0f));
			const float Rare = -120.0f * FMath::Exp(-0.5f * FMath::Square((t - 80) / 6.0f)); // suction LARGER
			R[t] = Comp + Rare;
		}
		return R;
	};
	float dP, sP; int32 dI, sI;

	// (1) Lone bipolar pulse, no reflector -> direct detected, but NO secondary (suction is opposite sign).
	TArray<float> Open = Bipolar(400);
	AnalyzeReverberation(Open, dP, dI, sP, sI);
	TestTrue(*FString::Printf(TEXT("direct detected (%.0f @ %d)"), dP, dI), dI != INDEX_NONE && dP > 0.0f);
	TestEqual(TEXT("no false secondary from the direct's own (larger) rarefaction"), sI, (int32)INDEX_NONE);

	// (2) Same pulse + a genuine SAME-SIGN reflection later -> secondary IS detected, after the direct.
	TArray<float> Reverb = Bipolar(400);
	for (int32 t = 0; t < 400; ++t)
	{
		Reverb[t] += 70.0f * FMath::Exp(-0.5f * FMath::Square((t - 250) / 5.0f));
	}
	AnalyzeReverberation(Reverb, dP, dI, sP, sI);
	TestTrue(*FString::Printf(TEXT("real same-sign reflection detected as secondary (%.0f @ %d > %d)"),
		sP, sI, dI), sI != INDEX_NONE && sI > dI && sP > 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Field_PressureToDebugColor,
	"RealisticExplosions.Voxel.Field_PressureToDebugColor", RX_TEST_FLAGS)
bool FRX_Field_PressureToDebugColor::RunTest(const FString&)
{
	using namespace UE::RealisticExplosions::Voxel;
	const float Ref = 1000.0f;

	// Signed (instantaneous): + (compression) -> red dominant; - (suction) -> blue dominant; 0 -> dim.
	const FColor Pos  = PressureToDebugColor(+Ref, Ref, /*bSigned*/ true);
	const FColor Neg  = PressureToDebugColor(-Ref, Ref, /*bSigned*/ true);
	const FColor Zero = PressureToDebugColor(0.0f, Ref, /*bSigned*/ true);
	TestTrue(TEXT("signed +p: red > blue"), Pos.R > Pos.B);
	TestTrue(TEXT("signed -p: blue > red"), Neg.B > Neg.R);
	TestTrue(TEXT("signed 0: both dim"), Zero.R < 60 && Zero.B < 60);
	TestTrue(TEXT("signed: red rises with +p"),
		PressureToDebugColor(Ref, Ref, true).R > PressureToDebugColor(0.3f * Ref, Ref, true).R);

	// Unsigned (peak-hold magnitude): 0 -> blue dominant; Ref -> red dominant; red monotone in |p|.
	const FColor U0 = PressureToDebugColor(0.0f, Ref, /*bSigned*/ false);
	const FColor UH = PressureToDebugColor(Ref,  Ref, /*bSigned*/ false);
	TestTrue(TEXT("unsigned 0: blue > red"), U0.B > U0.R);
	TestTrue(TEXT("unsigned high: red > blue"), UH.R > UH.B);
	TestTrue(TEXT("unsigned: red monotone in magnitude"),
		PressureToDebugColor(Ref, Ref, false).R > PressureToDebugColor(0.3f * Ref, Ref, false).R);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
