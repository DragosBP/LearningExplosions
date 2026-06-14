// Analytical solver + profile: detonation, Path B throw, damage, crumble, GC launch.
#include "ExplosionTestsCommon.h"

#if WITH_DEV_AUTOMATION_TESTS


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
// UExplosionProfile -- Visual Effects
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Profile_DebrisSystemDefaultsUnset,
	"RealisticExplosions.Profile.DebrisSystemDefaultsUnset", RX_TEST_FLAGS)
bool FRX_Profile_DebrisSystemDefaultsUnset::RunTest(const FString&)
{
	// a freshly constructed profile has no debris system, so a chunk break is
	// a graceful no-op (HandleGCBreakEvent early-returns) until NS_Debris is authored + assigned.
	UExplosionProfile* Profile = NewObject<UExplosionProfile>();
	TestTrue(TEXT("DebrisSystem defaults to unset (null soft ref)"), Profile->DebrisSystem.IsNull());
	return true;
}

// ===========================================================================
// UExplosionSolverComponent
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Solver_SurfaceBurstHemispherical,
	"RealisticExplosions.Solver.SurfaceBurstHemispherical", RX_TEST_FLAGS)
bool FRX_Solver_SurfaceBurstHemispherical::RunTest(const FString&)
{
	// Surface bursts now use the REAL charge mass with dedicated Kingery-Bulmash HEMISPHERICAL curves --
	// NOT the legacy 1.8x equivalent-mass shortcut. So the effective charge is unchanged for BOTH geometries,
	// and the ground enhancement shows up as a stronger blast (higher Pso -> bigger push, larger injury
	// radius) at the same range.
	using S = UExplosionSolverComponent;
	UExplosionProfile* Profile = NewObject<UExplosionProfile>();
	Profile->ChargeMass_kg = 1.0;
	Profile->ExplosiveType = EExplosiveType::TNT;

	UExplosionSolverComponent* FreeAir = NewObject<UExplosionSolverComponent>();
	FreeAir->Detonate(Profile, FVector::ZeroVector, EBlastGeometry::FreeAir);
	UExplosionSolverComponent* Surface = NewObject<UExplosionSolverComponent>();
	Surface->Detonate(Profile, FVector::ZeroVector, EBlastGeometry::Surface);

	// No mass scaling any more: the effective TNT mass is the real charge for both geometries.
	TestNearlyEqual(TEXT("FreeAir effective charge = real mass"), FreeAir->EffectiveCharge_kgTNT, 1.0, 1e-9);
	TestNearlyEqual(TEXT("Surface effective charge = real mass (no 1.8x)"), Surface->EffectiveCharge_kgTNT, 1.0, 1e-9);

	// Ground enhancement via the hemispherical curves: at the same range a surface burst pushes harder than
	// free-air and injures over a larger radius (its incident Pso is higher).
	const double W = 1.0, gain = 1.0;
	const double PushSurf = S::ComputeRadialPushImpulseStrength(3.0, W, EBlastGeometry::Surface, gain);
	const double PushAir  = S::ComputeRadialPushImpulseStrength(3.0, W, EBlastGeometry::FreeAir, gain);
	TestTrue(*FString::Printf(TEXT("surface push > free-air push (%.3g > %.3g)"), PushSurf, PushAir),
		PushSurf > PushAir);

	const double Thr = UE::RealisticExplosions::BlastInjury::Pso_InjuryThreshold_Pa;
	const double InjSurf = S::ComputeOverpressureInjuryRadius_m(W, Thr, EBlastGeometry::Surface);
	const double InjAir  = S::ComputeOverpressureInjuryRadius_m(W, Thr, EBlastGeometry::FreeAir);
	TestTrue(*FString::Printf(TEXT("surface injury radius > free-air (%.3g > %.3g)"), InjSurf, InjAir),
		InjSurf > InjAir);
	return true;
}

// ===========================================================================
// Blast MPC channel
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Profile_BlastMPCDefaultsUnset,
	"RealisticExplosions.Profile.BlastMPCDefaultsUnset", RX_TEST_FLAGS)
bool FRX_Profile_BlastMPCDefaultsUnset::RunTest(const FString&)
{
	// a fresh profile has no MPC, so the per-tick publish is skipped (graceful)
	// until MPC_BlastGlobals is assigned.
	UExplosionProfile* Profile = NewObject<UExplosionProfile>();
	TestNull(TEXT("BlastMPC defaults to unset"), Profile->BlastMPC.Get());
	return true;
}

// ===========================================================================
// Fireball spawn radius
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Solver_FireballRadiusFromCharge,
	"RealisticExplosions.Solver.FireballRadiusFromCharge", RX_TEST_FLAGS)
bool FRX_Solver_FireballRadiusFromCharge::RunTest(const FString&)
{
	// the cm radius the solver pushes to NS_Fireball must equal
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
// Shock front model
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_ShockFront_DeceleratesWithDistance,
	"RealisticExplosions.Solver.ShockFrontDeceleratesWithDistance", RX_TEST_FLAGS)
bool FRX_ShockFront_DeceleratesWithDistance::RunTest(const FString&)
{
	// the per-tick shock-front speed Us(Pso(Z(R))) that drives the shell radius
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
// Normalized blast time
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Solver_NormalizedBlastTimeClamps,
	"RealisticExplosions.Solver.NormalizedBlastTimeClamps", RX_TEST_FLAGS)
bool FRX_Solver_NormalizedBlastTimeClamps::RunTest(const FString&)
{
	// GetNormalizedBlastTime() is SimTime_s / MaxBlastDuration_s clamped to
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
// Debug visualization flag
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Solver_DebugVisualizationDefaultsOff,
	"RealisticExplosions.Solver.DebugVisualizationDefaultsOff", RX_TEST_FLAGS)
bool FRX_Solver_DebugVisualizationDefaultsOff::RunTest(const FString&)
{
	// a freshly constructed solver has debug visualization OFF, so a shipped
	// scene never shows debug primitives or the loud VFX look unless the flag is explicitly ticked.
	// (The DrawDebug draws + the per-system DebugMode User-param push need a live PIE world; those
	// are verified in the smoke test. Matches the world-less idiom of the *DefaultsUnset tests.)
	UExplosionSolverComponent* Solver = NewObject<UExplosionSolverComponent>();
	TestFalse(TEXT("bDebugVisualization defaults to false"), Solver->bDebugVisualization);
	return true;
}

// ===========================================================================
// Path B spatial Pso(R) falloff
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_PathB_PsoFalloffMonotonic,
	"RealisticExplosions.Solver.PathB_PsoFalloffMonotonic", RX_TEST_FLAGS)
bool FRX_PathB_PsoFalloffMonotonic::RunTest(const FString&)
{
	// the Path B per-body push magnitude is the LOCAL peak overpressure
	// Pso(Z(R)) * VelocityGain * Falloff. Calling the exact production helper, assert it falls off
	// with distance (near bodies fly harder than far). This is the primary verification while
	// in-editor PIE is blocked by the GPU driver crash; it fails if the magnitude regresses to flat.
	const double W       = 1.0;   // 1 kg TNT
	const double VGain   = 2.5;   // any positive (calibration value)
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
// Path B temporal Friedlander waveform
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_PathB_WaveformSignChangesAcrossPhases,
	"RealisticExplosions.Solver.PathB_WaveformSignChangesAcrossPhases", RX_TEST_FLAGS)
bool FRX_PathB_WaveformSignChangesAcrossPhases::RunTest(const FString&)
{
	// the signed Path B pressure must be 0 before the front arrives, positive in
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

	// Spatial falloff preserved (coverage): the positive-lobe pressure shortly after arrival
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
	// the EBlastNegativePhaseModel switch must actually change the suction profile:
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
// GC radial launch impulse
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_RadialImpulse_StrengthFalloffAndGain,
	"RealisticExplosions.Solver.RadialImpulse_StrengthFalloffAndGain", RX_TEST_FLAGS)
bool FRX_RadialImpulse_StrengthFalloffAndGain::RunTest(const FString&)
{
	// the radial launch impulse applied to crumbled GC chunks is the analytical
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
// Explosion damage -- thermal + overpressure
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Thermal_InnerRadiusFromFireball,
	"RealisticExplosions.Solver.Thermal_InnerRadiusFromFireball", RX_TEST_FLAGS)
bool FRX_Thermal_InnerRadiusFromFireball::RunTest(const FString&)
{
	// the thermal full-damage radius is the Brode fireball radius; outer = inner*factor.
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
	// mirror of the engine radial falloff: full inside inner, zero at/after outer,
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
	// overpressure injury fraction follows Pso(Z): saturated near in, zero past the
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
	// the injury radius is where Pso(Z(R)) == threshold, and (since Z is fixed at the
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
// Charge-dependent crumble gate
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Crumble_OverpressureThreshold,
	"RealisticExplosions.Solver.Crumble_OverpressureThreshold", RX_TEST_FLAGS)
bool FRX_Crumble_OverpressureThreshold::RunTest(const FString&)
{
	// a structure crumbles only where the local overpressure clears the failure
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
// Calibration -- impulse-momentum launch model
// ===========================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Calibration_ImpulseMomentumScaling,
	"RealisticExplosions.Solver.Calibration_ImpulseMomentumScaling", RX_TEST_FLAGS)
bool FRX_Calibration_ImpulseMomentumScaling::RunTest(const FString&)
{
	// the chunk launch speed follows the impulse-momentum theorem v = NET / mass, NET =
	// push (diffraction + drag) - capped suction: linear in VelocityGain, inverse in mass, and decreasing
	// with distance. Sources: Tyas/Rigby (2019) Exp. Mechanics; UFC 3-340-02.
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
	// per-chunk GC launch is DIRECTIONAL: a chunk flies along its OWN radial direction with the net
	// (push - capped suction)/mass magnitude scaled by the charge-shape factor. For a +X-axis rod a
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

	// Suction-cap guarantee: far out (where the incident i- exceeds i+) the cap engages, so a chunk STILL
	// launches outward at exactly 50% of the drag-inclusive push/mass -- never the dead "crumble but don't
	// fly" case. (Sphere -> ShapeF = 1, so |v| = net/mass.)
	{
		const double Rfar_m = 5.0;
		const FVector Far(Rfar_m * 100.0, 0, 0);
		const double NetFar = S::ComputeDirectionalChunkLaunchVelocity(Far, Det, W, G, gain, m, Ball).Size();
		const double PushFar = S::ComputeRadialPushImpulseStrength(Rfar_m, W, G, gain);
		TestTrue(TEXT("far chunk still launches outward"), NetFar > 0.0);
		TestNearlyEqual(TEXT("far chunk launch == 0.5*push/mass (cap engaged)"),
			NetFar, 0.5 * PushFar / m, (0.5 * PushFar / m) * 1e-6);
	}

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
	// Path B rigid bodies launch via the impulse-momentum model: an OUTWARD push impulse (UFC total loading =
	// diffraction i+ + drag i_drag) at arrival, then a smaller INWARD i- ("implosion") after T+. The inward
	// impulse is the physical INCIDENT negative impulse, CAPPED at 0.5*push so the net throw is always outward.
	using S = UExplosionSolverComponent;
	using M = UExplosionMathLibrary;
	const double W = 1.0, gain = 1.0;
	const EBlastGeometry G = EBlastGeometry::FreeAir;

	// OUTWARD push = diffraction + drag: positive, falls with distance, linear in gain, and > the
	// diffraction-only i+ (the drag term is added).
	const double Push1  = S::ComputeRadialPushImpulseStrength(1.0,  W, G, gain);
	const double Push5  = S::ComputeRadialPushImpulseStrength(5.0,  W, G, gain);
	const double Push10 = S::ComputeRadialPushImpulseStrength(10.0, W, G, gain);
	TestTrue(TEXT("push positive"), Push1 > 0.0);
	TestTrue(TEXT("push decreases with distance"), Push1 > Push5 && Push5 > Push10);
	TestTrue(TEXT("push includes drag (> diffraction-only i+)"),
		Push1 > S::ComputeRadialImpulseStrength(1.0, W, G, gain));
	TestNearlyEqual(TEXT("push linear in gain"),
		S::ComputeRadialPushImpulseStrength(1.0, W, G, 2.0 * gain), 2.0 * Push1, FMath::Abs(Push1) * 1e-9);

	// INWARD suction: positive, falls with distance, linear in gain.
	const double Sn1  = S::ComputeRadialSuctionImpulseStrength(1.0,  W, G, gain);
	const double Sn5  = S::ComputeRadialSuctionImpulseStrength(5.0,  W, G, gain);
	TestTrue(TEXT("suction impulse positive"), Sn1 > 0.0);
	TestTrue(TEXT("suction impulse decreases with distance"), Sn1 > Sn5);
	TestNearlyEqual(TEXT("suction impulse linear in gain"),
		S::ComputeRadialSuctionImpulseStrength(1.0, W, G, 2.0 * gain), 2.0 * Sn1, FMath::Abs(Sn1) * 1e-9);

	// Suction is always <= 0.5*push (the cap) -> net throw is always >= 0.5*push outward, never reverses.
	TestTrue(TEXT("suction <= 0.5*push at R=1"), Sn1 <= 0.5 * Push1 + 1e-9);
	TestTrue(TEXT("suction <= 0.5*push at R=5"), Sn5 <= 0.5 * Push5 + 1e-9);
	TestTrue(TEXT("suction < push so net outward"), Sn1 < Push1);

	// Near the charge the incident i- is below the cap, so the helper returns the REAL incident impulse.
	const double Z1 = M::ScaledDistance(1.0, W);
	const double iMinus1 = M::IncidentNegativeImpulse(M::PeakOverpressure(Z1), M::PositiveDuration(Z1, W), Z1) * gain;
	TestTrue(TEXT("near-field incident i- below the cap"), iMinus1 < 0.5 * Push1);
	TestNearlyEqual(TEXT("near-field suction == incident i- (uncapped)"), Sn1, iMinus1, FMath::Abs(iMinus1) * 1e-9);

	// Far out the incident i- exceeds the cap, so the cap engages: suction == 0.5*push.
	const double Z5 = M::ScaledDistance(5.0, W);
	const double iMinus5 = M::IncidentNegativeImpulse(M::PeakOverpressure(Z5), M::PositiveDuration(Z5, W), Z5) * gain;
	TestTrue(TEXT("far-field incident i- exceeds the cap"), iMinus5 > 0.5 * Push5);
	TestNearlyEqual(TEXT("far-field suction == 0.5*push (capped)"), Sn5, 0.5 * Push5, FMath::Abs(0.5 * Push5) * 1e-9);

	// Defensive: degenerate inputs -> 0.
	TestNearlyEqual(TEXT("zero distance -> 0"), S::ComputeRadialSuctionImpulseStrength(0.0, W, G, gain), 0.0, 1e-12);
	TestNearlyEqual(TEXT("zero charge -> 0"),   S::ComputeRadialSuctionImpulseStrength(1.0, 0.0, G, gain), 0.0, 1e-12);
	return true;
}

// ===========================================================================
// geometry-aware damage fraction (from a local overpressure)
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

#endif // WITH_DEV_AUTOMATION_TESTS
