// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "ExplosionStructureComponent.generated.h"

/**
 * Per-target structural metadata for a destructible actor (one owning a UGeometryCollectionComponent).
 * Add this component to a structure to give it its OWN blast failure threshold; the explosion solver reads
 * it at the crumble decision. Targets WITHOUT this component fall back to the project-wide default
 * (UExplosionLabDeveloperSettings::DefaultCrumbleOverpressureThreshold_kPa), so existing scenes are unchanged.
 */
UCLASS(ClassGroup = (RealisticExplosions), meta = (BlueprintSpawnableComponent))
class REALISTICEXPLOSIONS_API UExplosionStructureComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UExplosionStructureComponent();

	/**
	 * This structure crumbles only if the LOCAL peak overpressure exceeds this failure threshold (kPa).
	 * Masonry fails ~20-70 kPa; default 30. Lower = more fragile, higher = more blast-resistant.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Real Explosion", meta = (ClampMin = "0.0"))
	double CrumbleOverpressureThreshold_kPa = 30.0;
};
