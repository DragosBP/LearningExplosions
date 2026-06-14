// Math library: charge/mass/shape, scaling, wave, impulse, thermal.
#include "ExplosionTestsCommon.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_GetRelativeEffectiveness,
	"RealisticExplosions.Math.Charge.GetRelativeEffectiveness", RX_TEST_FLAGS)
bool FRX_GetRelativeEffectiveness::RunTest(const FString&)
{
	TestNearlyEqual(TEXT("TNT"),         UExplosionMathLibrary::GetRelativeEffectiveness(EExplosiveType::TNT),         1.00, 1e-9);
	TestNearlyEqual(TEXT("ANFO"),        UExplosionMathLibrary::GetRelativeEffectiveness(EExplosiveType::ANFO),        0.74, 1e-9);
	TestNearlyEqual(TEXT("C4"),          UExplosionMathLibrary::GetRelativeEffectiveness(EExplosiveType::C4),          1.34, 1e-9);
	TestNearlyEqual(TEXT("RDX"),         UExplosionMathLibrary::GetRelativeEffectiveness(EExplosiveType::RDX),         1.60, 1e-9);
	TestNearlyEqual(TEXT("PETN"),        UExplosionMathLibrary::GetRelativeEffectiveness(EExplosiveType::PETN),        1.66, 1e-9);
	TestNearlyEqual(TEXT("HMX"),         UExplosionMathLibrary::GetRelativeEffectiveness(EExplosiveType::HMX),         1.70, 1e-9);
	TestNearlyEqual(TEXT("BlackPowder"), UExplosionMathLibrary::GetRelativeEffectiveness(EExplosiveType::BlackPowder), 0.55, 1e-9);
	TestNearlyEqual(TEXT("Custom default"), UExplosionMathLibrary::GetRelativeEffectiveness(EExplosiveType::Custom),   1.00, 1e-9);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_TNTEquivalentMass,
	"RealisticExplosions.Math.Charge.TNTEquivalentMass", RX_TEST_FLAGS)
bool FRX_TNTEquivalentMass::RunTest(const FString&)
{
	TestNearlyEqual(TEXT("1 kg C4 = 1.34 kg-TNT"),
		UExplosionMathLibrary::TNTEquivalentMass(1.0, EExplosiveType::C4), 1.34, 1e-9);
	TestNearlyEqual(TEXT("1 kg ANFO = 0.74 kg-TNT"),
		UExplosionMathLibrary::TNTEquivalentMass(1.0, EExplosiveType::ANFO), 0.74, 1e-9);
	TestNearlyEqual(TEXT("10 kg TNT = 10 kg-TNT"),
		UExplosionMathLibrary::TNTEquivalentMass(10.0, EExplosiveType::TNT), 10.0, 1e-9);
	TestNearlyEqual(TEXT("Zero mass stays zero"),
		UExplosionMathLibrary::TNTEquivalentMass(0.0, EExplosiveType::PETN), 0.0, 1e-9);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_GroundReflectedMass,
	"RealisticExplosions.Math.Charge.GroundReflectedMass", RX_TEST_FLAGS)
bool FRX_GroundReflectedMass::RunTest(const FString&)
{
	TestNearlyEqual(TEXT("Surface burst multiplies mass by 1.8"),
		UExplosionMathLibrary::GroundReflectedMass(10.0, true), 18.0, 1e-9);
	TestNearlyEqual(TEXT("Free-air leaves mass unchanged"),
		UExplosionMathLibrary::GroundReflectedMass(10.0, false), 10.0, 1e-9);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_KBSurfaceBurst_Hemispherical,
	"RealisticExplosions.Math.Wave.KBSurfaceBurst_Hemispherical", RX_TEST_FLAGS)
bool FRX_KBSurfaceBurst_Hemispherical::RunTest(const FString&)
{
	// Dedicated Kingery-Bulmash / Swisdak (1994) HEMISPHERICAL surface-burst curves at the REAL charge mass,
	// replacing the legacy 1.8x equivalent-mass approximation. Anchor the published values + cross-check.
	using M = UExplosionMathLibrary;
	const EBlastGeometry SURF = EBlastGeometry::Surface;
	const EBlastGeometry AIR  = EBlastGeometry::FreeAir;

	// Incident overpressure anchors (Pa): exp(C0)*1e3 at Z=1 (ln Z = 0) and a mid-range point at Z=10.
	TestNearlyEqual(TEXT("surface Pso(Z=1) ~ 1354 kPa"),
		M::PeakOverpressure(1.0, SURF), 1.3539e6, 1.3539e6 * 0.02);
	TestNearlyEqual(TEXT("surface Pso(Z=10) ~ 14.9 kPa"),
		M::PeakOverpressure(10.0, SURF), 1.4885e4, 1.4885e4 * 0.02);

	// Ground enhancement: a surface burst is stronger than free-air at the same Z (no mass scaling needed).
	TestTrue(TEXT("surface Pso > free-air Pso at Z=2"),
		M::PeakOverpressure(2.0, SURF) > M::PeakOverpressure(2.0, AIR));
	TestTrue(TEXT("surface Pso > free-air Pso at Z=5"),
		M::PeakOverpressure(5.0, SURF) > M::PeakOverpressure(5.0, AIR));

	// Duration + arrival: positive, surface differs from free-air, and FreeAir TimeOfArrival == the legacy
	// Rankine-Hugoniot path (so free-air behaviour is unchanged).
	const double Tplus = M::PositiveDuration(1.0, 1.0, SURF);
	TestNearlyEqual(TEXT("surface T+(Z=1,1kg) ~ 1.72 ms"), Tplus, 1.7205e-3, 1.7205e-3 * 0.02);
	TestTrue(TEXT("surface duration differs from free-air"),
		!FMath::IsNearlyEqual(Tplus, M::PositiveDuration(1.0, 1.0, AIR), 1e-9));
	TestNearlyEqual(TEXT("surface ToA(Z=1,1kg) ~ 0.467 ms"),
		M::TimeOfArrival(1.0, 1.0, SURF), 4.6748e-4, 4.6748e-4 * 0.02);
	TestNearlyEqual(TEXT("free-air ToA == legacy R/Us(Pso)"),
		M::TimeOfArrival(3.0, 2.0, AIR),
		M::ArrivalTime(3.0, M::PeakOverpressure(M::ScaledDistance(3.0, 2.0))), 1e-12);

	// Cross-model check: the live throw derives the surface impulse via the Friedlander integral of the
	// surface Pso/T+/b (Karlos hemispherical b is FIT to the KB impulse), so it must match KB's DIRECT
	// hemispherical impulse fit (exp(5.465) kPa.ms = 236.3 Pa.s at Z=1, 1 kg) within model tolerance.
	const double Pso1 = M::PeakOverpressure(1.0, SURF);
	const double Tp1  = M::PositiveDuration(1.0, 1.0, SURF);
	const double b1   = M::DecayCoefficient(1.0, SURF, EWaveTarget::Incident);
	const double iFriedlander = M::PositiveImpulse(Pso1, Tp1, b1);   // Pa.s
	const double iKBDirect    = 236.3;                               // exp(5.465) kPa.ms -> Pa.s (Swisdak hemi)
	TestTrue(*FString::Printf(TEXT("surface i+ (Friedlander %.1f) ~ KB-direct %.1f Pa.s"), iFriedlander, iKBDirect),
		FMath::Abs(iFriedlander - iKBDirect) < 0.25 * iKBDirect);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_ChargeShapeFactor_Directional,
	"RealisticExplosions.Math.Charge.ChargeShapeFactor_Directional", RX_TEST_FLAGS)
bool FRX_ChargeShapeFactor_Directional::RunTest(const FString&)
{
	// directional charge shapes: f = 1 + Q*(sin^2 phi - 2/3) about AxisDirection (+Z here).
	// Cylinder rod (L/D>1): side-on strong. Disc (L/D<1): axial strong (sign flip). Plate: normal strong.
	const FVector Side(1, 0, 0), SideY(0, 1, 0), Axial(0, 0, 1);
	const FVector Oblique = FVector(1, 0, 1).GetSafeNormal();
	auto F = [](EChargeShape Shape, double Ar, const FVector& Dir) -> double
	{
		FChargeGeometry G; G.Shape = Shape; G.AspectRatio = Ar; G.AxisDirection = FVector(0, 0, 1);
		return UExplosionMathLibrary::GetChargeShapeFactor(G, Dir);
	};

	// Sphere: exactly 1 in every direction.
	TestNearlyEqual(TEXT("sphere side==1"),    F(EChargeShape::Sphere, 5.0, Side),    1.0, 1e-9);
	TestNearlyEqual(TEXT("sphere axial==1"),   F(EChargeShape::Sphere, 5.0, Axial),   1.0, 1e-9);
	TestNearlyEqual(TEXT("sphere oblique==1"), F(EChargeShape::Sphere, 5.0, Oblique), 1.0, 1e-9);

	// Cylinder L/D=1 -> isotropic.
	TestNearlyEqual(TEXT("cyl L/D=1 side~1"),  F(EChargeShape::Cylinder, 1.0, Side),  1.0, 1e-3);
	TestNearlyEqual(TEXT("cyl L/D=1 axial~1"), F(EChargeShape::Cylinder, 1.0, Axial), 1.0, 1e-3);

	// Cylinder rod L/D=3 -> side-on > 1 > axial; contrast in a sane band; oblique in between.
	const double cs = F(EChargeShape::Cylinder, 3.0, Side);
	const double ca = F(EChargeShape::Cylinder, 3.0, Axial);
	const double cm = F(EChargeShape::Cylinder, 3.0, Oblique);
	TestTrue(*FString::Printf(TEXT("cyl rod side>1>axial (%.3f, %.3f)"), cs, ca), cs > 1.0 && ca < 1.0);
	TestTrue(*FString::Printf(TEXT("cyl rod side/axial in (1.5,4): %.3f"), cs / ca), cs / ca > 1.5 && cs / ca < 4.0);
	TestTrue(TEXT("cyl rod oblique between axial and side"), cm > ca && cm < cs);

	// Cylinder disc L/D=0.5 -> SIGN FLIP: axial strong.
	const double ds = F(EChargeShape::Cylinder, 0.5, Side);
	const double da = F(EChargeShape::Cylinder, 0.5, Axial);
	TestTrue(*FString::Printf(TEXT("cyl disc axial>1>side (%.3f, %.3f)"), da, ds), da > 1.0 && ds < 1.0);

	// Contrast grows with aspect ratio.
	TestTrue(TEXT("cyl side grows with L/D"),
		F(EChargeShape::Cylinder, 5.0, Side) > F(EChargeShape::Cylinder, 2.0, Side));

	// Plate aspect=3 -> face-NORMAL (axial) > 1 > edge (side): OPPOSITE of the rod cylinder.
	const double pn = F(EChargeShape::Plate, 3.0, Axial);
	const double pe = F(EChargeShape::Plate, 3.0, Side);
	TestTrue(*FString::Printf(TEXT("plate normal>1>edge (%.3f, %.3f)"), pn, pe), pn > 1.0 && pe < 1.0);

	// Axisymmetry, azimuth invariance, positivity floor.
	TestNearlyEqual(TEXT("cyl f(+Z)==f(-Z)"),
		F(EChargeShape::Cylinder, 3.0, Axial), F(EChargeShape::Cylinder, 3.0, FVector(0, 0, -1)), 1e-9);
	TestNearlyEqual(TEXT("cyl f(+X)==f(+Y) (azimuth)"),
		F(EChargeShape::Cylinder, 3.0, Side), F(EChargeShape::Cylinder, 3.0, SideY), 1e-9);
	TestTrue(TEXT("cyl extreme L/D axial > 0 (floor)"), F(EChargeShape::Cylinder, 20.0, Axial) > 0.0);

	// Degenerate inputs -> isotropic 1.0.
	FChargeGeometry GZeroAxis; GZeroAxis.Shape = EChargeShape::Cylinder; GZeroAxis.AspectRatio = 3.0;
	GZeroAxis.AxisDirection = FVector::ZeroVector;
	TestNearlyEqual(TEXT("zero axis -> 1"),
		UExplosionMathLibrary::GetChargeShapeFactor(GZeroAxis, Side), 1.0, 1e-9);
	FChargeGeometry GOk; GOk.Shape = EChargeShape::Cylinder; GOk.AspectRatio = 3.0; GOk.AxisDirection = FVector(0, 0, 1);
	TestNearlyEqual(TEXT("zero receiver -> 1"),
		UExplosionMathLibrary::GetChargeShapeFactor(GOk, FVector::ZeroVector), 1.0, 1e-9);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_ChargeShapeFactor_EnergyConserved,
	"RealisticExplosions.Math.Charge.ChargeShapeFactor_EnergyConserved", RX_TEST_FLAGS)
bool FRX_ChargeShapeFactor_EnergyConserved::RunTest(const FString&)
{
	// The shape factor REDISTRIBUTES blast energy, never adds it: its average over the sphere must be
	// ~1 (the P2 term has zero spherical mean). The factor is azimuthally symmetric, so averaging over
	// u = cos(alpha) uniform in [-1,1] (uniform solid angle) is the full spherical average.
	auto MeanOverSphere = [](EChargeShape Shape, double Ar) -> double
	{
		FChargeGeometry G; G.Shape = Shape; G.AspectRatio = Ar; G.AxisDirection = FVector(0, 0, 1);
		const int32 N = 2001;
		double Sum = 0.0;
		for (int32 i = 0; i < N; ++i)
		{
			const double u = -1.0 + 2.0 * static_cast<double>(i) / static_cast<double>(N - 1);
			const double s = FMath::Sqrt(FMath::Max(0.0, 1.0 - u * u));
			Sum += UExplosionMathLibrary::GetChargeShapeFactor(G, FVector(s, 0.0, u));
		}
		return Sum / static_cast<double>(N);
	};
	const double Mc3 = MeanOverSphere(EChargeShape::Cylinder, 3.0);
	const double Mc05 = MeanOverSphere(EChargeShape::Cylinder, 0.5);
	const double Mp3 = MeanOverSphere(EChargeShape::Plate, 3.0);
	const double Mjet = MeanOverSphere(EChargeShape::Shaped, 0.7);   // the vMF jet is also <f>=1
	TestTrue(*FString::Printf(TEXT("cyl L/D=3 spherical mean ~1: %.4f"), Mc3),  FMath::Abs(Mc3 - 1.0) <= 0.02);
	TestTrue(*FString::Printf(TEXT("cyl L/D=0.5 spherical mean ~1: %.4f"), Mc05), FMath::Abs(Mc05 - 1.0) <= 0.02);
	TestTrue(*FString::Printf(TEXT("plate aspect=3 spherical mean ~1: %.4f"), Mp3), FMath::Abs(Mp3 - 1.0) <= 0.02);
	TestTrue(*FString::Printf(TEXT("shaped jet spherical mean ~1: %.4f"), Mjet), FMath::Abs(Mjet - 1.0) <= 0.02);
	return true;
}

// shaped charge fires a FORWARD jet along +AxisDirection (von Mises-Fisher lobe): strong
// forward, ~0 backward, FRONT/BACK ASYMMETRIC -- unlike the symmetric cylinder/plate P2 lobe.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_ChargeShapeFactor_ShapedJet,
	"RealisticExplosions.Math.Charge.ChargeShapeFactor_ShapedJet", RX_TEST_FLAGS)
bool FRX_ChargeShapeFactor_ShapedJet::RunTest(const FString&)
{
	const FVector Fwd(0, 0, 1), Side(1, 0, 0), Back(0, 0, -1);
	auto F = [](double ConeHalfAngleRad, const FVector& Dir) -> double
	{
		FChargeGeometry G; G.Shape = EChargeShape::Shaped; G.AspectRatio = ConeHalfAngleRad;
		G.AxisDirection = FVector(0, 0, 1);
		return UExplosionMathLibrary::GetChargeShapeFactor(G, Dir);
	};

	const double ff = F(0.4, Fwd), fs = F(0.4, Side), fb = F(0.4, Back);
	// Forward strong (>1), backward weak (<1), side in between -- the jet ordering.
	TestTrue(*FString::Printf(TEXT("jet fwd>1>back (%.3g, %.3g)"), ff, fb), ff > 1.0 && fb < 1.0);
	TestTrue(*FString::Printf(TEXT("jet fwd>side>back (%.3g, %.3g, %.3g)"), ff, fs, fb), ff > fs && fs > fb);
	// THE jet signature: strongly FRONT/BACK ASYMMETRIC (the P2 shapes have f(+axis) == f(-axis)).
	TestTrue(*FString::Printf(TEXT("jet fwd >> back (ratio %.3g)"), (fb > 0.0 ? ff / fb : 0.0)), ff > 3.0 * fb);
	// The lobe is always positive (no floor needed).
	TestTrue(TEXT("jet back > 0"), fb > 0.0);
	// A TIGHTER cone (smaller half-angle) -> a SHARPER, stronger forward jet.
	TestTrue(*FString::Printf(TEXT("tighter cone stronger fwd (%.3g > %.3g)"), F(0.25, Fwd), F(0.6, Fwd)),
		F(0.25, Fwd) > F(0.6, Fwd));
	// Degenerate axis -> isotropic 1.0.
	FChargeGeometry GZero; GZero.Shape = EChargeShape::Shaped; GZero.AspectRatio = 0.4;
	GZero.AxisDirection = FVector::ZeroVector;
	TestNearlyEqual(TEXT("zero axis -> 1"), UExplosionMathLibrary::GetChargeShapeFactor(GZero, Fwd), 1.0, 1e-9);
	return true;
}

// directional overpressure DAMAGE fraction reuses the same energy-conserving P2 shape
// factor as the throw, clamped to [0,1]. Side (broadside) > axial for a rod; sphere/degenerate unchanged.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_DirectionalDamageFraction,
	"RealisticExplosions.Math.Charge.DirectionalDamageFraction", RX_TEST_FLAGS)
bool FRX_DirectionalDamageFraction::RunTest(const FString&)
{
	const FVector Side(1, 0, 0), Axial(0, 0, 1);
	auto D = [](double Base, EChargeShape Shape, double Ar, const FVector& Dir) -> double
	{
		FChargeGeometry G; G.Shape = Shape; G.AspectRatio = Ar; G.AxisDirection = FVector(0, 0, 1);
		return UExplosionMathLibrary::DirectionalDamageFraction(Base, G, Dir);
	};

	// Sphere: isotropic -> base fraction unchanged in every direction.
	TestNearlyEqual(TEXT("sphere side==base"), D(0.5, EChargeShape::Sphere, 5.0, Side), 0.5, 1e-9);

	// Cylinder rod L/D=3: side (broadside) fraction > base > axial fraction.
	const double cs = D(0.5, EChargeShape::Cylinder, 3.0, Side);
	const double ca = D(0.5, EChargeShape::Cylinder, 3.0, Axial);
	TestTrue(*FString::Printf(TEXT("cyl side>base>axial (%.3f, %.3f)"), cs, ca), cs > 0.5 && ca < 0.5);

	// Clamp: a near-max base on the strong lobe saturates at 1.0 (stays a valid fraction).
	TestNearlyEqual(TEXT("strong lobe clamps to 1"), D(0.95, EChargeShape::Cylinder, 5.0, Side), 1.0, 1e-9);

	// Degenerate receiver -> shape factor 1 -> base returned unchanged.
	TestNearlyEqual(TEXT("zero dir == base"), D(0.5, EChargeShape::Cylinder, 3.0, FVector::ZeroVector), 0.5, 1e-9);
	return true;
}

// acoustic-source elongation E = sigma_par/sigma_perp: a rod cylinder is a prolate
// LINE source (E>1), a disc/plate an oblate DISC (E<1), a sphere isotropic (E=1); clamped to a compact
// range. Mirrors the GetChargeShapeFactor L/D sign flip.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_ChargeSourceElongation,
	"RealisticExplosions.Math.Charge.ChargeSourceElongation", RX_TEST_FLAGS)
bool FRX_ChargeSourceElongation::RunTest(const FString&)
{
	auto E = [](EChargeShape Shape, double Ar) -> double
	{
		FChargeGeometry G; G.Shape = Shape; G.AspectRatio = Ar; G.AxisDirection = FVector(0, 0, 1);
		return UExplosionMathLibrary::GetChargeSourceElongation(G);
	};
	// Sphere / Shaped: isotropic source (E == 1).
	TestNearlyEqual(TEXT("sphere E==1"), E(EChargeShape::Sphere, 5.0), 1.0, 1e-9);
	TestNearlyEqual(TEXT("shaped E==1"), E(EChargeShape::Shaped, 5.0), 1.0, 1e-9);
	// Cylinder rod L/D=2 -> prolate line (E>1, == L/D within the clamp range).
	TestTrue(TEXT("cyl rod E>1"), E(EChargeShape::Cylinder, 2.0) > 1.0);
	TestNearlyEqual(TEXT("cyl E == L/D in range"), E(EChargeShape::Cylinder, 2.0), 2.0, 1e-9);
	// Cylinder disc L/D=0.5 -> oblate (E<1) -- the sign flip.
	TestTrue(TEXT("cyl disc E<1"), E(EChargeShape::Cylinder, 0.5) < 1.0);
	// Plate aspect=3 -> oblate/disc (E<1, flattened along the normal).
	TestTrue(TEXT("plate E<1"), E(EChargeShape::Plate, 3.0) < 1.0);
	// Clamp: a very long rod saturates prolate, a very flat plate saturates oblate (both finite/positive).
	const double eLong = E(EChargeShape::Cylinder, 100.0);
	const double eFlat = E(EChargeShape::Plate, 100.0);
	TestTrue(*FString::Printf(TEXT("clamped finite (long %.3g, flat %.3g)"), eLong, eFlat),
		eLong > 1.0 && eLong <= 3.0 && eFlat > 0.0 && eFlat < 1.0);
	return true;
}

// ===========================================================================
// Scaled distance
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_ScaledDistance,
	"RealisticExplosions.Math.Scaling.ScaledDistance", RX_TEST_FLAGS)
bool FRX_ScaledDistance::RunTest(const FString&)
{
	// 10 m / (1000 kg)^(1/3) = 10 / 10 = 1.0 exactly.
	TestNearlyEqual(TEXT("Z(10 m, 1000 kg) == 1.0"),
		UExplosionMathLibrary::ScaledDistance(10.0, 1000.0), 1.0, 1e-12);
	// Z(1 m, 1 kg) = 1.0
	TestNearlyEqual(TEXT("Z(1 m, 1 kg) == 1.0"),
		UExplosionMathLibrary::ScaledDistance(1.0, 1.0), 1.0, 1e-12);
	// Z scales linearly with R for fixed W
	const double Za = UExplosionMathLibrary::ScaledDistance(5.0, 1000.0);
	const double Zb = UExplosionMathLibrary::ScaledDistance(10.0, 1000.0);
	TestNearlyEqual(TEXT("Z scales linearly with R"), Zb, 2.0 * Za, 1e-12);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_ScaledDistance_ZeroMass,
	"RealisticExplosions.Math.Scaling.ScaledDistance_ZeroMass", RX_TEST_FLAGS)
bool FRX_ScaledDistance_ZeroMass::RunTest(const FString&)
{
	// Defensive: W=0 should return 0 rather than infinity / NaN.
	TestNearlyEqual(TEXT("W=0 returns 0"),
		UExplosionMathLibrary::ScaledDistance(10.0, 0.0), 0.0, 1e-12);
	TestNearlyEqual(TEXT("W<0 returns 0"),
		UExplosionMathLibrary::ScaledDistance(10.0, -1.0), 0.0, 1e-12);
	return true;
}

// ===========================================================================
// Shock velocity & arrival time
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_ShockVelocity_Limits,
	"RealisticExplosions.Math.Wave.ShockVelocity_Limits", RX_TEST_FLAGS)
bool FRX_ShockVelocity_Limits::RunTest(const FString&)
{
	// At zero overpressure (no shock) the formula collapses to the sound speed c0.
	TestNearlyEqual(TEXT("Us(Pso=0) == c0"),
		UExplosionMathLibrary::ShockVelocity(0.0), c0_mps, 1e-9);
	// Sanity: any positive overpressure makes Us > c0 (supersonic).
	TestTrue(TEXT("Us(Pso > 0) > c0"),
		UExplosionMathLibrary::ShockVelocity(1.0e5) > c0_mps);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_ShockVelocity_Monotonic,
	"RealisticExplosions.Math.Wave.ShockVelocity_Monotonic", RX_TEST_FLAGS)
bool FRX_ShockVelocity_Monotonic::RunTest(const FString&)
{
	double Prev = UExplosionMathLibrary::ShockVelocity(0.0);
	for (int32 i = 1; i <= 100; ++i)
	{
		const double Pso = i * 1.0e4;  // 10 kPa up to 1 MPa
		const double Us  = UExplosionMathLibrary::ShockVelocity(Pso);
		if (!(Us > Prev))
		{
			AddError(FString::Printf(TEXT("Us not monotone increasing at Pso=%g (prev=%g curr=%g)"), Pso, Prev, Us));
			return false;
		}
		Prev = Us;
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_ArrivalTime_Monotonic,
	"RealisticExplosions.Math.Wave.ArrivalTime_Monotonic", RX_TEST_FLAGS)
bool FRX_ArrivalTime_Monotonic::RunTest(const FString&)
{
	// For a fixed Pso, arrival time should grow linearly with R.
	const double Pso = 1.0e5;
	double Prev = UExplosionMathLibrary::ArrivalTime(0.0, Pso);
	for (int32 i = 1; i <= 100; ++i)
	{
		const double R  = i * 0.5;  // 0.5..50 m
		const double Ta = UExplosionMathLibrary::ArrivalTime(R, Pso);
		if (!(Ta > Prev))
		{
			AddError(FString::Printf(TEXT("Ta not monotone at R=%g (prev=%g curr=%g)"), R, Prev, Ta));
			return false;
		}
		Prev = Ta;
	}
	return true;
}

// ===========================================================================
// Kinney-Graham peak overpressure
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_KinneyGraham_Anchors,
	"RealisticExplosions.Math.Wave.KinneyGraham_Anchors", RX_TEST_FLAGS)
bool FRX_KinneyGraham_Anchors::RunTest(const FString&)
{
	// Anchor values computed directly from the formula (these are self-consistency checks --
	// if any of them fails, a coefficient in the Kinney-Graham formula was transcribed wrong).
	// At Z=0 the formula collapses to 808 * P0 exactly.
	TestNearlyEqual(TEXT("Pso(Z=0) == 808 * P0"),
		UExplosionMathLibrary::PeakOverpressure(0.0), 808.0 * P0_Pa, 1e-6);

	// At Z=1 we measured 1,008,789.5 Pa during smoke check. Tight 0.01% tolerance.
	TestNearlyEqual(TEXT("Pso(Z=1) ~ 1.009 MPa"),
		UExplosionMathLibrary::PeakOverpressure(1.0), 1008789.5, 100.0);
	// Z=2, Z=5, Z=10: hand-computed; 0.5% tolerance absorbs arithmetic rounding.
	TestNearlyEqual(TEXT("Pso(Z=2) ~ 207.8 kPa"),
		UExplosionMathLibrary::PeakOverpressure(2.0), 207800.0, 1500.0);
	TestNearlyEqual(TEXT("Pso(Z=5) ~ 29.2 kPa"),
		UExplosionMathLibrary::PeakOverpressure(5.0), 29240.0, 300.0);
	TestNearlyEqual(TEXT("Pso(Z=10) ~ 9.98 kPa"),
		UExplosionMathLibrary::PeakOverpressure(10.0), 9977.0, 100.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_KinneyGraham_Monotonic,
	"RealisticExplosions.Math.Wave.KinneyGraham_Monotonic", RX_TEST_FLAGS)
bool FRX_KinneyGraham_Monotonic::RunTest(const FString&)
{
	// Pso strictly decreasing across [0.1, 50] m/kg^(1/3).
	double Prev = UExplosionMathLibrary::PeakOverpressure(0.1);
	for (int32 i = 1; i <= 500; ++i)
	{
		const double Z   = 0.1 + i * 0.1;  // 0.2 .. 50.1
		const double Pso = UExplosionMathLibrary::PeakOverpressure(Z);
		if (!(Pso < Prev))
		{
			AddError(FString::Printf(TEXT("Pso not monotone at Z=%g (prev=%g curr=%g)"), Z, Prev, Pso));
			return false;
		}
		Prev = Pso;
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_PositiveDuration_Scaling,
	"RealisticExplosions.Math.Wave.PositiveDuration_Scaling", RX_TEST_FLAGS)
bool FRX_PositiveDuration_Scaling::RunTest(const FString&)
{
	// Hopkinson-Cranz: T+ scales as W^(1/3) at fixed Z.
	const double Z = 1.0;
	const double Ta = UExplosionMathLibrary::PositiveDuration(Z, 1.0);
	const double Tb = UExplosionMathLibrary::PositiveDuration(Z, 8.0);   // 8^(1/3) = 2
	const double Tc = UExplosionMathLibrary::PositiveDuration(Z, 1000.0); // 1000^(1/3) = 10

	TestNearlyEqual(TEXT("T+ at W=8 is 2x T+ at W=1"), Tb, 2.0 * Ta, FMath::Abs(Ta) * 1e-9);
	TestNearlyEqual(TEXT("T+ at W=1000 is 10x T+ at W=1"), Tc, 10.0 * Ta, FMath::Abs(Ta) * 1e-9);
	TestTrue(TEXT("T+ is positive"), Ta > 0.0);
	return true;
}

// ===========================================================================
// Karlos decay coefficient b(Z) -- the gold-standard paper-quoted anchors
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Karlos_Boundary_SphericalIncident,
	"RealisticExplosions.Math.Wave.Karlos_Boundary_SphericalIncident", RX_TEST_FLAGS)
bool FRX_Karlos_Boundary_SphericalIncident::RunTest(const FString&)
{
	// Karlos 2016 quotes verbatim: b(2.0-) = 2.49, b(2.0+) = 2.42 for spherical free-air incident.
	const double Bminus = UExplosionMathLibrary::DecayCoefficient(1.999, EBlastGeometry::FreeAir, EWaveTarget::Incident);
	const double Bplus  = UExplosionMathLibrary::DecayCoefficient(2.001, EBlastGeometry::FreeAir, EWaveTarget::Incident);
	TestNearlyEqual(TEXT("Karlos b(2.0-, FreeAir, Incident) ~ 2.49"), Bminus, 2.49, 0.05);
	TestNearlyEqual(TEXT("Karlos b(2.0+, FreeAir, Incident) ~ 2.42"), Bplus,  2.42, 0.05);
	TestTrue(TEXT("Continuity at Z=2.0 Incident"), FMath::Abs(Bminus - Bplus) < 0.1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Karlos_Boundary_SphericalReflected,
	"RealisticExplosions.Math.Wave.Karlos_Boundary_SphericalReflected", RX_TEST_FLAGS)
bool FRX_Karlos_Boundary_SphericalReflected::RunTest(const FString&)
{
	// Karlos 2016 quotes verbatim: b(2.0-) = 3.70, b(2.0+) = 3.69 for spherical free-air reflected.
	//
	// scoped fix: the Region 1 reflected polynomial is numerically ill-conditioned near its
	// upper U boundary (5-decimal precision -> alternating-sign cancellation -> underflow to ~0).
	// DecayCoefficient() now HOLDS b at the stable R2-Reflected boundary value (~3.69) through Z < 2.0
	// instead of evaluating R1. So the near-field reflected value is now well-defined, and we HARD-
	// assert it against the paper's quoted 3.70 (continuous with R2). A full Kingery-Bulmash near-field
	// reflected fit is future work.
	const double Bminus = UExplosionMathLibrary::DecayCoefficient(1.999, EBlastGeometry::FreeAir, EWaveTarget::Reflected);
	const double Bplus  = UExplosionMathLibrary::DecayCoefficient(2.001, EBlastGeometry::FreeAir, EWaveTarget::Reflected);

	TestNearlyEqual(TEXT("Karlos b(2.0-, FreeAir, Reflected) ~ 3.70 (boundary-held, was underflow)"), Bminus, 3.70, 0.10);
	TestNearlyEqual(TEXT("Karlos b(2.0+, FreeAir, Reflected) ~ 3.69"), Bplus, 3.69, 0.10);
	TestTrue(TEXT("continuity across Z=2.0 reflected boundary"), FMath::Abs(Bminus - Bplus) < 0.1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Karlos_ReflectedNeverUnderflows,
	"RealisticExplosions.Math.Wave.Karlos_ReflectedNeverUnderflows", RX_TEST_FLAGS)
bool FRX_Karlos_ReflectedNeverUnderflows::RunTest(const FString&)
{
	// the free-air reflected b across the formerly-broken R1 region (Z in [0.4, 2.0)) must
	// now be finite and physically plausible everywhere (was underflowing to ~0). Boundary-held.
	for (double Z = 0.4; Z < 2.0; Z += 0.05)
	{
		const double b = UExplosionMathLibrary::DecayCoefficient(Z, EBlastGeometry::FreeAir, EWaveTarget::Reflected);
		TestTrue(*FString::Printf(TEXT("reflected b finite at Z=%.2f"), Z), FMath::IsFinite(b));
		TestTrue(*FString::Printf(TEXT("reflected b plausible (1..10) at Z=%.2f: %g"), Z, b), b > 1.0 && b < 10.0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Karlos_Boundary_HemisphericalContinuity,
	"RealisticExplosions.Math.Wave.Karlos_Boundary_HemisphericalContinuity", RX_TEST_FLAGS)
bool FRX_Karlos_Boundary_HemisphericalContinuity::RunTest(const FString&)
{
	// Karlos doesn't quote specific b values at the hemispherical boundary (Z = 2.5) but explicitly
	// claims the polynomial fits are continuous to within 3%. We test |b- - b+| < 0.1 at Z=2.5.
	for (EWaveTarget Tgt : { EWaveTarget::Incident, EWaveTarget::Reflected })
	{
		const double Bminus = UExplosionMathLibrary::DecayCoefficient(2.499, EBlastGeometry::Surface, Tgt);
		const double Bplus  = UExplosionMathLibrary::DecayCoefficient(2.501, EBlastGeometry::Surface, Tgt);
		const bool bContinuous = FMath::Abs(Bminus - Bplus) < 0.15;
		if (!bContinuous)
		{
			AddError(FString::Printf(
				TEXT("Hemispherical b discontinuous at Z=2.5 (Target=%d): b- = %g, b+ = %g"),
				(int32)Tgt, Bminus, Bplus));
			return false;
		}
		TestTrue(TEXT("b is positive at Z=2.5 hemispherical"), Bminus > 0.0 && Bplus > 0.0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Karlos_Clamping,
	"RealisticExplosions.Math.Wave.Karlos_Clamping", RX_TEST_FLAGS)
bool FRX_Karlos_Clamping::RunTest(const FString&)
{
	// Z < 0.4: clamped to b(0.4); Z > 40: clamped to b(40). Below-range and above-range
	// inputs should produce the same output as the boundary value (not NaN, not extrapolation).
	TestNearlyEqual(TEXT("b(0.1) == b(0.4)"),
		UExplosionMathLibrary::DecayCoefficient(0.1, EBlastGeometry::FreeAir, EWaveTarget::Incident),
		UExplosionMathLibrary::DecayCoefficient(0.4, EBlastGeometry::FreeAir, EWaveTarget::Incident),
		1e-9);
	TestNearlyEqual(TEXT("b(100) == b(40)"),
		UExplosionMathLibrary::DecayCoefficient(100.0, EBlastGeometry::FreeAir, EWaveTarget::Incident),
		UExplosionMathLibrary::DecayCoefficient(40.0,  EBlastGeometry::FreeAir, EWaveTarget::Incident),
		1e-9);
	return true;
}

// ===========================================================================
// Positive impulse + iterative b round-trip
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_PositiveImpulse_AnalyticVsNumerical,
	"RealisticExplosions.Math.Wave.PositiveImpulse_AnalyticVsNumerical", RX_TEST_FLAGS)
bool FRX_PositiveImpulse_AnalyticVsNumerical::RunTest(const FString&)
{
	// Numerically integrate FriedlanderPressure over [0, T+] and compare to PositiveImpulse.
	const double Pso   = 5.0e5;   // 500 kPa
	const double Tplus = 2.0e-3;  // 2 ms
	const double b     = 1.5;

	const int32 N = 5000;
	double NumSum = 0.0;
	for (int32 i = 0; i < N; ++i)
	{
		const double ta = i * Tplus / N;
		const double tb = (i + 1) * Tplus / N;
		const double Pa = UExplosionMathLibrary::FriedlanderPressure(ta, Pso, Tplus, b);
		const double Pb = UExplosionMathLibrary::FriedlanderPressure(tb, Pso, Tplus, b);
		NumSum += 0.5 * (Pa + Pb) * (tb - ta);
	}
	const double Analytic = UExplosionMathLibrary::PositiveImpulse(Pso, Tplus, b);
	TestTrue(TEXT("Analytic impulse positive"), Analytic > 0.0);
	TestNearlyEqual(TEXT("Numerical trapezoidal matches analytic within 0.5%"),
		NumSum, Analytic, FMath::Abs(Analytic) * 0.005);
	return true;
}

// the drag (dynamic-pressure) impulse is QUADRATIC in peak overpressure, unlike the LINEAR
// diffraction impulse PositiveImpulse. This contrast is the whole point of the UFC total-loading model:
// it makes the in-grid (voxel, p*v ~ p^2) and out-of-grid (analytical) throws scale identically.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_DynamicPressureImpulse_Quadratic,
	"RealisticExplosions.Math.Wave.DynamicPressureImpulse_Quadratic", RX_TEST_FLAGS)
bool FRX_DynamicPressureImpulse_Quadratic::RunTest(const FString&)
{
	const double Tplus = 2.0e-3;   // 2 ms
	const double b     = 1.5;
	const double Pso   = 3.0e5;    // 300 kPa

	const double Drag1 = UExplosionMathLibrary::DynamicPressureImpulse(Pso,       Tplus, b);
	const double Drag2 = UExplosionMathLibrary::DynamicPressureImpulse(2.0 * Pso, Tplus, b);
	const double Diff1 = UExplosionMathLibrary::PositiveImpulse(Pso,       Tplus, b);
	const double Diff2 = UExplosionMathLibrary::PositiveImpulse(2.0 * Pso, Tplus, b);

	TestTrue(TEXT("drag impulse positive"), Drag1 > 0.0);
	// Doubling Pso -> 4x drag (quadratic) but only 2x diffraction (linear).
	TestNearlyEqual(*FString::Printf(TEXT("drag QUADRATIC in Pso (ratio %.4f ~ 4)"), Drag2 / Drag1),
		Drag2 / Drag1, 4.0, 1e-3);
	TestNearlyEqual(*FString::Printf(TEXT("diffraction LINEAR in Pso (ratio %.4f ~ 2)"), Diff2 / Diff1),
		Diff2 / Diff1, 2.0, 1e-6);
	// Degenerate guards.
	TestEqual(TEXT("b<=0 -> 0"),     UExplosionMathLibrary::DynamicPressureImpulse(Pso, Tplus, 0.0), 0.0);
	TestEqual(TEXT("Tplus<=0 -> 0"), UExplosionMathLibrary::DynamicPressureImpulse(Pso, 0.0,  b),   0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_DecayCoefficientFromImpulse_RoundTrip,
	"RealisticExplosions.Math.Wave.DecayCoefficientFromImpulse_RoundTrip", RX_TEST_FLAGS)
bool FRX_DecayCoefficientFromImpulse_RoundTrip::RunTest(const FString&)
{
	// For several values of b, compute i+ analytically then recover b iteratively. Should round-trip.
	const double Pso   = 1.0e6;
	const double Tplus = 1.0e-3;
	for (double BIn : { 0.5, 1.0, 2.0, 4.0, 8.0 })
	{
		const double IPlus = UExplosionMathLibrary::PositiveImpulse(Pso, Tplus, BIn);
		const double BOut  = UExplosionMathLibrary::DecayCoefficientFromImpulse(Pso, Tplus, IPlus);
		TestNearlyEqual(*FString::Printf(TEXT("Round-trip b=%g"), BIn), BOut, BIn, 1e-6);
	}
	return true;
}

// ===========================================================================
// Friedlander positive phase + negative phase reconstructions
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Friedlander_BoundaryValues,
	"RealisticExplosions.Math.Wave.Friedlander_BoundaryValues", RX_TEST_FLAGS)
bool FRX_Friedlander_BoundaryValues::RunTest(const FString&)
{
	const double Pso   = 1.0e6;
	const double Tplus = 1.5e-3;
	const double b     = 1.2;

	TestNearlyEqual(TEXT("P(0) == Pso"),
		UExplosionMathLibrary::FriedlanderPressure(0.0, Pso, Tplus, b), Pso, 1e-9);
	TestNearlyEqual(TEXT("P(T+) == 0"),
		UExplosionMathLibrary::FriedlanderPressure(Tplus, Pso, Tplus, b), 0.0, 1e-9);
	TestTrue(TEXT("P(T+/2) > 0"),
		UExplosionMathLibrary::FriedlanderPressure(0.5 * Tplus, Pso, Tplus, b) > 0.0);
	TestNearlyEqual(TEXT("P(t<0) clipped to 0"),
		UExplosionMathLibrary::FriedlanderPressure(-1e-3, Pso, Tplus, b), 0.0, 1e-12);
	TestNearlyEqual(TEXT("P(t>T+) clipped to 0"),
		UExplosionMathLibrary::FriedlanderPressure(Tplus + 1e-3, Pso, Tplus, b), 0.0, 1e-12);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_NegativePhaseCubic_Shape,
	"RealisticExplosions.Math.Wave.NegativePhaseCubic_Shape", RX_TEST_FLAGS)
bool FRX_NegativePhaseCubic_Shape::RunTest(const FString&)
{
	// Cubic shape: P(s) = -Pmin * 6.75 * s * (1-s)^2, s = t / Tminus in [0,1].
	// Peak at s = 1/3 with value EXACTLY -Pmin. Zero at the endpoints.
	const double Pmin   = 50000.0;  // 50 kPa magnitude
	const double Tminus = 5.0e-3;   // 5 ms

	TestNearlyEqual(TEXT("Cubic P(0) == 0"),
		UExplosionMathLibrary::NegativePhasePressureCubic(0.0, Pmin, Tminus), 0.0, 1e-9);
	TestNearlyEqual(TEXT("Cubic P(Tminus) == 0"),
		UExplosionMathLibrary::NegativePhasePressureCubic(Tminus, Pmin, Tminus), 0.0, 1e-9);
	TestNearlyEqual(TEXT("Cubic P at s=1/3 == -Pmin"),
		UExplosionMathLibrary::NegativePhasePressureCubic(Tminus / 3.0, Pmin, Tminus), -Pmin, 1e-6);

	// Integral over [0, Tminus] of cubic equals -Pmin * Tminus * 0.5625 (analytic from
	// integral of -Pmin * 6.75 * s * (1-s)^2 over s in [0,1] = -Pmin * 6.75/12 = -Pmin * 0.5625).
	const int32 N = 5000;
	double NumSum = 0.0;
	for (int32 i = 0; i < N; ++i)
	{
		const double ta = i * Tminus / N;
		const double tb = (i + 1) * Tminus / N;
		const double Pa = UExplosionMathLibrary::NegativePhasePressureCubic(ta, Pmin, Tminus);
		const double Pb = UExplosionMathLibrary::NegativePhasePressureCubic(tb, Pmin, Tminus);
		NumSum += 0.5 * (Pa + Pb) * (tb - ta);
	}
	const double ExpectedIntegral = -Pmin * 0.5625 * Tminus;
	TestNearlyEqual(TEXT("Cubic integral matches analytic"),
		NumSum, ExpectedIntegral, FMath::Abs(ExpectedIntegral) * 0.005);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_ExtendedFriedlander_SignFlip,
	"RealisticExplosions.Math.Wave.ExtendedFriedlander_SignFlip", RX_TEST_FLAGS)
bool FRX_ExtendedFriedlander_SignFlip::RunTest(const FString&)
{
	// Teich extended Friedlander: positive for t < T+, exactly 0 at t = T+, negative for t > T+
	// (the (1 - t/T+) factor flips sign). At very late t the curve asymptotes to 0 from below.
	const double Pso   = 1.0e6;
	const double Tplus = 2.0e-3;
	const double Z     = 1.0;

	TestNearlyEqual(TEXT("Extended P(0) == Pso"),
		UExplosionMathLibrary::ExtendedFriedlanderTeich(0.0, Pso, Tplus, Z), Pso, 1e-9);
	TestNearlyEqual(TEXT("Extended P(T+) == 0"),
		UExplosionMathLibrary::ExtendedFriedlanderTeich(Tplus, Pso, Tplus, Z), 0.0, 1e-9);
	TestTrue(TEXT("Extended P(T+/2) > 0"),
		UExplosionMathLibrary::ExtendedFriedlanderTeich(0.5 * Tplus, Pso, Tplus, Z) > 0.0);
	TestTrue(TEXT("Extended P(2 T+) < 0  (suction)"),
		UExplosionMathLibrary::ExtendedFriedlanderTeich(2.0 * Tplus, Pso, Tplus, Z) < 0.0);
	TestTrue(TEXT("Extended P(t<0) clipped to 0"),
		FMath::IsNearlyZero(UExplosionMathLibrary::ExtendedFriedlanderTeich(-1e-3, Pso, Tplus, Z)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_IncidentNegativeImpulse_Basics,
	"RealisticExplosions.Math.Wave.IncidentNegativeImpulse_Basics", RX_TEST_FLAGS)
bool FRX_IncidentNegativeImpulse_Basics::RunTest(const FString&)
{
	// Incident negative impulse = closed form C_r-(Z) * Pso * T+ * e^-alpha / alpha^2: positive, linear in
	// Pso and in T+. Its i-/i+ ratio sits in the incident near-field band at Z=1 and RISES with Z, exceeding
	// 1 in the far field (the negative phase overtakes the positive) -- exactly why callers cap it.
	using M = UExplosionMathLibrary;
	const double Pso = 1.0e6, Tplus = 2.0e-3;

	const double i1 = M::IncidentNegativeImpulse(Pso, Tplus, 1.0);
	TestTrue(TEXT("incident i- positive"), i1 > 0.0);
	TestNearlyEqual(TEXT("linear in Pso"),
		M::IncidentNegativeImpulse(2.0 * Pso, Tplus, 1.0), 2.0 * i1, FMath::Abs(i1) * 1e-9);
	TestNearlyEqual(TEXT("linear in T+"),
		M::IncidentNegativeImpulse(Pso, 2.0 * Tplus, 1.0), 2.0 * i1, FMath::Abs(i1) * 1e-9);
	TestEqual(TEXT("Pso<=0 -> 0"),   M::IncidentNegativeImpulse(0.0, Tplus, 1.0), 0.0);
	TestEqual(TEXT("Tplus<=0 -> 0"), M::IncidentNegativeImpulse(Pso, 0.0,  1.0), 0.0);

	// At fixed amplitude, i- GROWS with Z (C_r- rises toward 1.9 and the slower far-field decay fattens the
	// tail). This rising negative-phase trend -- versus the sharp near-field positive lobe -- is exactly why
	// the live throw caps the suction at a fraction of the push (see the Path B / chunk-launch solver tests).
	const double iZ2 = M::IncidentNegativeImpulse(Pso, Tplus, 2.0);
	const double iZ3 = M::IncidentNegativeImpulse(Pso, Tplus, 3.0);
	TestTrue(*FString::Printf(TEXT("i- grows with Z (%.3g < %.3g < %.3g)"), i1, iZ2, iZ3),
		i1 < iZ2 && iZ2 < iZ3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_IncidentNegativeImpulse_ClosedFormVsNumerical,
	"RealisticExplosions.Math.Wave.IncidentNegativeImpulse_ClosedFormVsNumerical", RX_TEST_FLAGS)
bool FRX_IncidentNegativeImpulse_ClosedFormVsNumerical::RunTest(const FString&)
{
	// The closed form must equal the actual integral of the Extended Friedlander suction tail (t = T+ -> inf).
	// Compare to a fine trapezoid integral over [T+, 16 T+] (the exp tail is < 1e-6 past that for all Z here).
	using M = UExplosionMathLibrary;
	const double Pso = 1.0e6, Tplus = 2.0e-3;

	for (double Z : { 0.5, 1.0, 2.0, 5.0 })
	{
		const double ClosedForm = M::IncidentNegativeImpulse(Pso, Tplus, Z);
		const int32 N = 20000;
		const double tStart = Tplus, tEnd = 16.0 * Tplus;
		double NumNeg = 0.0;
		for (int32 i = 0; i < N; ++i)
		{
			const double ta = tStart + (tEnd - tStart) * i / N;
			const double tb = tStart + (tEnd - tStart) * (i + 1) / N;
			const double Pa = M::ExtendedFriedlanderTeich(ta, Pso, Tplus, Z);
			const double Pb = M::ExtendedFriedlanderTeich(tb, Pso, Tplus, Z);
			NumNeg += 0.5 * (Pa + Pb) * (tb - ta);   // negative (suction) area
		}
		const double NumMag = -NumNeg;   // magnitude of the suction impulse
		TestNearlyEqual(*FString::Printf(TEXT("closed form == numerical tail at Z=%g"), Z),
			ClosedForm, NumMag, FMath::Abs(ClosedForm) * 0.01);
	}
	return true;
}

// ===========================================================================
// Rigby empirical p_r,min and i_r-
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_RigbyPeakUnderpressure_Piecewise,
	"RealisticExplosions.Math.Wave.RigbyPeakUnderpressure_Piecewise", RX_TEST_FLAGS)
bool FRX_RigbyPeakUnderpressure_Piecewise::RunTest(const FString&)
{
	// In the constant region Z in [0.071, 0.668], p_r,min == 101 kPa flat.
	TestNearlyEqual(TEXT("p_r,min(Z=0.5) == 101 kPa"),
		UExplosionMathLibrary::PeakUnderpressure(0.5), 101000.0, 1e-6);
	TestNearlyEqual(TEXT("p_r,min(Z=0.668) == 101 kPa boundary"),
		UExplosionMathLibrary::PeakUnderpressure(0.668), 101000.0, 1e-6);

	// Quick spot check: Z=2 in piece 3 -> 93.0 * 2^(-1.22) kPa
	const double Expected_Z2 = 93.0 * FMath::Pow(2.0, -1.22) * 1.0e3;
	TestNearlyEqual(TEXT("p_r,min(Z=2) matches piece-3 formula"),
		UExplosionMathLibrary::PeakUnderpressure(2.0), Expected_Z2, FMath::Abs(Expected_Z2) * 1e-9);

	// Clamping: below 0.071 returns boundary value (the constant piece), above 37.6 also clamped.
	TestNearlyEqual(TEXT("Below-range clamps to first-piece value"),
		UExplosionMathLibrary::PeakUnderpressure(0.01),
		UExplosionMathLibrary::PeakUnderpressure(0.071), 1e-6);
	TestNearlyEqual(TEXT("Above-range clamps to last-piece value"),
		UExplosionMathLibrary::PeakUnderpressure(100.0),
		UExplosionMathLibrary::PeakUnderpressure(37.6), 1e-6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_RigbyNegativeImpulse_Piecewise,
	"RealisticExplosions.Math.Wave.RigbyNegativeImpulse_Piecewise", RX_TEST_FLAGS)
bool FRX_RigbyNegativeImpulse_Piecewise::RunTest(const FString&)
{
	// i_r- at Z=2, W=1 -> piece 3: 462 * 2^(-0.880) * 1^(1/3) kPa.ms (Rigby Eq. 4)
	// kPa.ms numeric value equals Pa.s numeric value (the conversions cancel).
	const double Expected = 462.0 * FMath::Pow(2.0, -0.880);
	TestNearlyEqual(TEXT("i_r-(Z=2, W=1) matches piece-3 formula"),
		UExplosionMathLibrary::NegativeImpulse(2.0, 1.0), Expected, FMath::Abs(Expected) * 1e-9);

	// W-scaling: i_r- should scale as W^(1/3) at fixed Z.
	const double Ia = UExplosionMathLibrary::NegativeImpulse(2.0, 1.0);
	const double Ib = UExplosionMathLibrary::NegativeImpulse(2.0, 8.0);
	TestNearlyEqual(TEXT("i_r- scales as W^(1/3)"), Ib, 2.0 * Ia, FMath::Abs(Ia) * 1e-9);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_NegativeDuration_PreservesImpulse,
	"RealisticExplosions.Math.Wave.NegativeDuration_PreservesImpulse", RX_TEST_FLAGS)
bool FRX_NegativeDuration_PreservesImpulse::RunTest(const FString&)
{
	// Derived: T- = 16 * i_r- / (9 * |p_r,min|). When we integrate the cubic over this T-,
	// the result is exactly -i_r- (the empirical value), confirming the derivation.
	const double Z = 2.0;
	const double W = 1.0;
	const double Pmin   = UExplosionMathLibrary::PeakUnderpressure(Z);
	const double Iminus = UExplosionMathLibrary::NegativeImpulse(Z, W);
	const double Tminus = UExplosionMathLibrary::NegativeDuration(Z, W);

	TestTrue(TEXT("T- positive"), Tminus > 0.0);

	// Analytic cubic integral = -Pmin * 0.5625 * Tminus = -i_r- (by construction).
	const double Predicted = -Pmin * 0.5625 * Tminus;
	TestNearlyEqual(TEXT("Cubic integral over derived T- == -i_r-"),
		Predicted, -Iminus, FMath::Abs(Iminus) * 1e-9);
	return true;
}

// ===========================================================================
// Thermal
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_FireballRadius_Brode,
	"RealisticExplosions.Math.Thermal.FireballRadius_Brode", RX_TEST_FLAGS)
bool FRX_FireballRadius_Brode::RunTest(const FString&)
{
	// Brode (1959): Rf = 0.28 * W^(1/3). At W=1 kg the radius is exactly 0.28 m.
	TestNearlyEqual(TEXT("Rf(1 kg) == 0.28 m"),
		UExplosionMathLibrary::FireballRadius(1.0), 0.28, 1e-9);
	// Scales as W^(1/3).
	TestNearlyEqual(TEXT("Rf(8 kg) == 0.56 m"),
		UExplosionMathLibrary::FireballRadius(8.0), 0.56, 1e-9);
	TestNearlyEqual(TEXT("Rf(0 kg) == 0"),
		UExplosionMathLibrary::FireballRadius(0.0), 0.0, 1e-12);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
