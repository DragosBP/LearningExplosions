#pragma once

#include "CoreMinimal.h"
#include "GameFramework/DamageType.h"
#include "ExplosionDamageTypes.generated.h"

/**
 * Thermal (burn) damage from the explosion fireball. A marker UDamageType so damage receivers can
 * apply burn-specific reactions (scorch, ignition) distinct from blast concussion. Dealt by
 * UExplosionSolverComponent via ApplyRadialDamageWithFalloff, full inside the Brode fireball radius
 * with inverse-square falloff to the thermal outer radius.
 */
UCLASS(BlueprintType)
class REALISTICEXPLOSIONS_API UExplosionThermalDamageType : public UDamageType
{
	GENERATED_BODY()
};

/**
 * Overpressure (blast / concussion) damage from the pressure wave. A marker UDamageType so damage
 * receivers can apply blast-specific reactions (ragdoll, stun) distinct from thermal burns. Dealt
 * per-actor, scaled by the Kinney-Graham Pso(Z) ramped between the injury threshold and lethal
 * overpressure, out to the Pso injury radius.
 */
UCLASS(BlueprintType)
class REALISTICEXPLOSIONS_API UExplosionBlastDamageType : public UDamageType
{
	GENERATED_BODY()
};
