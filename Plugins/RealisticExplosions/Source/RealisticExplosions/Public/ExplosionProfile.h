// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "ExplosionTypes.h"
#include "Templates/SubclassOf.h"
#include "ExplosionProfile.generated.h"

class UNiagaraSystem;
class UMaterialParameterCollection;
class UDamageType;

/**
 * Data carrier for one explosion configuration: explosive material, charge mass, physical
 * geometry, waveform-model choice, and the calibration constant the solver uses to convert
 * Friedlander overpressure into Chaos field impulses.
 *
 * One UDataAsset instance ("DA_TNT_1kg", "DA_C4_2kg", ...) per reusable preset. The Step 5
 * solver component will take a TObjectPtr<UExplosionProfile> and read these values directly.
 *
 * Deliberately omitted (so a single profile is reusable across scenes):
 *   - EBlastGeometry (FreeAir vs Surface): derived per-detonation by the solver via a
 *     height-of-burst ray-cast (Phase 1 Step 5+).
 *   - EWaveTarget (Incident vs Reflected): chosen at the call site based on intent
 *     (field force on chunks -> Incident; damage on walls -> Reflected).
 */
UCLASS(BlueprintType)
class REALISTICEXPLOSIONS_API UExplosionProfile : public UDataAsset
{
	GENERATED_BODY()

public:
	// ===== Identification (used by the asset browser and the Phase 4 inspector) =====

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Display")
	FText DisplayName;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Display", meta = (MultiLine = "true"))
	FText Description;

	// ===== Charge composition =====

	/** Charge mass in kg of the actual explosive material (NOT pre-converted to TNT-equivalent). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Charge", meta = (ClampMin = "0.0", Units = "kg"))
	double ChargeMass_kg = 1.0;

	/** Which explosive material the charge is made of. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Charge")
	EExplosiveType ExplosiveType = EExplosiveType::TNT;

	/**
	 * Used only when ExplosiveType == Custom. For preset materials (TNT, ANFO, C4, etc.) the
	 * canonical relative-effectiveness factor from UExplosionMathLibrary::GetRelativeEffectiveness()
	 * is used and this field is ignored.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Charge",
			  meta = (EditCondition = "ExplosiveType == EExplosiveType::Custom", ClampMin = "0.0"))
	double CustomRelativeEffectiveness = 1.0;

	/**
	 * Physical shape of the charge. Step 2 / Step 4 use only Shape == Sphere (the underlying
	 * formulas assume spherical geometry). Directional models for Cylinder / Plate / Shaped
	 * are scheduled for Phase 4 -- the fields here are recorded so existing call sites won't
	 * need API changes when the directional math lands.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Charge")
	FChargeGeometry Geometry;

	// ===== Wave-model selection =====

	/**
	 * Which negative-phase model the analytical solver should use.
	 * Cubic (Granstrom/Rigby Eq. 12) preserves empirical negative impulse exactly.
	 * ExtendedFriedlanderTeich (Rigby Eq. 10) is the smoother single-curve alternative.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wave Model")
	EBlastNegativePhaseModel NegativePhaseModel = EBlastNegativePhaseModel::Cubic;

	// ===== Solver calibration =====

	/**
	 * Scaling factor that converts Friedlander overpressure (Pa) into the field impulse the
	 * solver dispatches to Chaos chunks. Has no closed-form derivation -- it absorbs the
	 * "exposed area / chunk mass" ratio that Chaos's field application doesn't otherwise know
	 * about.
	 *
	 * Calibration protocol (Phase 1 Step 8, once the solver + showcase scene exist):
	 *   1. Place a reference rigid body (mass 50 kg, side 0.3 m) at 5 m from the detonation point.
	 *   2. Detonate using this profile.
	 *   3. Adjust VelocityGain until the observed throw matches Rigby et al. (2014) Table 2
	 *      at the equivalent scaled distance, within ~20% tolerance.
	 *   4. Record the calibrated value in the Description field for traceability.
	 *
	 * Placeholder default: 1.0e-4 (order-of-magnitude estimate). Tuning expected to land in
	 * [1e-5, 1e-3] depending on the dispatched field type (LinearImpulse vs LinearVelocity).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Calibration",
			  meta = (DisplayName = "Velocity Gain (Pa to m/s, calibrated)", ClampMin = "0.0"))
	double VelocityGain = 1.0e-4;

	// ===== Visual effects (Phase 2) =====

	/**
	 * Niagara system spawned once per chunk break (Phase 2 Step 2) at FChaosBreakEvent.Location,
	 * with User.DebrisVelocity (cm/s) and User.ChunkMass (kg) pushed from the break payload.
	 * Optional: if unset, a break is a graceful no-op (no debris). Authored as NS_Debris.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Visual Effects")
	TSoftObjectPtr<UNiagaraSystem> DebrisSystem;

	/**
	 * Shockwave shell Niagara system (Phase 2 Step 3). Spawned once per detonation, held, and
	 * driven each tick via User.Radius_cm (the integrated Rankine-Hugoniot shock-front radius)
	 * and User.Intensity (overpressure ratio Pso/P0). Optional: if unset, no shell (graceful).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Visual Effects")
	TSoftObjectPtr<UNiagaraSystem> ShockwaveSystem;

	/**
	 * Fireball Niagara system (Phase 2 Step 4). Spawned once at the epicenter on Detonate; its
	 * sphere radius is set ONCE via User.Radius_cm = FireballRadius(W)*100 (Brode 1959). The
	 * flash + fade is the system's own animation. Optional: if unset, no fireball.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Visual Effects")
	TSoftObjectPtr<UNiagaraSystem> FireballSystem;

	/**
	 * Rising dust mushroom column (Phase 2 Step 4). Spawned once at the epicenter, fire-and-forget
	 * (self-contained; no parameters). Optional: if unset, no dust column.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Visual Effects")
	TSoftObjectPtr<UNiagaraSystem> DustSystem;

	/**
	 * Material Parameter Collection published each tick during a blast (Phase 2 Step 5):
	 * Scalar ShockRadius_cm, Scalar Intensity (Pso/P0 clamped 0..1), Vector Origin_World.
	 * Consumed by the NS_Shockwave shell refraction material now, and by Step 8 thermal
	 * scorch later. Optional: if unset, nothing is published (graceful).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Visual Effects")
	TObjectPtr<UMaterialParameterCollection> BlastMPC;

	// ===== Damage (Phase 2 Step 8) =====

	/** Master toggle: deal thermal + overpressure damage to actors on detonation. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Damage")
	bool bApplyExplosionDamage = true;

	/**
	 * Full thermal (burn) damage dealt to actors inside the Brode fireball; falls off inverse-square
	 * to the thermal outer radius. HP amount is a game-abstraction tunable; the physics is the radius.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Damage", meta = (ClampMin = "0.0"))
	double BaseThermalDamage = 200.0;

	/** Thermal outer (zero-damage) radius = FireballRadius(W) * this (lumps fireball temp + burn threshold). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Damage", meta = (ClampMin = "1.0"))
	double ThermalOuterRadiusFactor = 6.0;

	/**
	 * Blast (overpressure) damage dealt at/above the lethal overpressure; scales down with the local
	 * Kinney-Graham Pso(Z) to zero at the injury threshold (constants in ExplosionTypes.h BlastInjury).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Damage", meta = (ClampMin = "0.0"))
	double BaseBlastDamage = 100.0;

	/** Damage type for the thermal (fireball) damage. Defaults to UExplosionThermalDamageType when unset. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Damage")
	TSubclassOf<UDamageType> ThermalDamageType;

	/** Damage type for the overpressure (blast) damage. Defaults to UExplosionBlastDamageType when unset. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Damage")
	TSubclassOf<UDamageType> BlastDamageType;

	// ===== Derived values =====

	/**
	 * Returns the effective TNT-equivalent mass in kg.
	 * For preset materials, multiplies ChargeMass_kg by the canonical RE factor.
	 * For Custom, multiplies by CustomRelativeEffectiveness instead.
	 */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Profile")
	double GetEffectiveTNTMass_kg() const;
};
