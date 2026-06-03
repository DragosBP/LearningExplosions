// Fill out your copyright notice in the Description page of Project Settings.


#include "ExplosionSolverComponent.h"

#include "ExplosionMathLibrary.h"
#include "ExplosionProfile.h"
#include "DrawDebugHelpers.h"
#include "Components/PrimitiveComponent.h"  // AddForce, IsSimulatingPhysics, GetComponentLocation
#include "Engine/Engine.h"                  // GEngine (on-screen diagnostic messages)
#include "Engine/OverlapResult.h"           // full FOverlapResult definition (forward-declared in WorldCollision.h)
#include "Engine/World.h"                   // GetWorld(), OverlapMultiByObjectType

UExplosionSolverComponent::UExplosionSolverComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;  // enable when Detonate is called
}

void UExplosionSolverComponent::Detonate(UExplosionProfile* InProfile, FVector InWorldLocation, EBlastGeometry InGeometry)
{
	if (!InProfile)
	{
		UE_LOG(LogTemp, Warning, TEXT("UExplosionSolverComponent::Detonate called with null profile -- ignoring."));
		return;
	}

	ActiveProfile          = InProfile;
	DetonationLocation     = InWorldLocation;
	BurstGeometry          = InGeometry;
	SimTime_s              = 0.0;
	EffectiveCharge_kgTNT  = InProfile->GetEffectiveTNTMass_kg();
	if (InGeometry == EBlastGeometry::Surface)
	{
		EffectiveCharge_kgTNT = UExplosionMathLibrary::GroundReflectedMass(EffectiveCharge_kgTNT, true);
	}

	bActive = true;
	SetComponentTickEnabled(true);

	// Step 5 diagnostic (remove after smoke test passes): confirm Detonate actually fired and
	// captured sane state. Logs to Output Log AND on screen.
	UE_LOG(LogTemp, Warning,
		TEXT("RX Solver::Detonate fired -- EffectiveCharge=%.2f kgTNT, Loc=%s, ValidPhysState=%d"),
		EffectiveCharge_kgTNT, *DetonationLocation.ToString(), HasValidPhysicsState() ? 1 : 0);
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(/*Key=*/ 2, /*Time=*/ 5.0f, FColor::Green,
			FString::Printf(TEXT("RX Solver::Detonate fired (charge=%.2f kgTNT, validPhys=%d)"),
				EffectiveCharge_kgTNT, HasValidPhysicsState() ? 1 : 0));
	}
}

void UExplosionSolverComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!bActive)
	{
		return;
	}

	SimTime_s += DeltaTime;

	DispatchPlaceholderField();

	if (bDrawDebugBlastRadius)
	{
		if (UWorld* World = GetWorld())
		{
			// UE world units are cm; multiply meters by 100.
			DrawDebugSphere(World, DetonationLocation, GetCurrentShockRadius_m() * 100.0, 24,
			                FColor::Red, /*bPersistentLines=*/ false, /*LifeTime=*/ -1.0f, /*DepthPriority=*/ 0,
			                /*Thickness=*/ 2.0f);
		}
	}

	if (SimTime_s >= MaxBlastDuration_s)
	{
		bActive = false;
		SetComponentTickEnabled(false);
	}
}

double UExplosionSolverComponent::GetCurrentShockRadius_m() const
{
	if (!bActive)
	{
		return 0.0;
	}
	// Crude placeholder: front travels at the shock velocity for a representative Pso of 100 kPa.
	// Step 6 will replace this with the proper Rankine-Hugoniot Us(Pso) integrated over SimTime,
	// because Pso itself decays with R as the wave propagates.
	return UExplosionMathLibrary::ShockVelocity(1.0e5) * SimTime_s;
}

void UExplosionSolverComponent::DispatchPlaceholderField()
{
	if (!ActiveProfile)
	{
		return;
	}

	// Linear decay over the active window. Step 6's field node will compute Pso(R, t) per
	// evaluated sample point, which gives the correct spatial+temporal profile instead of this
	// space-uniform, linearly-decaying placeholder.
	const double Falloff = FMath::Clamp(1.0 - (SimTime_s / MaxBlastDuration_s), 0.0, 1.0);

	// Crude scaling: effective charge mass times a representative pressure scale times VelocityGain.
	// The exact value here is meaningless physically; the goal in Step 5 is just to verify the
	// dispatch chain works end-to-end and chunks visibly react. Step 8 calibrates VelocityGain.
	const double Magnitude = EffectiveCharge_kgTNT * 1.0e5 * ActiveProfile->VelocityGain * Falloff;
	if (Magnitude <= 0.0)
	{
		return;
	}

	// Step 5 diagnostic (remove once the smoke test passes): show on screen whether this field
	// component is registered with a physics scene (HasValidPhysicsState) and the dispatch magnitude.
	// If ValidPhysState reads 0, the field never reaches the solver and nothing moves.
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(/*Key=*/ 1, /*Time=*/ 2.0f, FColor::Yellow,
			FString::Printf(TEXT("RX dispatch: ValidPhysState=%d  Mag=%.0f  Loc=%s"),
				HasValidPhysicsState() ? 1 : 0, Magnitude, *DetonationLocation.ToString()));
	}

	// Path A -- Chaos Field System dispatch (Field_LinearForce + FRadialVector). This is the
	// architecturally correct path and WILL drive Geometry Collection chunks in Step 6+. In the
	// Step 5 smoke test with plain UStaticMeshComponent rigid bodies the field doesn't visibly
	// move them despite ValidPhysState=1 (likely a default-filter or solver-routing nuance with
	// non-GC particles in 5.7). Kept here so the dispatch chain is exercised and so Step 6's
	// custom Friedlander node has a known dispatch path to replace.
	ApplyRadialForce(/*Enabled=*/ true, DetonationLocation, static_cast<float>(Magnitude));

	// Path B -- direct AddForce on overlapping simulating primitives. This is the Step 5 smoke
	// test path that produces visible motion on plain rigid bodies. Step 6's Friedlander field
	// node subsumes both paths once it computes per-particle Pso(R, t) correctly via the field
	// system. Until then this gives the user a working visible demo for any physics body, not
	// just Geometry Collections.
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	constexpr float SearchRadius_cm = 1000.0f;  // 10 m
	TArray<FOverlapResult> Overlaps;

	// Broadened object-type query: a StaticMeshActor with Simulate Physics often KEEPS its
	// default ECC_WorldStatic collision object type, so a "dynamic objects only" query would
	// miss it. We include every common object type and rely on IsSimulatingPhysics() below to
	// actually gate on "is this body responding to physics".
	FCollisionObjectQueryParams ObjQuery;
	ObjQuery.AddObjectTypesToQuery(ECC_WorldStatic);
	ObjQuery.AddObjectTypesToQuery(ECC_WorldDynamic);
	ObjQuery.AddObjectTypesToQuery(ECC_PhysicsBody);
	ObjQuery.AddObjectTypesToQuery(ECC_Pawn);
	ObjQuery.AddObjectTypesToQuery(ECC_Vehicle);
	ObjQuery.AddObjectTypesToQuery(ECC_Destructible);

	FCollisionQueryParams Params(SCENE_QUERY_STAT(RX_RadialImpulse), /*bTraceComplex=*/ false, GetOwner());
	World->OverlapMultiByObjectType(Overlaps, DetonationLocation, FQuat::Identity,
		ObjQuery, FCollisionShape::MakeSphere(SearchRadius_cm), Params);

	int32 PushedCount = 0;
	for (const FOverlapResult& Overlap : Overlaps)
	{
		UPrimitiveComponent* Prim = Overlap.GetComponent();
		if (!Prim || !Prim->IsSimulatingPhysics())
		{
			continue;
		}

		const FVector Delta = Prim->GetComponentLocation() - DetonationLocation;
		const float Dist_cm = Delta.Size();
		if (Dist_cm < 1.0f)
		{
			continue;  // skip degenerate (co-located) cases
		}

		const FVector Dir = Delta / Dist_cm;
		// AddForce is in Newtons; called every tick -> integrates as a sustained push over the blast.
		Prim->AddForce(Dir * static_cast<float>(Magnitude), NAME_None, /*bAccelChange=*/ false);
		++PushedCount;
	}

	// Step 5 diagnostic: report how many overlapping components were found and how many of them
	// were actually pushed (simulating). If "Found N, Pushed 0" with the cube near the epicenter,
	// IsSimulatingPhysics() returned false -> the cube's "Simulate Physics" setting isn't actually
	// engaging at runtime.
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(/*Key=*/ 4, /*Time=*/ 2.0f, FColor::Orange,
			FString::Printf(TEXT("RX overlap: Found=%d  Pushed=%d"),
				Overlaps.Num(), PushedCount));
	}
}

