// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "ExplosionTypes.h"
#include "ExplosionEpicenter.generated.h"

class UExplosionProfile;
class UExplosionSolverComponent;

/**
 * Placeable detonation actor. Holds a UExplosionProfile reference and owns a
 * UExplosionSolverComponent subobject. Calling Detonate() forwards the profile + world
 * location + auto-detected EBlastGeometry to the solver, which begins dispatching
 * field commands into the Chaos solver.
 */
UCLASS(Blueprintable, BlueprintType, ClassGroup = (RealisticExplosions))
class REALISTICEXPLOSIONS_API AExplosionEpicenter : public AActor
{
	GENERATED_BODY()

public:
	AExplosionEpicenter();

	/** Profile this epicenter detonates -- pick a UExplosionProfile asset (e.g. DA_TNT_1kg). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Detonation")
	TObjectPtr<UExplosionProfile> Profile;

	/** Solver subobject created in the constructor. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Detonation")
	TObjectPtr<UExplosionSolverComponent> Solver;

	/** If true, Detonate() is called automatically when the actor begins play. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Detonation")
	bool bDetonateOnBeginPlay = false;

	/** HOB threshold (meters) for surface-burst classification. Below this, BurstGeometry = Surface. UFC 3-340-02 uses ~1.5 m. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Detonation",
			  meta = (Units = "m", ClampMin = "0.0"))
	double SurfaceBurstHeightThreshold_m = 1.5;

	/** Ray-cast straight down (up to 5 m) and classify the burst as FreeAir or Surface based on HOB. */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Detonation")
	EBlastGeometry DetectBurstGeometry() const;

	/** Detonate at this actor's current world location using the assigned Profile. */
	UFUNCTION(BlueprintCallable, Category = "Detonation")
	void Detonate();

protected:
	virtual void BeginPlay() override;
};
