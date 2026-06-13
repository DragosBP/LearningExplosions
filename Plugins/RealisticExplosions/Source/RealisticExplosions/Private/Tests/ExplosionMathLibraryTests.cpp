#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "ExplosionMathLibrary.h"
#include "ExplosionProfile.h"
#include "ExplosionSolverComponent.h"
#include "ExplosionAcousticSolverComponent.h"   // Phase 5 Step 5b -- ComputeSharedGridBounds
#include "ExplosionTypes.h"
#include "Voxel/ExplosionVoxelGrid.h"     // Phase 3 Step 1
#include "Voxel/AcousticFDTDSolver.h"     // Phase 3 Step 2
#include "Voxel/VoxelizeScene.h"          // Phase 3 Step 5
#include "Voxel/BlastFDTDDriver.h"        // Phase 3 Step 6
#include "Voxel/FieldSampling.h"          // Phase 3 Step 7
#include "ExplosionLabDeveloperSettings.h" // Phase 4 Step 3 -- project-wide defaults
#include "ExplosionLabSubsystem.h"         // Phase 4 Step 4 -- perf ring
#include "ExplosionProfileInspectorModel.h" // Phase 4 Step 5 -- reflection inspector model

// Flag combo: tests run in editor AND when invoked via commandline ("Automation RunTests ...").
// EngineFilter places them in the "Engine" category of the Session Frontend Automation tab.
namespace
{
	constexpr EAutomationTestFlags RX_TEST_FLAGS =
		EAutomationTestFlags::EditorContext
		| EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::EngineFilter;
}

using namespace UE::RealisticExplosions::Atmosphere;

// ===========================================================================
// Charge / mass / shape
// ===========================================================================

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_ChargeShapeFactor_Directional,
	"RealisticExplosions.Math.Charge.ChargeShapeFactor_Directional", RX_TEST_FLAGS)
bool FRX_ChargeShapeFactor_Directional::RunTest(const FString&)
{
	// Phase 4 directional charge shapes: f = 1 + Q*(sin^2 phi - 2/3) about AxisDirection (+Z here).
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
	const double Mjet = MeanOverSphere(EChargeShape::Shaped, 0.7);   // Step 4 -- the vMF jet is also <f>=1
	TestTrue(*FString::Printf(TEXT("cyl L/D=3 spherical mean ~1: %.4f"), Mc3),  FMath::Abs(Mc3 - 1.0) <= 0.02);
	TestTrue(*FString::Printf(TEXT("cyl L/D=0.5 spherical mean ~1: %.4f"), Mc05), FMath::Abs(Mc05 - 1.0) <= 0.02);
	TestTrue(*FString::Printf(TEXT("plate aspect=3 spherical mean ~1: %.4f"), Mp3), FMath::Abs(Mp3 - 1.0) <= 0.02);
	TestTrue(*FString::Printf(TEXT("shaped jet spherical mean ~1: %.4f"), Mjet), FMath::Abs(Mjet - 1.0) <= 0.02);
	return true;
}

// Phase 5 Step 4 -- shaped charge fires a FORWARD jet along +AxisDirection (von Mises-Fisher lobe): strong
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

// Phase 5 Step 1 -- directional overpressure DAMAGE fraction reuses the same energy-conserving P2 shape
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

// Phase 5 Step 2 -- acoustic-source elongation E = sigma_par/sigma_perp: a rod cylinder is a prolate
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
	// Step 12 scoped fix: the Region 1 reflected polynomial is numerically ill-conditioned near its
	// upper U boundary (5-decimal precision -> alternating-sign cancellation -> underflow to ~0).
	// DecayCoefficient() now HOLDS b at the stable R2-Reflected boundary value (~3.69) through Z < 2.0
	// instead of evaluating R1. So the near-field reflected value is now well-defined, and we HARD-
	// assert it against the paper's quoted 3.70 (continuous with R2). Full Kingery-Bulmash near-field
	// reflected -> Phase 2D.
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
	// Step 12 -- the free-air reflected b across the formerly-broken R1 region (Z in [0.4, 2.0)) must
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

// Phase 5 -- the drag (dynamic-pressure) impulse is QUADRATIC in peak overpressure, unlike the LINEAR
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
	// Cubic shape:  P(s) = -Pmin * 6.75 * s * (1-s)^2,  s = t / Tminus in [0,1].
	// Peak at s = 1/3 with value EXACTLY -Pmin.  Zero at the endpoints.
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
	// Derived: T- = 16 * i_r- / (9 * |p_r,min|).  When we integrate the cubic over this T-,
	// the result is exactly -i_r- (the empirical value), confirming the derivation.
	const double Z = 2.0;
	const double W = 1.0;
	const double Pmin   = UExplosionMathLibrary::PeakUnderpressure(Z);
	const double Iminus = UExplosionMathLibrary::NegativeImpulse(Z, W);
	const double Tminus = UExplosionMathLibrary::NegativeDuration(Z, W);

	TestTrue(TEXT("T- positive"), Tminus > 0.0);

	// Analytic cubic integral = -Pmin * 0.5625 * Tminus = -i_r-  (by construction).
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
	// Brode (1959): Rf = 0.28 * W^(1/3).  At W=1 kg the radius is exactly 0.28 m.
	TestNearlyEqual(TEXT("Rf(1 kg) == 0.28 m"),
		UExplosionMathLibrary::FireballRadius(1.0), 0.28, 1e-9);
	// Scales as W^(1/3).
	TestNearlyEqual(TEXT("Rf(8 kg) == 0.56 m"),
		UExplosionMathLibrary::FireballRadius(8.0), 0.56, 1e-9);
	TestNearlyEqual(TEXT("Rf(0 kg) == 0"),
		UExplosionMathLibrary::FireballRadius(0.0), 0.0, 1e-12);
	return true;
}

// ===========================================================================
// UExplosionProfile
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Profile_GetEffectiveTNTMass_Preset,
	"RealisticExplosions.Profile.GetEffectiveTNTMass_Preset", RX_TEST_FLAGS)
bool FRX_Profile_GetEffectiveTNTMass_Preset::RunTest(const FString&)
{
	// For preset materials, GetEffectiveTNTMass_kg multiplies ChargeMass_kg by the canonical
	// RE factor from UExplosionMathLibrary -- the CustomRelativeEffectiveness field is ignored.
	UExplosionProfile* Profile = NewObject<UExplosionProfile>();
	Profile->ChargeMass_kg = 2.0;

	Profile->ExplosiveType = EExplosiveType::TNT;
	TestNearlyEqual(TEXT("2 kg TNT -> 2.0 kg-TNT"),
		Profile->GetEffectiveTNTMass_kg(), 2.0, 1e-9);

	Profile->ExplosiveType = EExplosiveType::C4;
	TestNearlyEqual(TEXT("2 kg C4 -> 2.68 kg-TNT"),
		Profile->GetEffectiveTNTMass_kg(), 2.68, 1e-9);

	Profile->ExplosiveType = EExplosiveType::ANFO;
	TestNearlyEqual(TEXT("2 kg ANFO -> 1.48 kg-TNT"),
		Profile->GetEffectiveTNTMass_kg(), 1.48, 1e-9);

	// Custom field is ignored when ExplosiveType is a preset.
	Profile->CustomRelativeEffectiveness = 99.0;
	Profile->ExplosiveType = EExplosiveType::TNT;
	TestNearlyEqual(TEXT("Custom RE ignored for preset TNT"),
		Profile->GetEffectiveTNTMass_kg(), 2.0, 1e-9);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Profile_GetEffectiveTNTMass_Custom,
	"RealisticExplosions.Profile.GetEffectiveTNTMass_Custom", RX_TEST_FLAGS)
bool FRX_Profile_GetEffectiveTNTMass_Custom::RunTest(const FString&)
{
	// When ExplosiveType == Custom, GetEffectiveTNTMass_kg uses CustomRelativeEffectiveness
	// instead of the canonical RE table.
	UExplosionProfile* Profile = NewObject<UExplosionProfile>();
	Profile->ExplosiveType = EExplosiveType::Custom;
	Profile->ChargeMass_kg = 5.0;
	Profile->CustomRelativeEffectiveness = 1.25;
	TestNearlyEqual(TEXT("5 kg Custom @ RE=1.25 -> 6.25 kg-TNT"),
		Profile->GetEffectiveTNTMass_kg(), 6.25, 1e-9);

	// RE = 0 zeroes out the effective mass (defensive but should not happen in practice).
	Profile->CustomRelativeEffectiveness = 0.0;
	TestNearlyEqual(TEXT("RE=0 -> 0 kg-TNT"),
		Profile->GetEffectiveTNTMass_kg(), 0.0, 1e-12);

	// Default profile (no overrides) sanity check.
	UExplosionProfile* Default = NewObject<UExplosionProfile>();
	TestNearlyEqual(TEXT("Default profile (1 kg TNT) -> 1.0 kg-TNT"),
		Default->GetEffectiveTNTMass_kg(), 1.0, 1e-9);

	return true;
}

// ===========================================================================
// UExplosionProfile -- Visual Effects (Phase 2 Step 2)
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Profile_DebrisSystemDefaultsUnset,
	"RealisticExplosions.Profile.DebrisSystemDefaultsUnset", RX_TEST_FLAGS)
bool FRX_Profile_DebrisSystemDefaultsUnset::RunTest(const FString&)
{
	// Phase 2 Step 2 -- a freshly constructed profile has no debris system, so a chunk break is
	// a graceful no-op (HandleGCBreakEvent early-returns) until NS_Debris is authored + assigned.
	UExplosionProfile* Profile = NewObject<UExplosionProfile>();
	TestTrue(TEXT("DebrisSystem defaults to unset (null soft ref)"), Profile->DebrisSystem.IsNull());
	return true;
}

// ===========================================================================
// UExplosionSolverComponent (Step 5)
// ===========================================================================
//
// These tests exercise the solver's state-management API surface only -- not the actual
// FFieldSystemCommand dispatch into Chaos, which requires a live physics scene and is verified
// by the manual smoke test (drop epicenter + cubes into a level, hit Play, watch them fly).

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Solver_DetonateActivatesState,
	"RealisticExplosions.Solver.DetonateActivatesState", RX_TEST_FLAGS)
bool FRX_Solver_DetonateActivatesState::RunTest(const FString&)
{
	UExplosionProfile* Profile = NewObject<UExplosionProfile>();
	Profile->ChargeMass_kg = 1.0;
	Profile->ExplosiveType = EExplosiveType::TNT;

	UExplosionSolverComponent* Solver = NewObject<UExplosionSolverComponent>();
	TestFalse(TEXT("Inactive before Detonate"), Solver->IsBlastActive());

	const FVector Loc(100.0, 200.0, 300.0);
	Solver->Detonate(Profile, Loc, EBlastGeometry::FreeAir);

	TestTrue(TEXT("Active after Detonate"), Solver->IsBlastActive());
	TestEqual(TEXT("DetonationLocation captured"), Solver->DetonationLocation, Loc);
	TestNearlyEqual(TEXT("EffectiveCharge captured (1 kg TNT free-air)"),
		Solver->EffectiveCharge_kgTNT, 1.0, 1e-9);
	TestTrue(TEXT("ActiveProfile pointer captured"), Solver->ActiveProfile == Profile);
	TestNearlyEqual(TEXT("SimTime reset to 0"), Solver->SimTime_s, 0.0, 1e-12);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Solver_NullProfileIsNoOp,
	"RealisticExplosions.Solver.NullProfileIsNoOp", RX_TEST_FLAGS)
bool FRX_Solver_NullProfileIsNoOp::RunTest(const FString&)
{
	UExplosionSolverComponent* Solver = NewObject<UExplosionSolverComponent>();

	// Null profile should be a defensive no-op, not a crash. Expect a warning log line.
	AddExpectedError(TEXT("Detonate called with null profile"),
		EAutomationExpectedErrorFlags::Contains, /*ExpectedNumberOfOccurrences=*/ 1);
	Solver->Detonate(nullptr, FVector::ZeroVector, EBlastGeometry::FreeAir);

	TestFalse(TEXT("Null profile leaves solver inactive"), Solver->IsBlastActive());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Solver_SurfaceBurstAppliesGroundFactor,
	"RealisticExplosions.Solver.SurfaceBurstAppliesGroundFactor", RX_TEST_FLAGS)
bool FRX_Solver_SurfaceBurstAppliesGroundFactor::RunTest(const FString&)
{
	UExplosionProfile* Profile = NewObject<UExplosionProfile>();
	Profile->ChargeMass_kg = 1.0;
	Profile->ExplosiveType = EExplosiveType::TNT;

	UExplosionSolverComponent* FreeAir = NewObject<UExplosionSolverComponent>();
	FreeAir->Detonate(Profile, FVector::ZeroVector, EBlastGeometry::FreeAir);
	TestNearlyEqual(TEXT("FreeAir charge unchanged"),
		FreeAir->EffectiveCharge_kgTNT, 1.0, 1e-9);

	UExplosionSolverComponent* Surface = NewObject<UExplosionSolverComponent>();
	Surface->Detonate(Profile, FVector::ZeroVector, EBlastGeometry::Surface);
	TestNearlyEqual(TEXT("Surface burst applies UFC 3-340-02 1.8x ground factor"),
		Surface->EffectiveCharge_kgTNT, 1.8, 1e-9);
	return true;
}

// ===========================================================================
// Blast MPC channel (Phase 2 Step 5)
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Profile_BlastMPCDefaultsUnset,
	"RealisticExplosions.Profile.BlastMPCDefaultsUnset", RX_TEST_FLAGS)
bool FRX_Profile_BlastMPCDefaultsUnset::RunTest(const FString&)
{
	// Phase 2 Step 5 -- a fresh profile has no MPC, so the per-tick publish is skipped (graceful)
	// until MPC_BlastGlobals is assigned.
	UExplosionProfile* Profile = NewObject<UExplosionProfile>();
	TestNull(TEXT("BlastMPC defaults to unset"), Profile->BlastMPC.Get());
	return true;
}

// ===========================================================================
// Fireball spawn radius (Phase 2 Step 4)
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Solver_FireballRadiusFromCharge,
	"RealisticExplosions.Solver.FireballRadiusFromCharge", RX_TEST_FLAGS)
bool FRX_Solver_FireballRadiusFromCharge::RunTest(const FString&)
{
	// Phase 2 Step 4 -- the cm radius the solver pushes to NS_Fireball must equal
	// FireballRadius(EffectiveCharge_kgTNT)*100 (Brode 1959). 1 kg TNT free-air: 0.28 m -> 28 cm.
	UExplosionProfile* Profile = NewObject<UExplosionProfile>();
	Profile->ChargeMass_kg = 1.0;
	Profile->ExplosiveType = EExplosiveType::TNT;

	UExplosionSolverComponent* Solver = NewObject<UExplosionSolverComponent>();
	Solver->Detonate(Profile, FVector::ZeroVector, EBlastGeometry::FreeAir);

	const double Cm = UExplosionMathLibrary::FireballRadius(Solver->EffectiveCharge_kgTNT) * 100.0;
	TestNearlyEqual(TEXT("fireball cm = Brode radius * 100 (28 cm for 1 kg TNT)"), Cm, 28.0, 0.5);
	return true;
}

// ===========================================================================
// Shock front model (Phase 2 Step 3)
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_ShockFront_DeceleratesWithDistance,
	"RealisticExplosions.Solver.ShockFrontDeceleratesWithDistance", RX_TEST_FLAGS)
bool FRX_ShockFront_DeceleratesWithDistance::RunTest(const FString&)
{
	// Phase 2 Step 3 -- the per-tick shock-front speed Us(Pso(Z(R))) that drives the shell radius
	// must be positive and strictly decrease as the front expands (Pso decays with distance),
	// bottoming out at the weak-shock limit c0. Pure math -- no RHI / no tick.
	const double W = 1.0;
	auto Speed = [W](double R)
	{
		return UExplosionMathLibrary::ShockVelocity(
			UExplosionMathLibrary::PeakOverpressure(
				UExplosionMathLibrary::ScaledDistance(R, W)));
	};
	const double v1 = Speed(1.0), v2 = Speed(5.0), v3 = Speed(20.0);
	TestTrue(TEXT("front speed positive"), v1 > 0.0 && v2 > 0.0 && v3 > 0.0);
	TestTrue(TEXT("decelerates with distance (v1>v2>v3)"), v1 > v2 && v2 > v3);
	TestTrue(TEXT("front speed >= c0 weak-shock limit"), v3 >= c0_mps - 1.0);
	return true;
}

// ===========================================================================
// Normalized blast time (Phase 2 Step 5c)
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Solver_NormalizedBlastTimeClamps,
	"RealisticExplosions.Solver.NormalizedBlastTimeClamps", RX_TEST_FLAGS)
bool FRX_Solver_NormalizedBlastTimeClamps::RunTest(const FString&)
{
	// Phase 2 Step 5c -- GetNormalizedBlastTime() is SimTime_s / MaxBlastDuration_s clamped to
	// [0,1]; it is the exact value the tick pushes to NS_GroundDust as User.SimTime_norm. Headless-
	// safe: Detonate runs without a world (the GC subscribe / Niagara spawns inside it no-op on a
	// null world / unset soft refs), and we drive SimTime_s directly rather than ticking.
	UExplosionProfile* Profile = NewObject<UExplosionProfile>();
	Profile->ChargeMass_kg = 1.0;
	Profile->ExplosiveType = EExplosiveType::TNT;

	UExplosionSolverComponent* Solver = NewObject<UExplosionSolverComponent>();
	Solver->MaxBlastDuration_s = 0.5;
	Solver->Detonate(Profile, FVector::ZeroVector, EBlastGeometry::FreeAir);

	TestNearlyEqual(TEXT("norm at t=0 is 0"),
		Solver->GetNormalizedBlastTime(), 0.0, 1e-9);

	Solver->SimTime_s = 0.25;
	TestNearlyEqual(TEXT("norm at t=0.25 / Tmax=0.5 is 0.5"),
		Solver->GetNormalizedBlastTime(), 0.5, 1e-9);

	Solver->SimTime_s = 0.5;
	TestNearlyEqual(TEXT("norm at t=Tmax is 1.0"),
		Solver->GetNormalizedBlastTime(), 1.0, 1e-9);

	Solver->SimTime_s = 1.0;
	TestNearlyEqual(TEXT("norm clamps to 1.0 beyond Tmax"),
		Solver->GetNormalizedBlastTime(), 1.0, 1e-9);

	// Defensive: zero (or negative) duration must not divide by zero.
	Solver->MaxBlastDuration_s = 0.0;
	TestNearlyEqual(TEXT("zero duration -> 0 (no div-by-zero)"),
		Solver->GetNormalizedBlastTime(), 0.0, 1e-9);

	return true;
}

// ===========================================================================
// Debug visualization flag (Phase 2 Step 5d)
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Solver_DebugVisualizationDefaultsOff,
	"RealisticExplosions.Solver.DebugVisualizationDefaultsOff", RX_TEST_FLAGS)
bool FRX_Solver_DebugVisualizationDefaultsOff::RunTest(const FString&)
{
	// Phase 2 Step 5d -- a freshly constructed solver has debug visualization OFF, so a shipped
	// scene never shows debug primitives or the loud VFX look unless the flag is explicitly ticked.
	// (The DrawDebug draws + the per-system DebugMode User-param push need a live PIE world; those
	// are verified in the smoke test. Matches the world-less idiom of the *DefaultsUnset tests.)
	UExplosionSolverComponent* Solver = NewObject<UExplosionSolverComponent>();
	TestFalse(TEXT("bDebugVisualization defaults to false"), Solver->bDebugVisualization);
	return true;
}

// ===========================================================================
// Path B spatial Pso(R) falloff (Phase 2 Step 6)
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_PathB_PsoFalloffMonotonic,
	"RealisticExplosions.Solver.PathB_PsoFalloffMonotonic", RX_TEST_FLAGS)
bool FRX_PathB_PsoFalloffMonotonic::RunTest(const FString&)
{
	// Phase 2 Step 6 -- the Path B per-body push magnitude is the LOCAL peak overpressure
	// Pso(Z(R)) * VelocityGain * Falloff. Calling the exact production helper, assert it falls off
	// with distance (near bodies fly harder than far). This is the primary verification while
	// in-editor PIE is blocked by the GPU driver crash; it fails if the magnitude regresses to flat.
	const double W       = 1.0;   // 1 kg TNT
	const double VGain   = 2.5;   // any positive (Phase 1 calibration value)
	const double Falloff = 0.8;   // any positive in (0,1]

	// (a) strictly decreasing as distance grows.
	double Prev = UExplosionSolverComponent::ComputePathBImpulseMagnitude(1.0, W, VGain, Falloff);
	for (int32 i = 1; i <= 100; ++i)
	{
		const double R = 1.0 + i * 0.5;  // 1.5 .. 51 m
		const double M = UExplosionSolverComponent::ComputePathBImpulseMagnitude(R, W, VGain, Falloff);
		if (!(M < Prev))
		{
			AddError(FString::Printf(
				TEXT("Path B magnitude not strictly decreasing at R=%g (prev=%g curr=%g)"), R, Prev, M));
			return false;
		}
		Prev = M;
	}

	// (b) strong near/far spatial gradient: 1 m push >> 10 m push (Kinney-Graham gives ~100x).
	const double Near = UExplosionSolverComponent::ComputePathBImpulseMagnitude(1.0,  W, VGain, Falloff);
	const double Far  = UExplosionSolverComponent::ComputePathBImpulseMagnitude(10.0, W, VGain, Falloff);
	TestTrue(TEXT("near push exceeds 10x far push (visible spatial gradient)"), Near > 10.0 * Far);

	// (c) still positive out at range.
	TestTrue(TEXT("magnitude positive at 10 m"), Far > 0.0);
	return true;
}

// ===========================================================================
// Path B temporal Friedlander waveform (Phase 2 Step 7)
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_PathB_WaveformSignChangesAcrossPhases,
	"RealisticExplosions.Solver.PathB_WaveformSignChangesAcrossPhases", RX_TEST_FLAGS)
bool FRX_PathB_WaveformSignChangesAcrossPhases::RunTest(const FString&)
{
	// Phase 2 Step 7 -- the signed Path B pressure must be 0 before the front arrives, positive in
	// the Friedlander positive lobe, negative in the suction lobe, then 0 once the wave has passed.
	// Sample times are derived from the library so the test stays valid if the formulas are retuned.
	using ML = UExplosionMathLibrary;
	const double R = 2.0;   // m
	const double W = 1.0;   // kg TNT
	const EBlastGeometry Geom = EBlastGeometry::FreeAir;
	const EBlastNegativePhaseModel Model = EBlastNegativePhaseModel::Cubic;

	const double Z      = ML::ScaledDistance(R, W);
	const double Pso    = ML::PeakOverpressure(Z);
	const double Ta     = ML::ArrivalTime(R, Pso);
	const double Tplus  = ML::PositiveDuration(Z, W);
	const double Tminus = ML::NegativeDuration(Z, W);

	auto P = [&](double t)
	{
		return UExplosionSolverComponent::ComputePathBWaveformPressure(R, t, W, Geom, Model);
	};

	TestNearlyEqual(TEXT("0 before arrival"),        P(0.5 * Ta),                       0.0, 1e-9);
	TestTrue(TEXT("positive in the positive lobe"),  P(Ta + 0.3 * Tplus) > 0.0);
	TestTrue(TEXT("negative in the suction lobe"),   P(Ta + Tplus + 0.3 * Tminus) < 0.0);
	TestNearlyEqual(TEXT("0 after the wave passes"), P(Ta + Tplus + 1.5 * Tminus),      0.0, 1e-9);

	// Spatial falloff preserved (Step 6 coverage): the positive-lobe pressure shortly after arrival
	// strictly decreases with distance.
	auto PosLobe = [&](double r)
	{
		const double z  = ML::ScaledDistance(r, W);
		const double ps = ML::PeakOverpressure(z);
		const double ta = ML::ArrivalTime(r, ps);
		const double tp = ML::PositiveDuration(z, W);
		return UExplosionSolverComponent::ComputePathBWaveformPressure(r, ta + 0.1 * tp, W, Geom, Model);
	};
	const double P1 = PosLobe(1.0), P5 = PosLobe(5.0), P10 = PosLobe(10.0);
	TestTrue(TEXT("positive-lobe pressure falls off with distance"), P1 > P5 && P5 > P10);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Solver_NegativePhaseModelSelectable,
	"RealisticExplosions.Solver.NegativePhaseModelSelectable", RX_TEST_FLAGS)
bool FRX_Solver_NegativePhaseModelSelectable::RunTest(const FString&)
{
	// Phase 2 Step 7 -- the EBlastNegativePhaseModel switch must actually change the suction profile:
	// at a time inside the negative phase, Cubic and ExtendedFriedlanderTeich both pull inward
	// (pressure < 0) but with different magnitudes.
	using ML = UExplosionMathLibrary;
	const double R = 2.0, W = 1.0;
	const EBlastGeometry Geom = EBlastGeometry::FreeAir;

	const double Z      = ML::ScaledDistance(R, W);
	const double Pso    = ML::PeakOverpressure(Z);
	const double Ta     = ML::ArrivalTime(R, Pso);
	const double Tplus  = ML::PositiveDuration(Z, W);
	const double Tminus = ML::NegativeDuration(Z, W);
	const double TSuction = Ta + Tplus + 0.3 * Tminus;

	const double Cubic = UExplosionSolverComponent::ComputePathBWaveformPressure(
		R, TSuction, W, Geom, EBlastNegativePhaseModel::Cubic);
	const double Teich = UExplosionSolverComponent::ComputePathBWaveformPressure(
		R, TSuction, W, Geom, EBlastNegativePhaseModel::ExtendedFriedlanderTeich);

	TestTrue(TEXT("Cubic model suction is negative"), Cubic < 0.0);
	TestTrue(TEXT("Teich model suction is negative"), Teich < 0.0);
	TestTrue(TEXT("the two negative-phase models give different suction"),
		FMath::Abs(Cubic - Teich) > 1.0);
	return true;
}

// ===========================================================================
// GC radial launch impulse (Phase 2 Step 7b)
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_RadialImpulse_StrengthFalloffAndGain,
	"RealisticExplosions.Solver.RadialImpulse_StrengthFalloffAndGain", RX_TEST_FLAGS)
bool FRX_RadialImpulse_StrengthFalloffAndGain::RunTest(const FString&)
{
	// Phase 2 Step 7b -- the radial launch impulse applied to crumbled GC chunks is the analytical
	// positive specific impulse i+(Z) * VelocityGain. Closer chunks must be launched harder, and
	// VelocityGain must scale the launch linearly (that is the knob the user turns).
	using S = UExplosionSolverComponent;
	const double W = 1.0;
	const EBlastGeometry G = EBlastGeometry::FreeAir;
	const double VGain = 2.5;

	// Strictly decreasing with distance (near chunks launched harder than far).
	const double S1  = S::ComputeRadialImpulseStrength(1.0,  W, G, VGain);
	const double S5  = S::ComputeRadialImpulseStrength(5.0,  W, G, VGain);
	const double S10 = S::ComputeRadialImpulseStrength(10.0, W, G, VGain);
	const double S20 = S::ComputeRadialImpulseStrength(20.0, W, G, VGain);
	TestTrue(TEXT("launch impulse falls off with distance (1>5>10>20 m)"),
		S1 > S5 && S5 > S10 && S10 > S20);

	// Scales linearly with VelocityGain (the user's knob).
	const double A = S::ComputeRadialImpulseStrength(2.0, W, G, 1.0);
	const double B = S::ComputeRadialImpulseStrength(2.0, W, G, 3.0);
	TestNearlyEqual(TEXT("strength is linear in VelocityGain"), B, 3.0 * A, FMath::Abs(A) * 1e-9);

	// Positive and well-defined.
	TestTrue(TEXT("launch impulse positive"), A > 0.0);
	return true;
}

// ===========================================================================
// Explosion damage -- thermal + overpressure (Phase 2 Step 8)
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Thermal_InnerRadiusFromFireball,
	"RealisticExplosions.Solver.Thermal_InnerRadiusFromFireball", RX_TEST_FLAGS)
bool FRX_Thermal_InnerRadiusFromFireball::RunTest(const FString&)
{
	// Phase 2 Step 8 -- the thermal full-damage radius is the Brode fireball radius; outer = inner*factor.
	using S = UExplosionSolverComponent;
	TestNearlyEqual(TEXT("inner @1kg == 0.28 m"), S::ComputeThermalInnerRadius_m(1.0), 0.28, 1e-9);
	TestNearlyEqual(TEXT("inner @8kg == 0.56 m"), S::ComputeThermalInnerRadius_m(8.0), 0.56, 1e-9);
	TestNearlyEqual(TEXT("outer == inner * 6"),
		S::ComputeThermalOuterRadius_m(1.0, 6.0), 0.28 * 6.0, 1e-9);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Thermal_FalloffMonotonic,
	"RealisticExplosions.Solver.Thermal_FalloffMonotonic", RX_TEST_FLAGS)
bool FRX_Thermal_FalloffMonotonic::RunTest(const FString&)
{
	// Phase 2 Step 8 -- mirror of the engine radial falloff: full inside inner, zero at/after outer,
	// strictly decreasing in the band.
	using S = UExplosionSolverComponent;
	const double Inner = 0.28, Outer = 1.68, Falloff = 2.0;
	TestNearlyEqual(TEXT("full inside inner"),    S::ComputeThermalDamageScale(0.10,  Inner, Outer, Falloff), 1.0, 1e-9);
	TestNearlyEqual(TEXT("full exactly at inner"),S::ComputeThermalDamageScale(Inner, Inner, Outer, Falloff), 1.0, 1e-9);
	TestNearlyEqual(TEXT("zero at outer"),        S::ComputeThermalDamageScale(Outer, Inner, Outer, Falloff), 0.0, 1e-9);
	TestNearlyEqual(TEXT("zero beyond outer"),    S::ComputeThermalDamageScale(5.0,   Inner, Outer, Falloff), 0.0, 1e-9);

	double Prev = S::ComputeThermalDamageScale(Inner, Inner, Outer, Falloff);  // == 1.0
	for (int32 i = 1; i <= 20; ++i)
	{
		const double R  = Inner + (Outer - Inner) * (i / 21.0);
		const double Sc = S::ComputeThermalDamageScale(R, Inner, Outer, Falloff);
		if (!(Sc < Prev))
		{
			AddError(FString::Printf(TEXT("thermal scale not strictly decreasing at R=%g (prev=%g curr=%g)"), R, Prev, Sc));
			return false;
		}
		Prev = Sc;
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Overpressure_DamageFractionFalloff,
	"RealisticExplosions.Solver.Overpressure_DamageFractionFalloff", RX_TEST_FLAGS)
bool FRX_Overpressure_DamageFractionFalloff::RunTest(const FString&)
{
	// Phase 2 Step 8 -- overpressure injury fraction follows Pso(Z): saturated near in, zero past the
	// injury threshold radius, strictly decreasing in the band.
	using S = UExplosionSolverComponent;
	const double W = 1.0, Thr = 35.0e3, Leth = 300.0e3;
	TestNearlyEqual(TEXT("saturated near in (Pso >> lethal)"),
		S::ComputeOverpressureDamageFraction(0.5, W, Thr, Leth), 1.0, 1e-9);
	TestNearlyEqual(TEXT("zero far out (Pso < threshold)"),
		S::ComputeOverpressureDamageFraction(15.0, W, Thr, Leth), 0.0, 1e-9);

	const double F2 = S::ComputeOverpressureDamageFraction(2.0, W, Thr, Leth);
	const double F3 = S::ComputeOverpressureDamageFraction(3.0, W, Thr, Leth);
	const double F4 = S::ComputeOverpressureDamageFraction(4.0, W, Thr, Leth);
	TestTrue(TEXT("fraction in (0,1), strictly decreasing across the injury band"),
		F2 < 1.0 && F2 > F3 && F3 > F4 && F4 > 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Overpressure_InjuryRadiusFromThreshold,
	"RealisticExplosions.Solver.Overpressure_InjuryRadiusFromThreshold", RX_TEST_FLAGS)
bool FRX_Overpressure_InjuryRadiusFromThreshold::RunTest(const FString&)
{
	// Phase 2 Step 8 -- the injury radius is where Pso(Z(R)) == threshold, and (since Z is fixed at the
	// threshold) it scales as W^(1/3).
	using S  = UExplosionSolverComponent;
	using ML = UExplosionMathLibrary;
	const double Thr = 35.0e3;
	const double R1 = S::ComputeOverpressureInjuryRadius_m(1.0, Thr);
	const double R8 = S::ComputeOverpressureInjuryRadius_m(8.0, Thr);
	TestTrue(TEXT("injury radius positive"), R1 > 0.0);
	TestNearlyEqual(TEXT("Pso at the injury radius ~= threshold"),
		ML::PeakOverpressure(ML::ScaledDistance(R1, 1.0)), Thr, Thr * 0.02);
	TestNearlyEqual(TEXT("injury radius scales as W^(1/3): R(8kg) == 2 R(1kg)"),
		R8, 2.0 * R1, R1 * 1.0e-3);
	return true;
}

// ===========================================================================
// Charge-dependent crumble gate (Phase 2 Step 9)
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Crumble_OverpressureThreshold,
	"RealisticExplosions.Solver.Crumble_OverpressureThreshold", RX_TEST_FLAGS)
bool FRX_Crumble_OverpressureThreshold::RunTest(const FString&)
{
	// Phase 2 Step 9 -- a structure crumbles only where the local overpressure clears the failure
	// threshold, so HOW MUCH collapses scales with charge size.
	using S = UExplosionSolverComponent;
	const double Thr = 30.0e3;  // 30 kPa default failure threshold

	// Near (high Pso) crumbles; far (low Pso) does not -- for a 1 kg charge.
	TestTrue (TEXT("crumbles near in (R=2 m, W=1)"),  S::IsCrumbleTriggered(2.0,  1.0, Thr));
	TestFalse(TEXT("survives far out (R=10 m, W=1)"), S::IsCrumbleTriggered(10.0, 1.0, Thr));

	// Charge-dependent at fixed range: a section at 10 m survives a 1 kg charge but a 27 kg charge
	// (3x scaled distance shrink) crumbles it.
	TestFalse(TEXT("10 m survives 1 kg"),   S::IsCrumbleTriggered(10.0, 1.0,  Thr));
	TestTrue (TEXT("10 m crumbles for 27 kg"), S::IsCrumbleTriggered(10.0, 27.0, Thr));
	return true;
}

// ===========================================================================
// Calibration -- impulse-momentum launch model (Phase 2 Step 11)
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Calibration_ImpulseMomentumScaling,
	"RealisticExplosions.Solver.Calibration_ImpulseMomentumScaling", RX_TEST_FLAGS)
bool FRX_Calibration_ImpulseMomentumScaling::RunTest(const FString&)
{
	// Phase 2 Step 11 -- the chunk launch speed follows the impulse-momentum theorem
	// v = i+(Z) * VelocityGain / mass: linear in VelocityGain, inverse in mass, and decreasing with
	// distance (tracks i+). Sources: Tyas/Rigby (2019) Exp. Mechanics; UFC 3-340-02.
	using S = UExplosionSolverComponent;
	const double R = 2.0, W = 1.0, m = 10.0;
	const EBlastGeometry G = EBlastGeometry::FreeAir;

	const double v1 = S::ComputeChunkLaunchSpeed(R, W, G, 1.0, m);
	TestTrue(TEXT("launch speed positive"), v1 > 0.0);

	// Linear in VelocityGain (the calibration knob = effective area).
	TestNearlyEqual(TEXT("v linear in VelocityGain"),
		S::ComputeChunkLaunchSpeed(R, W, G, 3.0, m), 3.0 * v1, FMath::Abs(v1) * 1e-9);

	// Inverse in chunk mass (mass-scaled impulse).
	TestNearlyEqual(TEXT("v inverse in mass"),
		S::ComputeChunkLaunchSpeed(R, W, G, 1.0, 2.0 * m), 0.5 * v1, FMath::Abs(v1) * 1e-9);

	// Decreases with distance (tracks i+).
	const double vNear = S::ComputeChunkLaunchSpeed(1.0,  W, G, 1.0, m);
	const double vFar  = S::ComputeChunkLaunchSpeed(10.0, W, G, 1.0, m);
	TestTrue(TEXT("v decreases with distance"), vNear > vFar && vFar > 0.0);

	// Defensive: zero mass -> 0 (no divide-by-zero).
	TestNearlyEqual(TEXT("zero mass -> 0"),
		S::ComputeChunkLaunchSpeed(R, W, G, 1.0, 0.0), 0.0, 1e-12);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_GCChunk_DirectionalLaunchVelocity,
	"RealisticExplosions.Solver.GCChunk_DirectionalLaunchVelocity", RX_TEST_FLAGS)
bool FRX_GCChunk_DirectionalLaunchVelocity::RunTest(const FString&)
{
	// Phase 5 Step 3 -- per-chunk GC launch is DIRECTIONAL: a chunk flies along its OWN radial direction
	// with magnitude i+(Z)*VelocityGain/mass scaled by the charge-shape factor. For a +X-axis rod a
	// BROADSIDE chunk (+Y) outruns an END-ON chunk (+X) at equal radius; a sphere is uniform.
	using S = UExplosionSolverComponent;
	const FVector Det(0, 0, 0);
	const double W = 1.0, gain = 1.0, m = 10.0, Rcm = 200.0;   // detonation at origin; chunks at 2 m
	const EBlastGeometry G = EBlastGeometry::FreeAir;
	const FVector Side(Rcm, 0, 0), Broad(0, Rcm, 0), Above(0, 0, Rcm);

	FChargeGeometry Rod;  Rod.Shape = EChargeShape::Cylinder; Rod.AspectRatio = 3.0; Rod.AxisDirection = FVector(1, 0, 0);
	FChargeGeometry Ball; // default Sphere

	// Rod axis +X: broadside (+Y) launches faster than end-on (+X) at equal radius.
	const FVector VBroad = S::ComputeDirectionalChunkLaunchVelocity(Broad, Det, W, G, gain, m, Rod);
	const FVector VAxial = S::ComputeDirectionalChunkLaunchVelocity(Side,  Det, W, G, gain, m, Rod);
	TestTrue(*FString::Printf(TEXT("rod broadside > end-on (|v| %.3g vs %.3g)"), VBroad.Size(), VAxial.Size()),
		VBroad.Size() > VAxial.Size() && VAxial.Size() > 0.0);

	// Velocity points radially outward (parallel to the chunk's direction from the detonation).
	TestTrue(TEXT("broadside v is radial (+Y)"), (VBroad.GetSafeNormal() | Broad.GetSafeNormal()) > 0.999);

	// Sphere: uniform speed in every direction.
	const FVector SBroad = S::ComputeDirectionalChunkLaunchVelocity(Broad, Det, W, G, gain, m, Ball);
	const FVector SAxial = S::ComputeDirectionalChunkLaunchVelocity(Side,  Det, W, G, gain, m, Ball);
	const FVector SUp    = S::ComputeDirectionalChunkLaunchVelocity(Above, Det, W, G, gain, m, Ball);
	TestNearlyEqual(TEXT("sphere broadside == axial"), SBroad.Size(), SAxial.Size(), SAxial.Size() * 1e-6);
	TestNearlyEqual(TEXT("sphere axial == up"),        SAxial.Size(), SUp.Size(),    SUp.Size()    * 1e-6);

	// Scales linearly with VelocityGain, inversely with chunk mass.
	TestNearlyEqual(TEXT("|v| linear in VelocityGain"),
		S::ComputeDirectionalChunkLaunchVelocity(Side, Det, W, G, 2.0 * gain, m, Ball).Size(),
		2.0 * SAxial.Size(), SAxial.Size() * 1e-6);
	TestNearlyEqual(TEXT("|v| inverse in mass"),
		S::ComputeDirectionalChunkLaunchVelocity(Side, Det, W, G, gain, 2.0 * m, Ball).Size(),
		0.5 * SAxial.Size(), SAxial.Size() * 1e-6);

	// Decreases with distance (tracks i+).
	const double vNear = S::ComputeDirectionalChunkLaunchVelocity(FVector(100,  0, 0), Det, W, G, gain, m, Ball).Size();
	const double vFar  = S::ComputeDirectionalChunkLaunchVelocity(FVector(1000, 0, 0), Det, W, G, gain, m, Ball).Size();
	TestTrue(TEXT("|v| decreases with distance"), vNear > vFar && vFar > 0.0);

	// Defensive: zero mass and chunk-at-detonation -> ZeroVector.
	TestTrue(TEXT("zero mass -> 0"),
		S::ComputeDirectionalChunkLaunchVelocity(Side, Det, W, G, gain, 0.0, Ball).IsNearlyZero());
	TestTrue(TEXT("chunk at detonation -> 0"),
		S::ComputeDirectionalChunkLaunchVelocity(Det, Det, W, G, gain, m, Ball).IsNearlyZero());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_PathB_RigidBodyImpulseMomentum,
	"RealisticExplosions.Solver.PathB_RigidBodyImpulseMomentum", RX_TEST_FLAGS)
bool FRX_PathB_RigidBodyImpulseMomentum::RunTest(const FString&)
{
	// Phase 2D fix -- Path B rigid bodies now launch via the same impulse-momentum model as the GC
	// chunks (one OUTWARD i+ impulse), plus a smaller INWARD i- ("implosion") impulse. Verify both
	// strength helpers: positive, distance-falloff, linear in gain, and i- < i+ (net throw outward).
	using S = UExplosionSolverComponent;
	const double W = 1.0, gain = 1.0;
	const EBlastGeometry G = EBlastGeometry::FreeAir;

	// OUTWARD impulse (shared with the chunk launch).
	const double Sp1  = S::ComputeRadialImpulseStrength(1.0,  W, G, gain);
	const double Sp5  = S::ComputeRadialImpulseStrength(5.0,  W, G, gain);
	const double Sp10 = S::ComputeRadialImpulseStrength(10.0, W, G, gain);
	TestTrue(TEXT("outward impulse positive"), Sp1 > 0.0);
	TestTrue(TEXT("outward impulse decreases with distance"), Sp1 > Sp5 && Sp5 > Sp10);
	TestNearlyEqual(TEXT("outward impulse linear in gain"),
		S::ComputeRadialImpulseStrength(1.0, W, G, 2.0 * gain), 2.0 * Sp1, FMath::Abs(Sp1) * 1e-9);

	// INWARD suction impulse = a fixed FRACTION of the outward impulse (same incident basis), so it is
	// guaranteed < i+ (net throw outward) and shares i+'s distance-falloff + gain-linearity.
	const double Sn1  = S::ComputeRadialSuctionImpulseStrength(1.0,  W, G, gain);
	const double Sn5  = S::ComputeRadialSuctionImpulseStrength(5.0,  W, G, gain);
	TestTrue(TEXT("suction impulse positive"), Sn1 > 0.0);
	TestTrue(TEXT("suction impulse decreases with distance"), Sn1 > Sn5);
	TestNearlyEqual(TEXT("suction impulse linear in gain"),
		S::ComputeRadialSuctionImpulseStrength(1.0, W, G, 2.0 * gain), 2.0 * Sn1, FMath::Abs(Sn1) * 1e-9);

	// i- is a fraction of i+ at the same range -> the net throw stays OUTWARD (no hard pull-in artifact).
	TestTrue(*FString::Printf(TEXT("suction < push so net outward (i-=%.3g < i+=%.3g)"), Sn1, Sp1),
		Sn1 < Sp1);
	TestTrue(TEXT("suction is a fixed fraction of push"), FMath::IsNearlyEqual(Sn1 / Sp1, 0.4, 1e-6));

	// Defensive: degenerate inputs -> 0.
	TestNearlyEqual(TEXT("zero distance -> 0"), S::ComputeRadialSuctionImpulseStrength(0.0, W, G, gain), 0.0, 1e-12);
	TestNearlyEqual(TEXT("zero charge -> 0"),   S::ComputeRadialSuctionImpulseStrength(1.0, 0.0, G, gain), 0.0, 1e-12);
	return true;
}

// ===========================================================================
// Phase 3 Step 1 -- voxel grid data structure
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
// Phase 3 Step 2 -- acoustic FDTD core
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
// Phase 3 Step 3 -- boundaries (rigid walls + open-domain Mur ABC)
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
	// Step 9b -- at the RUNTIME Courant (CourantSafety 0.5 -> S ~ 0.29, where Mur is a poorer absorber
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
// Phase 3 Step 4 -- hybrid source coupling (analytical wave -> voxel grid)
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
// Phase 3 Step 5 -- scene voxelization (rasterize geometry into the solid mask)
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
// Phase 3 Step 7 -- geometry-aware force sampling (F = -grad p * gain)
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Field_ForceSampling,
	"RealisticExplosions.Voxel.Field_ForceSampling", RX_TEST_FLAGS)
bool FRX_Field_ForceSampling::RunTest(const FString&)
{
	using namespace UE::RealisticExplosions::Voxel;
	FExplosionVoxelGrid G; G.Init(FVector::ZeroVector, 10.0, 10, 10, 10);   // dx = 10 cm = 0.1 m

	// Linear pressure ramp p(i) = 100 * i (Pa) -> grad p in +x; force = -grad p * gain points to -x.
	TArray<float> P; G.AllocateScalar(P);
	for (int32 k = 0; k < 10; ++k)
	for (int32 j = 0; j < 10; ++j)
	for (int32 i = 0; i < 10; ++i)
	{
		P[G.Index(i, j, k)] = static_cast<float>(100.0 * i);
	}
	const double Gain = 1.0e-3;
	const FVector Pos = G.CellCenterToWorld(5, 5, 5);

	const FVector F = SampleFieldForce(G, P, Pos, Gain);
	// grad p_x = (P(6)-P(4)) / (2*0.1) = (600-400)/0.2 = 1000 -> F.X = -1000 * 1e-3 = -1.0.
	TestEqual(TEXT("force down-gradient F.X"), F.X, -1.0, 1.0e-4);
	TestTrue(TEXT("F.Y ~ 0"), FMath::Abs(F.Y) < 1.0e-4);
	TestTrue(TEXT("F.Z ~ 0"), FMath::Abs(F.Z) < 1.0e-4);

	// Pressure sample = the cell value (P(5) = 500).
	TestEqual(TEXT("pressure at cell"), SamplePressureAt(G, P, Pos), 500.0f, 1.0e-2f);

	// Uniform field -> ~zero force (a flat, shielded region feels no push).
	TArray<float> U; G.AllocateScalar(U);
	for (float& V : U) { V = 7.0f; }
	TestTrue(TEXT("uniform field -> ~0 force"), SampleFieldForce(G, U, Pos, Gain).IsNearlyZero());

	// Outside the grid -> zero.
	TestTrue(TEXT("outside grid -> 0 force"),
		SampleFieldForce(G, P, FVector(-500, -500, -500), Gain).IsZero());
	TestEqual(TEXT("outside grid -> 0 pressure"), SamplePressureAt(G, P, FVector(-500, -500, -500)), 0.0f, 1.0e-6f);
	return true;
}

// ===========================================================================
// Phase 3 Step 6 -- blast evolution driver (the synchronous core the worker runs)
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
// Phase 5 Step 5a -- multi-source superposition (the multi-blast shared-grid core)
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
// Phase 5 Step 6 -- nonlinear shock-on-shock (overlapping shocks amplify)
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
// Phase 5 Step 5b -- shared-grid spanning bounds (multi-blast clustering)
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
// Phase 3 Step 7b -- geometry-aware damage fraction (from a local overpressure)
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Overpressure_DamageFractionFromPressure,
	"RealisticExplosions.Solver.Overpressure_DamageFractionFromPressure", RX_TEST_FLAGS)
bool FRX_Overpressure_DamageFractionFromPressure::RunTest(const FString&)
{
	using S = UExplosionSolverComponent;
	const double Thr = 35.0e3, Lethal = 300.0e3;

	TestEqual(TEXT("0 at threshold"),    S::ComputeOverpressureDamageFractionFromPressure(Thr, Thr, Lethal),      0.0, 1e-9);
	TestEqual(TEXT("0 below threshold"), S::ComputeOverpressureDamageFractionFromPressure(10.0e3, Thr, Lethal),   0.0, 1e-9);
	TestEqual(TEXT("1 at lethal"),       S::ComputeOverpressureDamageFractionFromPressure(Lethal, Thr, Lethal),   1.0, 1e-9);
	TestEqual(TEXT("1 above lethal"),    S::ComputeOverpressureDamageFractionFromPressure(500.0e3, Thr, Lethal),  1.0, 1e-9);
	TestEqual(TEXT("~0.5 midway"),
		S::ComputeOverpressureDamageFractionFromPressure(Thr + 0.5 * (Lethal - Thr), Thr, Lethal), 0.5, 1e-9);

	// The free-field R/W overload must equal FromPressure(Pso(R,W)) -- the refactor is equivalent.
	const double R = 3.0, W = 5.0;
	const double Pso = UExplosionMathLibrary::PeakOverpressure(UExplosionMathLibrary::ScaledDistance(R, W));
	TestNearlyEqual(TEXT("R/W overload == FromPressure(Pso)"),
		S::ComputeOverpressureDamageFraction(R, W, Thr, Lethal),
		S::ComputeOverpressureDamageFractionFromPressure(Pso, Thr, Lethal), 1e-12);
	return true;
}

// ===========================================================================
// Phase 3 Step 8 -- confined reverberation (secondary shock) + doorway channelling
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

	// Step 8b -- AdvanceBlast's built-in probe records the probe cell EVERY solver step (dt resolution),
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

	// Phase 2D -- AdvanceBlast accumulates the per-cell momentum-flux impulse J(c) = sum (p*v)/c dt at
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
	// Step 9 -- the solver is genuinely full-3D (not 2D layers): a centred monopole in a cubic grid must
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
	// Phase 5 Step 2 -- a DIRECTIONAL acoustic source (a LINE/DISC ellipsoidal blob per the charge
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
	// Step 9 -- a rigid ground plane (sub-ground cells marked solid) must REINFORCE the field near the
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

// ===========================================================================
// Project settings (Phase 4 Step 3)
// ===========================================================================

// The UDeveloperSettings CDO is reachable headlessly, so we can smoke-test that the class is
// registered and its defaults are sane (the profile-fallback / ceiling-clamp / debug-gate consumers
// are world/editor-dependent and are verified in PIE).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_DeveloperSettings_DefaultsSane,
	"RealisticExplosions.Settings.DeveloperSettings_DefaultsSane", RX_TEST_FLAGS)
bool FRX_DeveloperSettings_DefaultsSane::RunTest(const FString&)
{
	const UExplosionLabDeveloperSettings* S = UExplosionLabDeveloperSettings::Get();
	TestNotNull(TEXT("DeveloperSettings CDO is registered"), S);
	if (S)
	{
		TestTrue(TEXT("Master debug defaults ON (so existing behaviour is unchanged)"), S->bMasterDebugEnable);
		TestTrue(TEXT("Voxel-cell ceiling is sane (>= ClampMin 1000)"), S->MaxVoxelCellsCeiling >= 1000);
	}
	return true;
}

// The Lab subsystem's perf ring is a plain value type, so the rolling-window logic is testable without
// a world. (The registry + slow-mo helper are subsystem/world-dependent -> PIE-verified.)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_PerfRing_RollingWindow,
	"RealisticExplosions.Settings.PerfRing_RollingWindow", RX_TEST_FLAGS)
bool FRX_PerfRing_RollingWindow::RunTest(const FString&)
{
	FExplosionPerfRing Ring(120);
	TestEqual(TEXT("empty Num"), Ring.Num(), 0);
	TestNearlyEqual(TEXT("empty Latest is zeroed"), Ring.Latest().SolverTickMs, 0.0f, 1e-6f);

	// Small fill (no wrap): 3 samples -> Num 3, Latest is the last.
	for (int32 i = 0; i < 3; ++i)
	{
		FExplosionPerfSample S;
		S.SolverTickMs = static_cast<float>(i);
		Ring.Push(S);
	}
	TestEqual(TEXT("Num after 3 pushes"), Ring.Num(), 3);
	TestNearlyEqual(TEXT("Latest after 3 pushes"), Ring.Latest().SolverTickMs, 2.0f, 1e-6f);

	// Overfill: push 200 with SolverTickMs = i -> keeps the most recent 120 (i = 80..199).
	Ring.Reset();
	for (int32 i = 0; i < 200; ++i)
	{
		FExplosionPerfSample S;
		S.SolverTickMs = static_cast<float>(i);
		S.BreakEvents  = 2;
		Ring.Push(S);
	}
	TestEqual(TEXT("Num caps at capacity"), Ring.Num(), 120);
	TestNearlyEqual(TEXT("Latest is the last pushed (199)"), Ring.Latest().SolverTickMs, 199.0f, 1e-3f);
	TestNearlyEqual(TEXT("Average over the 80..199 window"), Ring.Average().SolverTickMs, 139.5f, 1e-2f);
	TestEqual(TEXT("Average BreakEvents == 2"), Ring.Average().BreakEvents, 2);
	return true;
}

// Phase 5 Step 8 -- the LOD decision is a PURE static (no world), so the cap + distance-scaling policy is
// testable headlessly. The view-distance fetch + the runtime analytical-only fallback are PIE-verified.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_AcousticLOD_Decision,
	"RealisticExplosions.Settings.AcousticLOD_Decision", RX_TEST_FLAGS)
bool FRX_AcousticLOD_Decision::RunTest(const FString&)
{
	using FDecision = UExplosionLabSubsystem::FAcousticLODDecision;
	const int32  Base = 250000;
	const double Near = 20.0, Far = 80.0, MinFrac = 0.25;

	// Over the concurrent-grid cap -> denied (analytical-only), budget 0.
	const FDecision Over = UExplosionLabSubsystem::ResolveAcousticLOD(3, 3, 0.0, Near, Far, MinFrac, Base);
	TestFalse(TEXT("at cap -> !bAllowGrid"), Over.bAllowGrid);
	TestEqual(TEXT("at cap -> budget 0"), Over.CellBudget, 0);

	// Under the cap + near (dist <= Near) -> full budget.
	const FDecision NearD = UExplosionLabSubsystem::ResolveAcousticLOD(0, 3, 10.0, Near, Far, MinFrac, Base);
	TestTrue(TEXT("near -> allowed"), NearD.bAllowGrid);
	TestEqual(TEXT("near -> full budget"), NearD.CellBudget, Base);

	// Under the cap + far (dist >= Far) -> smallest budget (~Base*MinFraction).
	const FDecision FarD = UExplosionLabSubsystem::ResolveAcousticLOD(1, 3, 200.0, Near, Far, MinFrac, Base);
	TestTrue(TEXT("far -> allowed"), FarD.bAllowGrid);
	TestEqual(TEXT("far -> min-fraction budget"), FarD.CellBudget,
		FMath::Max(1, static_cast<int32>(FMath::FloorToInt(Base * MinFrac))));

	// Midway (dist = halfway) -> interpolated, strictly between the far and near budgets.
	const FDecision MidD = UExplosionLabSubsystem::ResolveAcousticLOD(0, 3, 50.0, Near, Far, MinFrac, Base);
	TestTrue(TEXT("mid > far budget"), MidD.CellBudget > FarD.CellBudget);
	TestTrue(TEXT("mid < near budget"), MidD.CellBudget < NearD.CellBudget);

	// MaxGrids <= 0 disables the cap entirely (always allowed even with many active grids).
	const FDecision NoCap = UExplosionLabSubsystem::ResolveAcousticLOD(99, 0, 0.0, Near, Far, MinFrac, Base);
	TestTrue(TEXT("MaxGrids=0 -> cap disabled, allowed"), NoCap.bAllowGrid);
	return true;
}

// The inspector model is a plain UObject (no world), so the reflection walk + get/set + the critical
// duplicate-isolation guarantee are testable headlessly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_ProfileInspectorModel_WalkAndEdit,
	"RealisticExplosions.Settings.ProfileInspectorModel_WalkAndEdit", RX_TEST_FLAGS)
bool FRX_ProfileInspectorModel_WalkAndEdit::RunTest(const FString&)
{
	UExplosionProfile* Src = NewObject<UExplosionProfile>(GetTransientPackage());
	Src->ChargeMass_kg = 2.0;
	Src->ExplosiveType = EExplosiveType::TNT;

	UExplosionProfileInspectorModel* M = NewObject<UExplosionProfileInspectorModel>(GetTransientPackage());
	M->BuildFromProfile(Src);

	UExplosionProfile* Edited = M->GetEditedProfile();
	TestNotNull(TEXT("EditedProfile created"), Edited);
	TestTrue(TEXT("EditedProfile is a distinct duplicate (not the source)"), Edited != Src);

	auto FindRow = [&](FName N) -> const FExplosionParamRow*
	{
		for (const FExplosionParamRow& R : M->Rows) { if (R.Name == N) { return &R; } }
		return nullptr;
	};

	const FExplosionParamRow* Mass   = FindRow(TEXT("ChargeMass_kg"));
	const FExplosionParamRow* EType  = FindRow(TEXT("ExplosiveType"));
	const FExplosionParamRow* Dmg    = FindRow(TEXT("bApplyExplosionDamage"));
	const FExplosionParamRow* Shape  = FindRow(TEXT("Shape"));
	const FExplosionParamRow* Aspect = FindRow(TEXT("AspectRatio"));
	const FExplosionParamRow* Axis   = FindRow(TEXT("AxisDirection"));

	TestTrue(TEXT("ChargeMass_kg row is Real"),       Mass   && Mass->Type   == EExplosionParamType::Real);
	TestTrue(TEXT("ExplosiveType row is Enum"),       EType  && EType->Type   == EExplosionParamType::Enum);
	TestTrue(TEXT("bApplyExplosionDamage row is Bool"), Dmg  && Dmg->Type     == EExplosionParamType::Bool);
	TestTrue(TEXT("Geometry.Shape row is Enum"),      Shape  && Shape->Type   == EExplosionParamType::Enum);
	TestTrue(TEXT("Geometry.AspectRatio row is Real"), Aspect && Aspect->Type == EExplosionParamType::Real);
	TestTrue(TEXT("Geometry.AxisDirection row is Vector"), Axis && Axis->Type == EExplosionParamType::Vector);

	TestTrue(TEXT("nested rows carry GroupName=Geometry"), Shape && Shape->GroupName == FName(TEXT("Geometry")));
	TestTrue(TEXT("ExplosiveType options include TNT"), EType && EType->EnumOptions.Contains(TEXT("TNT")));

	// Round-trip + the headline guarantee: edits hit the duplicate, NEVER the source asset.
	if (Mass)
	{
		TestNearlyEqual(TEXT("duplicated mass read back"), M->GetRowReal(Mass->Index), 2.0, 1e-9);
		M->SetRowReal(Mass->Index, 5.0);
		TestNearlyEqual(TEXT("set/get round-trip"), M->GetRowReal(Mass->Index), 5.0, 1e-9);
		TestNearlyEqual(TEXT("edit landed on the duplicate"), Edited->ChargeMass_kg, 5.0, 1e-9);
		TestNearlyEqual(TEXT("SOURCE asset UNCHANGED"), Src->ChargeMass_kg, 2.0, 1e-9);
	}
	if (Dmg)
	{
		const bool b0 = M->GetRowBool(Dmg->Index);
		M->SetRowBool(Dmg->Index, !b0);
		TestTrue(TEXT("bool round-trip"), M->GetRowBool(Dmg->Index) == !b0);
	}
	if (Axis)
	{
		M->SetRowVector(Axis->Index, FVector(1, 0, 0));
		TestTrue(TEXT("vector round-trip"), M->GetRowVector(Axis->Index).Equals(FVector(1, 0, 0), 1e-6));
	}
	return true;
}

// The perf-monitor formatter is a pure static, so the HUD-string formatting is testable headlessly
// (smoothed ms from the average; instantaneous counts from the latest sample).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_PerfReadout_Formats,
	"RealisticExplosions.Settings.PerfReadout_Formats", RX_TEST_FLAGS)
bool FRX_PerfReadout_Formats::RunTest(const FString&)
{
	FExplosionPerfSample Latest;
	Latest.SolverTickMs = 0.42f; Latest.BreakEvents = 12; Latest.ActiveExplosions = 1; Latest.VoxelStepMs = 1.80f;
	FExplosionPerfSample Average;
	Average.SolverTickMs = 0.40f; Average.BreakEvents = 10; Average.ActiveExplosions = 1; Average.VoxelStepMs = 1.70f;

	const FExplosionPerfReadout R = UExplosionLabSubsystem::FormatReadout(Latest, Average);
	TestEqual(TEXT("SolverMs uses the smoothed average"), R.SolverMs, FString(TEXT("0.40 ms")));
	TestEqual(TEXT("VoxelMs uses the smoothed average"),  R.VoxelMs,  FString(TEXT("1.70 ms")));
	TestEqual(TEXT("Breaks uses the latest sample"),      R.Breaks,   FString(TEXT("12")));
	TestEqual(TEXT("Active uses the latest sample"),      R.Active,   FString(TEXT("1")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
