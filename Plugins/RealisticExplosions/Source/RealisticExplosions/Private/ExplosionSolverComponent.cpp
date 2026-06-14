// Fill out your copyright notice in the Description page of Project Settings.


#include "ExplosionSolverComponent.h"

#include "ExplosionMathLibrary.h"
#include "ExplosionProfile.h"
#include "DrawDebugHelpers.h"
#include "Components/PrimitiveComponent.h"  // AddForce, IsSimulatingPhysics, GetComponentLocation
#include "Engine/Engine.h"                  // GEngine (on-screen diagnostic messages)
#include "Engine/OverlapResult.h"           // full FOverlapResult definition (forward-declared in WorldCollision.h)
#include "Engine/World.h"                   // GetWorld(), OverlapMultiByObjectType
#include "GeometryCollection/GeometryCollectionComponent.h"           // SetNotifyBreaks + OnChaosBreakEvent
#include "ExplosionAcousticSolverComponent.h"                          // in-grid Path B deferral
#include "ExplosionLabSubsystem.h"                                     // shared-grid in-grid query
#include "GeometryCollection/GeometryCollectionSimulationTypes.h"   // EGeometryCollectionPhysicsTypeEnum
#include "GeometryCollection/GeometryCollectionObject.h"            // UGeometryCollection (rest collection)
#include "GeometryCollection/GeometryCollection.h"                  // FGeometryCollection (leaf Children)
#include "Physics/Experimental/ChaosEventType.h"                    // FChaosBreakEvent payload
#include "NiagaraFunctionLibrary.h"   // SpawnSystemAtLocation
#include "NiagaraComponent.h"         // SetVariableVec3 / SetVariableFloat
#include "NiagaraSystem.h"            // UNiagaraSystem (DebrisSystem soft ref)
#include "Materials/MaterialParameterCollection.h"          // BlastMPC asset
#include "Materials/MaterialParameterCollectionInstance.h"  // Set*ParameterValue
#include "Kismet/GameplayStatics.h"                          // ApplyRadialDamageWithFalloff / ApplyDamage
#include "ExplosionDamageTypes.h"                            // thermal / blast damage types
#include "ExplosionLabDeveloperSettings.h"                   // master debug gate
#include "ExplosionEpicenter.h"                              // owner cast for registry
#include "ExplosionLabSubsystem.h"                           // registry + perf buffer
#include "HAL/PlatformTime.h"                                // per-tick perf timing

namespace
{
	// project-wide master gate for all C++ debug draws (Project Settings ->
	// Plugins -> Real Explosion). ANDed into every debug-draw / on-screen-message condition below.
	static bool MasterDebugEnabled()
	{
		return UExplosionLabDeveloperSettings::Get()->bMasterDebugEnable;
	}
}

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

	// cache the sibling acoustic solver (if any) so Path B can defer in-grid bodies.
	AcousticSibling = GetOwner() ? GetOwner()->FindComponentByClass<UExplosionAcousticSolverComponent>() : nullptr;
	// cache the Lab subsystem so Path B can also defer bodies inside a SHARED cluster grid.
	CachedLab = UExplosionLabSubsystem::Get(this);
	// Surface bursts use the REAL charge mass with dedicated Kingery-Bulmash HEMISPHERICAL curves (threaded
	// via BurstGeometry into PeakOverpressure / PositiveDuration / TimeOfArrival), NOT a 1.8x equivalent mass.

	// bind OnChaosBreakEvent on any nearby Geometry Collections so their break events
	// fire HandleGCBreakEvent. Idempotent: skips any GC we've already bound to.
	SubscribeToNearbyGCs();

	// shove any ALREADY-loose debris (chunks freed by a PRIOR blast) outward from this
	// detonation. Fresh crumbles from THIS blast stay on the per-chunk break path (no double-push: an
	// intact GC's leaves are clustered/disabled right now, so the scan no-ops on them).
	if (bPushLooseDebris)
	{
		PushLooseDebris();
	}

	// reset per-detonation crumble tracking so each GC fires its CrumbleActiveClusters
	// exactly once when this blast's wave arrives. Stale entries from a previous detonation would
	// otherwise prevent the same GC from breaking on the new shot.
	CrumbledGCs.Reset();
	PendingChunkLaunches.Reset();

	// fix -- reset per-body Path B impulse staging (outward push + inward suction, once each).
	BodyImpulseStage.Reset();

	// start the shock front at the fireball surface (Brode 1959) so the wave
	// detaches from a physical radius rather than a singular Z=0, then (re)spawn the held shell.
	// The front is integrated each tick in TickComponent; the shell reads it via User.Radius_cm.
	ShockFrontRadius_m = UExplosionMathLibrary::FireballRadius(EffectiveCharge_kgTNT);
	if (ActiveShockwave)
	{
		ActiveShockwave->DestroyComponent();
		ActiveShockwave = nullptr;
	}
	if (!ActiveProfile->ShockwaveSystem.IsNull())
	{
		if (UNiagaraSystem* ShockFX = ActiveProfile->ShockwaveSystem.LoadSynchronous())
		{
			ActiveShockwave = UNiagaraFunctionLibrary::SpawnSystemAtLocation(
				this, ShockFX, DetonationLocation, FRotator::ZeroRotator, FVector(1.0),
				/*bAutoDestroy=*/ false, /*bAutoActivate=*/ true);
		}
	}

	// one-shot fireball (Brode radius) at the epicenter. Fire-and-forget
	// (bAutoDestroy defaults true); the fireball's sphere radius is set once.
	const double FireballR_cm = UExplosionMathLibrary::FireballRadius(EffectiveCharge_kgTNT) * 100.0;
	if (!ActiveProfile->FireballSystem.IsNull())
	{
		if (UNiagaraSystem* FireFX = ActiveProfile->FireballSystem.LoadSynchronous())
		{
			if (UNiagaraComponent* Fireball = UNiagaraFunctionLibrary::SpawnSystemAtLocation(
					this, FireFX, DetonationLocation))
			{
				Fireball->SetVariableFloat(TEXT("Radius_cm"), static_cast<float>(FireballR_cm));
				Fireball->SetVariableFloat(TEXT("DebugMode"), bDebugVisualization ? 1.0f : 0.0f);   //
			}
		}
	}

	// ground dust is now a HELD component (not fire-and-forget) so its ring can
	// track the live shock front. Niagara cannot read the MPC in 5.7 (the MPC data interface is
	// write-only), so we push User params each tick, exactly like the shockwave shell above.
	if (ActiveGroundDust)
	{
		ActiveGroundDust->DestroyComponent();
		ActiveGroundDust = nullptr;
	}
	if (!ActiveProfile->DustSystem.IsNull())
	{
		if (UNiagaraSystem* DustFX = ActiveProfile->DustSystem.LoadSynchronous())
		{
			ActiveGroundDust = UNiagaraFunctionLibrary::SpawnSystemAtLocation(
				this, DustFX, DetonationLocation, FRotator::ZeroRotator, FVector(1.0),
				/*bAutoDestroy=*/ false, /*bAutoActivate=*/ true);
		}
	}

	// capture the ground plane under the epicenter once, so the debug shock-front
	// circle (drawn in TickComponent) sits on the ground even for an above-ground burst. Falls back
	// to the detonation Z when there's no world (unit tests) or nothing is below.
	CachedGroundZ_cm = DetonationLocation.Z;
	if (UWorld* World = GetWorld())
	{
		FHitResult GroundHit;
		const FVector TraceStart = DetonationLocation;
		const FVector TraceEnd   = TraceStart - FVector(0.0, 0.0, 100000.0);  // 1 km straight down
		if (World->LineTraceSingleByChannel(GroundHit, TraceStart, TraceEnd, ECC_WorldStatic))
		{
			CachedGroundZ_cm = GroundHit.ImpactPoint.Z;
		}
	}

	// explosion damage to gameplay actors: an intense THERMAL core inside the Brode
	// fireball plus OVERPRESSURE blast injury scaled by the real Kinney-Graham Pso(Z) out to a Pso
	// injury-threshold radius. Both fire once here (wave transit to nearby actors is sub-0.1 s).
	if (ActiveProfile->bApplyExplosionDamage)
	{
		AActor* const Causer = GetOwner();

		// 1) Thermal: engine radial damage, full inside the fireball, inverse-square falloff to outer.
		if (ActiveProfile->BaseThermalDamage > 0.0)
		{
			const double InnerR_m = ComputeThermalInnerRadius_m(EffectiveCharge_kgTNT);
			const double OuterR_m = ComputeThermalOuterRadius_m(EffectiveCharge_kgTNT, ActiveProfile->ThermalOuterRadiusFactor);
			TSubclassOf<UDamageType> ThermalDT = ActiveProfile->ThermalDamageType;
			if (!ThermalDT.Get())
			{
				ThermalDT = UExplosionThermalDamageType::StaticClass();
			}
			TArray<AActor*> IgnoreActors;
			if (Causer)
			{
				IgnoreActors.Add(Causer);
			}
			UGameplayStatics::ApplyRadialDamageWithFalloff(
				this, static_cast<float>(ActiveProfile->BaseThermalDamage), 0.0f, DetonationLocation,
				static_cast<float>(InnerR_m * 100.0), static_cast<float>(OuterR_m * 100.0),
				/*DamageFalloff=*/ 2.0f, ThermalDT, IgnoreActors, Causer);
		}

		// 2) Overpressure: per-actor blast injury scaled by Pso(Z), out to the injury radius. Custom
		// pass because the engine's pow-falloff cannot follow the Kinney-Graham curve. GCs are skipped
		// (the crumble path owns them).
		int32 BlastActors = 0;
		double InjuryR_m  = 0.0;
		if (ActiveProfile->BaseBlastDamage > 0.0)
		{
			InjuryR_m = ComputeOverpressureInjuryRadius_m(
				EffectiveCharge_kgTNT, UE::RealisticExplosions::BlastInjury::Pso_InjuryThreshold_Pa, BurstGeometry);
			if (UWorld* DamageWorld = GetWorld())
			{
				TSubclassOf<UDamageType> BlastDT = ActiveProfile->BlastDamageType;
				if (!BlastDT.Get())
				{
					BlastDT = UExplosionBlastDamageType::StaticClass();
				}

				FCollisionObjectQueryParams ObjQuery;
				ObjQuery.AddObjectTypesToQuery(ECC_WorldStatic);
				ObjQuery.AddObjectTypesToQuery(ECC_WorldDynamic);
				ObjQuery.AddObjectTypesToQuery(ECC_PhysicsBody);
				ObjQuery.AddObjectTypesToQuery(ECC_Pawn);
				ObjQuery.AddObjectTypesToQuery(ECC_Vehicle);
				ObjQuery.AddObjectTypesToQuery(ECC_Destructible);

				TArray<FOverlapResult> DamageOverlaps;
				FCollisionQueryParams DmgParams(SCENE_QUERY_STAT(RX_BlastDamage), /*bTraceComplex=*/ false, Causer);
				DamageWorld->OverlapMultiByObjectType(DamageOverlaps, DetonationLocation, FQuat::Identity,
					ObjQuery, FCollisionShape::MakeSphere(static_cast<float>(InjuryR_m * 100.0)), DmgParams);

				TSet<AActor*> Damaged;
				for (const FOverlapResult& Overlap : DamageOverlaps)
				{
					UPrimitiveComponent* Prim = Overlap.GetComponent();
					if (Prim && Prim->IsA<UGeometryCollectionComponent>())
					{
						continue;  // GCs are handled by the crumble path, not HP damage
					}
					AActor* A = Overlap.GetActor();
					if (!A || A == Causer || Damaged.Contains(A))
					{
						continue;
					}
					// actors inside the active voxel grid get GEOMETRY-AWARE damage
					// from the acoustic field (applied at blast end); skip them here so the free-field
					// analytical overpressure damage only covers actors OUTSIDE the grid.
					if ((AcousticSibling.IsValid() && AcousticSibling->IsActiveAndContains(A->GetActorLocation())) ||
					    (CachedLab.IsValid() && CachedLab->IsPointInActiveAcousticGrid(A->GetActorLocation())))
					{
						continue;
					}
					// directional charge shapes: reuse ONE Delta for the distance and the
					// receiver direction, then weight the overpressure damage by the SAME shape factor that
					// already steers the throw, so a cylinder's broadside takes more blast injury than its
					// ends (energy-conserving P2 multipole; clamped to a valid [0,1] fraction).
					const FVector Delta = A->GetActorLocation() - DetonationLocation;
					const double  R_m   = Delta.Size() * 0.01;
					const double  Frac  = ComputeOverpressureDamageFraction(
						R_m, EffectiveCharge_kgTNT,
						UE::RealisticExplosions::BlastInjury::Pso_InjuryThreshold_Pa,
						UE::RealisticExplosions::BlastInjury::Pso_Lethal_Pa, BurstGeometry);
					const double  DirFrac = UExplosionMathLibrary::DirectionalDamageFraction(
						Frac, ActiveProfile->Geometry, Delta.GetSafeNormal());
					if (DirFrac > 0.0)
					{
						UGameplayStatics::ApplyDamage(A,
							static_cast<float>(ActiveProfile->BaseBlastDamage * DirFrac), nullptr, Causer, BlastDT);
						Damaged.Add(A);
						++BlastActors;
					}
				}
			}
		}

		if (GEngine && bDrawDebugBlastRadius && MasterDebugEnabled())
		{
			GEngine->AddOnScreenDebugMessage(/*Key=*/ 9, /*Time=*/ 4.0f, FColor::Red,
				FString::Printf(TEXT("RX Damage: blastActors=%d  injuryR=%.1fm  fireballR=%.2fm"),
					BlastActors, InjuryR_m, ComputeThermalInnerRadius_m(EffectiveCharge_kgTNT)));
		}
	}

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

	const double TickStart_s = FPlatformTime::Seconds();   // perf sample timing

	SimTime_s += DeltaTime;

	// advance the shock front. Rankine-Hugoniot: the front travels at
	// Us(Pso(Z(R))), and Pso decays with distance, so the front decelerates as it expands.
	// Drive the held shell's User params from the integrated radius + overpressure ratio.
	{
		const double Z_front   = UExplosionMathLibrary::ScaledDistance(ShockFrontRadius_m, EffectiveCharge_kgTNT);
		const double Pso_front = UExplosionMathLibrary::PeakOverpressure(Z_front, BurstGeometry);
		ShockFrontRadius_m += UExplosionMathLibrary::ShockVelocity(Pso_front) * DeltaTime;
		const double Intensity = FMath::Clamp(Pso_front / UE::RealisticExplosions::Atmosphere::P0_Pa, 0.0, 1.0);

		// debug flag broadcast to every held Niagara system (1 = loud debug appearance).
		const float DebugVal = bDebugVisualization ? 1.0f : 0.0f;

		// drive the shockwave shell.
		if (ActiveShockwave)
		{
			ActiveShockwave->SetVariableFloat(TEXT("Radius_cm"),  static_cast<float>(ShockFrontRadius_m * 100.0));
			ActiveShockwave->SetVariableFloat(TEXT("Intensity"), static_cast<float>(Intensity));
			ActiveShockwave->SetVariableFloat(TEXT("DebugMode"), DebugVal);   //
		}

		// drive the held ground-dust system. Same per-tick User-param push as the shell
		// (Niagara cannot read the MPC in 5.7). The ring spawns at ShockRadius_cm, scaled by
		// Intensity; the buoyancy-proxy column decays with SimTime_norm.
		if (ActiveGroundDust)
		{
			ActiveGroundDust->SetVariableFloat(TEXT("ShockRadius_cm"), static_cast<float>(ShockFrontRadius_m * 100.0));
			ActiveGroundDust->SetVariableFloat(TEXT("Intensity"),      static_cast<float>(Intensity));
			ActiveGroundDust->SetVariableVec3 (TEXT("Origin_World"),   DetonationLocation);
			ActiveGroundDust->SetVariableFloat(TEXT("SimTime_norm"),   static_cast<float>(GetNormalizedBlastTime()));
			ActiveGroundDust->SetVariableFloat(TEXT("DebugMode"),      DebugVal);   //
		}

		// publish blast globals so materials (shell refraction now, scorch in ) can
		// read the live shock front. Refraction strength ~ overpressure -> physically motivated.
		if (ActiveProfile->BlastMPC)
		{
			if (UWorld* World = GetWorld())
			{
				if (UMaterialParameterCollectionInstance* MPCI =
						World->GetParameterCollectionInstance(ActiveProfile->BlastMPC))
				{
					MPCI->SetScalarParameterValue(TEXT("ShockRadius_cm"), static_cast<float>(ShockFrontRadius_m * 100.0));
					MPCI->SetScalarParameterValue(TEXT("Intensity"),      static_cast<float>(Intensity));
					MPCI->SetVectorParameterValue(TEXT("Origin_World"),   DetonationLocation);
				}
			}
		}

		// ground-intersection circle of the shock front (flat on the XY plane at the
		// cached ground Z), color green->red with overpressure intensity. Pure C++ (no Niagara).
		if (bDebugVisualization && MasterDebugEnabled())
		{
			if (UWorld* World = GetWorld())
			{
				const uint8 Rc = (uint8)FMath::Clamp(Intensity * 255.0, 0.0, 255.0);
				const uint8 Gc = (uint8)FMath::Clamp((1.0 - Intensity) * 255.0, 0.0, 255.0);
				const FVector Center(DetonationLocation.X, DetonationLocation.Y, CachedGroundZ_cm);
				DrawDebugCircle(World, Center, static_cast<float>(ShockFrontRadius_m * 100.0), 48,
				                FColor(Rc, Gc, 0), /*bPersistentLines=*/ false, /*LifeTime=*/ -1.0f,
				                /*DepthPriority=*/ 0, /*Thickness=*/ 2.0f,
				                /*YAxis=*/ FVector(1, 0, 0), /*ZAxis=*/ FVector(0, 1, 0),
				                /*bDrawAxis=*/ false);
			}
		}
	}

	// The throw is IMPULSE-based everywhere and frame-rate-independent: Path A2 (GC radial impulse) +
	// Path B (arrival impulses) + the acoustic momentum-flux impulse. The analytical formulas
	// (Pso/Friedlander/Karlos/i+) live in the math library and feed these impulse paths + the acoustic source.
	DispatchStrainField();              // Path A2: scalar strain; breaks GC clusters as wave passes
	DispatchDirectImpulseToOverlaps();  // Path B: arrival-impulse throw for plain rigid bodies

	if (bDrawDebugBlastRadius && MasterDebugEnabled())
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
		// stop the shell emitting; it fades out per its own age curve.
		if (ActiveShockwave)
		{
			ActiveShockwave->Deactivate();
		}
		// likewise stop the ground-dust ring spawning; live particles age out.
		if (ActiveGroundDust)
		{
			ActiveGroundDust->Deactivate();
		}

		// blast window ended: drop this explosion from the Lab registry.
		if (UExplosionLabSubsystem* Lab = UExplosionLabSubsystem::Get(this))
		{
			Lab->UnregisterExplosion(Cast<AExplosionEpicenter>(GetOwner()));
		}
	}

	// push this frame's perf sample to the Lab subsystem (read by the Step-6 monitor).
	if (UExplosionLabSubsystem* Lab = UExplosionLabSubsystem::Get(this))
	{
		FExplosionPerfSample Sample;
		Sample.SolverTickMs     = static_cast<float>((FPlatformTime::Seconds() - TickStart_s) * 1000.0);
		Sample.BreakEvents      = BreakEventsThisFrame;
		Sample.ActiveExplosions = Lab->GetActiveExplosionCount();
		Lab->PushPerfSample(Sample);
	}
	BreakEventsThisFrame = 0;   // reset the per-frame break counter
}

double UExplosionSolverComponent::GetCurrentShockRadius_m() const
{
	// the real integrated Rankine-Hugoniot front (advanced in TickComponent).
	// Debug sphere and the NS_Shockwave shell now share this exact radius.
	return bActive ? ShockFrontRadius_m : 0.0;
}

double UExplosionSolverComponent::GetNormalizedBlastTime() const
{
	// blast progress in [0,1]. Drives the NS_GroundDust buoyancy-proxy column
	// (User.SimTime_norm); reused by the debug HUD and the temporal waveform.
	return MaxBlastDuration_s > 0.0
		? FMath::Clamp(SimTime_s / MaxBlastDuration_s, 0.0, 1.0)
		: 0.0;
}

double UExplosionSolverComponent::ComputePathBImpulseMagnitude(
	double Distance_m, double ChargeMass_kgTNT, double VelocityGain, double TimeFalloff)
{
	// the local peak overpressure sets the push magnitude, so near bodies get
	// driven far harder than far ones. Kinney-Graham Pso(Z), Z = Hopkinson-Cranz scaled distance.
	// Retained as a tested building block (the spatial-only milestone). The LIVE Path B uses the two-impulse
	// model: ComputeRadialPushImpulseStrength outward at arrival, then the capped ComputeRadialSuction-
	// ImpulseStrength inward after T+. (ComputePathBWaveformPressure is the signed waveform, used by tests.)
	const double Z   = UExplosionMathLibrary::ScaledDistance(Distance_m, ChargeMass_kgTNT);
	const double Pso = UExplosionMathLibrary::PeakOverpressure(Z);
	return Pso * VelocityGain * TimeFalloff;
}

double UExplosionSolverComponent::ComputePathBWaveformPressure(
	double Distance_m, double TimeSinceDetonation_s, double ChargeMass_kgTNT,
	EBlastGeometry Geometry, EBlastNegativePhaseModel Model)
{
	// the full per-body blast pressure signature, sampled at this body's own
	// arrival time. INCIDENT wave: the Karlos R1 reflected polynomial is unstable for Z < 2, but the
	// incident branch is well-conditioned (memory project-karlos-r1-reflected-instability).
	if (Distance_m <= 0.0 || ChargeMass_kgTNT <= 0.0)
	{
		return 0.0;
	}

	const double Z   = UExplosionMathLibrary::ScaledDistance(Distance_m, ChargeMass_kgTNT);
	const double Pso = UExplosionMathLibrary::PeakOverpressure(Z, Geometry);
	const double Ta  = UExplosionMathLibrary::TimeOfArrival(Distance_m, ChargeMass_kgTNT, Geometry);
	const double Tau = TimeSinceDetonation_s - Ta;   // time since the front reached this body
	if (Tau < 0.0)
	{
		return 0.0;   // wave has not arrived here yet
	}

	const double Tplus = UExplosionMathLibrary::PositiveDuration(Z, ChargeMass_kgTNT, Geometry);

	if (Model == EBlastNegativePhaseModel::ExtendedFriedlanderTeich)
	{
		// Single smooth curve spans both phases (naturally negative past T+).
		return UExplosionMathLibrary::ExtendedFriedlanderTeich(Tau, Pso, Tplus, Z);
	}

	// Cubic (default): Friedlander positive lobe, then the Granstrom/Rigby cubic suction lobe.
	if (Tau <= Tplus)
	{
		const double b = UExplosionMathLibrary::DecayCoefficient(Z, Geometry, EWaveTarget::Incident);
		return UExplosionMathLibrary::FriedlanderPressure(Tau, Pso, Tplus, b);
	}

	const double TAfter = Tau - Tplus;
	const double Tminus = UExplosionMathLibrary::NegativeDuration(Z, ChargeMass_kgTNT);
	if (TAfter > Tminus)
	{
		return 0.0;   // negative phase complete -> wave has fully passed this body
	}
	const double Pmin = UExplosionMathLibrary::PeakUnderpressure(Z);
	return UExplosionMathLibrary::NegativePhasePressureCubic(TAfter, Pmin, Tminus);
}

double UExplosionSolverComponent::ComputeRadialImpulseStrength(
	double Distance_m, double ChargeMass_kgTNT, EBlastGeometry Geometry, double VelocityGain)
{
	// Diffraction (positive-phase) specific impulse i+(Z) (integral of the Friedlander positive lobe) times
	// VelocityGain, which lumps the exposed-area / coupling factor. Incident wave (well-conditioned). This is
	// the LINEAR part of the outward loading; ComputeRadialPushImpulseStrength adds the quadratic drag term to
	// form the full push, and the live throw applies push minus the capped incident suction.
	if (Distance_m <= 0.0 || ChargeMass_kgTNT <= 0.0)
	{
		return 0.0;
	}
	const double Z     = UExplosionMathLibrary::ScaledDistance(Distance_m, ChargeMass_kgTNT);
	const double Pso   = UExplosionMathLibrary::PeakOverpressure(Z, Geometry);
	const double Tplus = UExplosionMathLibrary::PositiveDuration(Z, ChargeMass_kgTNT, Geometry);
	const double b     = UExplosionMathLibrary::DecayCoefficient(Z, Geometry, EWaveTarget::Incident);
	const double iPlus = UExplosionMathLibrary::PositiveImpulse(Pso, Tplus, b);
	// Impulse-momentum model: a body reaches dv = J/m, with blast impulse J = specific-impulse * effective
	// loaded area; VelocityGain plays the role of that area (x a fixed unit constant). Sources: impulse-momentum
	// theorem; Tyas/Rigby et al. (2019) Experimental Mechanics; UFC 3-340-02.
	return iPlus * VelocityGain;
}

double UExplosionSolverComponent::ComputeRadialPushImpulseStrength(
	double Distance_m, double ChargeMass_kgTNT, EBlastGeometry Geometry, double VelocityGain)
{
	// UFC 3-340-02 total outward object loading = diffraction i+(Z) (LINEAR) + drag i_drag(Z) (dynamic
	// pressure, QUADRATIC), both times VelocityGain. Shared by the Path B outward kick, the GC chunk launch,
	// and the suction cap, so the throw scales identically in/out of the voxel grid and at every charge.
	if (Distance_m <= 0.0 || ChargeMass_kgTNT <= 0.0)
	{
		return 0.0;
	}
	const double Z     = UExplosionMathLibrary::ScaledDistance(Distance_m, ChargeMass_kgTNT);
	const double Pso   = UExplosionMathLibrary::PeakOverpressure(Z, Geometry);
	const double Tplus = UExplosionMathLibrary::PositiveDuration(Z, ChargeMass_kgTNT, Geometry);
	const double b     = UExplosionMathLibrary::DecayCoefficient(Z, Geometry, EWaveTarget::Incident);
	const double iPlus = UExplosionMathLibrary::PositiveImpulse(Pso, Tplus, b);
	const double iDrag = UExplosionMathLibrary::DynamicPressureImpulse(Pso, Tplus, b);
	return (iPlus + iDrag) * VelocityGain;
}

FVector UExplosionSolverComponent::ComputeDirectionalChunkLaunchVelocity(
	const FVector& ChunkWorldPos, const FVector& DetonationLocation, double ChargeMass_kgTNT,
	EBlastGeometry Geometry, double VelocityGain, double ChunkMass_kg, const FChargeGeometry& ChargeShape)
{
	// per-chunk directional launch (cm/s) along THIS chunk's own radial direction, scaled by the
	// energy-conserving charge-shape factor (broadside > end-on for a rod; sphere -> 1). The magnitude is the
	// NET impulse/mass: the drag-inclusive outward push minus the capped incident suction, so a chunk feels
	// the negative phase yet always launches outward (net >= 0.5*push by the suction cap).
	const FVector Delta = ChunkWorldPos - DetonationLocation;
	const FVector Dir   = Delta.GetSafeNormal();
	if (Dir.IsNearlyZero() || ChunkMass_kg <= 0.0)
	{
		return FVector::ZeroVector;
	}
	const double R_m     = Delta.Size() * 0.01;
	const double Push    = ComputeRadialPushImpulseStrength(R_m, ChargeMass_kgTNT, Geometry, VelocityGain);
	const double Suction = ComputeRadialSuctionImpulseStrength(R_m, ChargeMass_kgTNT, Geometry, VelocityGain);
	const double Net     = Push - Suction;   // Suction is capped at 0.5*Push, so Net is in [0.5*Push, Push]
	const double ShapeF  = UExplosionMathLibrary::GetChargeShapeFactor(ChargeShape, Dir);
	return Dir * (Net * ShapeF / ChunkMass_kg);
}

double UExplosionSolverComponent::ComputeRadialSuctionImpulseStrength(
	double Distance_m, double ChargeMass_kgTNT, EBlastGeometry Geometry, double VelocityGain)
{
	// INWARD ("implosion") impulse, applied after the positive phase (Path B) and subtracted from the chunk
	// launch (Path A2). The physical INCIDENT negative-phase specific impulse i-(Z) -- the closed-form integral
	// of the Extended Friedlander suction tail (IncidentNegativeImpulse) -- times VelocityGain, on the SAME
	// incident basis as the push. The raw Rigby NegativeImpulse is reflected-hemispherical (~2.5-3x the
	// incident i+ near the charge -> the suck-in bug) and is deliberately NOT used. i-/i+ rises with Z and
	// exceeds 1 past Z ~ 1.8, so we CAP it at half the outward push: the net throw is always >= 50% outward
	// and never reverses (0.5 = top of the empirical near-field i-/i+ ~ 0.2-0.5 band; also bounds the Teich
	// large-Z tail over-estimate).
	if (Distance_m <= 0.0 || ChargeMass_kgTNT <= 0.0)
	{
		return 0.0;
	}
	const double Z      = UExplosionMathLibrary::ScaledDistance(Distance_m, ChargeMass_kgTNT);
	const double Pso    = UExplosionMathLibrary::PeakOverpressure(Z, Geometry);
	const double Tplus  = UExplosionMathLibrary::PositiveDuration(Z, ChargeMass_kgTNT, Geometry);
	const double iMinus = UExplosionMathLibrary::IncidentNegativeImpulse(Pso, Tplus, Z) * VelocityGain;

	constexpr double MaxSuctionFractionOfPush = 0.5;
	const double Cap = MaxSuctionFractionOfPush
		* ComputeRadialPushImpulseStrength(Distance_m, ChargeMass_kgTNT, Geometry, VelocityGain);
	return FMath::Min(iMinus, Cap);
}

double UExplosionSolverComponent::ComputeChunkLaunchSpeed(
	double Distance_m, double ChargeMass_kgTNT, EBlastGeometry Geometry, double VelocityGain, double ChunkMass_kg)
{
	// impulse-momentum NET launch speed v = (push - capped suction) / m (sphere reference, no shape factor) --
	// the dv a chunk actually receives via ApplyLinearVelocity. See ComputeRadialPushImpulseStrength /
	// ComputeRadialSuctionImpulseStrength for the model + sources.
	if (ChunkMass_kg <= 0.0)
	{
		return 0.0;
	}
	const double Push    = ComputeRadialPushImpulseStrength(Distance_m, ChargeMass_kgTNT, Geometry, VelocityGain);
	const double Suction = ComputeRadialSuctionImpulseStrength(Distance_m, ChargeMass_kgTNT, Geometry, VelocityGain);
	return (Push - Suction) / ChunkMass_kg;
}

double UExplosionSolverComponent::ComputeThermalInnerRadius_m(double ChargeMass_kgTNT)
{
	// Inside the Brode fireball = full thermal exposure (incineration).
	return UExplosionMathLibrary::FireballRadius(ChargeMass_kgTNT);
}

double UExplosionSolverComponent::ComputeThermalOuterRadius_m(double ChargeMass_kgTNT, double OuterFactor)
{
	// Thermal radiative flux ~ 1/R^2 from the fireball; the factor lumps fireball temperature and
	// burn threshold. Paired with DamageFalloff = 2 in the radial-damage call (inverse-square).
	return UExplosionMathLibrary::FireballRadius(ChargeMass_kgTNT) * FMath::Max(OuterFactor, 1.0);
}

double UExplosionSolverComponent::ComputeThermalDamageScale(
	double Distance_m, double InnerRadius_m, double OuterRadius_m, double DamageFalloff)
{
	// EXACT mirror of FRadialDamageParams::GetDamageScale (engine DamageEvents.cpp) so the headless
	// test reproduces the falloff that ApplyRadialDamageWithFalloff applies in the live call.
	const double VInner = FMath::Max(0.0, InnerRadius_m);
	const double VOuter = FMath::Max(OuterRadius_m, VInner);
	const double VDist  = FMath::Max(0.0, Distance_m);
	if (VDist >= VOuter)
	{
		return 0.0;
	}
	if (DamageFalloff == 0.0 || VDist <= VInner)
	{
		return 1.0;
	}
	const double Scale = 1.0 - (VDist - VInner) / (VOuter - VInner);
	return FMath::Pow(Scale, DamageFalloff);
}

double UExplosionSolverComponent::ComputeOverpressureDamageFractionFromPressure(
	double LocalOverpressure_Pa, double PsoThreshold_Pa, double PsoLethal_Pa)
{
	// Blast-injury fraction: overpressure ramped linearly from 0 at the injury threshold to 1 at the
	// lethal overpressure (a defensible simplification of the Bowen & Richmond curves). Takes the
	// local overpressure directly, so it works for the analytical Pso AND the geometry-aware voxel |p|.
	if (PsoLethal_Pa <= PsoThreshold_Pa)
	{
		return (LocalOverpressure_Pa >= PsoLethal_Pa) ? 1.0 : 0.0;
	}
	return FMath::Clamp((LocalOverpressure_Pa - PsoThreshold_Pa) / (PsoLethal_Pa - PsoThreshold_Pa), 0.0, 1.0);
}

double UExplosionSolverComponent::ComputeOverpressureDamageFraction(
	double Distance_m, double ChargeMass_kgTNT, double PsoThreshold_Pa, double PsoLethal_Pa, EBlastGeometry Geometry)
{
	// Free-field analytical: the local geometry-aware Pso(Z) (free-air Kinney-Graham / surface KB) fed into the
	// shared pressure->fraction ramp.
	const double Z   = UExplosionMathLibrary::ScaledDistance(Distance_m, ChargeMass_kgTNT);
	const double Pso = UExplosionMathLibrary::PeakOverpressure(Z, Geometry);
	return ComputeOverpressureDamageFractionFromPressure(Pso, PsoThreshold_Pa, PsoLethal_Pa);
}

double UExplosionSolverComponent::ComputeOverpressureInjuryRadius_m(double ChargeMass_kgTNT, double PsoThreshold_Pa, EBlastGeometry Geometry)
{
	// Largest R where Pso(Z(R)) >= threshold. Pso is monotone decreasing in R, so bisect the crossover.
	if (ChargeMass_kgTNT <= 0.0 || PsoThreshold_Pa <= 0.0)
	{
		return 0.0;
	}
	auto PsoAtR = [ChargeMass_kgTNT, Geometry](double R)
	{
		return UExplosionMathLibrary::PeakOverpressure(UExplosionMathLibrary::ScaledDistance(R, ChargeMass_kgTNT), Geometry);
	};
	double Lo = 0.0;      // Pso(0) = 808 * P0, far above any threshold
	double Hi = 1000.0;   // expand until Pso(Hi) < threshold (far-field Pso is tiny)
	for (int32 i = 0; i < 12 && PsoAtR(Hi) >= PsoThreshold_Pa; ++i)
	{
		Hi *= 2.0;
	}
	for (int32 Iter = 0; Iter < 60; ++Iter)
	{
		const double Mid = 0.5 * (Lo + Hi);
		if (PsoAtR(Mid) >= PsoThreshold_Pa)
		{
			Lo = Mid;
		}
		else
		{
			Hi = Mid;
		}
	}
	return 0.5 * (Lo + Hi);
}

bool UExplosionSolverComponent::IsCrumbleTriggered(double Distance_m, double ChargeMass_kgTNT, double FailureThreshold_Pa, EBlastGeometry Geometry)
{
	// a structure collapses only if the blast is strong enough at its range (geometry-aware Pso).
	const double Z   = UExplosionMathLibrary::ScaledDistance(Distance_m, ChargeMass_kgTNT);
	const double Pso = UExplosionMathLibrary::PeakOverpressure(Z, Geometry);
	return Pso >= FailureThreshold_Pa;
}

void UExplosionSolverComponent::DispatchDirectImpulseToOverlaps()
{
	if (!ActiveProfile)
	{
		return;
	}

	// 's visible-motion fallback, now (Steps 6 + 7) a physically-motivated SPATIO-TEMPORAL
	// blast load: each overlapping body is pushed by the LOCAL Friedlander pressure at its distance
	// and the current sim time -- spatial Pso(Z(R)) falloff AND the positive-then-suction time
	// signature. Works on any UPrimitiveComponent with Simulate Physics ticked. The per-body pressure
	// is 0 before the front arrives and after it passes, so no global linear time taper is needed.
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
	double MaxMagnitude = 0.0;   // strongest (nearest) push this tick, for the diagnostic
	for (const FOverlapResult& Overlap : Overlaps)
	{
		UPrimitiveComponent* Prim = Overlap.GetComponent();
		if (!Prim || !Prim->IsSimulatingPhysics())
		{
			continue;
		}

		// Geometry Collections are launched by a radial blast IMPULSE at crumble time
		// (DispatchStrainField): radial-per-chunk and frame-rate-robust. Skip them here so Path B's
		// per-tick uniform AddForce doesn't also drive the GC bluntly (non-radially) / doubly.
		if (Prim->IsA<UGeometryCollectionComponent>())
		{
			continue;
		}

		// bodies INSIDE the active voxel grid are driven by the geometry-aware
		// acoustic field (shielding / diffraction); Path B is the free-field analytical fallback for
		// bodies OUTSIDE the grid only. Skip in-grid bodies so they aren't double-pushed (and so the
		// free-field straight-line push doesn't override the shielded result).
		if ((AcousticSibling.IsValid() && AcousticSibling->IsActiveAndContains(Prim->GetComponentLocation())) ||
		    (CachedLab.IsValid() && CachedLab->IsPointInActiveAcousticGrid(Prim->GetComponentLocation())))
		{
			continue;
		}

		const FVector Delta = Prim->GetComponentLocation() - DetonationLocation;
		const float Dist_cm = Delta.Size();
		if (Dist_cm < 1.0f)
		{
			continue;  // skip degenerate (co-located) cases
		}

		// fix -- launch each body with TWO one-shot IMPULSES instead of a per-tick force
		// (which is frame-rate-dependent for the sharp Friedlander transient -> the long suction lobe
		// over-integrates and the body gets sucked in). (1) OUTWARD i+(Z) at wave arrival, then
		// (2) INWARD i-(Z) ("implosion") once the positive phase ends. Both are analytical impulses
		// (impulse-momentum, the GC-chunk model), so the result is frame-rate independent; i+ > i-
		// keeps the net throw outward.
		uint8& Stage = BodyImpulseStage.FindOrAdd(Prim, 0);
		if (Stage >= 2)
		{
			continue;   // both impulses already delivered to this body
		}
		const double R_m   = Dist_cm * 0.01;
		const double Z     = UExplosionMathLibrary::ScaledDistance(R_m, EffectiveCharge_kgTNT);
		const double Ta    = UExplosionMathLibrary::TimeOfArrival(R_m, EffectiveCharge_kgTNT, BurstGeometry);
		const double Tplus = UExplosionMathLibrary::PositiveDuration(Z, EffectiveCharge_kgTNT, BurstGeometry);
		const FVector Dir  = Delta / Dist_cm;

		// directional charge shapes: scale the throw by the shape factor along THIS receiver
		// direction (cylinder: side-on > axial; plate: broadside > edge; 1.0 for a sphere). Energy-
		// conserving (the factor's spherical average is 1), so a non-spherical charge redistributes the
		// throw, it does not amplify the total.
		const double ShapeF = UExplosionMathLibrary::GetChargeShapeFactor(ActiveProfile->Geometry, Dir);

		if (Stage == 0 && SimTime_s >= Ta)   // (1) outward push when the front reaches this body
		{
			// UFC 3-340-02 total object loading = diffraction impulse (i+, LINEAR in Pso) + drag impulse
			// (dynamic pressure i_drag = integral p^2/(rho*c^2) dt, QUADRATIC), both scaled by VelocityGain.
			// In-grid bodies reuse this same analytical magnitude (scaled by a voxel shielding factor), so the
			// throw scales with charge identically in and out of the grid.
			const double Sp = ComputeRadialPushImpulseStrength(
				R_m, EffectiveCharge_kgTNT, BurstGeometry, ActiveProfile->VelocityGain) * ShapeF;
			Prim->AddImpulse(Dir * static_cast<float>(Sp), NAME_None, /*bVelChange=*/ false);
			Stage = 1;
			++PushedCount;
			MaxMagnitude = FMath::Max(MaxMagnitude, Sp);
		}
		if (Stage == 1 && SimTime_s >= Ta + Tplus)   // (2) inward suction (implosion) after T+
		{
			const double Sn = ComputeRadialSuctionImpulseStrength(
				R_m, EffectiveCharge_kgTNT, BurstGeometry, ActiveProfile->VelocityGain) * ShapeF;
			Prim->AddImpulse(-Dir * static_cast<float>(Sn), NAME_None, /*bVelChange=*/ false);
			Stage = 2;
		}

		// one-frame line from epicenter to each pushed chunk; red (near, pushed hard) ->
		// green (far). LifeTime -1 = single frame, so these do NOT accumulate -- unlike the per-break
		// DrawDebugString (text), which was removed for crashing the editor at ~80 breaks/GC
		// (see memory project-drawdebugstring-per-break-crash).
		if (bDebugVisualization && MasterDebugEnabled())
		{
			const float T = FMath::Clamp(Dist_cm / SearchRadius_cm, 0.0f, 1.0f);
			DrawDebugLine(World, DetonationLocation, Prim->GetComponentLocation(),
			              FColor((uint8)((1.0f - T) * 255.0f), (uint8)(T * 255.0f), 0),
			              /*bPersistentLines=*/ false, /*LifeTime=*/ -1.0f, /*DepthPriority=*/ 0,
			              /*Thickness=*/ 2.0f);
		}
	}

	if (GEngine && bDrawDebugBlastRadius && MasterDebugEnabled())
	{
		GEngine->AddOnScreenDebugMessage(/*Key=*/ 4, /*Time=*/ 2.0f, FColor::Orange,
			FString::Printf(TEXT("RX Path B (impulse): Found=%d  Launched=%d  MaxImp=%.0f"),
				Overlaps.Num(), PushedCount, MaxMagnitude));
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
	// diagnostic, but no cluster ever broke). CrumbleActiveClusters is the engine's
	// own direct break API and works reliably; we trade per-chunk wave timing for whole-GC
	// arrival-time timing as a simplification. Per-chunk wave-pass timing is a
	// refinement (would subscribe each chunk's cluster handle individually).
	//
	// Pso(R, t) math is still authoritative: it drives the force magnitude in Path B's
	// per-tick AddForce (chunks then fly outward correctly once broken) and the arrival time
	// here. The math layer's 32 unit tests still validate the analytical core.
	const double W   = EffectiveCharge_kgTNT;

	// (DEFERRED PER-CHUNK launch) -- the chunks freed last tick (collected from the break events)
	// are now free particles, so a per-chunk DIRECTIONAL velocity reaches them (a same-tick set misses --
	// Chaos releases the cluster after the field in the shared physics step). Each chunk flies along its
	// own radial direction, scaled by the charge-shape factor (broadside > end-on for a rod; sphere -> 1).
	int32  ChunksLaunched = 0;
	double MaxLaunchSpeed = 0.0;
	for (const FPendingChunkLaunch& Chunk : PendingChunkLaunches)
	{
		UGeometryCollectionComponent* GC = Chunk.GC.Get();
		if (!GC || Chunk.Bone == INDEX_NONE)
		{
			continue;
		}
		// Per-chunk mass for the impulse-momentum launch (v = J / m). Read it from the rest collection
		// (the bone's own Mass attribute) so it is correct for whatever the break index refers to -- a leaf,
		// or a sub-cluster in a multi-level GC. (BreakEvent.Mass also gives the leaf mass for a flat GC.)
		// NOTE: heavy chunks just launch SLOWLY -- they need a higher Profile VelocityGain, not a code fix
		// (e.g. GC_TestPillar at density 2500 kg/m^3 -> ~10-50 kg chunks).
		float ChunkMass = 0.0f; FBox ChunkExtents;
		GC->GetMassAndExtents(Chunk.Bone, ChunkMass, ChunkExtents);
		const FVector V = ComputeDirectionalChunkLaunchVelocity(Chunk.Location, DetonationLocation, W,
			BurstGeometry, ActiveProfile->VelocityGain, ChunkMass, ActiveProfile->Geometry);
		if (!V.IsNearlyZero())
		{
			GC->ApplyLinearVelocity(Chunk.Bone, V);
			++ChunksLaunched;
			MaxLaunchSpeed = FMath::Max(MaxLaunchSpeed, V.Size());
		}
	}
	if (GEngine && bDrawDebugBlastRadius && ChunksLaunched > 0 && MasterDebugEnabled())
	{
		GEngine->AddOnScreenDebugMessage(/*Key=*/ 8, /*Time=*/ 4.0f, FColor::Green,
			FString::Printf(TEXT("RX Step3 (GC throw): launched %d chunks  max|v|=%.0f cm/s"),
				ChunksLaunched, MaxLaunchSpeed));
	}
	PendingChunkLaunches.Reset();

	int32 NewlyCrumbled = 0;
	double LastCrumbleR_m = 0.0;   // distance of the most recent crumble, for the launch-speed readout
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

		const double Ta = UExplosionMathLibrary::TimeOfArrival(R_m, EffectiveCharge_kgTNT, BurstGeometry);

		// crumble only once the wave has ARRIVED (SimTime >= Ta) AND the local overpressure
		// is strong enough to fail the structure. So a weak charge leaves far GCs standing; a big one
		// levels them. (Re-checked cheaply each tick; a sub-threshold GC simply never crumbles.)
		if (SimTime_s >= Ta && IsCrumbleTriggered(R_m, EffectiveCharge_kgTNT, CrumbleOverpressureThreshold_kPa * 1000.0, BurstGeometry))
		{
			GC->CrumbleActiveClusters();

			// the freed chunks are collected per-chunk from the break events (HandleGCBreakEvent)
			// and launched directionally on the NEXT tick (the deferred per-chunk block at the top of this
			// function). Nothing to queue here beyond the crumble itself.

			CrumbledGCs.Add(GC);
			LastCrumbleR_m = R_m;
			++NewlyCrumbled;
		}
	}

	if (GEngine && bDrawDebugBlastRadius && NewlyCrumbled > 0 && MasterDebugEnabled())
	{
		// show the impulse-momentum launch speed for a reference chunk mass so VelocityGain
		// can be tuned to realistic near-field debris speeds (~tens of m/s).
		constexpr double RefChunkMass_kg = 10.0;
		const double LaunchV = ComputeChunkLaunchSpeed(LastCrumbleR_m, W, BurstGeometry,
			ActiveProfile->VelocityGain, RefChunkMass_kg);
		GEngine->AddOnScreenDebugMessage(/*Key=*/ 7, /*Time=*/ 4.0f, FColor::Cyan,
			FString::Printf(TEXT("RX Path A2 (crumble): %d GC(s) at SimT=%.4fs  | launch v(%.0fkg)=%.1f m/s"),
				NewlyCrumbled, SimTime_s, RefChunkMass_kg, LaunchV));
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

	if (NewlySubscribed > 0 && GEngine && bDrawDebugBlastRadius && MasterDebugEnabled())
	{
		GEngine->AddOnScreenDebugMessage(/*Key=*/ 5, /*Time=*/ 5.0f, FColor::Magenta,
			FString::Printf(TEXT("RX subscribed to %d new GeometryCollection(s); total=%d"),
				NewlySubscribed, SubscribedGCs.Num()));
	}
}

void UExplosionSolverComponent::PushLooseDebris()
{
	if (!ActiveProfile)
	{
		return;
	}
	const double W = EffectiveCharge_kgTNT;
	int32 ChunksShoved = 0;
	for (const TObjectPtr<UGeometryCollectionComponent>& GCPtr : SubscribedGCs)
	{
		UGeometryCollectionComponent* GC = GCPtr;
		if (!GC || !GC->GetRestCollection())
		{
			continue;
		}
		const FGeometryCollection* Rest = GC->GetRestCollection()->GetGeometryCollection().Get();
		if (!Rest)
		{
			continue;
		}
		const TManagedArray<TSet<int32>>& Children = Rest->Children;
		const TArray<FTransform3f>& CompXf = GC->GetComponentSpaceTransforms3f();
		const FTransform CompToWorld = GC->GetComponentTransform();
		for (int32 i = 0; i < CompXf.Num(); ++i)
		{
			// LEAF only -- never push a cluster node (an intact GC's active root would be shoved whole).
			if (!Children.IsValidIndex(i) || Children[i].Num() != 0)
			{
				continue;
			}
			const FVector WorldPos = CompToWorld.TransformPosition(FVector(CompXf[i].GetTranslation()));
			float ChunkMass = 0.0f; FBox ChunkExtents;
			GC->GetMassAndExtents(i, ChunkMass, ChunkExtents);
			const FVector V = ComputeDirectionalChunkLaunchVelocity(WorldPos, DetonationLocation, W,
				BurstGeometry, ActiveProfile->VelocityGain, ChunkMass, ActiveProfile->Geometry);
			if (!V.IsNearlyZero())
			{
				// ApplyLinearVelocity sets the particle velocity directly AND wakes it -> works on settled
				// (sleeping) debris. A disabled leaf of an INTACT GC no-ops; the crumble path handles it.
				GC->ApplyLinearVelocity(i, V);
				++ChunksShoved;
			}
		}
	}
	if (ChunksShoved > 0 && GEngine && bDrawDebugBlastRadius && MasterDebugEnabled())
	{
		GEngine->AddOnScreenDebugMessage(/*Key=*/ 9, /*Time=*/ 4.0f, FColor::Orange,
			FString::Printf(TEXT("RX debris re-push: shoved %d loose chunk(s)"), ChunksShoved));
	}
}

void UExplosionSolverComponent::HandleGCBreakEvent(const FChaosBreakEvent& BreakEvent)
{
	++BreakEventsThisFrame;   // counted into the per-frame perf sample

	// collect this freed chunk for its PER-CHUNK directional launch on the next tick
	// (only while the blast is active, so settling debris isn't re-kicked). The break payload gives the
	// bone index + world location; BreakEvent.Velocity is (0,0,0) and BreakEvent.Mass is the CLUSTER mass
	// for crumble breaks, so the launch derives direction geometrically and queries the real chunk mass.
	if (bActive)
	{
		if (UGeometryCollectionComponent* GC = Cast<UGeometryCollectionComponent>(BreakEvent.Component))
		{
			FPendingChunkLaunch& P = PendingChunkLaunches.AddDefaulted_GetRef();
			P.GC       = GC;
			P.Bone     = BreakEvent.Index;
			P.Location = BreakEvent.Location;
		}
	}

	// spawn a one-shot Niagara debris burst at the break point, driven by the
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
				Burst->SetVariableFloat(TEXT("DebugMode"), bDebugVisualization ? 1.0f : 0.0f);   //
			}
		}
	}

	if (GEngine && bDrawPerChunkBreakInfo)
	{
		GEngine->AddOnScreenDebugMessage(/*Key=*/ -1, /*Time=*/ 3.0f, FColor::Purple,
			FString::Printf(TEXT("RX BREAK: bone %d  mass=%.1f kg  |v|=%.1f cm/s"),
				BreakEvent.Index, BreakEvent.Mass, BreakEvent.Velocity.Size()));
	}
	// note: a per-break DrawDebugString was removed -- one persistent text component per
	// chunk (~80 per GC, x several seconds, x re-detonations) overwhelms the debug-text renderer and
	// crashes the editor. Per-chunk physics is instead inspected via the aggregate shock-front circle
	// (TickComponent) plus the existing on-screen Path-A/B summary counts.
}

