// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Field/FieldSystemComponent.h"
#include "ExplosionTypes.h"
#include "ExplosionSolverComponent.generated.h"

class UExplosionProfile;
class UBlastFieldNode_Friedlander;
class UBlastFieldNode_Strain;
class UGeometryCollectionComponent;
class UNiagaraComponent;
struct FChaosBreakEvent;

/**
 * Per-explosion solver. Inherits UFieldSystemComponent so it can call the protected
 * DispatchFieldCommand (see FieldSystemComponent.h:288). On Detonate() it captures the profile
 * state, enables tick, and each tick dispatches a transient FFieldSystemCommand into the Chaos
 * solver via the Friedlander field node (Step 6).
 *
 * As of Step 6 the tick runs TWO dispatch paths:
 *   Path A -- Field System: the UBlastFieldNode_Friedlander UObject (held persistently) updates
 *             its params each tick and produces a fresh native FFieldNode<FVector> that computes
 *             Pso(R, t) per Chaos sample point. This is the architecturally correct path and
 *             will drive Geometry Collection chunks at Step 8. Currently invisible on plain
 *             UStaticMeshComponent rigid bodies in our 5.7 setup.
 *   Path B -- Direct AddForce on overlapping primitives: keeps Step 5's visible smoke-test path
 *             alive on plain rigid bodies until Step 8 validates Path A against a GC. Step 8
 *             can then decide whether to remove Path B or keep it as a non-GC fallback.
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

	/**
	 * Phase 2 Step 5c -- normalized blast progress in [0,1] = SimTime_s / MaxBlastDuration_s
	 * (clamped; returns 0 when the duration is non-positive). Pushed to NS_GroundDust as
	 * User.SimTime_norm to decay the buoyancy-proxy column; reused by the Step 5d debug HUD and the
	 * Step 7 temporal waveform.
	 */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Solver")
	double GetNormalizedBlastTime() const;

	/**
	 * Phase 2 Step 6 -- Path B per-body impulse magnitude from the LOCAL peak overpressure:
	 * PeakOverpressure(ScaledDistance(R, W)) * VelocityGain * TimeFalloff. Static + pure so the
	 * monotonic-falloff automation test exercises the exact production expression (PIE visual
	 * verification is unavailable while the editor GPU-crashes). Force scaled by VelocityGain.
	 */
	static double ComputePathBImpulseMagnitude(double Distance_m, double ChargeMass_kgTNT,
	                                           double VelocityGain, double TimeFalloff);

	// ===== Solver settings =====

	/** Active duration of the placeholder dispatch (seconds). After this, bActive flips false. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver Settings", meta = (Units = "s", ClampMin = "0.0"))
	double MaxBlastDuration_s = 0.5;

	/** Draw a debug sphere around the active blast region. Useful for the Step 5 smoke test. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver Settings")
	bool bDrawDebugBlastRadius = true;

	/**
	 * Phase 2 Step 5d -- master debug visualization toggle (separate from bDrawDebugBlastRadius).
	 * When true: C++ draws per-chunk force lines, per-break text (mass/R/Pso/Ta) and the shock-front
	 * ground circle, AND a DebugMode=1 User param is pushed to every Niagara system so the VFX switch
	 * to a loud debug appearance (bright colors, large particles). The DrawDebug primitives are pure
	 * C++, so they keep working even with the Niagara assets removed.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver Settings")
	bool bDebugVisualization = false;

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

	/**
	 * Phase 2 Step 3 -- integrated Rankine-Hugoniot shock-front radius (meters). Advances each
	 * tick at ShockVelocity(PeakOverpressure(Z(R))), so the front decelerates as it expands.
	 * Drives the NS_Shockwave shell (User.Radius_cm) and the debug sphere.
	 */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Solver State", Transient)
	double ShockFrontRadius_m = 0.0;

protected:
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	/**
	 * Path A -- builds an FBlastFieldGraph_Friedlander native node from the persistent UObject and
	 * dispatches it with Field_LinearForce. Computes Pso(R, t) per Chaos sample point. Will drive
	 * Geometry Collection chunks at Step 8.
	 */
	void DispatchFriedlanderField();

	/**
	 * Path A2 (Step 7) -- builds an FBlastFieldGraph_Strain scalar node and dispatches it with
	 * Field_ExternalClusterStrain. The solver applies MAX(current, dispatched) to each clustered
	 * particle's external strain; when accumulated strain exceeds the cluster's DamageThreshold,
	 * Chaos breaks the cluster. Gating by SimTime >= Ta(R) gives "chunks break as wave passes".
	 */
	void DispatchStrainField();

	/**
	 * Path B -- sphere-overlap query on simulating primitives within SearchRadius_cm, then
	 * Prim->AddForce(...) on each. Step 5 fallback that produces visible motion on plain rigid
	 * bodies. Will be re-evaluated at Step 8 once Path A is verified against a GC.
	 */
	void DispatchDirectImpulseToOverlaps();

	/**
	 * Step 7 -- 20 m sphere overlap looking for UGeometryCollectionComponent. For each found,
	 * calls SetNotifyBreaks(true) and binds OnChaosBreakEvent -> HandleGCBreakEvent. Tracks bound
	 * components in SubscribedGCs to avoid double-binding across multiple detonations.
	 */
	void SubscribeToNearbyGCs();

	/**
	 * Step 7 -- fires when any subscribed Geometry Collection reports a chunk break. Step 7 just
	 * logs the event payload; Phase 2 will replace this body with a Niagara debris spawn using
	 * BreakEvent.Location / Velocity / Mass.
	 */
	UFUNCTION()
	void HandleGCBreakEvent(const FChaosBreakEvent& BreakEvent);

private:
	UPROPERTY(Transient)
	bool bActive = false;

	/**
	 * Persistent UObject that carries Friedlander parameters. Allocated lazily on first Detonate
	 * and reused across all subsequent ticks/blasts -- the underlying UFieldNodeBase IS a UObject,
	 * so re-creating it per tick would churn the GC. Each tick we update its UPROPERTYs in place
	 * and call NewEvaluationGraph() to produce a fresh native graph the FFieldSystemCommand owns.
	 */
	UPROPERTY(Transient)
	TObjectPtr<UBlastFieldNode_Friedlander> FriedlanderNode;

	/** Step 7 companion to FriedlanderNode -- same lifetime pattern, scalar strain field instead. */
	UPROPERTY(Transient)
	TObjectPtr<UBlastFieldNode_Strain> StrainNode;

	/**
	 * Phase 2 Step 3 -- the spawned shockwave shell Niagara component, held (bAutoDestroy=false)
	 * so we can push User.Radius_cm / User.Intensity each tick. Re-spawned per Detonate and
	 * Deactivate()d at blast end. Null when the profile has no ShockwaveSystem.
	 */
	UPROPERTY(Transient)
	TObjectPtr<UNiagaraComponent> ActiveShockwave;

	/**
	 * Phase 2 Step 5c -- held ground-dust Niagara component. Spawned per Detonate (bAutoDestroy=
	 * false) and fed User.ShockRadius_cm / User.Intensity / User.Origin_World / User.SimTime_norm
	 * each tick so the dust ring tracks the live shock front. Niagara cannot read the MPC in 5.7
	 * (the MPC data interface is write-only), so the values are pushed as User params -- the same
	 * pattern as ActiveShockwave above. Null when the profile has no DustSystem.
	 */
	UPROPERTY(Transient)
	TObjectPtr<UNiagaraComponent> ActiveGroundDust;

	/**
	 * Phase 2 Step 5d -- ground-plane Z (cm) under the epicenter, captured once per Detonate by a
	 * downward line trace, so the debug shock-front circle sits on the ground for an above-ground
	 * burst. Plain member (debug-only; not reflected).
	 */
	double CachedGroundZ_cm = 0.0;

	/**
	 * Step 7 -- GeometryCollection components whose OnChaosBreakEvent we've already bound to.
	 * Lets SubscribeToNearbyGCs() be idempotent across re-detonations.
	 */
	UPROPERTY(Transient)
	TSet<TObjectPtr<UGeometryCollectionComponent>> SubscribedGCs;

	/**
	 * Step 8c -- GCs we've already called CrumbleActiveClusters on this detonation. Wave-timed
	 * dispatch in DispatchStrainField uses this to ensure each GC crumbles EXACTLY ONCE at its
	 * Friedlander arrival time Ta(R, Pso), not every tick afterwards. Reset at each new Detonate.
	 */
	UPROPERTY(Transient)
	TSet<TObjectPtr<UGeometryCollectionComponent>> CrumbledGCs;
};
