// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "ExplosionTypes.h"
#include "ExplosionMathLibrary.generated.h"

/**
 * Stateless, deterministic, thread-safe analytical blast formulas.
 * All functions are pure: same inputs map to same outputs, no globals, no allocation.
 *
 * Primary sources:
 *   - Kinney & Graham, "Explosive Shocks in Air" 2nd ed. (Springer 1985), Ch. 5
 *   - Karlos, Solomos & Larcher (2016), IntJ Protective Structures 7(3): 409-429
 *     https://doi.org/10.1177/2041419616659572 (decay coefficient b(Z), Table 1)
 *   - Kavicky et al. (2020), CBU Int. Conf. Proc. (Kinney-Graham Pso quote, Eq. 2)
 *   - Rigby, Tyas, Bennett, Clarke, Fay (2014), IntJ Protective Structures 5(1): 1-19
 *     https://doi.org/10.1260/2041-4196.5.1.1 (cubic + extended-Friedlander negative phase,
 *     Teich coefficients alpha and C_r-, empirical p_r,min and i_r-)
 *   - Anderson, J.D. (2003), "Modern Compressible Flow" 3rd ed., McGraw-Hill, Ch. 7
 *     (Rankine-Hugoniot moving normal shock relations, Eqs. 7.20-7.22)
 *   - UFC 3-340-02 (Mach reflection ground burst factor)
 *   - Brode (1959), Phys. of Fluids 2(2): 217 (fireball radius)
 */
UCLASS(meta = (BlueprintThreadSafe))
class REALISTICEXPLOSIONS_API UExplosionMathLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	// ===== Charge mass adjustments =====

	/** Relative effectiveness factor (kg of this explosive times factor = kg of TNT). */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Math|Charge",
			  meta = (DisplayName = "Get Relative Effectiveness (TNT)"))
	static double GetRelativeEffectiveness(EExplosiveType Type);

	/** Converts a charge mass of arbitrary explosive into kg-TNT. */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Math|Charge",
			  meta = (Keywords = "TNT equivalent mass"))
	static double TNTEquivalentMass(double ChargeMass_kg, EExplosiveType Type);

	/**
	 * Quick engineering shortcut for surface bursts: effective W_TNT = 1.8 * W. Source: UFC 3-340-02
	 * surface-burst Mach reflection factor (the value reflects energy losses to cratering, dust,
	 * and ground heating; a perfect rigid reflection would give 2.0). Multiply W by this and feed
	 * the result through the normal free-air Kinney-Graham formulas to approximate ground-burst
	 * Pso and t+ without separate hemispherical equations.
	 *
	 * NOTE: LEGACY shortcut, NOT used by the live solver. Surface bursts now use the dedicated
	 * Kingery-Bulmash HEMISPHERICAL curves at the real charge mass (PeakOverpressure / PositiveDuration /
	 * TimeOfArrival with EBlastGeometry::Surface). Kept as a quick-demo / Blueprint convenience.
	 */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Math|Charge",
			  meta = (DisplayName = "Ground Reflected Equivalent Mass (1.8x shortcut)"))
	static double GroundReflectedMass(double W_TNT_kg, bool bIsSurfaceBurst);

	/**
	 * Directional blast factor for non-spherical charges. A non-spherical charge is
	 * anisotropic: a Cylinder sends more blast radially (side-on) than along its ends; a Plate sends
	 * more along its face normal than edge-on. Modeled as the leading axisymmetric multipole term:
	 *     f(dir) = 1 + Q * (sin^2(phi) - 2/3)
	 * with phi = angle between Geometry.AxisDirection and ReceiverDirectionFromCharge. (sin^2 - 2/3) is
	 * the P2 Legendre term; its spherical mean is 0, so the angular AVERAGE of f is EXACTLY 1 -- the
	 * shape REDISTRIBUTES blast energy, it does not create any. Q is set by Shape + AspectRatio:
	 *   Cylinder: Q grows with L/D (radial/side-on lobe); for L/D < 1 (a disc) Q flips negative ->
	 *             AXIAL lobe (energy directed along the axis).
	 *   Plate: negative Q (face-normal/broadside lobe); contrast grows with AspectRatio (~3x max).
	 *   Shaped: Munroe-effect FORWARD JET along +AxisDirection -- a von Mises-Fisher lobe (FRONT/BACK
	 *             ASYMMETRIC, unlike the symmetric P2 shapes), energy-conserving (<f> = 1); jet sharpness
	 *             from the cone half-angle (AspectRatio, rad). Sphere: 1.0 (isotropic, exact).
	 * Returns 1.0 for a degenerate (near-zero) axis or receiver. ReceiverDirectionFromCharge points
	 * from the charge centre toward the point of interest (normalized internally).
	 * Sources: Held (1983); Knock & Davies (2015); "Blast loads ... cylindrical shells ... charge
	 * orientations," Sci. Reports 13 (2023); Zhao et al. (2021); UFC 3-340-02 (plate broadside/edge);
	 * Birkhoff/MacDougall/Pugh/Taylor (1948) + Walters & Zukas (shaped-charge jet); Fisher (1953) (vMF).
	 */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Math|Charge",
			  meta = (DisplayName = "Get Charge Shape Factor"))
	static double GetChargeShapeFactor(const FChargeGeometry& Geometry, FVector ReceiverDirectionFromCharge);

	/**
	 * Directional overpressure DAMAGE fraction for non-spherical charges. Scales a base [0,1] blast-damage
	 * fraction by the charge shape factor along the receiver direction, so damage is anisotropic in the
	 * SAME way the throw is (a cylinder's broadside takes more blast injury than its ends). Shares the
	 * energy-conserving P2 multipole of GetChargeShapeFactor (<f> = 1, so it REDISTRIBUTES damage, it does
	 * not inflate the total); the result is clamped back to a valid [0,1] fraction, which caps the strong
	 * lobe at full damage. A Sphere (or a degenerate axis/receiver) returns BaseFraction unchanged.
	 * ReceiverDirectionFromCharge points from the charge centre toward the actor (normalized internally;
	 * same convention as the throw). See AD-23 / formula (R); same sources as GetChargeShapeFactor.
	 */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Math|Damage")
	static double DirectionalDamageFraction(double BaseFraction, const FChargeGeometry& Geometry,
	                                        FVector ReceiverDirectionFromCharge);

	/**
	 * Acoustic-source aspect ratio E = sigma_parallel / sigma_perp for a charge's IN-GRID FDTD source.
	 * A rod cylinder (L/D > 1) is modeled as a LINE source elongated along its axis (E > 1, prolate ->
	 * radiates broadside-strong, like a coherent line array); a plate/disc as an OBLATE source flattened
	 * along its normal (E < 1 -> axial/normal-strong); a sphere is isotropic (E = 1). Mirrors
	 * GetChargeShapeFactor's L/D sign flip at L/D = 1. A line/disc SOURCE GEOMETRY is the physically
	 * correct mechanism for directional blast -- a per-cell amplitude weight radiates the inverted lobe
	 * for a finite source. Refs: Knock & Davies (2015); Sci. Reports 13 (2023); Zhao (2021) (cylindrical-
	 * charge directional blast) + Kinsler & Frey, "Fundamentals of Acoustics" (line-source broadside lobe).
	 */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Math|Charge")
	static double GetChargeSourceElongation(const FChargeGeometry& Geometry);

	// ===== Scaled distance & arrival =====

	/** Hopkinson-Cranz: Z = R / W^(1/3), Z in m/kg^(1/3). */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Math|Scaling",
			  meta = (DisplayName = "Scaled Distance (Hopkinson-Cranz)"))
	static double ScaledDistance(double Distance_m, double ChargeMass_kgTNT);

	/** Rankine-Hugoniot weak-shock front velocity. Source: Anderson 2003 Eq. 7.20-7.22. */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Math|Wave")
	static double ShockVelocity(double PeakOverpressure_Pa);

	/** Time for the shock front to reach distance R from detonation (Rankine-Hugoniot R / Us(Pso)). */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Math|Wave")
	static double ArrivalTime(double Distance_m, double PeakOverpressure_Pa);

	/**
	 * Geometry-aware time of arrival (s). Surface (hemispherical) uses the dedicated Kingery-Bulmash /
	 * Swisdak (1994) surface-burst arrival fit at the REAL charge mass (valid 0.06 <= Z <= 40); FreeAir
	 * falls back to ArrivalTime(R, PeakOverpressure(Z)) (R / Us). The live solver uses this so a surface
	 * burst arrives on its dedicated curve, not via an equivalent-mass hack.
	 */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Math|Wave",
			  meta = (DisplayName = "Time Of Arrival", AdvancedDisplay = "Geometry"))
	static double TimeOfArrival(double Distance_m, double ChargeMass_kgTNT,
							   EBlastGeometry Geometry = EBlastGeometry::FreeAir);

	// ===== Peak overpressure & positive-phase parameters =====

	/**
	 * Peak side-on (incident) overpressure (Pa). FreeAir (spherical) = Kinney-Graham (valid 0.05 <= Z <= 500);
	 * Surface (hemispherical) = dedicated Kingery-Bulmash / Swisdak (1994) surface-burst fit at the REAL
	 * charge mass (no 1.8x equivalent-mass approximation), valid 0.2 <= Z <= 198.5.
	 */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Math|Wave",
			  meta = (DisplayName = "Peak Overpressure", AdvancedDisplay = "Geometry"))
	static double PeakOverpressure(double Z, EBlastGeometry Geometry = EBlastGeometry::FreeAir);

	/**
	 * Positive-phase duration (s). FreeAir = Zhou-Wang-Li (matches Kinney-Graham within 1%); Surface =
	 * Kingery-Bulmash / Swisdak (1994) hemispherical surface-burst fit (real mass), valid 0.2 <= Z <= 40.
	 */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Math|Wave",
			  meta = (DisplayName = "Positive Phase Duration", AdvancedDisplay = "Geometry"))
	static double PositiveDuration(double Z, double ChargeMass_kgTNT,
								   EBlastGeometry Geometry = EBlastGeometry::FreeAir);

	/**
	 * Karlos 2016 decay coefficient b(Z), via the piecewise-polynomial fit in Tables 1 & 2.
	 * Geometry (FreeAir / Surface) and Target (Incident / Reflected) pick which column is used.
	 * Defaults to spherical free-air incident wave (the free-air pillar case).
	 */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Math|Wave",
			  meta = (DisplayName = "Decay Coefficient b(Z) (Karlos)", AdvancedDisplay = "Geometry,Target"))
	static double DecayCoefficient(double Z,
								   EBlastGeometry Geometry = EBlastGeometry::FreeAir,
								   EWaveTarget    Target    = EWaveTarget::Incident);

	/**
	 * Alternative path to b: invert the Karlos Eq. 2 / Rigby Eq. 6 impulse relation iteratively.
	 *
	 *     i+ = Pso * T+ * (b - 1 + exp(-b) ) / b^2
	 *
	 * Given any consistent (Pso, T+, i+) triplet, solve for b such that the Friedlander positive
	 * lobe integrates exactly to the supplied i+. More flexible than the Karlos polynomial fit
	 * because it works for any source of empirical (Pso, T+, i+) (e.g., Kingery-Bulmash, Sadovsky,
	 * arena trials). Bisection on b in [0.01, 20]; 30 iterations gives 1e-7 precision.
	 *
	 * Returns 0 if the inputs are inconsistent (e.g. i+ exceeds the rectangular bound Pso*T+).
	 */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Math|Wave",
			  meta = (DisplayName = "Decay Coefficient b (Iterative from Impulse)"))
	static double DecayCoefficientFromImpulse(double Pso_Pa, double PositiveDuration_s, double PositiveImpulse_PaS);

	/** Analytic integral of Friedlander positive phase: i+ = Pso * T+ * (1/b - (1 - exp(-b))/b^2). */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Math|Wave",
			  meta = (DisplayName = "Positive Phase Impulse"))
	static double PositiveImpulse(double Pso_Pa, double PositiveDuration_s, double b);

	/**
	 * drag (momentum-flux) specific impulse: i_drag = integral_0^T+ p(t)^2 / (rho0 * c0^2) dt
	 * over the Friedlander positive lobe. In free air the voxel field's integral (p*v)/c dt reduces to
	 * exactly this (v = p/(rho*c) => p*v/c = p^2/(rho*c^2)), so the analytical (out-of-grid) drag matches
	 * the in-grid voxel drag with the SAME gain. QUADRATIC in Pso (p^2), vs the LINEAR PositiveImpulse
	 * (diffraction) -- together they form the UFC 3-340-02 total object loading i_total = i_diff + i_drag,
	 * so the throw scales identically across the grid boundary at every charge mass.
	 * Source: dynamic-pressure / drag loading -- UFC 3-340-02; Baker, Explosions in Air (1973).
	 */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Math|Wave",
			  meta = (DisplayName = "Dynamic Pressure (Drag) Impulse"))
	static double DynamicPressureImpulse(double Pso_Pa, double PositiveDuration_s, double b);

	// ===== Empirical negative-phase parameters (Rigby 2014) =====

	/** Empirical peak underpressure |p_r,min|(Z) in Pa. Source: Rigby 2014 Eq. 3 piecewise. */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Math|Wave",
			  meta = (DisplayName = "Peak Underpressure (Rigby)"))
	static double PeakUnderpressure(double Z);

	/** Empirical negative impulse i_r-(Z, W) in Pa.s. Source: Rigby 2014 Eq. 4 piecewise. */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Math|Wave",
			  meta = (DisplayName = "Negative Phase Impulse (Rigby)"))
	static double NegativeImpulse(double Z, double ChargeMass_kgTNT);

	/** Negative-phase duration T- in seconds, derived to preserve impulse: T- = 16*i_r- / (9*|p_r,min|). */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Math|Wave",
			  meta = (DisplayName = "Negative Phase Duration"))
	static double NegativeDuration(double Z, double ChargeMass_kgTNT);

	// ===== Waveform reconstruction =====

	/**
	 * Modified Friedlander positive phase: P(t) = Pso * (1 - tau) * exp(-b * tau),
	 * tau = TimeSinceArrival_s / PositiveDuration_s. Returns 0 outside [0, PositiveDuration_s].
	 */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Math|Wave",
			  meta = (DisplayName = "Friedlander Pressure (Positive Phase)"))
	static double FriedlanderPressure(
		double TimeSinceArrival_s, double Pso_Pa, double PositiveDuration_s, double b);

	/**
	 * Cubic negative phase (Granstrom/Rigby Eq. 12). Default model.
	 * P(s) = -PeakUnderpressure * 6.75 * s * (1-s)^2, s = TimeAfterPositiveEnd / NegativeDuration in [0,1].
	 * Pair with NegativeDuration() so the lobe integral matches empirical impulse.
	 */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Math|Wave",
			  meta = (DisplayName = "Negative Phase Pressure (Cubic)"))
	static double NegativePhasePressureCubic(
		double TimeAfterPositiveEnd_s, double PeakUnderpressure_Pa, double NegativeDuration_s);

	/**
	 * Extended Friedlander (Teich-Gebbeken / Rigby 2014 Eq. 10): single closed-form curve for all t >= 0
	 * including the suction tail. Uses alpha(Z) (Rigby Eq. 9) for both phases and amplifies the
	 * t > T+ region by C_r-(Z) (Rigby Eq. 8) to better match empirical peak underpressure.
	 *
	 * For 0 <= t <= T+: P = Pso * (1 - t/T+) * exp(-alpha * t/T+)
	 * For t > T+: P = C_r- * Pso * (1 - t/T+) * exp(-alpha * t/T+) (naturally negative)
	 *
	 * Does NOT preserve empirical negative impulse exactly; do not pair with NegativeDuration().
	 * Natural cutoff is wherever the curve approaches zero (t ~ 4..5 T+).
	 */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Math|Wave",
			  meta = (DisplayName = "Extended Friedlander Pressure (Teich)"))
	static double ExtendedFriedlanderTeich(
		double TimeSinceArrival_s, double Pso_Pa, double PositiveDuration_s, double Z);

	/**
	 * Incident negative-phase specific impulse i- in Pa.s, as the closed-form integral of the Extended
	 * Friedlander suction tail (t = T+ -> infinity): i- = C_r-(Z) * Pso * T+ * exp(-alpha) / alpha^2,
	 * with alpha(Z) and C_r-(Z) the same Teich coefficients used by ExtendedFriedlanderTeich. Because it
	 * rides on the INCIDENT Kinney-Graham Pso it is on the same basis as PositiveImpulse / DynamicPressureImpulse
	 * (unlike NegativeImpulse, which is reflected-hemispherical and ~2.5-3x the incident i+ near the charge).
	 * NOTE: i-/i+ rises with Z and exceeds 1 beyond Z ~ 1.8 (real far-field rise + Friedlander-tail inflation
	 * when alpha < 1), so callers cap it for a net-outward throw. Source: Teich & Gebbeken (2010); Rigby 2014 Eq. 10.
	 */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Math|Wave",
			  meta = (DisplayName = "Negative Phase Impulse (Incident, Teich tail)"))
	static double IncidentNegativeImpulse(double Pso_Pa, double PositiveDuration_s, double Z);

	// ===== Thermal =====

	/** Brode (1959) fireball radius: Rf ~ 0.28 * W^(1/3) m. */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Math|Thermal",
			  meta = (DisplayName = "Fireball Radius (Brode)"))
	static double FireballRadius(double ChargeMass_kgTNT);
};
