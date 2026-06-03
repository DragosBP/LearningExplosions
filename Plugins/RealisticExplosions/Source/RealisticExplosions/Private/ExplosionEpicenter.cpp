// Fill out your copyright notice in the Description page of Project Settings.


#include "ExplosionEpicenter.h"

#include "ExplosionProfile.h"
#include "ExplosionSolverComponent.h"
#include "Engine/Engine.h"            // GEngine (on-screen diagnostic messages)
#include "Engine/World.h"
#include "CollisionQueryParams.h"

AExplosionEpicenter::AExplosionEpicenter()
{
	// Actor itself doesn't need to tick -- the solver subobject does.
	PrimaryActorTick.bCanEverTick = false;

	Solver = CreateDefaultSubobject<UExplosionSolverComponent>(TEXT("Solver"));
	SetRootComponent(Solver);
}

void AExplosionEpicenter::BeginPlay()
{
	Super::BeginPlay();

	if (bDetonateOnBeginPlay)
	{
		Detonate();
	}
}

EBlastGeometry AExplosionEpicenter::DetectBurstGeometry() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return EBlastGeometry::FreeAir;
	}

	// Ray-cast straight down up to 5 m of search distance. UE world units are cm.
	constexpr double SearchDistance_cm = 500.0;

	FHitResult Hit;
	const FVector Start = GetActorLocation();
	const FVector End   = Start - FVector(0.0, 0.0, SearchDistance_cm);
	FCollisionQueryParams Params(SCENE_QUERY_STAT(BurstGeometryTrace), /*bTraceComplex=*/ false, this);

	if (World->LineTraceSingleByChannel(Hit, Start, End, ECC_WorldStatic, Params))
	{
		const double HOB_m = (Start.Z - Hit.ImpactPoint.Z) * 0.01;  // cm -> m
		if (HOB_m <= SurfaceBurstHeightThreshold_m)
		{
			return EBlastGeometry::Surface;
		}
	}
	return EBlastGeometry::FreeAir;
}

void AExplosionEpicenter::Detonate()
{
	// Step 5 diagnostic (remove after smoke test passes): confirm the ACTOR's Detonate is the one
	// being called (vs. the Blueprint accidentally calling the component's 3-arg Detonate).
	UE_LOG(LogTemp, Warning, TEXT("RX Epicenter::Detonate called. Solver=%s Profile=%s"),
		Solver ? TEXT("set") : TEXT("NULL"), Profile ? *Profile->GetName() : TEXT("NULL"));
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(/*Key=*/ 3, /*Time=*/ 5.0f, FColor::Cyan,
			FString::Printf(TEXT("RX Epicenter::Detonate called (Profile=%s)"),
				Profile ? *Profile->GetName() : TEXT("NULL")));
	}

	if (!Solver || !Profile)
	{
		UE_LOG(LogTemp, Warning,
			TEXT("AExplosionEpicenter::Detonate called with %s -- ignoring."),
			!Solver ? TEXT("no Solver") : TEXT("no Profile"));
		return;
	}

	Solver->Detonate(Profile, GetActorLocation(), DetectBurstGeometry());
}

