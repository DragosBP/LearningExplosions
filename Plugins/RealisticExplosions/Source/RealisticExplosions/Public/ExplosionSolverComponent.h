// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Field/FieldSystemComponent.h"
#include "ExplosionTypes.h"
#include "ExplosionSolverComponent.generated.h"

class UExplosionProfile;
class UGeometryCollectionComponent;
class UNiagaraComponent;
class UExplosionAcousticSolverComponent;
class UExplosionLabSubsystem;
struct FChaosBreakEvent;

/**
 * Per-explosion solver. Inherits UFieldSystemComponent so it can still call the protected
 * DispatchFieldCommand. On Detonate() it captures the profile state, enables tick, and each tick
 * drives the blast via IMPULSE-based paths (frame-rate-independent).
 *
 * The analytical formulas (Pso/Friedlander/Karlos/i+) live in the math library and feed the impulse
 * paths + the acoustic source. Active paths each tick:
 *   Path A2 (DispatchStrainField) -- arrival-timed GC cluster crumble + radial-impulse throw.
 *   Path B (DispatchDirectImpulseToOverlaps) -- arrival impulses on plain rigid bodies OUTSIDE the
 *           voxel grid (in-grid bodies are deferred to the sibling acoustic solver's momentum-flux
 *           impulse). GCs are skipped here (Path A2 owns them).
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
	 * normalized blast progress in [0,1] = SimTime_s / MaxBlastDuration_s
	 * (clamped; returns 0 when the duration is non-positive). Pushed to NS_GroundDust as
	 * User.SimTime_norm to decay the buoyancy-proxy column; reused by the debug HUD and the
	 * temporal waveform.
	 */
	UFUNCTION(BlueprintPure, Category = "Realistic Explosions|Solver")
	double GetNormalizedBlastTime() const;

	/**
	 * Path B per-body impulse magnitude from the LOCAL peak overpressure:
	 * PeakOverpressure(ScaledDistance(R, W)) * VelocityGain * TimeFalloff. Static + pure so the
	 * monotonic-falloff automation test exercises the exact production expression (PIE visual
	 * verification is unavailable while the editor GPU-crashes). Force scaled by VelocityGain.
	 */
	static double ComputePathBImpulseMagnitude(double Distance_m, double ChargeMass_kgTNT,
	                                           double VelocityGain, double TimeFalloff);

	/**
	 * signed Path B blast pressure (Pa) at distance R and sim time t for charge W:
	 * the modified Friedlander positive lobe on arrival, then the selected negative-phase model
	 * (Cubic default / ExtendedFriedlanderTeich). Positive = outward push, negative = inward suction;
	 * 0 before the front arrives and after the wave has passed. Static + pure. This is what the live
	 * Path B uses; ComputePathBImpulseMagnitude above is the retained spatial-only milestone.
	 */
	static double ComputePathBWaveformPressure(double Distance_m, double TimeSinceDetonation_s,
	                                           double ChargeMass_kgTNT, EBlastGeometry Geometry,
	                                           EBlastNegativePhaseModel Model);

	/**
	 * radial launch impulse magnitude (N.s, scaled by VelocityGain) applied to a
	 * crumbled Geometry Collection's chunks: the analytical positive-phase specific impulse i+(Z)
	 * (area under the Friedlander positive lobe) times VelocityGain, which lumps the exposed-area /
	 * coupling factor (calibrated in ). Static + pure for testing. Incident wave.
	 */
	static double ComputeRadialImpulseStrength(double Distance_m, double ChargeMass_kgTNT,
	                                           EBlastGeometry Geometry, double VelocityGain);

	/**
	 * total OUTWARD (push) specific-impulse magnitude (scaled by VelocityGain) for a body/chunk at range R:
	 * the UFC 3-340-02 total object loading = diffraction i+(Z) (PositiveImpulse) + drag i_drag(Z)
	 * (DynamicPressureImpulse). Shared by the Path B outward kick, the GC chunk launch, and the suction cap,
	 * so the throw is consistent across the grid boundary and at every charge. Static + pure. Incident wave.
	 */
	static double ComputeRadialPushImpulseStrength(double Distance_m, double ChargeMass_kgTNT,
	                                               EBlastGeometry Geometry, double VelocityGain);

	/**
	 * impulse-momentum NET launch SPEED (m/s) of a crumbled chunk (sphere reference, no shape factor):
	 *   v = (ComputeRadialPushImpulseStrength - ComputeRadialSuctionImpulseStrength) / ChunkMass.
	 * i.e. the drag-inclusive outward push minus the capped incident suction -- the dv a chunk actually
	 * receives (ApplyLinearVelocity is mass-scaled). Impulse-momentum theorem (J = m*v); VelocityGain plays
	 * the role of the effective loaded area. Sources: Tyas/Rigby et al. (2019) Experimental Mechanics;
	 * UFC 3-340-02. Returns 0 for non-positive mass.
	 */
	static double ComputeChunkLaunchSpeed(double Distance_m, double ChargeMass_kgTNT,
	                                      EBlastGeometry Geometry, double VelocityGain, double ChunkMass_kg);

	/**
	 * DIRECTIONAL per-chunk launch velocity (cm/s) for a crumbled GC fragment: the chunk flies along its OWN
	 * radial direction Dir = normalize(ChunkWorldPos - DetonationLocation), with the impulse-momentum magnitude
	 * (ComputeRadialPushImpulseStrength - ComputeRadialSuctionImpulseStrength)/ChunkMass scaled by the SAME
	 * energy-conserving charge-shape factor used by the rigid-body throw + damage. So a chunk feels the full
	 * drag-inclusive push minus the capped incident suction (net is always >= 0.5*push -> it always launches
	 * outward). Broadside chunks outrun end-on chunks for a rod; sphere -> factor 1. Returns ZeroVector for a
	 * degenerate direction / non-positive mass. See AD-23 / formula (R).
	 */
	static FVector ComputeDirectionalChunkLaunchVelocity(const FVector& ChunkWorldPos,
		const FVector& DetonationLocation, double ChargeMass_kgTNT, EBlastGeometry Geometry,
		double VelocityGain, double ChunkMass_kg, const FChargeGeometry& ChargeShape);

	/**
	 * inward (suction / "implosion") specific-impulse magnitude, applied INWARD once the positive phase ends
	 * (Path B) and subtracted from the chunk launch (Path A2). The physical INCIDENT negative impulse
	 * IncidentNegativeImpulse(Pso, T+, Z) * VelocityGain (closed-form Teich-tail integral, same basis as the
	 * push), CAPPED at MaxSuctionFractionOfPush (0.5) of ComputeRadialPushImpulseStrength so the net throw is
	 * always >= 50% outward and never reverses. The raw Rigby NegativeImpulse is reflected-hemispherical
	 * (~2.5-3x the incident i+) and is NOT used here. Static + pure.
	 */
	static double ComputeRadialSuctionImpulseStrength(double Distance_m, double ChargeMass_kgTNT,
	                                                  EBlastGeometry Geometry, double VelocityGain);

	// ===== damage model (pure, static, headless-testable) =====

	/** Thermal full-damage radius (m) = Brode fireball radius (inside the fireball = full burn). */
	static double ComputeThermalInnerRadius_m(double ChargeMass_kgTNT);

	/** Thermal outer (zero-damage) radius (m) = fireball radius * OuterFactor. */
	static double ComputeThermalOuterRadius_m(double ChargeMass_kgTNT, double OuterFactor);

	/**
	 * Radial damage scale in [0,1] -- EXACT mirror of FRadialDamageParams::GetDamageScale (engine
	 * DamageEvents.cpp): 1 at/inside InnerRadius, 0 at/beyond OuterRadius, pow(1-(R-in)/(out-in),
	 * Falloff) in the band. Lets the headless test reproduce what ApplyRadialDamageWithFalloff does.
	 */
	static double ComputeThermalDamageScale(double Distance_m, double InnerRadius_m,
	                                        double OuterRadius_m, double DamageFalloff);

	/**
	 * Overpressure blast-injury fraction in [0,1]: a local overpressure ramped linearly from 0 at
	 * PsoThreshold to 1 at PsoLethal (Bowen & Richmond). feeds the geometry-aware
	 * voxel peak |p| here so shielded actors take less damage.
	 */
	static double ComputeOverpressureDamageFractionFromPressure(double LocalOverpressure_Pa,
	                                                            double PsoThreshold_Pa, double PsoLethal_Pa);

	/**
	 * Overpressure blast-injury fraction in [0,1]: the local Kinney-Graham Pso(Z) ramped linearly
	 * from 0 at PsoThreshold to 1 at PsoLethal (free-field; delegates to ...FromPressure).
	 */
	static double ComputeOverpressureDamageFraction(double Distance_m, double ChargeMass_kgTNT,
	                                                double PsoThreshold_Pa, double PsoLethal_Pa,
	                                                EBlastGeometry Geometry = EBlastGeometry::FreeAir);

	/** Largest R (m) where Pso(Z(R)) >= PsoThreshold -- the overpressure injury radius (bisection). */
	static double ComputeOverpressureInjuryRadius_m(double ChargeMass_kgTNT, double PsoThreshold_Pa,
	                                                EBlastGeometry Geometry = EBlastGeometry::FreeAir);

	/**
	 * crumble gate predicate: true when the local peak overpressure at distance R
	 * reaches the structural failure threshold, i.e. PeakOverpressure(ScaledDistance(R,W)) >= Pa.
	 * So a structure only collapses if the blast is strong enough at its range.
	 */
	static bool IsCrumbleTriggered(double Distance_m, double ChargeMass_kgTNT, double FailureThreshold_Pa,
	                               EBlastGeometry Geometry = EBlastGeometry::FreeAir);

	// ===== Solver settings =====

	/** Active dispatch window (seconds); after this, bActive flips false. Set by the owning
	 *  ExplosionEpicenter's Blast Duration at Detonate; this value is the standalone fallback. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver Settings|Advanced", meta = (Units = "s", ClampMin = "0.0"))
	double MaxBlastDuration_s = 0.5;

	/** Draw a debug sphere around the active blast region. Useful for the smoke test. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver Settings|Debug")
	bool bDrawDebugBlastRadius = true;

	/**
	 * Print a per-chunk on-screen message on every Geometry Collection break (bone index / mass /
	 * speed). OFF by default -- a fractured GC breaks into ~80 pieces, which floods the screen.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver Settings|Debug")
	bool bDrawPerChunkBreakInfo = false;

	/**
	 * a Geometry Collection only crumbles if the LOCAL peak overpressure exceeds
	 * this failure threshold (kPa). Masonry fails ~20-70 kPa; default 30. So a weak charge leaves
	 * far structures standing and a big charge levels them -- collapse extent scales with charge.
	 * This is really a structural property; per-target metadata is a + refinement, so it
	 * lives on the solver for now.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver Settings|Tuning", meta = (ClampMin = "0.0"))
	double CrumbleOverpressureThreshold_kPa = 30.0;

	/**
	 * when true, a detonation also shoves ALREADY-loose Geometry Collection debris
	 * (chunks freed by a PRIOR blast) outward, so a later explosion scatters existing rubble. Fresh
	 * crumbles from this blast are unaffected (they use the per-chunk break path).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver Settings|Tuning")
	bool bPushLooseDebris = true;

	/**
	 * master debug visualization toggle (separate from bDrawDebugBlastRadius).
	 * When true: C++ draws per-chunk force lines, per-break text (mass/R/Pso/Ta) and the shock-front
	 * ground circle, AND a DebugMode=1 User param is pushed to every Niagara system so the VFX switch
	 * to a loud debug appearance (bright colors, large particles). The DrawDebug primitives are pure
	 * C++, so they keep working even with the Niagara assets removed.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver Settings|Debug")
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

	/** Chaos break events handled THIS frame (read + zeroed by the perf sample). */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Solver State", Transient)
	int32 BreakEventsThisFrame = 0;

	/**
	 * integrated Rankine-Hugoniot shock-front radius (meters). Advances each
	 * tick at ShockVelocity(PeakOverpressure(Z(R))), so the front decelerates as it expands.
	 * Drives the NS_Shockwave shell (User.Radius_cm) and the debug sphere.
	 */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Solver State", Transient)
	double ShockFrontRadius_m = 0.0;

protected:
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	/**
	 * Path A2 -- wave-arrival-timed cluster crumbling + fragment launch. For each nearby Geometry
	 * Collection, once SimTime crosses the analytical arrival time Ta(R), calls CrumbleActiveClusters()
	 * to break it and AddRadialImpulse() to throw the freed chunks. NOTE: despite the legacy
	 * name, this uses NO strain field -- Field_ExternalClusterStrain was a verified dead end on UE 5.7
	 * Linux Chaos (see the body comment / memory project-field-strain-dispatch-dead-end).
	 */
	void DispatchStrainField();

	/**
	 * Path B -- sphere-overlap query on simulating primitives within SearchRadius_cm, then two
	 * arrival IMPULSES per body (outward i+ at Ta, inward 0.4 i+ after T+), scaled by the charge-shape
	 * factor. Frame-rate-independent. Handles plain rigid bodies OUTSIDE the voxel grid; skips GCs
	 * (Path A2) and in-grid bodies (deferred to the acoustic solver).
	 */
	void DispatchDirectImpulseToOverlaps();

	/**
	 * 20 m sphere overlap looking for UGeometryCollectionComponent. For each found,
	 * calls SetNotifyBreaks(true) and binds OnChaosBreakEvent -> HandleGCBreakEvent. Tracks bound
	 * components in SubscribedGCs to avoid double-binding across multiple detonations.
	 */
	void SubscribeToNearbyGCs();

	/**
	 * shove ALREADY-freed GC chunks (debris from a prior blast) outward from the
	 * detonation. Iterates each subscribed GC's LEAF transforms (cluster nodes skipped) and applies a
	 * directional ApplyLinearVelocity, which wakes settled chunks. Called once in Detonate.
	 */
	void PushLooseDebris();

	/**
	 * fires when any subscribed Geometry Collection reports a chunk break. just
	 * logs the event payload; will replace this body with a Niagara debris spawn using
	 * BreakEvent.Location / Velocity / Mass.
	 */
	UFUNCTION()
	void HandleGCBreakEvent(const FChaosBreakEvent& BreakEvent);

private:
	UPROPERTY(Transient)
	bool bActive = false;

	/** sibling acoustic solver (if present); Path B defers in-grid bodies to it. */
	TWeakObjectPtr<UExplosionAcousticSolverComponent> AcousticSibling;

	// the Lab subsystem (cached at Detonate); Path B asks it whether a body sits inside
	// ANY active acoustic grid (this epicenter's OR a shared cluster lead's) and defers it if so.
	TWeakObjectPtr<UExplosionLabSubsystem> CachedLab;


	/**
	 * the spawned shockwave shell Niagara component, held (bAutoDestroy=false)
	 * so we can push User.Radius_cm / User.Intensity each tick. Re-spawned per Detonate and
	 * Deactivate()d at blast end. Null when the profile has no ShockwaveSystem.
	 */
	UPROPERTY(Transient)
	TObjectPtr<UNiagaraComponent> ActiveShockwave;

	/**
	 * held ground-dust Niagara component. Spawned per Detonate (bAutoDestroy=
	 * false) and fed User.ShockRadius_cm / User.Intensity / User.Origin_World / User.SimTime_norm
	 * each tick so the dust ring tracks the live shock front. Niagara cannot read the MPC in 5.7
	 * (the MPC data interface is write-only), so the values are pushed as User params -- the same
	 * pattern as ActiveShockwave above. Null when the profile has no DustSystem.
	 */
	UPROPERTY(Transient)
	TObjectPtr<UNiagaraComponent> ActiveGroundDust;

	/**
	 * ground-plane Z (cm) under the epicenter, captured once per Detonate by a
	 * downward line trace, so the debug shock-front circle sits on the ground for an above-ground
	 * burst. Plain member (debug-only; not reflected).
	 */
	double CachedGroundZ_cm = 0.0;

	/**
	 * GeometryCollection components whose OnChaosBreakEvent we've already bound to.
	 * Lets SubscribeToNearbyGCs() be idempotent across re-detonations.
	 */
	UPROPERTY(Transient)
	TSet<TObjectPtr<UGeometryCollectionComponent>> SubscribedGCs;

	/**
	 * GCs we've already called CrumbleActiveClusters on this detonation. Wave-timed
	 * dispatch in DispatchStrainField uses this to ensure each GC crumbles EXACTLY ONCE at its
	 * Friedlander arrival time Ta(R, Pso), not every tick afterwards. Reset at each new Detonate.
	 */
	UPROPERTY(Transient)
	TSet<TObjectPtr<UGeometryCollectionComponent>> CrumbledGCs;

	/**
	 * fix -- per-body Path B impulse stage: 0 = none, 1 = outward push applied, 2 = inward
	 * suction also applied. Each rigid body gets ONE outward impulse at wave arrival and ONE inward
	 * (implosion) impulse at arrival + T+ -- frame-rate-independent (impulse-momentum, not a per-tick
	 * force). Reset at each new Detonate.
	 */
	TMap<TWeakObjectPtr<UPrimitiveComponent>, uint8> BodyImpulseStage;

	/**
	 * chunks freed by CrumbleActiveClusters (collected from the break events), awaiting
	 * their PER-CHUNK directional launch on the NEXT tick. Deferred one tick for the same reason as the
	 * old whole-GC impulse (Chaos releases the cluster after the field in the shared physics step). The
	 * TWeakObjectPtr means no UPROPERTY is needed; a GC destroyed in between is skipped. Reset per Detonate.
	 */
	struct FPendingChunkLaunch
	{
		TWeakObjectPtr<UGeometryCollectionComponent> GC;
		int32   Bone     = INDEX_NONE;
		FVector Location = FVector::ZeroVector;   // world, captured at break (one-tick drift negligible)
	};
	TArray<FPendingChunkLaunch> PendingChunkLaunches;
};
