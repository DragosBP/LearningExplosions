// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Field/FieldSystemComponent.h"
#include "ExplosionTypes.h"
#include "ExplosionSolverComponent.generated.h"

class UExplosionProfile;

/**
 * Per-explosion solver. Inherits UFieldSystemComponent so it can call the protected
 * DispatchFieldCommand (see FieldSystemComponent.h:288). On Detonate() it captures the profile
 * state, enables tick, and each tick dispatches a transient FFieldSystemCommand into the Chaos
 * solver. Step 5 uses an FRadialVector placeholder; Step 6 will replace with the custom
 * Friedlander field node that computes Pso(R, t) per evaluated sample point.
 */
UCLASS(ClassGroup = (RealisticExplosions), meta = (BlueprintSpawnableComponent))
class REALISTICEXPLOSIONS_API UExplosionSolverComponent : public UFieldSystemComponent
{
	GENERATED_BODY()

public:
	UExplosionSolverComponent();

	/** Start a detonation. Captures profile state, computes effective TNT mass, enables tick. */
	UFUNCTION(BlueprintCallable, Category = "Realistic Explosions|Solver")
	void Detonate(UExplosionProfile* InProfile, FVector InWorldLocation, EBlastGeometry InGeometry);

	/**
	 * True while a blast is in progress (between Detonate and the end of MaxBlastDuration_s).
	 * NOTE: deliberately NOT named IsActive() -- that collides with the inherited
	 * UActorComponent::IsActive() UFUNCTION (different semantics: "is the component activated").
	 */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Solver")
	bool IsBlastActive() const { return bActive; }

	/** Current radius (meters) of the spherical region the field is dispatched into. */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Solver")
	double GetCurrentShockRadius_m() const;

	// ===== Solver settings =====

	/** Active duration of the placeholder dispatch (seconds). After this, bActive flips false. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver Settings", meta = (Units = "s", ClampMin = "0.0"))
	double MaxBlastDuration_s = 0.5;

	/** Draw a debug sphere around the active blast region. Useful for the Step 5 smoke test. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver Settings")
	bool bDrawDebugBlastRadius = true;

	// ===== Solver state (read-only at runtime; visible in PIE for inspection) =====

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Solver State", Transient)
	TObjectPtr<UExplosionProfile> ActiveProfile;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Solver State", Transient)
	FVector DetonationLocation = FVector::ZeroVector;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Solver State", Transient)
	EBlastGeometry BurstGeometry = EBlastGeometry::FreeAir;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Solver State", Transient)
	double EffectiveCharge_kgTNT = 0.0;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Solver State", Transient)
	double SimTime_s = 0.0;

protected:
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	/**
	 * Step 5 placeholder: dispatches an FRadialVector native field node with Field_LinearImpulse
	 * at DetonationLocation. Magnitude scales with EffectiveCharge_kgTNT and decays linearly over
	 * MaxBlastDuration_s. Step 6 will replace this with the proper Friedlander field node.
	 */
	void DispatchPlaceholderField();

private:
	UPROPERTY(Transient)
	bool bActive = false;
};
