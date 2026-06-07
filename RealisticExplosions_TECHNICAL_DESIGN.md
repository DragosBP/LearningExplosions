# RealisticExplosions -- Technical Design Document

ASCII-only. Last updated 2026-06-07 (Phase 2, through Step 7b + StrainGain cleanup).

PRIMARY GOAL: a real-time explosion system/simulation for Unreal Engine 5.7 that is as
PHYSICALLY REALISTIC as practical -- every visible behaviour (blast wave, fragment throw,
fireball, dust, structural break timing) is driven by published blast-physics formulas with
traceable sources, not by hand-animated "stage prop" effects. Accuracy and validation are
prioritised over spectacle (this is a thesis deliverable). The engine is a Linux UE 5.7.4
source build at /home/dragos/UnrealEngine.


================================================================================
1. SYSTEM DESIGN OVERVIEW
================================================================================

The plugin is built in three layers, deliberately separated so the physics can be unit-tested
in isolation and reused independently of any scene:

  LAYER 1 -- Analytical math (stateless, pure, thread-safe)
     UExplosionMathLibrary : UBlueprintFunctionLibrary
     ~19 static double-precision functions implementing the blast equations. No globals, no
     allocation, no engine side effects. Validated by 41 headless automation tests.

  LAYER 2 -- Per-explosion solver (stateful, ticking)
     UExplosionSolverComponent : UFieldSystemComponent
     Holds one detonation's live state (sim time, integrated shock-front radius, charge mass,
     geometry), advances it each tick, and drives all consumers (Chaos, Niagara, materials,
     debug draws) from that single source of truth.

  LAYER 3 -- Authoring + scene glue (data + placeable actor)
     UExplosionProfile : UDataAsset       -- the reusable "recipe" for one explosive charge
     AExplosionEpicenter : AActor         -- placeable detonation point owning a solver

Data flow for a single detonation:

  AExplosionEpicenter.Detonate()
     -> DetectBurstGeometry()  (downward line trace -> FreeAir / Surface)
     -> UExplosionSolverComponent.Detonate(Profile, WorldLocation, Geometry)
          - EffectiveCharge_kgTNT = Profile.GetEffectiveTNTMass_kg()  [* 1.8 if Surface]
          - ShockFrontRadius_m    = FireballRadius(W)   (front detaches from the fireball)
          - spawns held Niagara: NS_Shockwave, NS_GroundDust; one-shot NS_Fireball
          - caches ground Z (line trace) for the debug circle
          - enables tick
     -> TickComponent(dt) each frame while active:
          - SimTime_s += dt
          - integrate shock front: R += ShockVelocity(Pso(Z(R))) * dt
          - publish MPC_BlastGlobals (ShockRadius_cm, Intensity, Origin_World) for materials
          - push Niagara User params (Radius_cm, Intensity, SimTime_norm, DebugMode, ...)
          - Path A   : dispatch Friedlander Field_LinearForce (Chaos field)
          - Path A2  : per-GC, when SimTime >= ArrivalTime(R), CrumbleActiveClusters()
                       + AddRadialImpulse() to launch the freed chunks
          - Path B   : overlap query -> AddForce(signed Friedlander pressure) on plain rigid bodies
          - debug draws (shock sphere, ground circle, per-chunk force lines) if enabled
          - at SimTime_s >= MaxBlastDuration_s: deactivate held Niagara, stop ticking

Functionalities IMPLEMENTED so far:
  - Analytical blast wave: peak overpressure, positive/negative phase waveform, arrival time,
    shock-front propagation (decelerating Rankine-Hugoniot front).
  - Geometry Collection break timed by analytical wave arrival (CrumbleActiveClusters at Ta).
  - Fragment throw via radial blast impulse scaled by the analytical positive impulse.
  - Direct radial force on plain rigid bodies (spatio-temporal Friedlander load).
  - Visual effects driven by live physics: shockwave shell (integrated front radius),
    Brode fireball (charge-scaled), physics-driven ground dust ring (tracks the front),
    debris bursts on chunk break, material refraction via MPC.
  - Debug visualization mode (C++ primitives + Niagara debug appearance).
  - Surface vs free-air burst auto-detection (height-of-burst line trace).

Functionalities PLANNED:
  - Thermal/radial damage to actors (Step 8).
  - Multi-Geometry-Collection showcase (long fractured wall, Step 9).
  - Per-cluster wave-arrival crumble timing (Step 10, droppable).
  - Calibration against Rigby 2014 arena data (Step 11).
  - Kingery-Bulmash near-field reflected fix (Step 12).
  - Voxel acoustic hybrid solver + confined/bunker scenes (Phase 3).
  - UMG parameter inspector, runtime subsystem, editor module, directional charge shapes (Phase 4).
  - Fragmentation, GPU voxel, modular destructible building, audio/camera/networking (Phase 5).


================================================================================
2. PROJECT STRUCTURE
================================================================================

Plugin root: Plugins/RealisticExplosions/

  RealisticExplosions.uplugin            -- declares the plugin; enables the Niagara plugin dep
  Source/RealisticExplosions/
    RealisticExplosions.Build.cs          -- module dependency list (see section 6)
    Public/
      ExplosionTypes.h                    -- constants, enums, structs (no logic)
      ExplosionMathLibrary.h              -- the analytical math API (Layer 1)
      ExplosionProfile.h                  -- UExplosionProfile data asset (Layer 3)
      ExplosionSolverComponent.h          -- the solver component (Layer 2)
      ExplosionEpicenter.h                -- placeable detonation actor (Layer 3)
      RealisticExplosions.h               -- module interface
      Field/BlastFieldNode_Friedlander.h  -- Chaos field node UObject (Path A)
    Private/
      ExplosionMathLibrary.cpp            -- all formula implementations
      ExplosionProfile.cpp                -- GetEffectiveTNTMass_kg
      ExplosionSolverComponent.cpp        -- solver tick + dispatch paths
      ExplosionEpicenter.cpp              -- detonate + burst-geometry detection
      RealisticExplosions.cpp             -- IMPLEMENT_MODULE
      Field/BlastFieldNode_Friedlander.cpp-- native FFieldNode<FVector> (physics thread)
      Tests/ExplosionMathLibraryTests.cpp -- 41 automation tests
  Content/
    Profiles/DA_TNT_1kg                   -- the calibrated 1 kg TNT profile
    Meshes/GC_TestPillar                  -- fractured pillar Geometry Collection
    VFX/
      NS_Shockwave        -- expanding shock shell (mesh sphere, MPC/User-param driven)
      NS_Fireball         -- Brode fireball (one-shot, charge-sized)
      NS_GroundDust       -- physics-driven ground dust ring + buoyant column (Step 5c)
      NS_Debris           -- per-chunk debris burst (on Chaos break event)
      NS_DustMushroom     -- legacy pre-canned dust column (kept; source for NS_GroundDust column)
      M_ShockShell        -- refraction material for the shockwave shell (reads MPC)
      M_FireballEmissive  -- unlit additive HDR-orange fireball material
      MPC_BlastGlobals    -- Material Parameter Collection: ShockRadius_cm, Intensity, Origin_World

Project (host) content:
  Content/L_TestPillar.umap               -- smoke-test level (floor + GC_TestPillar + epicenter,
                                             F-key Level Blueprint calls Detonate)

NOTE: a former dead "strain field" path (UBlastFieldNode_Strain + profile StrainGain) was removed
in the Step 7b cleanup -- see sections 5 and 8.


================================================================================
3. PHYSICS AND FORMULAS
================================================================================

All formulas live in ExplosionMathLibrary.cpp as pure static functions and are exercised by the
automation tests. SI units internally (meters, seconds, Pascals, kilograms). UE world units are
centimeters, so the solver multiplies/divides by 100 at the boundary.

ATMOSPHERIC CONSTANTS (ExplosionTypes.h, namespace UE::RealisticExplosions::Atmosphere)
  P0   = 101325 Pa     (sea-level pressure)
  c0   = 343 m/s       (speed of sound, 15 C)
  gamma= 1.4           (ratio of specific heats, air)
  rho  = 1.225 kg/m^3  (air density)
  Source: International Standard Atmosphere (ISA), 15 C sea level.

Key scaling variable used by almost every formula:
  Z = HOPKINSON-CRANZ SCALED DISTANCE = R / W^(1/3)   [m/kg^(1/3)]
    R = distance from detonation (m), W = TNT-equivalent charge mass (kg).
    Two charges of different mass produce the same wave parameters at the same Z. This is what
    makes a single set of curves valid for any charge size.

--------------------------------------------------------------------------------
3.1 Formula reference table
--------------------------------------------------------------------------------
(For each: the equation, its source, and where it is used now / will be used.)

(A) TNT EQUIVALENCE
    RE(type): TNT 1.00, ANFO 0.74, C-4 1.34, RDX 1.60, PETN 1.66, HMX 1.70, Black Powder 0.55.
    W_TNT = ChargeMass_kg * RE(type)   (or * CustomRelativeEffectiveness for Custom)
    Source: canonical TNT-equivalent table (en.wikipedia.org/wiki/TNT_equivalent).
    Used: UExplosionProfile::GetEffectiveTNTMass_kg -> feeds W everywhere.

(B) GROUND-REFLECTED EQUIVALENT MASS (quick surface-burst shortcut)
    W_eff = 1.8 * W      (surface burst)   ;   W      (free air)
    Source: UFC 3-340-02 (DoD 2008) Mach-reflection factor (2.0 ideal; 1.8 accounts for crater /
    dust / ground heating losses).
    Used: UExplosionSolverComponent::Detonate when Geometry == Surface. The thesis-accurate path
    is instead to select the hemispherical Karlos Table 2 in DecayCoefficient.

(C) SCALED DISTANCE (Hopkinson-Cranz)
    Z = R / W^(1/3)
    Used: everywhere -- shock-front integration, crumble timing, waveform, field node, impulse.

(D) SHOCK-FRONT VELOCITY (Rankine-Hugoniot, moving normal shock)
    Us = c0 * sqrt( 1 + ((gamma+1)/(2*gamma)) * (Pso / P0) )
    Source: Anderson (2003) "Modern Compressible Flow" 3rd ed., Ch. 7 (Eqs. 7.16-7.17);
    equivalent forms in Liepmann & Roshko (1957), Whitham (1974), Kinney-Graham (1985).
    Used: per-tick shock-front integration (front decelerates as Pso decays with distance);
    ArrivalTime.

(E) ARRIVAL TIME
    Ta = R / Us(Pso)
    Used: GC crumble timing (Path A2), Path B temporal waveform, field node gating, radial impulse.

(F) PEAK SIDE-ON OVERPRESSURE (Kinney-Graham)
    Pso(Z) = P0 * 808 * (1 + (Z/4.5)^2)
             / [ sqrt(1+(Z/0.048)^2) * sqrt(1+(Z/0.32)^2) * sqrt(1+(Z/1.35)^2) ]
    Source: Kinney & Graham (1985) "Explosive Shocks in Air" 2nd ed.; quoted in Kavicky (2020) Eq. 2.
    Used: the central pressure quantity -- shock-front intensity, crumble timing, waveform peak,
    field node, radial impulse strength, debug intensity.

(G) POSITIVE-PHASE DURATION
    t+/W^(1/3) [ms/kg^(1/3)] = 980*(1+(Z/0.54)^10)
        / [ (1+(Z/0.02)^3) * (1+(Z/0.74)^6) * sqrt(1+(Z/6.9)^2) ]
    T+ = (above) * W^(1/3) * 1e-3   [s]
    Source: Zhou-Wang-Li (2019); matches Kinney-Graham tabulation within ~1%.
    Used: waveform, field node, positive impulse.

(H) DECAY COEFFICIENT b(Z, Geometry, Target)  (waveform sharpness)
    b = 10^( C0 + C1*U + C2*U^2 + ... )   with   U = K0 + K1*log10(Z)
    Four coefficient sets (Geometry in {FreeAir spherical, Surface hemispherical} x
    Target in {Incident, Reflected}); region split at Z = 2.0 (spherical) / 2.5 (hemispherical).
    Source: Karlos, Solomos & Larcher (2016), IJPS 7(3), Tables 1 and 2.
    Used: Friedlander positive lobe (waveform + field node + impulse). FORCES USE INCIDENT (the
    wave acts on free-flying chunks, not a reflecting surface), which also avoids the known
    R1-Reflected numerical instability (see section 9).

(I) DECAY COEFFICIENT FROM IMPULSE (iterative inverse)
    Solve i+ = Pso*T+*(b-1+exp(-b))/b^2 for b by bisection on [0.01, 20].
    Source: Karlos 2016 Eq. 2 / Rigby 2014 Eq. 6.
    Used: numerically-stable fallback for the unstable Karlos R1-Reflected branch; calibration and
    Kingery-Bulmash cross-check (Step 11/12). Not currently called by the live solver.

(J) POSITIVE-PHASE IMPULSE
    i+ = Pso * T+ * ( 1/b - (1 - exp(-b))/b^2 )
    Source: Rigby (2014) Eq. 6 (analytic integral of the Friedlander positive lobe).
    Used: GC fragment-launch impulse strength (Step 7b: Strength = i+ * VelocityGain);
    calibration anchor (Step 11).

(K) PEAK UNDERPRESSURE |p_r,min|(Z)  (suction-phase amplitude, piecewise)
    101 kPa                       for 0.071 < Z <= 0.668
    -32.9*Z^2 + 13.0*Z + 106 kPa  for 0.668 < Z <= 1.27
    93.0 * Z^(-1.22) kPa          for 1.27  < Z <= 2.78
    73.0 * Z^(-0.978) kPa         for 2.78  < Z <= 37.6
    Source: Rigby et al. (2014) Eq. 3 (reflected-hemispherical data, used as best-available fit).
    Used: cubic negative-phase pressure + NegativeDuration.

(L) NEGATIVE-PHASE IMPULSE i_r-(Z, W)  (piecewise, * W^(1/3))
    -724*Z^2 + 445*Z + 553        for 0.071 < Z <= 0.580
    11.4*Z^2 - 315*Z + 752        for 0.580 < Z <= 1.19
    462 * Z^(-0.880)              for 1.19  < Z <= 5.25
    434 * Z^(-0.842)              for 5.25  < Z <= 37.6   (units kPa.ms/kg^(1/3) -> Pa.s after *W^(1/3))
    Source: Rigby et al. (2014) Eq. 4.
    Used: NegativeDuration. NOTE: it is REFLECTED-basis data; subtracting it from the INCIDENT i+
    is invalid (see section 9, "net impulse" decision), so fragment launch uses i+ only for now.

(M) NEGATIVE-PHASE DURATION
    T- = 16 * i_r- / (9 * |p_r,min|)
    Source: Rigby (2014) -- chosen so the cubic lobe integral reproduces the empirical i_r-.
    Used: cubic negative-phase pressure.

(N) MODIFIED FRIEDLANDER (positive lobe)
    P(t) = Pso * (1 - tau) * exp(-b * tau),   tau = t/T+,   0 outside [0, T+]
    Source: Karlos 2016 Eq. 1.
    Used: Path B temporal waveform (positive), Friedlander field node (Path A).

(O) CUBIC NEGATIVE PHASE (default suction model)
    P(s) = -|p_r,min| * 6.75 * s * (1-s)^2,   s = t/T-,   peaks -|p_r,min| at s = 1/3
    Source: Granstrom / Rigby (2014) Eq. 12 (used in ConWep/SBEDS).
    Used: Path B temporal waveform (negative lobe, default model). Preserves empirical i_r-.

(P) EXTENDED FRIEDLANDER (alternative suction model, Teich)
    alpha = 1.5 * Z^(-0.38)           (Rigby Eq. 9)
    C_r-  = (1.9*Z - 0.45) / Z        (Rigby Eq. 8)
    P(t)  = scale * (1 - t/T+) * exp(-alpha * t/T+),  scale = Pso (t<=T+) or C_r-*Pso (t>T+)
    Source: Teich & Gebbeken (2010), reformulated in Rigby (2014) Eq. 10.
    Used: Path B temporal waveform (alternative negative model, selectable per profile). One smooth
    curve for both phases; does NOT preserve empirical i_r-.

(Q) FIREBALL RADIUS (Brode)
    Rf = 0.28 * W^(1/3)   [m]
    Source: Brode (1959), Phys. of Fluids 2(2):217.
    Used: NS_Fireball size; the shock front starts detached at Rf (not a singular point);
    thermal-damage inner radius (Step 8, planned).

(R) CHARGE SHAPE FACTOR (stub = 1.0)
    Returns 1.0 (spherical-equivalent) today. Phase 4 will add Held (1983) cylinder directional
    fit, plate aspect-ratio factor, and shaped-charge jet split.

--------------------------------------------------------------------------------
3.2 How the formulas chain into the live simulation
--------------------------------------------------------------------------------
  Charge:        W = ChargeMass_kg * RE  (x1.8 if surface)
  Per distance:  Z = R/W^(1/3) -> Pso(Z), T+(Z,W), b(Z), Ta(R,Pso)
  Shock front:   R(t+dt) = R(t) + Us(Pso(Z(R))) * dt           (decelerating front)
  Wave at body:  tau = SimTime - Ta;  P_signed = Friedlander(positive) then Cubic/Teich(negative)
  Rigid body:    Force = P_signed * VelocityGain along outward radial direction (Path B)
  GC fragment:   at SimTime >= Ta -> Crumble + radial impulse, Strength = i+(Z) * VelocityGain
  Fireball/dust: Rf(W) sizes the fireball; Intensity = clamp(Pso_front / P0, 0..1) drives VFX


================================================================================
4. ARCHITECTURAL DECISIONS (and why)
================================================================================

AD-1  PLUGIN FORM FACTOR, not project-internal code.
      Reusable across UE5 projects; clean module boundary; thesis-defensible packaging.

AD-2  HYBRID ANALYTICAL + VOXEL design (voxel is Phase 3).
      Closed-form Kinney-Graham/Friedlander curves give validated free-field behaviour cheaply in
      real time; a CPU voxel acoustic finite-difference solver (Phase 3) will add diffraction /
      reflection / channelling for CONFINED scenes (bunker) that closed-form cannot capture. The
      design deliberately omits analytical secondary-shock injection because the voxel solver will
      reproduce rebound naturally (documented design note in ExplosionMathLibrary.cpp).

AD-3  STATELESS PURE MATH LIBRARY separated from the stateful solver.
      UExplosionMathLibrary is BlueprintThreadSafe, side-effect-free, double precision. This lets
      the physics be unit-tested deterministically (41 tests) AND called from the physics thread
      (the native field node) without marshalling. The solver holds all mutable state.

AD-4  CHAOS BREAK VIA CrumbleActiveClusters TIMED BY ARRIVAL TIME -- NOT a strain field.
      UE 5.7 Linux Chaos's Field_ExternalClusterStrain dispatch was empirically verified to
      silently no-op (field evaluates, strain never reaches clustered particles). The working,
      engine-blessed path is UGeometryCollectionComponent::CrumbleActiveClusters(), gated by
      SimTime >= ArrivalTime(R) so the structure breaks WHEN the analytical wave reaches it. The
      entire dead strain-field path (UBlastFieldNode_Strain, profile StrainGain) was removed.

AD-5  THREE FORCE/BREAK PATHS, separated by target type.
      Path A  (Friedlander Field_LinearForce) -- the architecturally-correct Chaos field; drives
              particles via a per-sample Pso(R,t) vector field.
      Path A2 (Crumble + AddRadialImpulse)    -- the LIVE Geometry-Collection path: break at Ta,
              then a radial blast impulse launches the freed chunks (engine-native, reliable).
      Path B  (overlap + AddForce)            -- plain rigid bodies (UStaticMeshComponent with
              Simulate Physics): per-tick signed Friedlander force. GCs are skipped here so they
              are not double-driven.

AD-6  FRAGMENT THROW VIA RADIAL IMPULSE, scaled by the analytical positive impulse.
      UGeometryCollectionComponent::AddRadialImpulse(Origin, _, Strength, RIF_Constant, /*velChange*/false)
      with Strength = PositiveImpulse(Z) * VelocityGain. An IMPULSE (not a per-tick force) is
      frame-rate robust (the ms-scale waveform is otherwise under-sampled at 60 fps), radial per
      chunk, and mass-scaled (heavier chunks move less). This is the standard fast-running
      fragment-launch model; VelocityGain is the single calibration knob for launch speed.

AD-7  NIAGARA DRIVEN BY PER-TICK USER PARAMS on held components -- NOT by reading the MPC.
      In UE 5.7.4 the Niagara Material-Parameter-Collection data interface is WRITE-ONLY (exposes
      only SetScalarParameter / SetVector4Parameter; no getter). Niagara emitters therefore cannot
      read MPC_BlastGlobals. The solver holds the shockwave + ground-dust components and pushes
      User params (Radius_cm, Intensity, SimTime_norm, DebugMode, ...) every tick. The MPC remains
      the source of truth for MATERIALS (which CAN read it), e.g. the shock-shell refraction.

AD-8  PERSISTENT FIELD-NODE UOBJECT reused across ticks.
      UBlastFieldNode_Friedlander is allocated once and its UPROPERTYs updated in place each tick;
      NewEvaluationGraph() heap-allocates a fresh native FFieldNode<FVector> that the transient
      FFieldSystemCommand owns. Avoids per-tick UObject churn / GC pressure. Mirrors the engine's
      own URadialVector usage.

AD-9  INCIDENT WAVE FOR FORCES (reflected reserved for damage).
      Forces act on free-flying chunks, so the incident (side-on) decay coefficient is correct
      physically AND avoids the unstable Karlos R1-Reflected polynomial. Reflected pressures are
      for structural damage calc (later phases) and will use the Kingery-Bulmash fix (Step 12).

AD-10 SINGLE SOURCE OF PHYSICS TRUTH per detonation, fanned out to many consumers.
      The solver computes the integrated front + intensity once per tick and publishes to: the
      MPC (materials), Niagara User params (VFX), the Chaos field (forces), and debug draws. This
      scales cleanly to Phase 3 (the voxel solver can write the same channels).

AD-11 DEBUG-FIRST, NIAGARA-INDEPENDENT verification.
      A bDebugVisualization flag drives C++ DrawDebug primitives (shock-front ground circle,
      per-chunk force lines) that work with ALL Niagara removed, plus a DebugMode Niagara User
      param that switches the VFX to a loud debug appearance. Separate bDrawDebugBlastRadius gates
      the red shock sphere + on-screen Path A/B counters. (A per-chunk DrawDebugString was tried
      and reverted -- ~80 persistent text components per Geometry Collection crashed the editor.)

AD-12 HEADLESS AUTOMATION TESTS AS THE PRIMARY REGRESSION GATE.
      Every step adds at least one test; the suite must stay green (41 today). Tests are
      world-free where possible and call the exact production helpers (e.g.
      ComputePathBWaveformPressure, ComputeRadialImpulseStrength) so a regression to flat/constant
      behaviour fails. This was essential when GPU driver crashes blocked in-editor PIE.

AD-13 INCREMENTAL DEPENDENCY STRATEGY.
      Modules are added to Build.cs only when the code that needs them is written, producing a
      clean per-step audit trail for thesis defense.

AD-14 POSITIVE-IMPULSE-ONLY FRAGMENT LAUNCH (net-impulse rejected).
      A "net impulse" (i+ - i-) launch was considered for realism but rejected: our only i- is
      Rigby's REFLECTED-hemispherical data, ~3x our INCIDENT i+ at Z=1, so the net clamps to zero
      and no chunk launches. A correct incident-basis net (e.g. integrating the Teich negative
      tail) is a Phase 3+ refinement; the suction on an already-separating fragment is second-order.


================================================================================
5. UNREAL ENGINE TOOLS / FUNCTIONALITIES USED (and where)
================================================================================

CHAOS GEOMETRY COLLECTIONS (module GeometryCollectionEngine)
  - Modeling Mode -> Fracture (Uniform Voronoi) authored GC_TestPillar (editor tool).
  - UGeometryCollectionComponent::CrumbleActiveClusters()  -- break trigger (DispatchStrainField).
  - UGeometryCollectionComponent::AddRadialImpulse(Origin, Radius, Strength, RIF_Constant, bVelChange)
    -- fragment launch (Step 7b). Internally dispatches a Field_LinearImpulse radial field.
  - OnChaosBreakEvent (FChaosBreakEvent) + SetNotifyBreaks(true) -- per-chunk break callback
    (SubscribeToNearbyGCs / HandleGCBreakEvent), used to spawn debris. NOTE: BreakEvent.Velocity
    is (0,0,0) for CrumbleActiveClusters-driven breaks; BreakEvent.Mass/Location are valid.

CHAOS FIELD SYSTEM (modules Chaos, ChaosCore, ChaosSolverEngine, FieldSystemEngine)
  - UExplosionSolverComponent inherits UFieldSystemComponent to reach protected DispatchFieldCommand.
  - FFieldNode<FVector> native node (FBlastFieldGraph_Friedlander) -- per-sample Pso(R,t) on the
    physics thread (Path A). UFieldNodeVector UObject carrier (UBlastFieldNode_Friedlander).
  - EFieldPhysicsType::Field_LinearForce + FFieldSystemCommand -- dispatch (Path A).
  - AVOIDED: Field_ExternalClusterStrain (documented dead end, AD-4).

NIAGARA (module Niagara)
  - UNiagaraFunctionLibrary::SpawnSystemAtLocation -- spawns held (bAutoDestroy=false) shockwave +
    ground-dust, and one-shot fireball/debris.
  - UNiagaraComponent::SetVariableFloat / SetVariableVec3 -- per-tick User-param drive (AD-7).
  - Niagara editor: NS_Shockwave / NS_Fireball / NS_GroundDust / NS_Debris authoring; User
    Parameters (Radius_cm, ShockRadius_cm, Intensity, Origin_World, SimTime_norm, DebugMode);
    Shape Location (Torus) for the dust ring; Dynamic Material Parameter for the debug appearance.

MATERIALS + MATERIAL PARAMETER COLLECTION (module Engine)
  - UMaterialParameterCollection MPC_BlastGlobals (ShockRadius_cm, Intensity, Origin_World).
  - UWorld::GetParameterCollectionInstance -> SetScalarParameterValue / SetVectorParameterValue
    (per-tick publish for materials).
  - M_ShockShell -- translucent refraction (Fresnel rim * Intensity); M_FireballEmissive -- unlit
    additive HDR. (Niagara cannot read the MPC -> AD-7.)

GAMEPLAY / ENGINE PRIMITIVES (modules Engine, PhysicsCore)
  - UDataAsset (UExplosionProfile) -- the authoring recipe.
  - AActor + CreateDefaultSubobject (AExplosionEpicenter owns the solver as root component).
  - UWorld::LineTraceSingleByChannel -- height-of-burst classification (DetectBurstGeometry) and
    cached ground Z for the debug circle.
  - UWorld::OverlapMultiByObjectType + FCollisionObjectQueryParams -- Path B body discovery.
  - UPrimitiveComponent::AddForce / IsSimulatingPhysics -- Path B rigid-body push.
  - UGameplayStatics::ApplyRadialDamageWithFalloff -- thermal damage (Step 8, planned).
  - DrawDebugHelpers: DrawDebugSphere, DrawDebugCircle, DrawDebugLine (debug viz).
  - GEngine->AddOnScreenDebugMessage -- on-screen Path A/B/break diagnostics.

BLUEPRINT / EDITOR
  - UBlueprintFunctionLibrary (UExplosionMathLibrary) -- all formulas BlueprintPure + thread-safe.
  - Level Blueprint (L_TestPillar) -- F key calls AExplosionEpicenter.Detonate().
  - Automation Test framework (IMPLEMENT_SIMPLE_AUTOMATION_TEST, EAutomationTestFlags) -- 41 tests.

BUILD / TOOLCHAIN
  - Terminal Build.sh (editor closed) for any structural change (new UCLASS/UPROPERTY/UFUNCTION/
    Build.cs / new file / file deletion); Live Coding only for function-body-only edits.
  - Headless test run: UnrealEditor -ExecCmds="Automation RunTests RealisticExplosions;Quit"
    -unattended -nopause -nullrhi -log ; authoritative tally in Saved/Logs/LearningExplosions.log.


================================================================================
6. BUILD DEPENDENCIES (RealisticExplosions.Build.cs)
================================================================================

Public:  Core, PhysicsCore, Chaos, ChaosCore, ChaosSolverEngine, FieldSystemEngine,
         GeometryCollectionEngine, Niagara
Private: CoreUObject, Engine, Slate, SlateCore
.uplugin: enables the Niagara plugin. (Chaos / GeometryCollection / Field plugins ship enabled in UE5.)

Per-phase additions (audit trail): Phase 1 added the Chaos/Field/GeometryCollection set as the
solver/field-node/GC code was written; Phase 2 added only "Niagara". No further module deps are
expected for the rest of Phase 2 (MPC, ApplyRadialDamage, UDamageType all live in Engine).


================================================================================
7. EXPLOSION PROFILES -- creation and parameter meaning
================================================================================

A profile (UExplosionProfile : UDataAsset) is the reusable recipe for one explosive charge. One
asset per preset (DA_TNT_1kg, DA_C4_2kg, ...).

HOW TO CREATE ONE (editor):
  Content Browser -> right-click -> Miscellaneous -> Data Asset -> pick class "ExplosionProfile"
  (or Blueprint/Data Asset menu) -> name it "DA_<name>". Open it and set the fields below, then
  assign the Niagara/MPC assets in the Visual Effects section. Place an AExplosionEpicenter in a
  level and set its Profile to this asset.

PARAMETERS and what each one DOES (and where it enters the physics):

  Display / Description (FText)
    - Cosmetic; used by the asset browser and the future Phase 4 inspector. No physics effect.

  ChargeMass_kg (double, Category "Charge")
    - The actual mass of explosive material. Multiplied by relative effectiveness to give W.
    - Enters EVERY formula through W (W^(1/3) sets the scaled distance Z = R/W^(1/3), and scales
      T+ and impulses by W^(1/3)). Bigger mass -> larger Z reach, longer durations, bigger fireball.

  ExplosiveType (EExplosiveType: TNT/ANFO/C4/RDX/PETN/HMX/BlackPowder/Custom)
    - Selects the relative-effectiveness factor RE. W_TNT = ChargeMass_kg * RE.
    - C-4 (1.34) is a stronger blast than the same mass of ANFO (0.74). Pure scalar on W.

  CustomRelativeEffectiveness (double)
    - Used ONLY when ExplosiveType == Custom; replaces the table RE. Ignored otherwise.

  Geometry (FChargeGeometry: Shape, LongestDimension_m, AspectRatio, AxisDirection)
    - Records the charge's physical shape. TODAY only Sphere is fully modeled (shape factor = 1.0).
      Phase 4 will use these fields for directional blast (cylinder/plate/shaped). No effect yet
      beyond being passed through.

  NegativePhaseModel (EBlastNegativePhaseModel: Cubic / ExtendedFriedlanderTeich)
    - Chooses the suction-phase reconstruction in the Path B waveform.
      Cubic (default): Granstrom/Rigby, preserves empirical negative impulse.
      ExtendedFriedlanderTeich: single smooth Teich curve; different suction shape.
    - Affects the inward "pull-back" portion of the per-tick force on rigid bodies.

  VelocityGain (double, Category "Calibration")
    - THE master force/throw calibration constant. It converts blast pressure/impulse (Pa or Pa.s)
      into the engine force/impulse magnitude, absorbing the unmodeled "exposed area / coupling /
      chunk mass" lumped factor.
    - Path B rigid bodies: Force = FriedlanderPressure_signed * VelocityGain (per tick).
      GC fragments: launch impulse Strength = PositiveImpulse(Z) * VelocityGain.
    - This is the single knob you turn to make pieces fly faster/slower. Its absolute value is
      pinned down against real arena data in Step 11 (Rigby 2014). Profile default 1.0e-4;
      DA_TNT_1kg was set to a larger calibrated value for visible motion.
    - (The former StrainGain knob was removed -- it was wired to the dead strain-field path and did
      nothing.)

  Visual Effects (soft/hard asset references)
    - DebrisSystem (NS_Debris)        : spawned per chunk break, fed ChunkMass + DebugMode.
    - ShockwaveSystem (NS_Shockwave)  : held; fed Radius_cm = integrated front, Intensity, DebugMode.
    - FireballSystem (NS_Fireball)    : one-shot; Radius_cm set once = FireballRadius(W)*100, DebugMode.
    - DustSystem (NS_GroundDust)      : held; fed ShockRadius_cm, Intensity, Origin_World,
                                        SimTime_norm, DebugMode (ring tracks the front).
    - BlastMPC (MPC_BlastGlobals)     : per-tick publish for materials (refraction etc.).
    - All optional: a null reference is a graceful no-op (no crash, just no effect).

EFFECTIVE-MASS RULE (UExplosionProfile::GetEffectiveTNTMass_kg):
    Custom  -> ChargeMass_kg * CustomRelativeEffectiveness
    preset  -> ChargeMass_kg * RE(ExplosiveType)
  The solver then applies the 1.8x surface-burst factor at Detonate time if the burst is on/near
  the ground.


================================================================================
8. PHASES AND STEPS
================================================================================

Five phases total. Phase 1 = analytical MVP; Phase 2 = Niagara + heat + (this is current).

--------------------------------------------------------------------------------
PHASE 1 -- MVP analytical solver + fractured-pillar showcase  [COMPLETE]
--------------------------------------------------------------------------------
  1.  Plugin skeleton (Blank C++ plugin wizard; module bootstrap).
  2.  ExplosionTypes.h (constants/enums/structs) + UExplosionMathLibrary (the full formula set).
  3.  Automation test target + math anchor tests (paper-quoted values, monotonicity, round-trips).
  4.  UExplosionProfile data asset + DA_TNT_1kg instance; VelocityGain calibration scaffolding.
  5.  UExplosionSolverComponent (Chaos field dispatch) + AExplosionEpicenter actor (HOB detection);
      added the Chaos / Field module deps.
  6.  UBlastFieldNode_Friedlander -- the persistent UObject + native FFieldNode<FVector> (Path A).
  7.  Geometry Collection break-event wiring (GeometryCollectionEngine dep; SetNotifyBreaks +
      OnChaosBreakEvent); first strain-field break attempt.
  8.  Pillar showcase + calibration. KEY FINDING (Step 8c): Field_ExternalClusterStrain dispatch is
      a dead end on UE 5.7 Linux Chaos -> switched to CrumbleActiveClusters timed by ArrivalTime;
      also documented the Karlos R1-Reflected polynomial instability.

--------------------------------------------------------------------------------
PHASE 2 -- Niagara VFX + heat + realism passes  [IN PROGRESS]
--------------------------------------------------------------------------------
  1.  Enable Niagara dependency (Build.cs + .uplugin).                              [DONE]
  2.  Niagara debris on chunk break (NS_Debris via HandleGCBreakEvent).             [DONE]
  3.  Shockwave shell driven by the integrated Rankine-Hugoniot front (NS_Shockwave).[DONE]
  4.  Brode fireball + rising dust column (NS_Fireball, NS_DustMushroom).           [DONE]
  5a. Material distortion via MPC (C++ publish of ShockRadius/Intensity/Origin).    [DONE]
  5b. MPC_BlastGlobals + M_ShockShell refraction material (editor authoring).       [DONE]
  5c. Physics-driven ground dust (NS_GroundDust ring tracking the front + buoyant   [DONE - C++;
      column); SimTime_norm User param; held-component drive.                        editor authoring done]
  5d. Debug visualization mode: bDebugVisualization C++ primitives (shock-front      [C++ DONE;
      ground circle, per-chunk force lines) + DebugMode Niagara User param.          VFX authoring
      Per-chunk debug TEXT removed (editor-crash). Niagara-independent.              deferred]
  6.  Per-chunk spatial Pso(R) falloff in Path B (replace the flat magnitude with    [DONE]
      PeakOverpressure(ScaledDistance(R,W)) via ComputePathBImpulseMagnitude).
  7.  Per-chunk temporal Friedlander waveform + cubic/Teich negative phase in Path B [DONE]
      (signed pressure; positive push then suction pull-back; model-selectable).
  7b. GC fragment throw via radial blast impulse (AddRadialImpulse, Strength =       [DONE]
      PositiveImpulse(Z)*VelocityGain) so the gain actually controls launch speed.
      + cleanup: removed the dead strain-field path (UBlastFieldNode_Strain) and the
      orphaned profile StrainGain knob.
  8.  Thermal + OVERPRESSURE damage to actors: thermal via ApplyRadialDamageWithFalloff (inner =  [DONE]
      Brode fireball radius, inverse-square falloff) + UExplosionThermalDamageType; overpressure via
      a custom per-actor pass scaled by Kinney-Graham Pso(Z) out to a Pso injury radius (Bowen/UFC
      thresholds) + UExplosionBlastDamageType. Both fire once at Detonate.
  9.  L_Showcase_Wall: multi-segment fractured wall + a Pso-threshold crumble gate                 [DONE]
      (CrumbleOverpressureThreshold_kPa, ~30 kPa) so collapse extent scales with charge size; each
      segment is its own GC -> near->far collapse sweep + per-segment throw gradient.
  10. Per-cluster wave-arrival crumble timing (smooth single-GC sweep).        [DEFERRED -> Phase 2D, high risk]
  11. Calibration: first-principles impulse-momentum launch model.                                 [DONE]
      VelocityGain == effective loaded area; v = i+(Z)*A_eff/mass. See "Calibration & validation" below.
  12. Karlos R1-reflected instability: SCOPED fix -- bypass the ill-conditioned R1       [DONE]
      polynomial, HOLD b at the stable R2 boundary value (~3.70) for free-air reflected
      Z<2 + a defensive return clamp; the regression marker is now a HARD assertion.
      (Full Kingery-Bulmash near-field reflected -> Phase 2D.)

Test count progression: Phase 1 baseline 32 -> ... -> 36 (Step 5) -> 37 (5c) -> 38 (5d) -> 39 (6) ->
41 (7) -> 42 (7b) -> 41 (7b cleanup removed the strain-node test) -> 45 (8) -> 46 (9) -> 47 (11) ->
48 (12).

CALIBRATION & VALIDATION (Step 11). The chunk launch uses the IMPULSE-MOMENTUM theorem: an object
from rest reaches v = J/m, and for a blast the impulse J = specific impulse i+ * effective loaded
area A, so v = i+(Z) * A_eff / mass. The engine's AddRadialImpulse (mass-scaled) implements exactly
this, and VelocityGain plays the role of A_eff (modulo a fixed unit constant) -- a documentable
physical quantity, not a magic number. Validated by FRX_Calibration_ImpulseMomentumScaling and tuned
in PIE via the on-screen launch-speed readout (set VelocityGain so near-field debris ~ tens of m/s).
Sources: impulse-momentum theorem (classical mechanics); Tyas, Rigby et al. (2019) "Experimental
Measurement of Specific Impulse Distribution... of Plates Subjected to Near-Field Explosive Blasts,"
Experimental Mechanics (Springer), DOI 10.1007/s11340-018-00438-3 (object velocity proportional to
imparted specific impulse; i = v*rho*t -> v = i*A/m); UFC 3-340-02 (DoD 2008) (object/fragment
velocities from blast impulse); "Blast Loads -- an overview," ScienceDirect.

--------------------------------------------------------------------------------
PHASE 2D -- Deferred / High-Risk / Final-Cleanup Backlog   [BACKLOG]
--------------------------------------------------------------------------------
  Items pushed out of the linear sequence, tackled after Step 12: Step 10 (per-cluster smooth sweep,
  high-risk Chaos item-index work); the Step 5d VFX DebugMode Niagara authoring (C++ done); scorch /
  blast decals; post-process distortion volume; drag / dynamic-pressure (Cd*q) impulse + per-chunk
  effective area; arrival-time-staggered damage.

--------------------------------------------------------------------------------
PHASE 3 -- Voxel acoustic hybrid solver + confined/bunker scene   [PLANNED, names only]
--------------------------------------------------------------------------------
  CPU 64^3 acoustic finite-difference solver coupled to the analytical model for diffraction /
  reflection / channelling; bunker scene; secondary-shock rebound emerges naturally.

--------------------------------------------------------------------------------
PHASE 4 -- Tooling + interactivity   [PLANNED, names only]
--------------------------------------------------------------------------------
  UMG parameter inspector, runtime explosion subsystem, dedicated editor module, directional
  charge-shape models (cylinder/plate/shaped).

--------------------------------------------------------------------------------
PHASE 5 -- Advanced realism + polish   [PLANNED, names only]
--------------------------------------------------------------------------------
  Fragmentation model, GPU voxel solver, modular destructible building scene, audio, camera shake,
  networking.


================================================================================
9. KNOWN ISSUES, LIMITATIONS, AND PARKED ITEMS
================================================================================

  - KARLOS R1-REFLECTED INSTABILITY (SCOPED FIX, Step 12): the spherical free-air REFLECTED
    decay-coefficient polynomial (Z < 2.0) underflowed to ~0 (paper's 5-decimal coefficients + large
    K1). FIXED by bypassing R1 and holding b at the stable R2 boundary value (~3.70) for Z<2 reflected
    + a defensive return clamp; tests now hard-assert. Reflected b is DORMANT (forces/waveform use
    INCIDENT). Full Kingery-Bulmash near-field reflected (true Z<2 curve, needed once reflected loading
    drives live damage) -> Phase 2D.

  - NIAGARA CANNOT READ AN MPC (UE 5.7.4): MPC data interface is write-only. Drive emitters via
    per-tick User params on held components (AD-7).

  - FIELD_EXTERNALCLUSTERSTRAIN DEAD END: silently no-ops on UE 5.7 Linux Chaos. Use
    CrumbleActiveClusters timed by ArrivalTime (AD-4).

  - FRAME-RATE UNDER-SAMPLING of the ms-scale waveform: per-tick Path B force on rigid bodies is
    sampled ~once at 60 fps, so the positive-then-suction motion is subtle at real time (use the
    console "slomo 0.05" to see it). GC fragments avoid this by using a single radial IMPULSE (AD-6).

  - NET-IMPULSE LAUNCH rejected (AD-14): no incident-basis negative impulse available; launch uses
    positive impulse only.

  - PER-CHUNK DrawDebugString crashes the editor (~80 persistent text components per GC) -- removed;
    use the aggregate shock-front circl![alt text](image.png)e + per-chunk force lines instead.

  - ENVIRONMENT (this machine): NVIDIA 595.71.05 open kernel module + GTX 1660 causes UE Vulkan
    present crashes (Xid 109); Secure Boot rejects DKMS modules (use Canonical-signed precompiled
    linux-modules-nvidia-*). These are driver/system issues, not plugin issues.

  - SECONDARY SHOCKWAVE deliberately not analytically injected (will emerge from the Phase 3 voxel
    solver) -- documented design note in ExplosionMathLibrary.cpp.


================================================================================
10. VERIFICATION
================================================================================

  - Headless math/solver tests (41, must stay green): see section 5 "BUILD / TOOLCHAIN".
    Tests call the exact production helpers (ComputePathBWaveformPressure,
    ComputeRadialImpulseStrength, GetNormalizedBlastTime, ...) and assert paper-quoted anchors,
    monotonicity, sign changes across phases, and model-selectability.
  - In-editor PIE (L_TestPillar): press F to detonate; expanding shock shell + ground dust ring
    track the red debug sphere; fragments fly outward (VelocityGain controls speed); charge mass
    changes ring size and reach.
  - Per-step protocol: propose -> approve -> implement -> terminal Build.sh -> headless tests ->
    PIE confirm -> next step. Every step adds at least one test; nothing regresses.


================================================================================
11. SOURCE REFERENCES (locked thesis citation chain)
================================================================================

  - Kinney & Graham (1985), "Explosive Shocks in Air" 2nd ed., Springer -- peak overpressure Pso(Z).
  - Kavicky et al. (2020) -- Kinney-Graham Pso restatement (Eq. 2).
  - Zhou, Wang & Li (2019) -- positive-phase duration t+(Z).
  - Karlos, Solomos & Larcher (2016), IJPS 7(3):409-429 -- decay coefficient b(Z), Tables 1 & 2;
    modified Friedlander form.
  - Rigby, Tyas, Bennett, Clarke & Fay (2014), IJPS 5(1):1-19 -- negative phase (cubic + extended
    Friedlander), peak underpressure, negative impulse, Teich coefficients; arena calibration set.
  - Teich & Gebbeken (2010) -- extended-Friedlander negative-phase model.
  - Tyas, Rigby et al. (2019), "Experimental Measurement of Specific Impulse Distribution and
    Transient Deformation of Plates Subjected to Near-Field Explosive Blasts," Experimental Mechanics
    (Springer), DOI 10.1007/s11340-018-00438-3 -- object velocity proportional to imparted specific
    impulse via momentum (i = v*rho*t -> v = i*A/m); basis for the Step 11 launch calibration.
  - Anderson (2003), "Modern Compressible Flow" 3rd ed., McGraw-Hill, Ch. 7 -- Rankine-Hugoniot
    shock velocity.
  - Brode (1959), Phys. of Fluids 2(2):217 -- fireball radius.
  - UFC 3-340-02 (DoD, 2008) -- surface-burst Mach-reflection factor; reflected cross-check.
  - Kingery & Bulmash (1984), ARBRL-TR-02555; Swisdak (1994) -- KB airblast polynomials (Step 12).
  - Held (1983) -- cylindrical charge directional fit (Phase 4).
