#pragma once

#include "CoreMinimal.h"
#include "ExplosionTypes.generated.h"

namespace UE::RealisticExplosions::Atmosphere
{
	// Standard atmospheric conditions at 15 C, sea level.
	// Source: ISA (International Standard Atmosphere).
	inline constexpr double P0_Pa       = 101325.0;
	inline constexpr double c0_mps      = 343.0;
	inline constexpr double Gamma       = 1.4;
	inline constexpr double RhoAir_kgm3 = 1.225;
}

namespace UE::RealisticExplosions::BlastInjury
{
	// Personnel blast-injury INCIDENT overpressure thresholds (Pa). These describe the TARGET's
	// vulnerability (a human), not the charge, so they are constants here; per-target tuning is a
	// Phase 4+ refinement. The damage ramp between them is a defensible simplification of the
	// probabilistic Bowen injury curves.
	// Source: Bowen et al. (1968) blast-injury curves; UFC 3-340-02 personnel thresholds.
	inline constexpr double Pso_InjuryThreshold_Pa = 35.0e3;   // injury onset (eardrum rupture)
	inline constexpr double Pso_Lethal_Pa          = 300.0e3;  // near-100% lethality (severe lung)
}

UENUM(BlueprintType)
enum class EExplosiveType : uint8
{
	TNT          UMETA(DisplayName = "TNT"),
	ANFO         UMETA(DisplayName = "ANFO"),
	C4           UMETA(DisplayName = "C-4"),
	RDX          UMETA(DisplayName = "RDX"),
	PETN         UMETA(DisplayName = "PETN"),
	HMX          UMETA(DisplayName = "HMX"),
	BlackPowder  UMETA(DisplayName = "Black Powder"),
	Custom       UMETA(DisplayName = "Custom (use custom RE)")
};

/**
 * Which model the analytical solver uses for the negative ("suction") phase of the blast wave.
 *
 * Cubic (default): Granstrom/Rigby Eq. 12. Recommended by Rigby 2014 because it preserves the
 * empirical negative impulse exactly while matching observed peak underpressure.
 *
 * ExtendedFriedlanderTeich: Rigby 2014 Eq. 10 / Teich-Gebbeken 2010. Uses a single smooth
 * analytical curve for both phases via alpha(Z) and C_r-(Z), but does NOT preserve empirical
 * negative impulse. Picking this model also overrides the positive-phase decay constant --
 * the curve must use one decay constant for both phases to stay continuous at t = T+.
 */
UENUM(BlueprintType)
enum class EBlastNegativePhaseModel : uint8
{
	Cubic                       UMETA(DisplayName = "Cubic (Granstrom/Rigby, default)"),
	ExtendedFriedlanderTeich    UMETA(DisplayName = "Extended Friedlander (Teich-Gebbeken)")
};

/**
 * Burst geometry -- whether the charge detonates in free air (full spherical expansion) or on/near
 * the ground (hemispherical expansion). Selects which Karlos 2016 table is used for b(Z).
 *
 * FreeAir:  Karlos Table 1, spherical. Use when the charge is at least ~1.5 m off the ground.
 * Surface:  Karlos Table 2, hemispherical. Use when the charge is on the ground (HOB <= ~1.5 m).
 */
UENUM(BlueprintType)
enum class EBlastGeometry : uint8
{
	FreeAir   UMETA(DisplayName = "Free Air (spherical)"),
	Surface   UMETA(DisplayName = "Surface Burst (hemispherical)")
};

/**
 * Whether we want the free-flying wave (Incident) or the pressure on a reflecting surface (Reflected).
 *
 * Incident:  pressure as measured by a side-on probe in free air. Use when modeling the wave's
 *            propagation or when applying loads via Chaos field velocities (the wave hasn't "hit"
 *            anything yet from the field's perspective).
 * Reflected: pressure measured on a face-on surface (wall, target plate). Always larger than incident
 *            for the same Z because the wave doubles back. Use for damage calc on structures.
 */
UENUM(BlueprintType)
enum class EWaveTarget : uint8
{
	Incident   UMETA(DisplayName = "Incident (side-on)"),
	Reflected  UMETA(DisplayName = "Reflected (face-on)")
};

/**
 * Charge shape -- determines whether the spherical-equivalent approximation is sufficient or
 * whether directional corrections are needed.
 *
 * Step 2: all shapes are treated as spherical-equivalent (the underlying formulas assume spherical
 * symmetry). Directional models are scheduled for Phase 4 (parameter inspector step) where the
 * user can interactively choose shapes and immediately see the effect.
 *
 * Sphere:   default; current physics is fully accurate.
 * Cylinder: artillery shells, mortar bombs, pipe bombs. Phase 4 will add Held 1983 directional fit.
 * Plate:    flat slab charges. Phase 4 will add an aspect-ratio-dependent directional factor.
 * Shaped:   conical / shaped charges focused into a jet. Different physics regime; Phase 5 stretch.
 */
UENUM(BlueprintType)
enum class EChargeShape : uint8
{
	Sphere     UMETA(DisplayName = "Sphere (default, fully modeled)"),
	Cylinder   UMETA(DisplayName = "Cylinder (directional - implemented in Phase 4)"),
	Plate      UMETA(DisplayName = "Plate (directional - implemented in Phase 4)"),
	Shaped     UMETA(DisplayName = "Shaped charge (focused jet - Phase 5 stretch)")
};

USTRUCT(BlueprintType)
struct REALISTICEXPLOSIONS_API FExplosiveProperties
{
	GENERATED_BODY()

	// TNT equivalence factor: 1 kg of this explosive equals RelativeEffectiveness kg of TNT.
	// Source: en.wikipedia.org/wiki/TNT_equivalent (canonical table).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Explosive")
	double RelativeEffectiveness = 1.0;
};

/**
 * Charge physical geometry. In Step 2 the parameters are recorded but not yet used by the
 * directional math -- only EChargeShape::Sphere produces the "true" formula result.
 * Phase 4 will wire LongestDimension_m, AspectRatio, and AxisDirection into the directional
 * shape factor returned by UExplosionMathLibrary::GetChargeShapeFactor().
 */
USTRUCT(BlueprintType)
struct REALISTICEXPLOSIONS_API FChargeGeometry
{
	GENERATED_BODY()

	/** Geometric shape of the explosive charge. Sphere is fully modeled; others fall back to spherical-equivalent in Step 2. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Charge Geometry")
	EChargeShape Shape = EChargeShape::Sphere;

	/** For Cylinder: length along symmetry axis. For Plate: longest dimension. Sphere/Shaped: ignored. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Charge Geometry", meta = (Units = "m"))
	double LongestDimension_m = 0.1;

	/** For Cylinder: length/diameter ratio (L/D). For Plate: aspect ratio. For Shaped: half-cone-angle (rad). Sphere: ignored. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Charge Geometry")
	double AspectRatio = 1.0;

	/** Symmetry axis of the charge in world space. Used by directional models for non-spherical shapes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Charge Geometry")
	FVector AxisDirection = FVector::UpVector;
};
