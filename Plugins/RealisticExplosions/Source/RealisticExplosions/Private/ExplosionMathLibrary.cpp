// Fill out your copyright notice in the Description page of Project Settings.


#include "ExplosionMathLibrary.h"
#include "Math/UnrealMathUtility.h"

using namespace UE::RealisticExplosions::Atmosphere;

// ===== Karlos 2016 polynomial coefficients =====
// Source: Karlos, Solomos & Larcher (2016), Int. J. Protective Structures 7(3).
// https://journals.sagepub.com/doi/pdf/10.1177/2041419616659572
// Functional form (paper Eq. 7): log10(b) = sum_i (Ci * U^i), U = K0 + K1 * log10(Z)
//
// Table 1 -- Spherical free-air burst:
// Region 1: 0.4 <= Z < 2.0 m/kg^(1/3)
// Region 2: 2.0 <= Z < 40.0
//
// Table 2 -- Hemispherical surface burst:
// Region 1: 0.4 <= Z < 2.5 m/kg^(1/3)
// Region 2: 2.5 <= Z < 40.0
//
// All four (Geometry x Target) combinations are tabulated below. The polynomial order varies
// per fit (the paper picks N so the residual stays within 3% of the iterative solution); we
// use the exact count quoted in the paper. The arrays are in ascending coefficient order: the
// first element is C0, the last is Cn.

namespace
{
	// Table 1: Spherical free-air burst, INCIDENT -----
	constexpr double K0_S_Inc_R1 = -1.21918;
	constexpr double K1_S_Inc_R1 = -1.02211;
	constexpr double C_S_Inc_R1[17] = {
		-48.18977, -149.9999,  -98.92512,  62.44699,  30.85296,
		-37.17606,   15.40019,  10.37512,  -9.26648,   9.01084,
		  1.86709,    0.15419,   5.08837,   1.0771,    2.46682,
		  3.61837,    1.10167
	};

	constexpr double K0_S_Inc_R2 = 0.91029;
	constexpr double K1_S_Inc_R2 = -1.30156;
	constexpr double C_S_Inc_R2[13] = {
		 -0.09812,  1.35537,    0.3035,   -1.25125,  -2.43775,
		 -2.88558,  6.77186,    5.93303, -11.10183,   7.47192,
		 15.76656, -17.02748, -16.90636
	};

	// Table 1: Spherical free-air burst, REFLECTED -----
	//
	// KNOWN ISSUE (SCOPED FIX) -- numerical instability in R1 Reflected polynomial:
	//
	// The coefficients below match Karlos 2016 Table 1, column 2, exactly (verified against the
	// published PDF). However the degree-13 fit with K1 = -2.1578 (~2x the magnitude of the K1
	// values in the other three columns) yields a polynomial that diverges catastrophically near
	// its own upper-Z boundary: at Z = 1.999 (U ~ -1.84) the polynomial Y evaluates to ~-8400,
	// which after pow(10, Y) underflows to 0.0. The fit appears correct at the data points but
	// the paper's 5-decimal-place precision is insufficient to keep the alternating-sign
	// cancellation accurate over the wider U range that K1 = -2.1578 produces.
	//
	// Paper-quoted continuity check: b(2.0-, FreeAir, Reflected) = 3.70, b(2.0+) = 3.69. Our R2
	// Reflected polynomial reproduces 3.69 correctly; only R1 Reflected is broken.
	//
	// SCOPED FIX: DecayCoefficient() no longer evaluates this R1 polynomial. For free-air
	// reflected Z < 2.0 it HOLDS b at the stable R2-Reflected boundary value (~3.69, matching the
	// paper's quoted 3.70) -- a conservative, Karlos-cited near-field approximation. The coefficients
	// are retained for reference. FRX_Karlos_Boundary_SphericalReflected now HARD-asserts the held
	// value; FRX_Karlos_ReflectedNeverUnderflows guards against any underflow.
	//
	// FUTURE: replace with Kingery-Bulmash 1984 reflected pressure + impulse polynomials
	// (the underlying dataset Karlos fitted, better-conditioned) for a true near-field reflected b,
	// once reflected structural loading drives live damage. Needs careful real-coefficient sourcing
	// (Swisdak 1994) + geometry-basis handling (KB hemispherical-surface vs our free-air-spherical).
	constexpr double K0_S_Ref_R1 = -1.19297;
	constexpr double K1_S_Ref_R1 = -2.1578;
	constexpr double C_S_Ref_R1[14] = {
		  2.06997,  16.80778,  72.93669, 149.9999,  144.25099,
		 32.36555, -33.83582,  -4.03564,  14.50199,   1.0377,
		 -0.74065,   4.07724,  -2.76428,   0.49798
	};

	constexpr double K0_S_Ref_R2 = -0.81111;
	constexpr double K1_S_Ref_R2 = -0.79605;
	constexpr double C_S_Ref_R2[12] = {
		 36.02749, 131.07634, 149.9999,   24.5694,  -45.12465,
		 -1.25611,  15.84096,  -0.979,    -0.1457,    4.87916,
		  2.68134,   0.41271
	};

	// Table 2: Hemispherical surface burst, INCIDENT -----
	constexpr double K0_H_Inc_R1 = -1.207;
	constexpr double K1_H_Inc_R1 = -0.6075;
	constexpr double C_H_Inc_R1[18] = {
		-80.82064, -149.9999,    5.86418,  70.33463, -39.78227,
		  1.36248,   23.70363, -15.88316,   9.64966,   4.18554,
		 -2.36102,    6.42156,   0.85025,   2.47613,   3.0465,
		  2.12009,    2.88949,   1.1488
	};

	constexpr double K0_H_Inc_R2 = -0.47633;
	constexpr double K1_H_Inc_R2 = -0.40484;
	constexpr double C_H_Inc_R2[16] = {
		-20.49905, -86.59057, -130.60904, -81.27717,  14.4792,
		 41.6428,  -26.25798,  -10.67766,  26.18665, -16.53561,
		 15.2393,   18.91375,  -21.4657,    6.92392,  14.999,
		  0.06951
	};

	// Table 2: Hemispherical surface burst, REFLECTED -----
	constexpr double K0_H_Ref_R1 = -1.39431;
	constexpr double K1_H_Ref_R1 = -1.131;
	constexpr double C_H_Ref_R1[12] = {
		-35.3029, -99.999,  -69.1698,  22.58236,  21.11283,
		-10.2301,   2.92917,  6.19783,  -0.07562,   3.04334,
		  3.38368,  0.80842
	};

	constexpr double K0_H_Ref_R2 = -0.88388;
	constexpr double K1_H_Ref_R2 = -0.40506;
	constexpr double C_H_Ref_R2[12] = {
		-85.67879, -149.999,    -0.2713,  65.50689, -31.6652,
		-13.82701,   23.51511,  -3.1931,  -1.94955,   7.25556,
		  1.90496,   -0.39521
	};

	// Region boundary differs between the two tables.
	constexpr double Z_BOUNDARY_SPHERICAL     = 2.0;  // Karlos Table 1
	constexpr double Z_BOUNDARY_HEMISPHERICAL = 2.5;  // Karlos Table 2

	template<int N>
	static double EvalPoly(double U, const double (&C)[N])
	{
		// Horner's method, ascending coefficient order (C0 + C1*U + C2*U^2 + ...).
		double Y = C[N - 1];
		for (int i = N - 2; i >= 0; --i)
		{
			Y = Y * U + C[i];
		}
		return Y;
	}
}

// ===== Charge mass =====

double UExplosionMathLibrary::GetRelativeEffectiveness(EExplosiveType Type)
{
	// Source: en.wikipedia.org/wiki/TNT_equivalent (canonical table).
	switch (Type)
	{
		case EExplosiveType::TNT:         return 1.00;
		case EExplosiveType::ANFO:        return 0.74;
		case EExplosiveType::C4:          return 1.34;
		case EExplosiveType::RDX:         return 1.60;
		case EExplosiveType::PETN:        return 1.66;
		case EExplosiveType::HMX:         return 1.70;
		case EExplosiveType::BlackPowder: return 0.55;
		case EExplosiveType::Custom:      return 1.00;  // caller supplies via FExplosiveProperties
	}
	return 1.0;
}

double UExplosionMathLibrary::TNTEquivalentMass(double ChargeMass_kg, EExplosiveType Type)
{
	return ChargeMass_kg * GetRelativeEffectiveness(Type);
}

double UExplosionMathLibrary::GroundReflectedMass(double W_TNT_kg, bool bIsSurfaceBurst)
{
	// Source: UFC 3-340-02 "Structures to Resist the Effects of Accidental Explosions" (DoD, 2008),
	// surface-burst Mach reflection factor. A perfectly rigid instant reflection would give 2.0;
	// the 1.8 value accounts for energy lost to cratering, dust kick-up, and ground heating.
	// Use 1.7 for soft ground (sand, grass) if needed.
	//
	// LEGACY / Blueprint convenience -- the equivalent free-air mass shortcut. The LIVE solver NO LONGER uses
	// this: surface bursts now go through the dedicated Kingery-Bulmash HEMISPHERICAL curves at the REAL mass
	// (PeakOverpressure / PositiveDuration / TimeOfArrival with Geometry = Surface). Kept for quick demos.
	return bIsSurfaceBurst ? (1.8 * W_TNT_kg) : W_TNT_kg;
}

namespace
{
	// Quadrupole-gain ceilings for the directional shape factor. Calibrated so the
	// side-on/axial (cylinder) and normal/edge (plate) contrasts land in the experimental band:
	// cylinders show radial overpressure growing with L/D, ~2x at moderate L/D and a few-x ceiling for
	// long rods (Knock & Davies 2015; "Blast loads ... cylindrical shells ... charge orientations,"
	// Sci. Reports 13, 2023; Zhao et al. 2021); plates differ broadside vs edge-on by ~3x (UFC 3-340-02).
	constexpr double GMAX_CYL   = 0.9;   // side/axial -> ~2x at L/D=3, saturating ~3.25x for long rods
	constexpr double GMAX_PLATE = 1.2;   // normal/edge -> up to ~3x at high aspect

	// acoustic-source elongation E = sigma_par/sigma_perp, clamped so the ellipsoidal
	// FDTD source stays a few cells (well-resolved, not spanning a coarse grid). E>1 prolate/line (rod),
	// E<1 oblate/disc (plate). Bounds picked for clear-but-compact directivity on the test/preview grids.
	constexpr double MIN_SRC_E = 0.5;   // most-oblate disc (plate)
	constexpr double MAX_SRC_E = 2.5;   // most-prolate line (long rod)

	// shaped-charge forward JET, modeled as a von Mises-Fisher angular lobe of
	// concentration kappa (the spherical analog of a Gaussian; its spherical mean is EXACTLY 1, so it is
	// energy-conserving like the P2 shapes). kappa = 1/(cone half-angle)^2: a tighter cone -> a sharper,
	// stronger forward jet, clamped. Sources: Birkhoff/MacDougall/Pugh/Taylor (1948) J.Appl.Phys.19;
	// Walters & Zukas "Fundamentals of Shaped Charges"; von Mises-Fisher distribution -- Fisher (1953).
	constexpr double JET_K_MIN = 0.5;    // widest cone -> mild forward bias
	constexpr double JET_K_MAX = 20.0;   // tightest cone -> ~40x forward (caps the exp)
}

double UExplosionMathLibrary::GetChargeShapeFactor(const FChargeGeometry& Geometry, FVector ReceiverDirectionFromCharge)
{
	// Directional blast from a non-spherical charge, as the leading axisymmetric multipole correction:
	// f(dir) = 1 + Q * (sin^2(phi) - 2/3), where phi is the angle between the charge axis and the
	// receiver direction. (sin^2 - 2/3) = -(2/3) P2(cos phi) is the P2 Legendre term -- its mean over
	// the sphere is 0, so <f> = 1 EXACTLY: the shape REDISTRIBUTES the blast, it does not add energy.
	// Q > 0 -> equatorial (side-on) lobe; Q < 0 -> polar (axial) lobe; Q = 0 -> isotropic (sphere).
	// LongestDimension_m is a near-field quantity and does not enter this far-field angular factor.
	// Sources: Held 1983; Knock & Davies 2015; Sci. Reports 13 (2023); Zhao 2021; UFC 3-340-02.
	FVector Axis = Geometry.AxisDirection;
	FVector Recv = ReceiverDirectionFromCharge;
	if (!Axis.Normalize() || !Recv.Normalize())
	{
		return 1.0;   // degenerate axis / receiver -> treat as isotropic
	}
	const double Dot  = FVector::DotProduct(Axis, Recv);
	const double Sin2 = 1.0 - Dot * Dot;                 // sin^2(phi)
	const double Ar   = Geometry.AspectRatio;

	double Quad = 0.0;
	switch (Geometry.Shape)
	{
	case EChargeShape::Cylinder:
		// L/D > 1 (rod) -> Q > 0 (side-on strong); L/D < 1 (disc) -> Q < 0 (axial strong); L/D = 1 -> 0.
		// No max(Ar,1): the <1 (disc) branch is wanted (Sci. Reports 2023: axial-directed for L/D<1).
		Quad = FMath::Clamp(GMAX_CYL * (1.0 - 1.0 / FMath::Max(Ar, KINDA_SMALL_NUMBER)),
		                    -GMAX_CYL, GMAX_CYL);
		break;
	case EChargeShape::Plate:
		// Plate face-NORMAL (= AxisDirection) is strong -> negative Q (polar lobe). Aspect 1 = isotropic.
		Quad = -FMath::Clamp(GMAX_PLATE * (1.0 - 1.0 / FMath::Max(Ar, 1.0)), 0.0, GMAX_PLATE);
		break;
	case EChargeShape::Shaped:
	{
		// Munroe-effect forward JET: energy concentrated along +Axis (the cone/liner axis). A von Mises-
		// Fisher lobe f = kappa*exp(kappa*cos)/sinh(kappa); its spherical mean is EXACTLY 1, so the jet
		// REDISTRIBUTES the blast strongly forward without adding energy (like the P2 shapes). Unlike the
		// symmetric P2 lobe this is FRONT/BACK ASYMMETRIC: forward >> backward. kappa from the cone
		// half-angle (Ar, rad): tighter cone -> sharper jet. (Sources in the JET_K_* note above.)
		const double Kappa = FMath::Clamp(1.0 / FMath::Max(Ar * Ar, KINDA_SMALL_NUMBER), JET_K_MIN, JET_K_MAX);
		return Kappa * FMath::Exp(Kappa * Dot) / FMath::Sinh(Kappa);
	}
	case EChargeShape::Sphere:
	default:
		return 1.0;
	}

	// Floor keeps axial/edge loading positive at extreme aspect (the P2 term can drive f negative).
	return FMath::Max(1.0 + Quad * (Sin2 - 2.0 / 3.0), 0.05);
}

double UExplosionMathLibrary::DirectionalDamageFraction(double BaseFraction, const FChargeGeometry& Geometry,
                                                        FVector ReceiverDirectionFromCharge)
{
	// Same energy-conserving P2 shape factor that steers the throw, applied to the [0,1] damage fraction;
	// clamp back to a valid fraction (caps the strong lobe at full damage). Sphere/degenerate -> unchanged.
	return FMath::Clamp(BaseFraction * GetChargeShapeFactor(Geometry, ReceiverDirectionFromCharge), 0.0, 1.0);
}

double UExplosionMathLibrary::GetChargeSourceElongation(const FChargeGeometry& Geometry)
{
	// E = sigma_parallel / sigma_perp for the in-grid FDTD source ellipsoid. Cylinder -> E = L/D (prolate
	// line for a rod, oblate disc for L/D<1, the same sign flip as GetChargeShapeFactor). Plate -> oblate
	// along its normal (E = 1 / aspect). Sphere / Shaped -> isotropic (E = 1). See header for sources.
	switch (Geometry.Shape)
	{
	case EChargeShape::Cylinder:
		return FMath::Clamp(Geometry.AspectRatio, MIN_SRC_E, MAX_SRC_E);
	case EChargeShape::Plate:
		return FMath::Clamp(1.0 / FMath::Max(Geometry.AspectRatio, 1.0), MIN_SRC_E, MAX_SRC_E);
	case EChargeShape::Sphere:
	case EChargeShape::Shaped:
	default:
		return 1.0;
	}
}

// ===== Scaled distance & arrival =====

double UExplosionMathLibrary::ScaledDistance(double R_m, double W_TNT_kg)
{
	// Hopkinson-Cranz Z = R / W^(1/3)
	if (W_TNT_kg <= 0.0)
	{
		return 0.0;
	}
	return R_m / FMath::Pow(W_TNT_kg, 1.0 / 3.0);
}

double UExplosionMathLibrary::ShockVelocity(double Pso)
{
	// Source: Rankine-Hugoniot relations for a moving normal shock in an ideal gas.
	// Derivation in Anderson, J.D. (2003) "Modern Compressible Flow: With Historical Perspective"
	// 3rd ed., McGraw-Hill, Ch. 7. Specifically:
	// Eq. 7.16: p2/p1 = 1 + 2*gamma/(gamma+1) * (M_s^2 - 1) (pressure jump in terms of shock Mach)
	// Eq. 7.17: M_s^2 = 1 + (gamma+1)/(2*gamma) * (p2/p1 - 1) (inverted, shock Mach in terms of pressure jump)
	// Substituting p2/p1 - 1 = Pso/P0 (Pso is gauge / over-pressure, not absolute):
	// Us = c0 * M_s = c0 * sqrt(1 + (gamma + 1) / (2 * gamma) * (Pso / P0) )
	// Equivalent forms appear in Liepmann & Roshko (1957) Ch. 2, Whitham (1974), and Kinney-Graham (1985).
	const double Ratio = Pso / P0_Pa;
	return c0_mps * FMath::Sqrt(1.0 + ((Gamma + 1.0) / (2.0 * Gamma)) * Ratio);
}

// Kingery-Bulmash / Swisdak hemispherical polynomial helper (defined below, before PeakOverpressure).
static double KBPoly(double Z, double C0, double C1, double C2, double C3, double C4, double C5, double C6);

double UExplosionMathLibrary::ArrivalTime(double R_m, double Pso)
{
	const double Us = ShockVelocity(Pso);
	return (Us > 0.0) ? (R_m / Us) : 0.0;
}

double UExplosionMathLibrary::TimeOfArrival(double R_m, double W_TNT_kg, EBlastGeometry Geometry)
{
	if (Geometry == EBlastGeometry::Surface)
	{
		// Dedicated hemispherical surface-burst time of arrival (KB / Swisdak 1994), real mass.
		// poly(Z) is ta/W^(1/3) in ms/kg^(1/3); * W^(1/3) -> ms. Clamped to the fit's valid range [0.06, 40].
		const double Z = FMath::Clamp(ScaledDistance(R_m, W_TNT_kg), 0.06, 40.0);
		double ms_per_W13;
		if (Z <= 1.50) { ms_per_W13 = KBPoly(Z, -0.7604, 1.8058, 0.1257, -0.0437, -0.0310, -0.00669, 0.0); }
		else           { ms_per_W13 = KBPoly(Z, -0.7137, 1.5732, 0.5561, -0.4213,  0.1054, -0.00929, 0.0); }
		return ms_per_W13 * FMath::Pow(W_TNT_kg, 1.0 / 3.0) * 1.0e-3;   // ms -> s
	}

	// FreeAir (spherical): the Rankine-Hugoniot R / Us(Pso) method (identical to the legacy free-air path).
	return ArrivalTime(R_m, PeakOverpressure(ScaledDistance(R_m, W_TNT_kg)));
}

// ===== Positive phase =====

// Kingery-Bulmash / Swisdak (1994) airblast polynomial: value = exp( C0 + C1*ln Z + ... + C6*(ln Z)^6 ),
// Z = R / W^(1/3) in m/kg^(1/3). Source: Swisdak (1994) "Simplified Kingery Airblast Calculations" (NSWC),
// fitting Kingery & Bulmash (1984) ARBRL-TR-02555; coefficients per the open-source kingery-bulmash package
// (github.com/fcento100/kingery-bulmash). Used for the dedicated HEMISPHERICAL surface-burst curves below,
// which replace the legacy "1.8x equivalent free-air mass" approximation (a surface burst now uses its REAL
// mass with these curves). Pressure is a function of Z only; impulse/times carry the Hopkinson-Cranz W^(1/3).
static double KBPoly(double Z, double C0, double C1, double C2, double C3, double C4, double C5, double C6)
{
	const double L = FMath::Loge(Z);   // NATURAL log (ln)
	return FMath::Exp(C0 + L * (C1 + L * (C2 + L * (C3 + L * (C4 + L * (C5 + L * C6))))));
}

double UExplosionMathLibrary::PeakOverpressure(double Z, EBlastGeometry Geometry)
{
	if (Geometry == EBlastGeometry::Surface)
	{
		// Dedicated hemispherical surface-burst incident overpressure (KB / Swisdak 1994), kPa, at the REAL
		// charge mass. Piecewise in Z, clamped to the fit's valid range [0.2, 198.5].
		const double Zc = FMath::Clamp(Z, 0.2, 198.5);
		double kPa;
		if      (Zc <= 2.9)  { kPa = KBPoly(Zc, 7.2106, -2.1069, -0.3229,  0.1117,  0.0685,   0.0, 0.0); }
		else if (Zc <= 23.8) { kPa = KBPoly(Zc, 7.5938, -3.0523,  0.40977, 0.0261, -0.01267,  0.0, 0.0); }
		else                 { kPa = KBPoly(Zc, 6.0536, -1.4066,  0.0,     0.0,     0.0,      0.0, 0.0); }
		return kPa * 1.0e3;   // kPa -> Pa
	}

	// FreeAir (spherical): Kinney-Graham (1985), quoted verbatim in Kavicky 2020 Eq. (2).
	// https://www.dlubal.com/en/support-and-learning/support/formulas/000875
	// Pso(Z) = P0 * 808 * (1 + (Z/4.5)^2)
	// / [ sqrt(1+(Z/0.048)^2) * sqrt(1+(Z/0.32)^2) * sqrt(1+(Z/1.35)^2) ]
	const double num = 1.0 + FMath::Square(Z / 4.5);
	const double d1  = FMath::Sqrt(1.0 + FMath::Square(Z / 0.048));
	const double d2  = FMath::Sqrt(1.0 + FMath::Square(Z / 0.32));
	const double d3  = FMath::Sqrt(1.0 + FMath::Square(Z / 1.35));
	return P0_Pa * 808.0 * num / (d1 * d2 * d3);
}

double UExplosionMathLibrary::PositiveDuration(double Z, double W_TNT_kg, EBlastGeometry Geometry)
{
	if (Geometry == EBlastGeometry::Surface)
	{
		// Dedicated hemispherical surface-burst positive duration (KB / Swisdak 1994), real mass.
		// poly(Z) is t+/W^(1/3) in ms/kg^(1/3); * W^(1/3) -> ms. Clamped to the fit's valid range [0.2, 40].
		const double Zc = FMath::Clamp(Z, 0.2, 40.0);
		double ms_per_W13;
		if      (Zc <= 1.02) { ms_per_W13 = KBPoly(Zc,  0.5426, 3.2299, -1.5931, -5.9667, -4.0815, -0.9149,  0.0); }
		else if (Zc <= 2.8)  { ms_per_W13 = KBPoly(Zc,  0.5440, 2.7082, -9.7354, 14.3425, -9.7791,  2.8535,  0.0); }
		else                 { ms_per_W13 = KBPoly(Zc, -2.4608, 7.1639, -5.6215,  2.2711, -0.44994, 0.03486, 0.0); }
		return ms_per_W13 * FMath::Pow(W_TNT_kg, 1.0 / 3.0) * 1.0e-3;   // ms -> s
	}

	// FreeAir (spherical): Zhou-Wang-Li (2019), equivalent to Kinney-Graham tabulation within 1%.
	// https://www.researchgate.net/publication/347166681_ANALYSIS_OF_MATHEMATICAL_RELATIONS_FOR_CALCULATION_OF_EXPLOSION_WAVE_OVERPRESSURE
	// t+ / W^(1/3) [ms/kg^(1/3)]
	// = 980 * (1 + (Z/0.54)^10)
	// / [ (1 + (Z/0.02)^3) * (1 + (Z/0.74)^6) * sqrt(1 + (Z/6.9)^2) ]
	const double num = 1.0 + FMath::Pow(Z / 0.54, 10.0);
	const double d1  = 1.0 + FMath::Pow(Z / 0.02,  3.0);
	const double d2  = 1.0 + FMath::Pow(Z / 0.74,  6.0);
	const double d3  = FMath::Sqrt(1.0 + FMath::Square(Z / 6.9));
	const double t_ms_per_W13 = 980.0 * num / (d1 * d2 * d3);
	return (t_ms_per_W13 * FMath::Pow(W_TNT_kg, 1.0 / 3.0)) * 1.0e-3;  // ms -> s
}

double UExplosionMathLibrary::DecayCoefficient(double Z, EBlastGeometry Geometry, EWaveTarget Target)
{
	// Source: Karlos, Solomos & Larcher (2016), Tables 1 (spherical) and 2 (hemispherical).
	// https://journals.sagepub.com/doi/pdf/10.1177/2041419616659572
	// Paper notes the < 0.4 regime "should be used with caution"; we clamp at the boundary.
	Z = FMath::Clamp(Z, 0.4, 40.0);
	const double T = FMath::LogX(10.0, Z);

	double K0 = 0.0;
	double K1 = 0.0;
	double Y  = 0.0;

	if (Geometry == EBlastGeometry::FreeAir)
	{
		// Spherical free-air burst (Karlos Table 1). Region boundary Z = 2.0.
		if (Target == EWaveTarget::Incident)
		{
			if (Z < Z_BOUNDARY_SPHERICAL)
			{
				K0 = K0_S_Inc_R1; K1 = K1_S_Inc_R1;
				Y  = EvalPoly(K0 + K1 * T, C_S_Inc_R1);
			}
			else
			{
				K0 = K0_S_Inc_R2; K1 = K1_S_Inc_R2;
				Y  = EvalPoly(K0 + K1 * T, C_S_Inc_R2);
			}
		}
		else // Reflected
		{
			if (Z < Z_BOUNDARY_SPHERICAL)
			{
				// the Karlos R1-Reflected polynomial is numerically ill-conditioned here
				// (underflows to ~0; see the KNOWN ISSUE note above). Per the paper's own quoted
				// continuity value b(2.0-,reflected)=3.70, HOLD b at the stable R2-Reflected boundary
				// value (R2 evaluated at Z=2.0 -> ~3.69) through this near-field region until
				// Kingery-Bulmash is embedded. Conservative + Karlos-cited.
				const double Tb = FMath::LogX(10.0, Z_BOUNDARY_SPHERICAL);  // log10(2.0)
				Y = EvalPoly(K0_S_Ref_R2 + K1_S_Ref_R2 * Tb, C_S_Ref_R2);
			}
			else
			{
				K0 = K0_S_Ref_R2; K1 = K1_S_Ref_R2;
				Y  = EvalPoly(K0 + K1 * T, C_S_Ref_R2);
			}
		}
	}
	else // Surface (hemispherical)
	{
		// Hemispherical surface burst (Karlos Table 2). Region boundary Z = 2.5.
		if (Target == EWaveTarget::Incident)
		{
			if (Z < Z_BOUNDARY_HEMISPHERICAL)
			{
				K0 = K0_H_Inc_R1; K1 = K1_H_Inc_R1;
				Y  = EvalPoly(K0 + K1 * T, C_H_Inc_R1);
			}
			else
			{
				K0 = K0_H_Inc_R2; K1 = K1_H_Inc_R2;
				Y  = EvalPoly(K0 + K1 * T, C_H_Inc_R2);
			}
		}
		else // Reflected
		{
			if (Z < Z_BOUNDARY_HEMISPHERICAL)
			{
				K0 = K0_H_Ref_R1; K1 = K1_H_Ref_R1;
				Y  = EvalPoly(K0 + K1 * T, C_H_Ref_R1);
			}
			else
			{
				K0 = K0_H_Ref_R2; K1 = K1_H_Ref_R2;
				Y  = EvalPoly(K0 + K1 * T, C_H_Ref_R2);
			}
		}
	}

	// wide defensive clamp: catches any future polynomial underflow/overflow without
	// masking normal values (physical b is ~[1, 6]).
	return FMath::Clamp(FMath::Pow(10.0, Y), 0.01, 50.0);
}

double UExplosionMathLibrary::PositiveImpulse(double Pso, double Tplus, double b)
{
	// Source: Rigby 2014 Eq. 6 (analytic integral of Friedlander over [0, T+]).
	// i+ = Pso * T+ * (1/b - (1 - exp(-b))/b^2)
	if (b <= 0.0 || Tplus <= 0.0)
	{
		return 0.0;
	}
	return Pso * Tplus * (1.0 / b - (1.0 - FMath::Exp(-b)) / (b * b));
}

double UExplosionMathLibrary::DynamicPressureImpulse(double Pso, double Tplus, double b)
{
	// Drag (momentum-flux) specific impulse i_drag = integral_0^T+ p(t)^2 / (rho0 * c0^2) dt over the
	// Friedlander positive lobe. In free air the voxel field's integral (p*v)/c dt reduces to exactly this
	// (v = p/(rho*c) -> p*v/c = p^2/(rho*c^2)), so Path B's analytical drag matches the in-grid voxel drag
	// with the SAME gain. QUADRATIC in Pso, vs the LINEAR PositiveImpulse -- together they give the full
	// UFC 3-340-02 object loading. rho0*c0^2 (NOT gamma*P0) is used so the denominator equals the field's
	// p*v/c exactly (c0=343 is the standard sound speed, ~1.6% off the ideal-gas gamma*P0/rho value).
	// Simpson's rule over the smooth lobe (high accuracy at modest N).
	if (b <= 0.0 || Tplus <= 0.0 || Pso == 0.0)
	{
		return 0.0;
	}
	const double Stiffness = RhoAir_kgm3 * c0_mps * c0_mps;   // rho0 * c0^2 = the field's p*v/c denominator
	const int32  N = 1000;                                    // even -> Simpson
	const double h = Tplus / N;
	double Sum = 0.0;
	for (int32 i = 0; i <= N; ++i)
	{
		const double p = FriedlanderPressure(i * h, Pso, Tplus, b);
		const double w = (i == 0 || i == N) ? 1.0 : ((i % 2 == 1) ? 4.0 : 2.0);
		Sum += w * p * p;
	}
	return (h / 3.0) * Sum / Stiffness;
}

double UExplosionMathLibrary::DecayCoefficientFromImpulse(double Pso, double Tplus, double Iplus)
{
	// Source: Karlos 2016 Eq. 2 / Rigby 2014 Eq. 6 (same form), solved iteratively for b.
	// i+ = Pso * T+ * (b - 1 + exp(-b) ) / b^2
	// Equivalent to (1/b - (1 - exp(-b))/b^2). Bisection on b in [0.01, 20] since this is the
	// physically meaningful range; 50 iterations gives well below 1e-9 precision.
	if (Pso <= 0.0 || Tplus <= 0.0 || Iplus <= 0.0)
	{
		return 0.0;
	}
	// Rectangular bound: i+ <= Pso * T+ (the area under a constant-Pso step over [0, T+]).
	// In the limit b -> 0, the ratio (b - 1 + exp(-b))/b^2 -> 1/2 (the triangular limit).
	// So practical i+ / (Pso * T+) <= 0.5; values above that have no real-valued b.
	const double Target = Iplus / (Pso * Tplus);
	if (Target >= 0.5 || Target <= 0.0)
	{
		return 0.0;
	}

	// f(b) = (b - 1 + exp(-b)) / b^2 is monotonically DECREASING in b for b > 0,
	// going from 0.5 at b=0 to 0 at b=infinity. So bisection just inverts that.
	auto F = [](double b) -> double
	{
		return (b - 1.0 + FMath::Exp(-b)) / (b * b);
	};

	double Lo = 0.01;   // f(Lo) ~ 0.4983
	double Hi = 20.0;   // f(Hi) ~ 0.0475
	for (int Iter = 0; Iter < 50; ++Iter)
	{
		const double Mid = 0.5 * (Lo + Hi);
		const double FMid = F(Mid);
		if (FMid > Target)
		{
			Lo = Mid;  // need larger b to decrease f
		}
		else
		{
			Hi = Mid;
		}
		if ((Hi - Lo) < 1.0e-9)
		{
			break;
		}
	}
	return 0.5 * (Lo + Hi);
}

// ===== Empirical negative-phase parameters (Rigby 2014, reflected hemispherical data) =====
// Note: these piecewise relations come from reflected-hemispherical data. We accept them as the
// best-available open-literature fit for incident-spherical too, because the cubic SHAPE
// generalises across geometries even if absolute scale factors differ slightly.
// https://journals.sagepub.com/doi/pdf/10.1260/2041-4196.5.1.1

double UExplosionMathLibrary::PeakUnderpressure(double Z)
{
	// Source: Rigby 2014 Eq. 3 piecewise (returned in Pa, magnitude only).
	Z = FMath::Clamp(Z, 0.071, 37.6);
	double kPa;
	if (Z <= 0.668)
	{
		kPa = 101.0;
	}
	else if (Z <= 1.27)
	{
		kPa = -32.9 * Z * Z + 13.0 * Z + 106.0;
	}
	else if (Z <= 2.78)
	{
		kPa = 93.0 * FMath::Pow(Z, -1.22);
	}
	else
	{
		kPa = 73.0 * FMath::Pow(Z, -0.978);
	}
	return kPa * 1.0e3;  // kPa -> Pa
}

double UExplosionMathLibrary::NegativeImpulse(double Z, double W_TNT_kg)
{
	// Source: Rigby 2014 Eq. 4 piecewise. Paper gives i_r-(Z)/W^(1/3) in kPa.ms.
	// https://journals.sagepub.com/doi/pdf/10.1260/2041-4196.5.1.1
	Z = FMath::Clamp(Z, 0.071, 37.6);
	double i_per_W13_kPa_ms;
	if (Z <= 0.580)
	{
		i_per_W13_kPa_ms = -724.0 * Z * Z + 445.0 * Z + 553.0;
	}
	else if (Z <= 1.19)
	{
		i_per_W13_kPa_ms = 11.4 * Z * Z - 315.0 * Z + 752.0;
	}
	else if (Z <= 5.25)
	{
		i_per_W13_kPa_ms = 462.0 * FMath::Pow(Z, -0.880);
	}
	else
	{
		i_per_W13_kPa_ms = 434.0 * FMath::Pow(Z, -0.842);
	}
	const double i_kPa_ms = i_per_W13_kPa_ms * FMath::Pow(W_TNT_kg, 1.0 / 3.0);
	// kPa.ms -> Pa.s : *1e3 (kPa -> Pa) * *1e-3 (ms -> s) = *1.0 (kept explicit for clarity)
	return i_kPa_ms;
}

double UExplosionMathLibrary::NegativeDuration(double Z, double W_TNT_kg)
{
	// Source: Rigby 2014 -- derived so cubic-lobe integral matches empirical negative impulse.
	// T- = 16 * i_r- / (9 * |p_r,min|)
	const double Pmin = PeakUnderpressure(Z);
	if (Pmin <= 0.0)
	{
		return 0.0;
	}
	const double Iminus = NegativeImpulse(Z, W_TNT_kg);
	return (16.0 * Iminus) / (9.0 * Pmin);
}

// ===== Waveform reconstruction =====

double UExplosionMathLibrary::FriedlanderPressure(double t, double Pso, double Tplus, double b)
{
	// Source: modified Friedlander (Karlos 2016 Eq. 1).
	if (t < 0.0 || t > Tplus || Tplus <= 0.0)
	{
		return 0.0;
	}
	const double Tau = t / Tplus;
	return Pso * (1.0 - Tau) * FMath::Exp(-b * Tau);
}

double UExplosionMathLibrary::NegativePhasePressureCubic(double t, double Pmin_Pa, double Tminus)
{
	// Source: Granstrom / Rigby 2014 Eq. 12.
	// P(s) = -Pmin * 6.75 * s * (1-s)^2, s = t / Tminus in [0,1]
	// Peaks at s = 1/3 with value -Pmin. Pmin must be the positive |p_r,min| value.
	if (t < 0.0 || t > Tminus || Tminus <= 0.0)
	{
		return 0.0;
	}
	const double s = t / Tminus;
	return -Pmin_Pa * 6.75 * s * FMath::Square(1.0 - s);
}

// Teich/Rigby negative-phase coefficients (Rigby 2014 Eqs. 8-9), shared by ExtendedFriedlanderTeich and
// IncidentNegativeImpulse so the waveform and its tail integral never drift. alpha uses CLAMPED Z; the
// amplification C_r- uses RAW Z (matches the published fits' stated domains).
static double TeichAlpha(double Z)
{
	return 1.5 * FMath::Pow(FMath::Clamp(Z, 0.1, 30.0), -0.38);   // Rigby Eq. 9
}

static double TeichNegativeFactor(double Z)
{
	return (Z > 0.5) ? (1.9 * Z - 0.45) / Z : 1.0;               // Rigby Eq. 8 (C_r-)
}

double UExplosionMathLibrary::ExtendedFriedlanderTeich(double t, double Pso, double Tplus, double Z)
{
	// Source: Teich & Gebbeken (2010), reformulated in Rigby 2014 Eq. 10.
	// P(t) = scale(t) * (1 - t/T+) * exp(-alpha * t/T+); scale = Pso for t <= T+, C_r- * Pso for t > T+.
	// The (1 - t/T+) factor naturally goes negative for t > T+ -> suction phase.
	if (t < 0.0 || Tplus <= 0.0)
	{
		return 0.0;
	}
	const double alpha  = TeichAlpha(Z);
	const double Cr_neg = TeichNegativeFactor(Z);
	const double scale  = (t <= Tplus) ? Pso : (Cr_neg * Pso);
	return scale * (1.0 - t / Tplus) * FMath::Exp(-alpha * t / Tplus);
}

double UExplosionMathLibrary::IncidentNegativeImpulse(double Pso, double Tplus, double Z)
{
	// Closed-form integral of the Extended Friedlander suction tail over t = T+ -> infinity.
	// With tau = t/T+, the tail is C_r- * Pso * (1 - tau) * exp(-alpha*tau); integral_1^inf (1-tau) e^(-alpha*tau) dtau
	// = -e^(-alpha)/alpha^2, so the (positive) magnitude is |i-| = C_r- * Pso * T+ * exp(-alpha) / alpha^2.
	// Incident basis (rides on the incident Pso, like PositiveImpulse). alpha = TeichAlpha(Z) is always > 0,
	// so no divide-by-zero. Header note: i-/i+ rises with Z and exceeds 1 past Z ~ 1.8, so callers cap it.
	if (Pso <= 0.0 || Tplus <= 0.0)
	{
		return 0.0;
	}
	const double alpha  = TeichAlpha(Z);
	const double Cr_neg = TeichNegativeFactor(Z);
	return Cr_neg * Pso * Tplus * FMath::Exp(-alpha) / (alpha * alpha);
}

// ===== Thermal =====

double UExplosionMathLibrary::FireballRadius(double W_TNT_kg)
{
	// Source: Brode (1959), Phys. of Fluids 2(2): 217. Rf ~ 0.28 * W^(1/3) [m]
	return (W_TNT_kg > 0.0) ? (0.28 * FMath::Pow(W_TNT_kg, 1.0 / 3.0)) : 0.0;
}

// ===== Design note: secondary shockwave from negative-phase rebound =====
//
// The analytical model deliberately does NOT inject a secondary compression front from the
// suction phase rebound. Rationale:
// 1. For free-air spherical bursts the secondary-shock amplitude is roughly 5-10% of primary
// Pso and dissipates within ~3 positive-phase durations -- visually subtle and difficult
// to validate against open-literature data.
// 2. For confined volumes (the bunker scene with the voxel acoustic solver), the
// rebound is captured naturally by the wave equation; no analytical injection needed.
// This is one of the architectural justifications for the hybrid analytical+voxel design.
// 3. Closed-form analytical secondary-shock models for incident-spherical bursts are not
// well-established in the open literature; injecting one would require empirical
// curve-fitting outside Karlos/Rigby and would be hard to defend in a thesis context.

