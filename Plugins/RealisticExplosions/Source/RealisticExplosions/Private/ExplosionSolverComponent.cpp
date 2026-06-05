// Fill out your copyright notice in the Description page of Project Settings.


#include "ExplosionSolverComponent.h"

#include "ExplosionMathLibrary.h"
#include "ExplosionProfile.h"
#include "Field/BlastFieldNode_Friedlander.h"   // Step 6 -- the proper Pso(R,t) field node
#include "Field/BlastFieldNode_Strain.h"        // Step 7 -- scalar strain field for cluster breaking
#include "Field/FieldSystem.h"                  // FFieldSystemCommand, EFieldPhysicsType
#include "DrawDebugHelpers.h"
#include "Components/PrimitiveComponent.h"  // AddForce, IsSimulatingPhysics, GetComponentLocation
#include "Engine/Engine.h"                  // GEngine (on-screen diagnostic messages)
#include "Engine/OverlapResult.h"           // full FOverlapResult definition (forward-declared in WorldCollision.h)
#include "Engine/World.h"                   // GetWorld(), OverlapMultiByObjectType
#include "GeometryCollection/GeometryCollectionComponent.h"           // Step 7 -- SetNotifyBreaks + OnChaosBreakEvent
#include "GeometryCollection/GeometryCollectionSimulationTypes.h"   // Step 8c -- EGeometryCollectionPhysicsTypeEnum
#include "Physics/Experimental/ChaosEventType.h"                    // Step 7 -- FChaosBreakEvent payload
#include "NiagaraFunctionLibrary.h"   // Phase 2 Step 2 -- SpawnSystemAtLocation
#include "NiagaraComponent.h"         // Phase 2 Step 2 -- SetVariableVec3 / SetVariableFloat
#include "NiagaraSystem.h"            // Phase 2 Step 2 -- UNiagaraSystem (DebrisSystem soft ref)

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

	// Lazy-allocate the persistent Friedlander UObject. We reuse this same instance for every
	// subsequent Detonate; only its UPROPERTYs change per tick, and NewEvaluationGraph() heap-
	// allocates a fresh native node owned by each transient FFieldSystemCommand. Pattern follows
	// the engine's own URadialVector usage (FieldSystemObjects.cpp).
	if (!FriedlanderNode)
	{
		FriedlanderNode = NewObject<UBlastFieldNode_Friedlander>(this);
	}
	// Step 7 -- same lazy-allocate pattern for the strain field companion.
	if (!StrainNode)
	{
		StrainNode = NewObject<UBlastFieldNode_Strain>(this);
	}

	// Step 7 -- bind OnChaosBreakEvent on any nearby Geometry Collections so their break events
	// fire HandleGCBreakEvent. Idempotent: skips any GC we've already bound to.
	SubscribeToNearbyGCs();

	// Step 8c -- reset per-detonation crumble tracking so each GC fires its CrumbleActiveClusters
	// exactly once when this blast's wave arrives. Stale entries from a previous detonation would
	// otherwise prevent the same GC from breaking on the new shot.
	CrumbledGCs.Reset();

	bActive = true;
	SetComponentTickEnabled(true);
}

void UExplosionSolverComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!bActive)
	{
		return;
	}

	SimTime_s += DeltaTime;

	DispatchFriedlanderField();         // Path A:  proper Pso(R, t) force; drives GCs at Step 8
	DispatchStrainField();              // Path A2: scalar strain; breaks GC clusters as wave passes (Step 7)
	DispatchDirectImpulseToOverlaps();  // Path B:  visible-motion fallback for plain rigid bodies (Step 5)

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

void UExplosionSolverComponent::DispatchFriedlanderField()
{
	if (!ActiveProfile || !FriedlanderNode)
	{
		return;
	}

	// Update the persistent UObject's UPROPERTYs in place (no allocation). Step 6 design pattern.
	FriedlanderNode->DetonationLocation    = DetonationLocation;
	FriedlanderNode->SimTime_s             = SimTime_s;
	FriedlanderNode->EffectiveCharge_kgTNT = EffectiveCharge_kgTNT;
	FriedlanderNode->BurstGeometry         = BurstGeometry;
	FriedlanderNode->VelocityGain          = ActiveProfile->VelocityGain;

	// Heap-allocate the native graph and hand it off to the field system. The TUniquePtr inside
	// FFieldSystemCommand takes ownership; we never delete this pointer.
	TArray<const UFieldNodeBase*> Nodes;
	FFieldNodeBase* NativeRoot = FriedlanderNode->NewEvaluationGraph(Nodes);
	if (!NativeRoot)
	{
		return;
	}

	FFieldSystemCommand Command(EFieldPhysicsType::Field_LinearForce, NativeRoot);
	DispatchFieldCommand(Command, /*IsTransient=*/ true);

	// Step 5/6 diagnostic (keep for now -- removed once the GC test in Step 8 confirms Path A
	// reliably drives Chaos chunks). Confirms the dispatch chain is firing each tick.
	if (GEngine && bDrawDebugBlastRadius)
	{
		GEngine->AddOnScreenDebugMessage(/*Key=*/ 1, /*Time=*/ 2.0f, FColor::Yellow,
			FString::Printf(TEXT("RX Path A (Friedlander): ValidPhys=%d  SimT=%.3f s  W_TNT=%.2f kg"),
				HasValidPhysicsState() ? 1 : 0, SimTime_s, EffectiveCharge_kgTNT));
	}
}

void UExplosionSolverComponent::DispatchDirectImpulseToOverlaps()
{
	if (!ActiveProfile)
	{
		return;
	}

	// Step 5's visible-motion fallback. Linear-falloff magnitude in time -- matches what the
	// engine's ApplyRadialForce previously did. NOT physically correct (no spatial Pso(R) falloff
	// either); just produces a clean radial push that works on any UPrimitiveComponent with
	// Simulate Physics ticked. Step 8 (GC pillar) will decide whether to remove this path.
	const double Falloff   = FMath::Clamp(1.0 - (SimTime_s / MaxBlastDuration_s), 0.0, 1.0);
	const double Magnitude = EffectiveCharge_kgTNT * 1.0e5 * ActiveProfile->VelocityGain * Falloff;
	if (Magnitude <= 0.0)
	{
		return;
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	constexpr float SearchRadius_cm = 1000.0f;  // 10 m
	TArray<FOverlapResult> Overlaps;

	// Broadened object-type query: a StaticMeshActor with Simulate Physics often KEEPS its
	// default ECC_WorldStatic collision object type, so a "dynamic objects only" query would
	// miss it. We include every common type and rely on IsSimulatingPhysics() below to gate.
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

	if (GEngine && bDrawDebugBlastRadius)
	{
		GEngine->AddOnScreenDebugMessage(/*Key=*/ 4, /*Time=*/ 2.0f, FColor::Orange,
			FString::Printf(TEXT("RX Path B (overlap): Found=%d  Pushed=%d  Mag=%.0f"),
				Overlaps.Num(), PushedCount, Magnitude));
	}
}

void UExplosionSolverComponent::DispatchStrainField()
{
	if (!ActiveProfile)
	{
		return;
	}

	// Wave-arrival-timed cluster crumbling. For each subscribed GC, compute its scaled distance
	// Z and arrival time Ta(R, Pso) from the Friedlander analytical model; once SimTime crosses
	// Ta, call CrumbleActiveClusters() to break every active cluster inside the GC into its
	// child chunks. Each GC fires exactly once per detonation (tracked in CrumbledGCs).
	//
	// Why not a strain field: UE 5.7 Linux Chaos's Field_ExternalClusterStrain dispatch was
	// verified empirically to silently no-op even when the field evaluates correctly against
	// the GC's particle handles (81 samples / 183K strain reached the consumer code per the
	// Step 8c diagnostic, but no cluster ever broke). CrumbleActiveClusters is the engine's
	// own direct break API and works reliably; we trade per-chunk wave timing for whole-GC
	// arrival-time timing as a Phase 1 simplification. Per-chunk wave-pass timing is a Phase 2
	// refinement (would subscribe each chunk's cluster handle individually).
	//
	// Pso(R, t) math is still authoritative: it drives the force magnitude in Path B's
	// per-tick AddForce (chunks then fly outward correctly once broken) and the arrival time
	// here. The math layer's 32 unit tests still validate the analytical core.
	const double W   = EffectiveCharge_kgTNT;
	const double W13 = FMath::Pow(FMath::Max(W, 1.0e-9), 1.0 / 3.0);

	int32 NewlyCrumbled = 0;
	for (const TObjectPtr<UGeometryCollectionComponent>& GC : SubscribedGCs)
	{
		if (!GC || CrumbledGCs.Contains(GC))
		{
			continue;
		}

		const FVector GCLoc = GC->GetComponentLocation();
		const double R_m    = (GCLoc - DetonationLocation).Size() * 0.01;
		if (R_m < 1.0e-3)
		{
			continue;
		}

		const double Z   = R_m / W13;
		const double Pso = UExplosionMathLibrary::PeakOverpressure(Z);
		const double Ta  = UExplosionMathLibrary::ArrivalTime(R_m, Pso);

		if (SimTime_s >= Ta)
		{
			GC->CrumbleActiveClusters();
			CrumbledGCs.Add(GC);
			++NewlyCrumbled;
		}
	}

	if (GEngine && bDrawDebugBlastRadius && NewlyCrumbled > 0)
	{
		GEngine->AddOnScreenDebugMessage(/*Key=*/ 7, /*Time=*/ 4.0f, FColor::Cyan,
			FString::Printf(TEXT("RX Path A2 (crumble): %d GC(s) at SimT=%.4fs"),
				NewlyCrumbled, SimTime_s));
	}
}

void UExplosionSolverComponent::SubscribeToNearbyGCs()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	// 20 m search radius -- generous enough to catch any GC that could plausibly be affected by
	// this blast. Far-away GCs simply won't have the wave reach them, so binding them is harmless.
	constexpr float SearchRadius_cm = 2000.0f;
	TArray<FOverlapResult> Overlaps;

	FCollisionObjectQueryParams ObjQuery;
	ObjQuery.AddObjectTypesToQuery(ECC_WorldStatic);
	ObjQuery.AddObjectTypesToQuery(ECC_WorldDynamic);
	ObjQuery.AddObjectTypesToQuery(ECC_PhysicsBody);
	ObjQuery.AddObjectTypesToQuery(ECC_Destructible);

	FCollisionQueryParams Params(SCENE_QUERY_STAT(RX_GCSearch), /*bTraceComplex=*/ false, GetOwner());
	World->OverlapMultiByObjectType(Overlaps, DetonationLocation, FQuat::Identity,
		ObjQuery, FCollisionShape::MakeSphere(SearchRadius_cm), Params);

	int32 NewlySubscribed = 0;
	for (const FOverlapResult& Overlap : Overlaps)
	{
		UGeometryCollectionComponent* GC = Cast<UGeometryCollectionComponent>(Overlap.GetComponent());
		if (!GC || SubscribedGCs.Contains(GC))
		{
			continue;
		}

		GC->SetNotifyBreaks(true);
		GC->OnChaosBreakEvent.AddDynamic(this, &UExplosionSolverComponent::HandleGCBreakEvent);
		SubscribedGCs.Add(GC);
		++NewlySubscribed;
	}

	if (NewlySubscribed > 0 && GEngine && bDrawDebugBlastRadius)
	{
		GEngine->AddOnScreenDebugMessage(/*Key=*/ 5, /*Time=*/ 5.0f, FColor::Magenta,
			FString::Printf(TEXT("RX subscribed to %d new GeometryCollection(s); total=%d"),
				NewlySubscribed, SubscribedGCs.Num()));
	}
}

void UExplosionSolverComponent::HandleGCBreakEvent(const FChaosBreakEvent& BreakEvent)
{
	// Phase 2 Step 2 -- spawn a one-shot Niagara debris burst at the break point, driven by the
	// break payload. BreakEvent.Velocity is cm/s (UE world units); BreakEvent.Mass is kg.
	// Graceful no-op if no profile or no debris system is assigned.
	if (ActiveProfile && !ActiveProfile->DebrisSystem.IsNull())
	{
		if (UNiagaraSystem* DebrisFX = ActiveProfile->DebrisSystem.LoadSynchronous())
		{
			if (UNiagaraComponent* Burst = UNiagaraFunctionLibrary::SpawnSystemAtLocation(
					this, DebrisFX, BreakEvent.Location))
			{
				Burst->SetVariableVec3(TEXT("DebrisVelocity"), BreakEvent.Velocity);
				Burst->SetVariableFloat(TEXT("ChunkMass"), static_cast<float>(BreakEvent.Mass));
			}
		}
	}

	if (GEngine && bDrawDebugBlastRadius)
	{
		GEngine->AddOnScreenDebugMessage(/*Key=*/ -1, /*Time=*/ 3.0f, FColor::Purple,
			FString::Printf(TEXT("RX BREAK: bone %d  mass=%.1f kg  |v|=%.1f cm/s"),
				BreakEvent.Index, BreakEvent.Mass, BreakEvent.Velocity.Size()));
	}
}

