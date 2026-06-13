# RealisticExplosions -- Technical Design Document

ASCII-only. Last updated 2026-06-13 (Phase 3 COMPLETE through Step 9b + Phase 4 COMPLETE, Steps 1-8 +
PHASE 5 Theme 1 [directional follow-ups, Steps 1-4] DONE + Theme 2 [multi-blast, Steps 5a-5c DONE; Step 6
nonlinear code+headless DONE, PIE pending] + Theme 3 [GPU voxel solver: compute-shader FDTD port 7a-7f DONE
-- CPU/GPU parity proven, a flag-gated GPU runner drives the in-grid throw/damage/probe across frames, 7e
adds a GPU cell-budget scale-up + perf readout + LOD, and 7f makes voxelization bounded (~7x faster, no
detonation hitch)] + a THROW MODEL where the in-grid throw uses the calibrated ANALYTICAL magnitude (UFC
diffraction+drag) and the voxel field ONLY for geometry (shielding + diffracted direction), so in-grid and
out-of-grid scale identically with charge mass. PHASE 5 COMPLETE (all three themes). Phase 3:
voxel acoustic hybrid solver -- grid, FDTD core, boundaries, hybrid source coupling, scene voxelization,
real-time async run, geometry-aware forces + damage, confined/bunker showcase (emergent secondary shock
+ doorway diffraction), worker-side reverberation probe, Step 9 (cell-budget perf cap + voxelization
timing + rigid ground plane), Step 9b (absorbing outer boundary + AnalyzeReverberation same-sign
tightening), and the acoustic-field momentum-flux impulse for in-grid bodies. Phase 4: Step 1 DIRECTIONAL
CHARGE SHAPES (GetChargeShapeFactor, P2 multipole) + Step 2 SETTINGS CENTRALIZATION (one epicenter Blast
Duration drives both solvers; categorized panels); Steps 3-8 added the TOOLING layer:
UExplosionLabDeveloperSettings (project-wide defaults), UExplosionLabSubsystem (active-explosion
registry + perf buffer + slow-mo), UExplosionProfileInspectorModel (reflection-driven runtime parameter
inspector over a DUPLICATED profile), the perf-monitor readout, a separate editor-only module
(RealisticExplosionsEditor: profile details customization + asset factory + epicenter visualizer), and a
one-screen sandbox HUD verifying it all. MAJOR ARCHITECTURE CHANGE: the THROW is now
IMPULSE-BASED EVERYWHERE and frame-rate-independent -- the old Path A (per-tick Chaos Field_LinearForce +
the UBlastFieldNode_Friedlander class) was RETIRED; throwable bodies are excluded from voxelization; the
solver re-inits each detonation. PHASE 5 Theme 1 (DIRECTIONAL FOLLOW-UPS) pushed the GetChargeShapeFactor
lobe through the rest of the pipeline: it now also scales OVERPRESSURE DAMAGE (DirectionalDamageFraction),
the IN-GRID acoustic SOURCE (an ellipsoidal line/disc Gaussian, AddSoftSourceEllipsoid + GetChargeSource
Elongation), and the PER-CHUNK GC throw (ComputeDirectionalChunkLaunchVelocity replaces the uniform whole-GC
AddRadialImpulse) -- and EChargeShape::Shaped became a real Munroe-effect FORWARD JET (a von Mises-Fisher
lobe). Theme 2 (MULTI-BLAST): the FDTD driver/worker took a SOURCE LIST (FBlastSource); a subsystem
EAGER-JOIN clusters near-simultaneous nearby epicenters into ONE shared grid so their fields COMBINE; a
later blast now RE-PUSHES already-loose GC debris (PushLooseDebris -> per-chunk ApplyLinearVelocity, which
wakes settled chunks); and an OPT-IN weakly-nonlinear stiffness term gives overlapping shocks the
shock-on-shock amplification TENDENCY (default OFF keeps the LINEAR solver the validated reference). NOTE:
the roadmap is now SEVEN phases -- VFX moved to a new Phase 6 and
showcase levels to a new Phase 7 (see section 8). Source links are given inline in each part that uses them;
the full citation list with links is section 11.

PRIMARY GOAL: a real-time explosion system/simulation for Unreal Engine 5.7 that is as
PHYSICALLY REALISTIC as practical -- every visible behaviour (blast wave, fragment throw,
fireball, dust, structural break timing) is driven by published blast-physics formulas with
traceable sources, not by hand-animated "stage prop" effects. Accuracy and validation are
prioritised over spectacle (this is a thesis deliverable). The engine is a Linux UE 5.7.4
source build at /home/dragos/UnrealEngine.

# 1. SYSTEM DESIGN OVERVIEW

The plugin is built in three layers, deliberately separated so the physics can be unit-tested
in isolation and reused independently of any scene:

  LAYER 1 -- Analytical math (stateless, pure, thread-safe)
     UExplosionMathLibrary : UBlueprintFunctionLibrary
     ~19 static double-precision functions implementing the blast equations. No globals, no
     allocation, no engine side effects. Validated (with the Phase-3 voxel layer) by 65 headless
     automation tests.

  LAYER 1.5 -- Voxel acoustic FDTD core (Phase 3; pure C++, no UObject, thread-safe)
     FExplosionVoxelGrid + FAcousticFDTDSolver + Voxel/{VoxelizeScene, BlastFDTDDriver, FieldSampling}
     A staggered-grid linear-acoustic finite-difference solver that PROPAGATES the analytical wave
     through scene geometry (diffraction / reflection / shielding). No engine dependency -> fully
     headless-testable and runnable on a worker thread. (See sections 3.3 and 4 AD-15..AD-18.)

  LAYER 2 -- Per-explosion solver (stateful, ticking)
     UExplosionSolverComponent : UFieldSystemComponent   (analytical free-field paths A2 + B; Path A retired)
     UExplosionAcousticSolverComponent : UActorComponent  (Phase 3 -- owns the voxel grid + FDTD
       worker; voxelizes the scene, runs the solver async, drives geometry-aware forces + damage)
     Both sit on AExplosionEpicenter. Each holds one detonation's live state and drives its consumers
     (Chaos, Niagara, materials, debug draws / the voxel field) from a single source of truth.

  LAYER 3 -- Authoring + scene glue (data + placeable actor)
     UExplosionProfile : UDataAsset       -- the reusable "recipe" for one explosive charge
     AExplosionEpicenter : AActor         -- placeable detonation point owning BOTH solver components
       (the acoustic component is auto-created in C++ to dodge the NVIDIA-595 "Add Component" crash)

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
          - Path A2  : per-GC, when SimTime >= ArrivalTime(R), CrumbleActiveClusters()
                       + AddRadialImpulse() to launch the freed chunks
          - Path B   : overlap query -> at each body's wave arrival, ONE outward AddImpulse(i+(Z)),
                       then a smaller inward (suction) AddImpulse at arrival+T+ on plain rigid bodies,
                       both scaled by the directional charge-shape factor (Phase 4). Two frame-rate-
                       independent impulses; in-grid bodies defer to the voxel field.
          - (Path A -- a per-tick Friedlander Chaos Field_LinearForce -- was RETIRED in Phase 4: a force
                       field integrates as force*dt and under-sampled the ms-scale spike at coarse frame
                       rates -> frame-rate-dependent throw. The analytical formulas are unchanged; throw
                       is now impulse-based everywhere -- Path A2 + Path B + the acoustic momentum flux.)
          - debug draws (shock sphere, ground circle, per-chunk force lines) if enabled
          - at SimTime_s >= MaxBlastDuration_s: deactivate held Niagara, stop ticking

Functionalities IMPLEMENTED so far:
  - Analytical blast wave: peak overpressure, positive/negative phase waveform, arrival time,
    shock-front propagation (decelerating Rankine-Hugoniot front).
  - Geometry Collection break timed by analytical wave arrival (CrumbleActiveClusters at Ta).
  - Fragment throw via radial blast impulse scaled by the analytical positive impulse.
  - Direct rigid-body throw (Path B): TWO frame-rate-independent arrival impulses -- an outward i+(Z)
    impulse at the wave's arrival, then a smaller inward "implosion" (suction) impulse at arrival+T+
    (Phase-2D fix; replaced the earlier frame-rate-dependent per-tick Friedlander force).
  - Visual effects driven by live physics: shockwave shell (integrated front radius),
    Brode fireball (charge-scaled), physics-driven ground dust ring (tracks the front),
    debris bursts on chunk break, material refraction via MPC.
  - Debug visualization mode (C++ primitives + Niagara debug appearance).
  - Surface vs free-air burst auto-detection (height-of-burst line trace).
  - Thermal + overpressure damage to actors; multi-GC charge-scaled wall showcase; impulse-momentum
    VelocityGain calibration; Karlos R1-reflected scoped fix (Phase 2, Steps 8-12).
  - VOXEL ACOUSTIC HYBRID (Phase 3): a uniform-grid linear-acoustic FDTD that voxelizes the scene
    and propagates the analytical wave through it on a worker thread, yielding GEOMETRY-AWARE forces
    (shielded behind walls, amplified in corners) and damage (shielded actors take less). Detonation-
    synced; double-buffered; debug-drawable (voxelization surface + live pressure slice).
  - EMERGENT CONFINED-BLAST EFFECTS (Phase 3 Step 8): in a sealed/voxelized room the field produces
    a SECONDARY pressure peak from wall reflection (reverberation) and CHANNELLING/diffraction through
    a doorway -- effects the free-field model cannot. Measured at a probe (a placeable Probe Actor
    marker) recorded at the FDTD timestep on the worker thread (Step 8b) and reported as direct +
    secondary peak with the reverberation delay.
  - PHASE 4 COMPLETE -- tooling + interactivity + directional charge shapes (all 8 steps):
    (1) DIRECTIONAL CHARGE SHAPES: cylinder side-on / plate face-normal via an energy-conserving
        P2-multipole factor (GetChargeShapeFactor) scaling the Path-B throw.
    (2) SETTINGS CENTRALIZATION: one Blast Duration on the epicenter drives both solvers; each
        component's knobs grouped (Grid/Field/Run/Debug + Tuning/Debug).
    (3) PROJECT DEFAULTS: UExplosionLabDeveloperSettings (Project Settings -> Plugins -> Real Explosion)
        -- default profile, voxel-cell ceiling, master debug-draw gate.
    (4) LAB SUBSYSTEM: UExplosionLabSubsystem (GameInstance) -- active-explosion registry, rolling perf
        buffer, slow-mo helper.
    (5) RUNTIME PARAMETER INSPECTOR: UExplosionProfileInspectorModel reflection-walks a DUPLICATED
        profile (never mutates the asset) into typed get/set rows; a Blueprint widget renders + live-edits
        them, applied to the next detonation.
    (6) PERFORMANCE MONITOR: the perf buffer carries solver-tick + voxel-FDTD-step ms + breaks + active
        count; GetPerfReadout feeds a HUD.
    (7) EDITOR MODULE (RealisticExplosionsEditor, editor-only): profile details customization + asset
        factory + an epicenter component visualizer (charge-axis arrow + fireball ring).
    (8) SANDBOX HUD: a one-screen inspector + perf + Detonate + slow-mo, used to verify (1)-(7) in PIE.
  - THROW IS NOW IMPULSE-BASED EVERYWHERE (frame-rate-independent): Path A's per-tick Chaos
    Field_LinearForce was retired; throwable physics bodies are excluded from voxelization (they no
    longer self-voxelize into walls); the solver re-inits each detonation (repeat blasts re-run).

Functionalities PLANNED:
  - Phase 3 remaining: none in core -- Steps 9 (3D scale-up + perf cap + ground reflection) and 9b
    (absorbing outer boundary + AnalyzeReverberation tightening) are DONE; the old Step 10 VFX
    visualization moved to Phase 6.
  - Phase 2D backlog: per-cluster crumble timing; full Kingery-Bulmash reflected; (scorch decals etc.
    moved to Phase 6).
  - Phase 5 Theme 1 (directional follow-ups) + Theme 2 (multi-blast: shared multi-source grid, loose-debris
    re-push, opt-in nonlinear shock-on-shock) are DONE. Theme 3 (GPU voxel solver) 7a-7f DONE -- CPU/GPU
    bit-parity proven, a flag-gated (bUseGPUAcousticSolver) GPU runner streams the blast across frames and
    drives the same throw/damage/probe, 7e adds a GPU cell-budget scale-up + perf readout + LOD, and 7f makes
    voxelization bounded (~7x faster). The THROW MODEL is analytical-magnitude + voxel-geometry (3.2c).
    PHASE 5 COMPLETE. FOLLOW-UPS (parked): the bounded voxelization degrades for debris-cluttered grids
    (per-component cell test / async-worker / GPU voxelization); a true GPU-timestamp perf profile. (Networking
    was OUT of Phase 5 scope.)
  - VFX & presentation: pressure-field visualization, shrapnel (NS_Shrapnel), scorch/blast decals,
    post-process distortion, audio + camera shake (Phase 6).
  - Showcase & comparison levels: bunker / bridge / wall / modular building / projectile-launch +
    type/size/shape comparison scenes (Phase 7).


# 2. PROJECT STRUCTURE

Plugin root: Plugins/RealisticExplosions/

  RealisticExplosions.uplugin            -- declares the plugin; enables the Niagara plugin dep
  Source/RealisticExplosions/
    RealisticExplosions.Build.cs          -- module dependency list (see section 6)
    Public/
      ExplosionTypes.h                    -- constants, enums, structs (no logic)
      ExplosionMathLibrary.h              -- the analytical math API (Layer 1)
      ExplosionProfile.h                  -- UExplosionProfile data asset (Layer 3)
      ExplosionSolverComponent.h          -- the analytical solver component (Layer 2)
      ExplosionAcousticSolverComponent.h  -- Phase 3 voxel-FDTD component (Layer 2)
      ExplosionEpicenter.h                -- placeable detonation actor (Layer 3)
      ExplosionDamageTypes.h              -- UExplosionThermal/BlastDamageType (Step 8)
      RealisticExplosions.h               -- module interface
      ExplosionLabDeveloperSettings.h     -- Phase 4 Step 3: UDeveloperSettings (project-wide defaults)
      ExplosionLabSubsystem.h             -- Phase 4 Steps 4/6: UGameInstanceSubsystem (registry + perf + slow-mo)
      ExplosionProfileInspectorModel.h    -- Phase 4 Step 5: reflection inspector model (duplicated profile)
      (Field/BlastFieldNode_Friedlander.h -- REMOVED in Phase 4: was the Chaos field node UObject for the
                                             retired Path A; its native graph wrapped UExplosionMathLibrary
                                             ::FriedlanderPressure, which remains.)
      Voxel/ExplosionVoxelGrid.h          -- Phase 3 Step 1: FExplosionVoxelGrid (grid + indexing)
      Voxel/AcousticFDTDSolver.h          -- Phase 3 Steps 2-4: FAcousticFDTDSolver (staggered FDTD)
      Voxel/VoxelizeScene.h               -- Phase 3 Step 5: scene -> solid mask
      Voxel/BlastFDTDDriver.h             -- Phase 3 Step 6: AdvanceBlast (sync evolution driver;
                                             Step 8b adds optional per-step probe recording)
      Voxel/FieldSampling.h               -- Phase 3 Step 7: SampleFieldForce / SamplePressureAt;
                                             Step 8: AnalyzeReverberation (direct + secondary peak)
    Private/
      ExplosionMathLibrary.cpp            -- all formula implementations
      ExplosionProfile.cpp                -- GetEffectiveTNTMass_kg
      ExplosionSolverComponent.cpp        -- solver tick + dispatch paths
      ExplosionAcousticSolverComponent.cpp-- voxelize + async FDTD worker + field forces/damage
      ExplosionEpicenter.cpp              -- detonate + burst-geometry detection
      ExplosionDamageTypes.cpp            -- damage-type bodies
      RealisticExplosions.cpp             -- IMPLEMENT_MODULE
      ExplosionLabDeveloperSettings.cpp   -- Phase 4 Step 3 (minimal; data + inline accessors in the header)
      ExplosionLabSubsystem.cpp           -- Phase 4 Steps 4/6: registry + perf ring + readout + slow-mo
      ExplosionProfileInspectorModel.cpp  -- Phase 4 Step 5: reflection walk + typed get/set + apply
      (Field/BlastFieldNode_Friedlander.cpp -- REMOVED in Phase 4 with the retired Path A.)
      Voxel/{ExplosionVoxelGrid,AcousticFDTDSolver,VoxelizeScene,BlastFDTDDriver,FieldSampling}.cpp
      GPU/{AcousticGPUParity,AcousticGPUBlastParity,AcousticGPUImpulseParity,AcousticGPUStreamParity}Console.cpp
                                          -- Phase 5 Theme 3: RDG console harnesses (RX.GPU* parity, PIE-only)
      Tests/ExplosionMathLibraryTests.cpp -- 85 automation tests
  Source/RealisticExplosionsGPU/            -- Phase 5 Theme 3: GPU compute-shader FDTD (Runtime; PostConfigInit)
    RealisticExplosionsGPU.Build.cs         -- deps: Core, RenderCore, RHI, Projects (no UObjects)
    Public/AcousticGPUSolver.h (+ Private/.cpp) -- plain-C++ API: DispatchBlastFull + the streaming
                                          FAcousticGPUJob (BeginBlastJob/AdvanceBlastJob/PollBlastJob); 6 global shaders
    Private/RealisticExplosionsGPU.cpp      -- StartupModule maps /Plugin/RealisticExplosions -> Shaders/
    (Shaders/Private/AcousticFDTD.usf       -- the 6 compute kernels; under the plugin Shaders/ dir)
  Source/RealisticExplosionsEditor/         -- Phase 4 Step 7: EDITOR-ONLY module (Editor type; never cooked)
    RealisticExplosionsEditor.Build.cs      -- deps: UnrealEd, PropertyEditor, Slate/SlateCore + runtime module
    Public/RealisticExplosionsEditor.h      -- module interface (IModuleInterface)
    Private/RealisticExplosionsEditor.cpp   -- StartupModule registers the details customization + visualizer
    Private/ExplosionProfileDetails.{h,cpp} -- IDetailCustomization: "Derived" readouts (EffectiveTNT, fireball R)
    Public/ExplosionProfileFactory.h (+ Private/.cpp) -- UFactory: "Explosion Profile" in the Add menu
    Private/ExplosionEpicenterVisualizer.{h,cpp} -- FComponentVisualizer: charge-axis arrow + fireball ring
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


# 3. PHYSICS AND FORMULAS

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
    Used: everywhere -- shock-front integration, crumble timing, waveform, impulse, the acoustic source.

(D) SHOCK-FRONT VELOCITY (Rankine-Hugoniot, moving normal shock)
    Us = c0 * sqrt( 1 + ((gamma+1)/(2*gamma)) * (Pso / P0) )
    Source: Anderson (2003) "Modern Compressible Flow" 3rd ed., Ch. 7 (Eqs. 7.16-7.17);
    equivalent forms in Liepmann & Roshko (1957), Whitham (1974), Kinney-Graham (1985).
    Used: per-tick shock-front integration (front decelerates as Pso decays with distance);
    ArrivalTime.

(E) ARRIVAL TIME
    Ta = R / Us(Pso)
    Used: GC crumble timing (Path A2), Path B temporal waveform, radial impulse, the acoustic source.

(F) PEAK SIDE-ON OVERPRESSURE (Kinney-Graham)
    Pso(Z) = P0 * 808 * (1 + (Z/4.5)^2)
             / [ sqrt(1+(Z/0.048)^2) * sqrt(1+(Z/0.32)^2) * sqrt(1+(Z/1.35)^2) ]
    Source: Kinney & Graham (1985) "Explosive Shocks in Air" 2nd ed.; quoted in Kavicky (2020) Eq. 2.
    Used: the central pressure quantity -- shock-front intensity, crumble timing, waveform peak,
    radial impulse strength, overpressure damage, the acoustic source, debug intensity.

(G) POSITIVE-PHASE DURATION
    t+/W^(1/3) [ms/kg^(1/3)] = 980*(1+(Z/0.54)^10)
        / [ (1+(Z/0.02)^3) * (1+(Z/0.74)^6) * sqrt(1+(Z/6.9)^2) ]
    T+ = (above) * W^(1/3) * 1e-3   [s]
    Source: Zhou-Wang-Li (2019); matches Kinney-Graham tabulation within ~1%.
    Used: waveform, positive impulse, the acoustic source.

(H) DECAY COEFFICIENT b(Z, Geometry, Target)  (waveform sharpness)
    b = 10^( C0 + C1*U + C2*U^2 + ... )   with   U = K0 + K1*log10(Z)
    Four coefficient sets (Geometry in {FreeAir spherical, Surface hemispherical} x
    Target in {Incident, Reflected}); region split at Z = 2.0 (spherical) / 2.5 (hemispherical).
    Source: Karlos, Solomos & Larcher (2016), IJPS 7(3), Tables 1 and 2.
    Used: Friedlander positive lobe (waveform + impulse + the acoustic FDTD source). FORCES USE INCIDENT (the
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
    Used: Path B temporal waveform (positive); the acoustic FDTD source injection.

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

(R) CHARGE SHAPE FACTOR -- directional blast (Phase 4 Step 1; GetChargeShapeFactor)
    f(dir) = 1 + Q * (sin^2(phi) - 2/3)      phi = angle(AxisDirection, receiver dir)
    A leading axisymmetric multipole: monopole (1) + quadrupole (P2). (sin^2 - 2/3) = -(2/3) P2(cos phi)
    has zero spherical mean, so <f> = 1 EXACTLY -> the shape REDISTRIBUTES blast energy, never adds it.
      Sphere: f = 1 (exact, isotropic).
      Shaped (Phase 5 Step 4 -- a different branch, NOT the P2 path): a Munroe-effect FORWARD JET, modelled
                as a von Mises-Fisher lobe f = kappa*exp(kappa*cos phi)/sinh(kappa) (the spherical analog of
                a Gaussian; <f>=1 EXACTLY, so still energy-conserving, but FRONT/BACK ASYMMETRIC unlike the
                symmetric P2 shapes). kappa (jet sharpness) = 1/(cone half-angle = AspectRatio)^2, clamped
                [JET_K_MIN=0.5, JET_K_MAX=20] for stability; forward ~2.3x at the default, ~8-16x at a tight
                cone, ~0 backward. See AD-29.
      Cylinder: Q = clamp(GMAX_CYL*(1 - 1/AspectRatio), -GMAX_CYL, GMAX_CYL); AspectRatio = L/D,
                GMAX_CYL = 0.9. L/D>1 (rod) -> Q>0 SIDE-on strong; L/D<1 (disc) -> Q<0 AXIAL strong (the
                literature sign flip); L/D=1 -> isotropic. Side/axial ~2x at L/D=3.
      Plate:    Q = -clamp(GMAX_PLATE*(1 - 1/max(AspectRatio,1)), 0, GMAX_PLATE); GMAX_PLATE = 1.2 ->
                face-NORMAL (axial) lobe, up to ~3x normal/edge.
    Floored at 0.05 (P2 shapes); degenerate axis/receiver -> 1.0. LongestDimension_m is near-field only.
    Used: in Phase 4 the lobe scaled only the Path-B rigid-body throw; PHASE 5 Theme 1 pushed the SAME lobe
    through the whole pipeline -- the PER-CHUNK GC fragment throw (ComputeDirectionalChunkLaunchVelocity,
    AD-30), the OVERPRESSURE DAMAGE fraction (DirectionalDamageFraction, AD-29), and -- via the DUAL line/
    disc source geometry, not f directly -- the IN-GRID acoustic source (GetChargeSourceElongation, 3.4 +
    AD-29). Sources: Held (1983); Knock & Davies (2015); "Blast loads ... cylindrical shells ...
    orientations," Sci. Reports 13 (2023, the L/D<1 flip + ~2x contrast); Zhao et al. (2021); UFC 3-340-02
    (plate broadside/edge); shaped jet -- Birkhoff/MacDougall/Pugh/Taylor (1948) + Walters & Zukas; vMF --
    Fisher (1953). Tests: ChargeShapeFactor_Directional + _EnergyConserved + _ShapedJet +
    DirectionalDamageFraction + ChargeSourceElongation + FDTD_DirectionalSource.

--------------------------------------------------------------------------------
3.2 How the formulas chain into the live simulation
--------------------------------------------------------------------------------
  Charge:        W = ChargeMass_kg * RE  (x1.8 if surface)
  Per distance:  Z = R/W^(1/3) -> Pso(Z), T+(Z,W), b(Z), Ta(R,Pso)
  Shock front:   R(t+dt) = R(t) + Us(Pso(Z(R))) * dt           (decelerating front)
  Wave at body:  tau = SimTime - Ta;  P_signed = Friedlander(positive) then Cubic/Teich(negative)
  Rigid body:    at Ta -> outward AddImpulse(VelocityGain*(i+(Z) + i_drag(Z))*ShapeF) -- UFC diffraction
                 (linear) + drag (quadratic) total impulse (3.2c; in-grid bodies reuse this magnitude x a
                 voxel shielding factor); at Ta+T+ -> inward
                 AddImpulse(0.4*i+(Z)*VelocityGain*ShapeF, the "implosion"). Frame-rate-independent kicks
                 (Path B; see 3.2b). ShapeF = GetChargeShapeFactor(Geometry, Dir) (3.1 R).
  GC fragment:   at SimTime >= Ta -> Crumble + radial impulse, Strength = i+(Z) * VelocityGain (diffraction
                 only for now; drag term is a noted follow-up for GC chunks)
  Fireball/dust: Rf(W) sizes the fireball; Intensity = clamp(Pso_front / P0, 0..1) drives VFX

--------------------------------------------------------------------------------
3.2b Path B rigid-body throw: impulse-momentum, not per-tick force (Phase-2D fix)
--------------------------------------------------------------------------------
A blast positive phase lasts ~milliseconds -- far shorter than a game frame. Applying it as a
per-tick AddForce(P_signed) integrates a sharp transient as force x physics-dt, which UNDER-samples
the tall, brief positive spike and OVER-samples the long, shallow negative trough -> the result was
frame-rate-dependent and the suction dominated (objects sucked IN). Fixed by switching to the
impulse-momentum model the GC chunks already use (Step 11): each body gets TWO one-shot impulses --
  (1) OUTWARD at the wave's arrival Ta:        J+ = i+(Z) * VelocityGain          (AddImpulse, bVelChange=false -> dv = J/m)
  (2) INWARD ("implosion") at Ta + T+:         J- = SuctionFraction * J+,  SuctionFraction = 0.4
Because J- < J+ the net throw is OUTWARD with a smaller pull-back. Both are analytical impulses, so
the throw is frame-rate-independent (identical at normal speed and slomo). NOTE on the suction
magnitude: the raw Rigby NegativeImpulse i-(Z) is reflected-hemispherical basis and at Z~1 is ~8x the
incident i+ (it would re-create the suck-in artefact), so we use a fixed fraction of the incident i+
(empirical near-to-mid-field i-/i+ ~ 0.2-0.5; Rigby 2014) -- a consistent-basis approximation pending
a Z-dependent incident-basis i-. Bodies INSIDE the voxel grid are skipped here and driven by the
geometry-aware acoustic field instead. Used: ComputeRadialImpulseStrength (i+) +
ComputeRadialSuctionImpulseStrength (0.4*i+); DispatchDirectImpulseToOverlaps (per-body 2-stage gate).

--------------------------------------------------------------------------------
3.2c UFC total object loading: diffraction + drag (throw-model unification, Phase 5)
--------------------------------------------------------------------------------
WHY: two throw paths drove bodies depending on location -- Path B (analytical, OUTSIDE the voxel grid)
used the PRESSURE IMPULSE i+ = integral p dt (LINEAR in peak overpressure Pso), while the IN-GRID acoustic
field used the MOMENTUM FLUX integral (p*v)/c dt (QUADRATIC, since the FDTD particle velocity v ~ p). A
linear and a quadratic curve can be calibrated to AGREE AT ONE CHARGE but diverge as mass changes: at
50 kg both matched, at 500 kg the in-grid bodies flew far harder than out-of-grid ones (a boundary jump).

FIX (UFC 3-340-02 / Baker total object loading + ANALYTICAL-MAGNITUDE in-grid). The throw MAGNITUDE is the
SAME calibrated analytical impulse everywhere, so it scales with charge identically in and out of the grid:
  M_analytical(R) = VelocityGain * (i_diff + i_drag)
    i_diff = integral p+ dt              (positive-phase PRESSURE impulse; diffraction; LINEAR in Pso)  -- ML::PositiveImpulse
    i_drag = integral p^2/(rho0*c0^2) dt (DYNAMIC-PRESSURE / drag loading; QUADRATIC in Pso)            -- ML::DynamicPressureImpulse
  - OUT-OF-GRID (Path B):  throw = M_analytical * ShapeF * radial_dir.
  - IN-GRID (voxel):       throw = M_analytical * shield * dir, where the voxel field supplies ONLY geometry:
       g      = J_voxel(cell) / maxImp(R)   (the per-cell impulse normalized by the per-radius free-field
                                             envelope maxImp, interpolated at the body's EXACT radius to cancel
                                             the half-cell shell-max bias)
       dir    = g's direction (DIFFRACTED -- bent around corners / through doorways)
       shield = clamp(|g|, 0, 1)            (1 in the open, < 1 behind walls)
    NO ShapeF on the in-grid magnitude: the voxel field's directional soft source already carries the
    charge-shape lobe (side cells -> larger |J_voxel| -> higher shield), so ShapeF would double-count it.

WHY the magnitude is analytical, not the voxel field's own: the voxel field is LINEAR -- it spreads ~1/R from
a fixed near-field seed, so its impulse (especially the quadratic drag) grows with charge FASTER than the
empirical/analytical model. No constant gain reconciles two different growth CURVES (an earlier per-path-gain
attempt still diverged: calibrated at 50 kg, in-grid bodies flew far harder at 150 kg). Driving the magnitude
from the analytical model + using the voxel field for geometry ONLY makes in-grid == out-of-grid at EVERY
charge BY CONSTRUCTION (an open body has g ~ radial unit, shield ~ 1), while keeping the field's geometry-aware
shielding + diffraction.

THROW KNOB: VelocityGain is the SINGLE throw gain (in + out). AcousticForceGain is DEPRECATED-FOR-THROW -- it
cancels in the normalization g = J_voxel/maxImp, so it no longer affects the throw (the voxel impulse field
still exists purely to supply that geometry factor; overpressure DAMAGE uses the peak-pressure field, not this
gain). Used: AcousticSolverComponent::ApplyFieldImpulses (analytical magnitude + radial-max geometry factor);
UExplosionSolverComponent::ComputeRadialImpulseStrength (i+) reused for the magnitude. Sources: UFC 3-340-02;
Baker, Explosions in Air (1973). Tests: DynamicPressureImpulse_Quadratic (drag ~ Pso^2 vs diffraction ~ Pso);
FDTD_FieldImpulseOutward stays green (the solver impulse-gain defaults reproduce the legacy field bit-for-bit).

--------------------------------------------------------------------------------
3.3 Voxel acoustic hybrid (Phase 3) -- equations, schemes, and sources
--------------------------------------------------------------------------------
The analytical layer above is FREE-FIELD. Phase 3 adds a uniform-grid linear-acoustic FDTD that
propagates the wave through scene geometry, giving diffraction / reflection / shielding the closed-form
curves cannot. Files: Voxel/AcousticFDTDSolver, VoxelizeScene, BlastFDTDDriver, FieldSampling.

(S1) ACOUSTIC FDTD UPDATE (staggered "Yee" grid, leapfrog; Step 2). Linear acoustics, SI:
       dv/dt = -(1/rho) grad p ;  dp/dt = -rho c^2 div v
     Discretized (p at cell centres, v on faces; 2nd-order central differences):
       vx[i] -= (dt/(rho*dx)) * (p[i] - p[i-1])
       p[i]  -= (rho*c^2*dt/dx) * ((vx[i+1]-vx[i]) + (vy..) + (vz..))
     Sources: Yee (1966) IEEE TAP 14:302 (the staggered leapfrog scheme); Virieux (1986) Geophysics
     51:889 (velocity-stress analogue); Botteldooren (1995) JASA 98:3302 (canonical ACOUSTIC FDTD);
     Strang, MIT 18.086 OCW "Wave Equation and Staggered Leapfrog"
     (https://ocw.mit.edu/courses/18-086-mathematical-methods-for-engineers-ii-spring-2006/8eaa23367474c809cc0816f24fdacc7f_am53.pdf);
     Schneider "Understanding the FDTD Method" (https://eecs.wsu.edu/~schneidj/ufdtd/); and a direct
     UE precedent, "Acoustic Wave Modeling Using 2D FDTD: Applications in Unreal Engine,"
     arXiv:2507.09376 (https://arxiv.org/html/2507.09376v1), Eqs. 3-7.
     Used: FAcousticFDTDSolver::StepVelocity / StepPressure.

(S2) STABILITY (CFL / Courant) and DISPERSION.
       dt <= dx / (c * sqrt(D)),  D = active dimensions   (Courant number S = c*dt/dx <= 1/sqrt(D))
     2nd-order accurate; numerical dispersion bounded by keeping dx <= lambda_min/10.
     Source: Courant-Friedrichs-Lewy (1928); arXiv:2507.09376 Eqs. 6-7. Used: Init() sets dt; the
     plane-wave test uses a broad (well-resolved) pulse so its peak travels at c.

(S3) BOUNDARIES (Step 3). Rigid wall = zero NORMAL particle velocity (Neumann, dp/dn=0) -> in-phase
     reflection; open domain = Mur 1st-order ABC:
       p[0]^{n+1} = p[1]^n + ((c*dt - dx)/(c*dt + dx)) * (p[1]^{n+1} - p[0]^n)
     Sources: Mur (1981) IEEE TEMC 23:377 + Engquist & Majda (1977) one-way wave eqs
     (https://en.wikipedia.org/wiki/Engquist%E2%80%93Majda_absorbing_boundary_condition;
     worked example https://www.ece.mcmaster.ca/faculty/bakr/ECE757/FDTD-III.pdf); rigid/sound-hard
     boundary per Botteldooren (1995). PARKED alternative (better absorber): Berenger PML
     (Yuan et al. 1997, https://ieeexplore.ieee.org/document/655197/). Used: StepVelocity (solid mask),
     ApplyMurABC.

(S4) STAIRCASE-BOUNDARY APPROXIMATION + VOXELIZATION (Step 5). A Cartesian solid mask gives staircased
     walls (documented error); conformal / finite-volume fitting is the higher-accuracy alternative
     (parked). Sources: Bilbao (2013) IEEE TASLP 21(7):1524 (geometry on a grid: staircase vs fitted);
     Cangellaris & Wright (1991) IEEE TAP 39(10):1518 (staircase-error analysis); solid voxelization /
     inside-outside per Nooruddin & Turk (2003) IEEE TVCG 9(2):191. Used: VoxelizeScene (per-cell
     OverlapBlockingTest vs WorldStatic).

(S5) HYBRID SOURCE COUPLING + VALIDITY REGIME (Step 4/6). A SOFT (additive, transparent) Gaussian
     source injects the analytical Friedlander wave; the grid carries it. The solver is LINEAR-ACOUSTIC
     (speed c, ~1/r spreading): a blast is a supersonic shock until Z ~ 20 m/kg^(1/3), then decays
     ~1/r as sound -- so the hybrid faithfully reproduces SHAPE / arrival / 1/r decay, while the
     supersonic near-field amplitude stays the analytical model's job (Phase 2). Sources: soft-vs-hard
     + additive-source-matches-analytics, Sheaffer & Fazenda (2012) DAFx
     (https://dafx12.york.ac.uk/papers/dafx12_submission_48.pdf); shock->acoustic transition, "Blast
     wave kinematics," Shock Waves (2022) / arXiv:2110.09488 (https://arxiv.org/pdf/2110.09488).
     Used: AddSoftSource, AdvanceBlast.

(S6) GEOMETRY-AWARE THROW -- analytical magnitude x voxel geometry (Step 7; evolved through Phase 2D + 5).
     The in-grid body throw is NOT a per-tick force: a per-cell IMPULSE field is integrated over the whole
     blast (frame-rate-independent) and applied ONCE at blast end (ApplyFieldImpulses). TWO retired models:
     (a) F = -grad p * gain per tick -- integral(-grad p) dt -> ~0 once a linear pulse passes (AD-8/AD-20
     class); (b) the voxel impulse's MAGNITUDE directly -- the LINEAR field's magnitude scales wrong with
     charge (in-grid over-threw at high charge; AD-34 / 3.2c). NOW the voxel impulse field
       J(c) += DragScale*(p*v) + DiffScale*max(p,0)*v_hat   (both along v -> one scalar*v; ~0 behind walls,
                                                             directed along the diffracted wave)
     supplies ONLY geometry: ApplyFieldImpulses normalizes it by the per-radius free-field envelope ->
     g = J_voxel/maxImp(R), then throw = M_analytical(R) * |g|(clamped, the SHIELDING) along g (the DIFFRACTED
     direction). So magnitude scales correctly with charge (analytical, 3.2c) AND bends/attenuates with
     geometry (voxel). The voxel field's own gain cancels in the normalization. Sources: UFC 3-340-02
     (diffraction + drag object loading); Baker (1973); barrier shielding Isaac/Rigby et al. (2022)
     (https://journals.sagepub.com/doi/pdf/10.1177/20414196221118595). Used: AdvanceBlast impulse loop + GPU
     MainImpulseAccumCS (the geometry field); AcousticSolverComponent::ApplyFieldImpulses (analytical
     magnitude x normalized voxel geometry, with a radial-max free-field envelope).

(S7) GEOMETRY-AWARE DAMAGE (Step 7b). Per-actor PEAK local |p| over the blast -> overpressure-injury
     fraction = clamp((p - 35 kPa)/(300 kPa - 35 kPa), 0, 1), applied at blast end. A shielded actor
     saw a lower peak -> less damage. Sources: Bowen, Fletcher & Richmond (1968) lung-injury curves
     (DASA-2113); barrier reduces overpressure (hence injury) Isaac/Rigby (2022). Used:
     ComputeOverpressureDamageFractionFromPressure + AcousticSolverComponent::ApplyFieldDamage.

(S8) REAL-TIME ASYNC FEASIBILITY (Step 6). At 40^3 / dx=25 cm the CFL dt ~ 2e-4 s; a 0.5 s blast is a
     few Gflop -- real-time on one worker core. Finer/3D = GPU (Phase 5). Sources: Savioja (2010)
     DAFx-10 (https://www.dafx.de/paper-archive/2010/DAFx10/Savioja_DAFx10_P43.pdf) real-time FDTD room
     acoustics; Webb & Bilbao (2011) IEEE ICASSP (https://ieeexplore.ieee.org/document/5946404/) ~80x
     on GPU; Raghuvanshi et al. (2010) ACM TOG (https://dl.acm.org/doi/10.1145/1778765.1778805) /
     Triton -- wave-based game audio (the precompute alternative). Used: FAcousticFDTDWorker (FRunnable).

(S9) EMERGENT SECONDARY SHOCK (reverberation) + DOORWAY DIFFRACTION (Step 8). In a sealed rigid room
     the incident pulse is followed by wall-reflected pulses; the FDTD reproduces this as the discrete
     sum of reflections -> a SECONDARY pressure peak at a probe (= reverberation). A barrier with an
     opening passes a diffracted/channelled wave into the geometric shadow. Detection: AnalyzeReverbera-
     tion(pressure-series) returns the DIRECT peak (first |p| max) and the SECONDARY peak (largest |p|
     after the field dips back) -> their ratio + time gap is the reverberation. Validated headless: a
     rigid box yields a strong, clearly-separated secondary peak (a wall echo); a solid wall passes the
     blast to its far side ONLY through a doorway gap. Sources: confined/internal blast multiple-reflec-
     tion + barrier diffraction, Isaac/Rigby et al. (2022) "Blast wave interaction with structures"
     (https://journals.sagepub.com/doi/pdf/10.1177/20414196221118595); reverberation = summed reflections
     (room-acoustic FDTD), Botteldooren (1995) JASA 98:3302, Savioja (2010) DAFx-10. Used:
     FieldSampling::AnalyzeReverberation; tests FDTD_SecondaryShockEmerges / FDTD_DoorwayDiffraction.

(S10) FINE-RESOLUTION RUNTIME PROBE (Step 8b). The runtime probe samples the field at a placeable
     "Probe Actor" marker. Sampling once per GAME frame (~16-30 ms) is far too coarse to resolve the
     direct vs secondary peak (tens of ms apart), so recording is done on the WORKER THREAD at the FDTD
     timestep (~0.1 ms): AdvanceBlast appends the probe cell's pressure after every Step(); the worker
     publishes that fine history under the same lock as the pressure snapshot; the component fetches it
     at blast end, runs AnalyzeReverberation, and logs direct + secondary peak with the reverberation
     delay (timed from dt * sample-index). Used: AdvanceBlast(..., ProbeCell, OutProbe),
     FAcousticFDTDWorker::FetchProbeHistory, AcousticSolverComponent::ReportProbe; test
     FDTD_ProbeRecordsFineHistory.


--------------------------------------------------------------------------------
3.4 Phase 5 directional + multi-blast additions to the acoustic field
--------------------------------------------------------------------------------
DIRECTIONAL SOURCE (Theme 1 Step 2). The injected soft source is an ELLIPSOIDAL Gaussian -- along the charge
  axis W(r) = exp(-r_par^2/(2 sigma_par^2) - r_perp^2/(2 sigma_perp^2)), with sigma_par = SigmaBase*E^(2/3),
  sigma_perp = SigmaBase*E^(-1/3) so the volume sigma_par*sigma_perp^2 is preserved. E = GetChargeSource
  Elongation(Geometry): a rod cylinder -> E>1 (a PROLATE blob = a LINE source -> broadside-strong far field);
  a plate -> E<1 (OBLATE = a DISC -> axial-strong); sphere -> E=1 (isotropic). This is the line/disc-source
  far-field pattern, NOT a per-cell amplitude weight (which radiates the inverted lobe for a finite source;
  AD-29). Sources: Kinsler & Frey (a coherent line source -> a broadside lobe); Sheaffer & Fazenda (2012).

MULTI-SOURCE SUPERPOSITION (Theme 2 Step 5a). AdvanceBlast takes TArrayView<FBlastSource> {cell, mass,
  geometry, shape}; each step it injects EVERY source's Friedlander amplitude into the one grid. Because the
  soft source is additive and the solver linear, the fields SUPERPOSE -- a probe equidistant between two
  equal sources reads ~2x one alone (test). The whole-grid UFC impulse integral (diffraction+drag, 3.2c)
  + the probe stay grid-level (source-agnostic).

NONLINEAR STIFFNESS (Theme 2 Step 6, opt-in). StepPressure's coefficient becomes per-cell:
  p[c] -= (rho c0^2 dt/dx) * (1 + S*clamp(p[c]/P0, -C, C)) * div v,  P0 = 101325 Pa, S = NonlinearStrength,
  C = NonlinearClamp. The factor is the adiabatic stiffness (c^2 = gamma P/rho with P = P0 + overpressure);
  the clamp bounds the local sound speed so the CFL limit (fixed for c0) is not exceeded. The amplification
  is modest + non-monotonic (AD-33).

--------------------------------------------------------------------------------
3.5 GPU compute-shader acoustic solver (Phase 5 Theme 3, Steps 7a-7f)
--------------------------------------------------------------------------------
WHY: the CPU FDTD worker is real-time at ~40^3/dx=25cm but the cell count grows as 1/dx^3, so finer grids
/ bigger extents (more scene geometry in-grid) need the GPU. The SAME leapfrog math is ported to compute
shaders; the CPU solver stays the DEFAULT and the headless parity ORACLE (GPU is opt-in + inert under
-nullrhi). Approach: compute-shader RHI (not Niagara), proof-first + incremental.

MODULE: a SEPARATE runtime module RealisticExplosionsGPU (LoadingPhase PostConfigInit -- global shaders
must register before the gameplay module loads; IMPLEMENT_GLOBAL_SHADER asserts otherwise). Plain C++ API
(no UObjects) in AcousticGPUSolver.h so the gameplay module can call it without RenderCore. Shaders in
Shaders/Private/AcousticFDTD.usf (6 branch-free, Solid-gated kernels: velocity, pressure[+nonlinear],
ellipsoid source inject, Mur ABC X/Y/Z, impulse-accumulate, peak+probe) -- one per-step sequence shared
(AddFDTDStep) by the one-graph and streaming paths. Coefficients are computed CPU-side and passed in, so
the GPU never re-derives dt -> exact coefficient parity with the CPU solver.

PARITY (proven, GPU-vs-CPU): 7b linear core ~3e-7; 7c full blast (source+Mur+nonlinear) linear-tight +
nonlinear-short (float-vs-double sensitivity documented); 7d-1 the throw IMPULSE field + probe ~2e-7;
7d-2 the streaming job vs the one-graph dispatch BIT-EXACT. RDG console harnesses (RX.GPUParity /
GPUBlastParity / GPUImpulseParity / GPUStreamParity) run in PIE (need a real RHI; not headless tests).

STREAMING (7d-2): a full 0.5 s blast is ~6000 steps -> one dispatch would hitch. FAcousticGPUJob holds
PERSISTENT cross-frame pooled buffers (ConvertToExternalBuffer/RegisterExternalBuffer) advanced K steps
per frame (AdvanceBlastJob), with non-blocking FRHIGPUBufferReadback polled across frames (PollBlastJob,
no BlockUntilGPUIdle). Resolves once -> caches the final pressure snapshot, the per-cell PEAK field, the
impulse field, and the probe history under a lock.

INTEGRATION (7d-3): bUseGPUAcousticSolver (Project Settings -> Real Explosion -> Performance, default OFF).
An IAcousticFieldRunner interface abstracts the field backend; the CPU FAcousticFDTDWorker (thread) and a
new FAcousticGPURunner (no thread; pumps Advance+Poll each tick, fast-to-completion) both implement it, so
the component's throw/damage/probe consumers are backend-agnostic. The GPU runner serves the PEAK field for
damage + a STATIC peak reach-map slice (resolved once; the CPU path still animates). A shared PrepareBlast
Source helper derives the source identically for the CPU worker and the GPU runner (one prep, no drift).
The GPU impulse kernel produces the same geometry field the CPU does (used normalized for the throw, 3.2c/S6).
Verified: editor-closed build, headless 85/85 (CPU untouched, GPU inert), PIE A/B parity (probe bit-identical
CPU vs GPU). Sources: Webb & Bilbao (2011) IEEE ICASSP (~80x FDTD on GPU); Savioja (2010) DAFx-10.

SCALE-UP + PERF + LOD (7e). When bUseGPUAcousticSolver is on the grid uses a SEPARATE, much larger budget +
ceiling (GPUVoxelCellBudget ~2M, GPUMaxVoxelCellsCeiling 32M) instead of the CPU MaxVoxelCells/Ceiling, so it
can run a far finer grid the CPU couldn't step in real time (LOD still scales it by view distance + the
concurrent-grid cap; CPU path unchanged). GPUChunkSteps (default 2048) tunes the steps dispatched per frame
(snappier vs heavier per-frame graph). FAcousticGPURunner times end-to-end resolve and reports avg ms/step
via FetchAvgStepMs -> the Step-6 perf monitor's Voxel-ms + a "N steps resolved in T ms over F frames" log
(HONEST: this is RESOLVE latency incl. streaming/readback, NOT pure GPU compute -- a true GPU-timestamp
profile is a follow-up). PIE-measured: a 40^3 grid resolves in ~5 frames, ~0.15 ms/step amortized, no
game-thread hitch. NOTE: the budget is a CAP, not a target -- the resolution is set by the component
CellSize_cm/GridExtent_m, so to use a finer grid you lower CellSize_cm.

VOXELIZATION SPEEDUP (7f). Pushing a finer CellSize surfaced the next cost: VoxelizeSceneIntoMask did ONE
collision overlap query PER CELL over the WHOLE grid on the GAME THREAD (~50 ms at 64k cells -> ~1 s at 1M).
Fix: a cell can only be SOLID inside an in-grid collider's bounds, so ONE broadphase OverlapMulti gathers the
in-grid colliders and the per-cell test runs ONLY over each collider's (padded) cell-AABB; the mostly-air
rest is never tested -> IDENTICAL mask, queries proportional to near-geometry cells. PIE-measured: a clean
64k-cell grid dropped from ~47 ms to ~6 ms (~7x). HONEST LIMIT: the win scales with the AIR fraction -- a
scene cluttered with scattered colliders (e.g. post-fracture debris filling the grid) degrades toward the old
cost (~50 ms), which is the floor, never worse. REMAINING (Theme 3 follow-ups): test candidate cells against
ONLY the gathered components (helps the cluttered case), and/or async-worker / GPU voxelization for extreme
grids; a true GPU-timestamp perf profile.

# 4. ARCHITECTURAL DECISIONS (and why)

AD-1  PLUGIN FORM FACTOR, not project-internal code.
      Reusable across UE5 projects; clean module boundary; thesis-defensible packaging.

AD-2  HYBRID ANALYTICAL + VOXEL design (voxel is Phase 3).
      Closed-form Kinney-Graham/Friedlander curves give validated free-field behaviour cheaply in
      real time; a CPU voxel acoustic finite-difference solver (Phase 3, DONE) ADDS diffraction /
      reflection / channelling for CONFINED scenes (bunker) that closed-form cannot capture. The
      design deliberately omits analytical secondary-shock injection because the voxel solver
      reproduces rebound naturally (documented design note in ExplosionMathLibrary.cpp).

AD-3  STATELESS PURE MATH LIBRARY separated from the stateful solver.
      UExplosionMathLibrary is BlueprintThreadSafe, side-effect-free, double precision. This lets
      the physics be unit-tested deterministically (71 tests) AND called off the game thread (the FDTD
      worker, Path B, the acoustic source) without marshalling. The solver holds all mutable state.

AD-4  CHAOS BREAK VIA CrumbleActiveClusters TIMED BY ARRIVAL TIME -- NOT a strain field.
      UE 5.7 Linux Chaos's Field_ExternalClusterStrain dispatch was empirically verified to
      silently no-op (field evaluates, strain never reaches clustered particles). The working,
      engine-blessed path is UGeometryCollectionComponent::CrumbleActiveClusters(), gated by
      SimTime >= ArrivalTime(R) so the structure breaks WHEN the analytical wave reaches it. The
      entire dead strain-field path (UBlastFieldNode_Strain, profile StrainGain) was removed.

AD-5  FORCE/BREAK PATHS, separated by target type (Path A RETIRED -- see AD-8).
      Path A2 (Crumble + AddRadialImpulse)    -- the Geometry-Collection path: break at Ta, then a
              radial blast impulse launches the freed chunks (engine-native, reliable).
      Path B  (overlap + AddImpulse)          -- plain rigid bodies (Simulate Physics): TWO one-shot
              arrival impulses (outward i+ at Ta, inward suction at Ta+T+), each scaled by the
              directional charge-shape factor (AD-23) -- frame-rate-independent (AD-20). GCs are skipped
              here (Path A2 owns them) and so are bodies inside the voxel grid (the acoustic momentum-
              flux impulse owns them).
      (Path A was a per-tick Friedlander Chaos Field_LinearForce driving particles via a per-sample
      Pso(R,t) vector field -- RETIRED in Phase 4; see AD-8.)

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

AD-8  PATH A (per-tick Chaos Field_LinearForce) RETIRED in Phase 4.
      The Friedlander field node (UBlastFieldNode_Friedlander, deleted) dispatched a per-tick
      Field_LinearForce. The physics solver integrates a force field as force*dt, so the sharp ms-scale
      Friedlander spike was UNDER-SAMPLED at coarse frame rates -> the throw only worked in slow motion
      (frame-rate-dependent). A Field_LinearForce also hits ALL physics bodies, double-pushing rigid
      bodies. RETIRED: throw is now impulse-based everywhere (Path A2 GC radial impulse + Path B arrival
      impulses + the acoustic momentum-flux impulse) -- frame-rate-independent. The analytical formulas
      are UNCHANGED (they still feed the impulse paths + the acoustic source); only the per-tick force
      DELIVERY was removed -- Path B IS the same Friedlander physics, integrated (i+ = the positive-phase
      impulse, a measured/calibrated quantity). Same bug class as AD-20 and the acoustic momentum flux.
      (The solver still inherits UFieldSystemComponent, but no longer dispatches any field command.)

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
      the red shock sphere + on-screen Path B / damage counters. (A per-chunk DrawDebugString was tried
      and reverted -- ~80 persistent text components per Geometry Collection crashed the editor.)

AD-12 HEADLESS AUTOMATION TESTS AS THE PRIMARY REGRESSION GATE.
      Every step adds at least one test; the suite must stay green (65 today). Tests are
      world-free where possible and call the exact production helpers (e.g.
      ComputePathBWaveformPressure, ComputeRadialImpulseStrength, SampleFieldForce, AdvanceBlast) so a
      regression to flat/constant behaviour fails. This was essential when GPU driver crashes blocked
      in-editor PIE.

AD-13 INCREMENTAL DEPENDENCY STRATEGY.
      Modules are added to Build.cs only when the code that needs them is written, producing a
      clean per-step audit trail for thesis defense.

AD-14 POSITIVE-IMPULSE-ONLY FRAGMENT LAUNCH (net-impulse rejected).
      A "net impulse" (i+ - i-) launch was considered for realism but rejected: our only i- is
      Rigby's REFLECTED-hemispherical data, ~3x our INCIDENT i+ at Z=1, so the net clamps to zero
      and no chunk launches. A correct incident-basis net (e.g. integrating the Teich negative
      tail) is a Phase 3+ refinement; the suction on an already-separating fragment is second-order.

AD-15 LINEAR-ACOUSTIC FDTD AS THE HYBRID GRID, with the analytical model as its source (Phase 3).
      The strong nonlinear near-field shock stays analytical (validated, cheap); once the wave is
      ~acoustic (Z > ~20) a staggered velocity-pressure FDTD propagates it through geometry. This is
      the recognised "numerical near obstacles + analytic far field" split. The pure C++ core (no
      UObject) keeps it unit-testable AND thread-safe. Sources in 3.3 (S1, S5). The Cartesian grid
      means staircased boundaries (AD accepted; conformal fitting parked, S4).

AD-16 REAL-TIME ASYNC WORKER + DOUBLE BUFFER.
      The FDTD runs on an FRunnable worker thread paced to a game-thread elapsed-time clock, publishing
      pressure snapshots under a critical section; the game thread samples the latest snapshot. Safe by
      construction: voxelization (world queries) runs on the game thread BEFORE launch; the worker only
      touches the pure solver; grid geometry is const during the run; EndPlay aborts + joins before the
      solver/buffers are destroyed. CFL dt is sub-ms so the worker takes many substeps per frame (S8).

AD-17 GEOMETRY-AWARE FORCES + DAMAGE, with analytical FALLBACK outside the grid.
      Inside the active voxel grid, bodies are pushed by F = -grad p (S6) and actors take overpressure
      damage from their peak local |p| (S7). To avoid double-application, the analytical Path B (forces)
      and the Step-8 overpressure-damage pass both SKIP bodies/actors where the sibling acoustic solver
      IsActiveAndContains(pos) -- so the free-field analytical path covers only what is OUTSIDE the grid.
      The acoustic run is started by AExplosionEpicenter::Detonate (detonation-synced), not BeginPlay.

AD-18 SOFT (ADDITIVE) SOURCE for incident-wave injection.
      The analytical wave is injected as an additive Gaussian blob (transparent: it does not scatter
      diffracted / reflected returns), not a hard overwrite (which would reflect). Absolute amplitude
      calibration is the analytical model's job (acoustic-regime caveat, S5). Source: Sheaffer &
      Fazenda (2012). The rigorous total-field/scattered-field Huygens injection is parked.

AD-19 ACOUSTIC COMPONENT AUTO-ATTACHED IN C++ (driver-crash workaround).
      AExplosionEpicenter creates UExplosionAcousticSolverComponent via CreateDefaultSubobject so it
      never needs the editor "Add Component" dropdown, which crashes on this box's NVIDIA-595 open
      driver (a Slate+Vulkan present fault, same class as the Niagara user-param panel). Configure it
      via the normal Details panel (which does not crash). The charge it uses comes from the Profile
      (single source of truth) -- the earlier duplicate ChargeMass field was removed.

AD-20 PATH-B THROW AS TWO ARRIVAL IMPULSES, not a per-tick force (Phase-2D fix).
      A blast's positive phase is sub-frame; AddForce(P_signed) per tick integrates it as force x dt,
      under-sampling the brief positive spike and over-sampling the long negative trough -> frame-rate-
      dependent net-inward "suck-in". Replaced by the impulse-momentum model (AD-6): one OUTWARD
      impulse i+(Z)*VelocityGain at arrival, one INWARD impulse 0.4*i+ at arrival+T+ (the suction /
      "implosion", kept < i+ so the net is outward). Frame-rate-independent; unifies rigid bodies with
      the chunk launch. The suction uses a fraction of the incident i+ rather than the raw reflected-
      basis NegativeImpulse (which is ~8x i+ at Z~1 and would re-create the artefact); see 3.2b.

AD-21 RUNTIME PROBE VIA A PLACEABLE MARKER, RECORDED ON THE WORKER AT FDTD RESOLUTION.
      The reverberation probe samples a user-placed Probe Actor (an actor reference, not a numeric
      offset -- intuitive + always has a valid transform). Game-frame sampling (~16-30 ms) is too
      coarse to resolve direct vs secondary peak, so the worker records the probe cell every solver
      step (~0.1 ms) and publishes the fine history under the snapshot lock; the component reports the
      direct + secondary peak + reverberation delay at blast end (S10). The probe cell is resolved once
      at detonation; a marker outside the grid warns and records nothing.

AD-22 SECONDARY-SHOCK DETECTION VIA REVERBERATION ANALYSIS (not a hard-coded echo).
      Rather than inject a synthetic secondary shock, the confined effect EMERGES from the FDTD
      reflecting off voxelized walls; AnalyzeReverberation reads it back from a pressure time-series.
      Step-9b tightening: the secondary is the largest later SAME-SIGN rebound AFTER the direct pulse
      settles (a rigid reflection preserves polarity), so a lone free-field pulse's own opposite-sign
      suction lobe is no longer mislabelled as a reflection. Validated by the confined-vs-doorway tests
      (S9) + Field_ReverberationRejectsDirectRarefaction.

AD-23 DIRECTIONAL CHARGE SHAPES via an ENERGY-CONSERVING P2 MULTIPOLE (Phase 4 Step 1).
      f(dir) = 1 + Q*(sin^2 phi - 2/3) about the charge axis -- monopole (1) + leading quadrupole. The
      P2 term has zero spherical mean, so the angular average is EXACTLY 1: the shape REDISTRIBUTES blast
      energy, never adds it. Q (signed) comes from Shape + AspectRatio: cylinder side-on for L/D>1, axial
      for L/D<1 (the literature sign flip); plate face-normal. Chosen over an ad-hoc curve because it is
      the lowest-order anisotropic term of an axisymmetric source and is trivially energy-conserving
      (the headline test). Applied to the Path-B throw; GC/damage/acoustic-source directionality parked.
      Sources: Held 1983; Sci. Reports 13 (2023); UFC 3-340-02. (3.1 R.)

AD-24 THROWABLE BODIES EXCLUDED FROM VOXELIZATION.
      A simulating physics body that blocks WorldStatic (e.g. the PhysicsActor preset) would otherwise
      voxelize ITS OWN cell solid -> it sits inside a wall and the field accumulation skips it (zero
      force, zero damage). BuildAndVoxelize overlaps the grid for simulating bodies and adds them to the
      voxelizer IgnoreActors list (same mechanism as ignoring the probe marker). Only STATIC scene
      geometry stays solid; the things we throw stay air. (A body resting flush against a REAL wall cell
      is the remaining edge case -> nearest-air-cell sampling fallback parked, section 9.)

AD-25 SOLVER RE-INITIALISED EACH DETONATION (re-voxelize on every Detonate).
      StartSolverWorker re-voxelizes every detonation, which calls Solver.Init() (StepCount=0, fields
      zeroed). Without it a second blast reused the first run's StepCount, the worker loop
      (StepCount*dt < MaxDuration) was already satisfied, and the FDTD never re-ran ("integrated field
      impulse -> 0 body(ies)"). Re-voxelizing also re-centres the grid on the current detonation point
      and re-excludes the (now-moved) bodies. The old worker is stopped+joined BEFORE the re-init.

AD-26 SINGLE BLAST-DURATION ON THE EPICENTER drives both solvers (Phase 4 Step 2).
      AExplosionEpicenter::BlastDuration_s is pushed to Solver->MaxBlastDuration_s and
      AcousticSolver->BlastDuration_s at Detonate, so the analytical dispatch window and the acoustic
      FDTD run can't desync. The per-component values remain as documented standalone (bRunOnBeginPlay)
      fallbacks under an "Advanced" category.

AD-27 RUNTIME INSPECTOR EDITS A DUPLICATED PROFILE, NEVER THE ASSET (Phase 4 Step 5).
      UExplosionProfileInspectorModel::BuildFromProfile does DuplicateObject<UExplosionProfile>(Source,
      this) and edits the COPY -- editing a live UDataAsset would mutate the .uasset on disk. It then
      reflection-walks the copy (TFieldIterator<FProperty>, editable scalars + struct recursion) into typed
      rows with BlueprintCallable get/set, and ApplyToEpicenter points the epicenter's Profile at the copy
      so the NEXT detonation uses the edits. CHOSEN SPLIT (user, 2026-06-11): C++ owns the reflection DATA
      (headless-testable, no world); a Blueprint widget renders the rows -- avoids brittle runtime C++ UMG.
      The walk SKIPS object/soft-object/class/text properties (a physics-tuning inspector, not an asset
      picker), so future VFX asset-ref fields won't clutter it. Test ProfileInspectorModel_WalkAndEdit
      asserts the source asset is unchanged after an edit.

AD-28 EDITOR-ONLY NICETIES IN A SEPARATE MODULE (Phase 4 Step 7).
      A second module RealisticExplosionsEditor (Type "Editor", LoadingPhase PostEngineInit) holds the
      details customization + asset factory + component visualizer, keeping all UnrealEd/PropertyEditor
      dependencies OUT of the runtime module (so cooked/game builds never link editor code). StartupModule
      is commandlet-safe (visualizer registration guarded by GUnrealEd) so the headless -Cmd test run loads
      it without crashing -- that load is the agreed mid-flight check (no runtime test delta). A new module
      means Live Coding crashes on it -> terminal Build.sh with the editor closed (cf. AD-13 incremental deps).

AD-29 DIRECTIONAL FOLLOW-UPS: DAMAGE REUSE, A LINE/DISC ACOUSTIC SOURCE, AND A SHAPED JET (Phase 5 Theme 1).
      Step 1 -- overpressure DAMAGE reuses the SAME energy-conserving lobe as the throw:
      DirectionalDamageFraction = clamp(BaseFraction * GetChargeShapeFactor, 0, 1), so a rod damages
      broadside more than end-on consistently with how it throws (one model, not two). Step 2 -- the IN-GRID
      acoustic source is made directional NOT by a per-cell amplitude weight (a FINITE source radiates the
      DUAL / inverted lobe -- a broadside-heavy ring beams ALONG the axis; this was caught by a FAILING test,
      ratio 0.73) but by SOURCE GEOMETRY: an ellipsoidal Gaussian (AddSoftSourceEllipsoid) -- a PROLATE blob
      is a LINE source (broadside-strong = a rod), OBLATE is a DISC (axial-strong = a plate), set by
      GetChargeSourceElongation; the radiated far field then carries the correct lobe. Volume-preserving
      widths (sigma_par * sigma_perp^2 = const) so the shape redistributes the injected energy, never adds.
      Step 4 -- EChargeShape::Shaped is a FORWARD JET (a vMF lobe, 3.1 R), front/back asymmetric, which the
      symmetric P2 model structurally CANNOT represent -> a separate branch. The in-grid acoustic source
      stays isotropic for Shaped (an axisymmetric ellipsoid cannot make a one-sided jet -- PARKED); the jet
      shows in the free-field throw/damage + the GC throw.

AD-30 PER-CHUNK DIRECTIONAL GC FRAGMENT THROW (Phase 5 Step 3).
      The uniform whole-GC AddRadialImpulse (Phase 2 Step 7b) was REPLACED by a per-chunk launch: each freed
      chunk gets ApplyLinearVelocity(bone, Dir * i+(R_chunk) * GetChargeShapeFactor / chunkMass) so debris
      scatters DIRECTIONALLY + mass-scaled. (a) ApplyLinearVelocity(int32 ItemIndex) takes the transform/
      BONE index, which == the item index for a leaf (checked against engine source), so FChaosBreakEvent.
      Index works directly. (b) Per-chunk mass comes from GetMassAndExtents(bone) (robust across cluster
      levels; BreakEvent.Mass is the LEAF mass and also works). The "chunks just fall" symptom during
      bring-up was NOT a mass bug but CALIBRATION -- dense GC chunks (GC_TestPillar ~2500 kg/m^3 -> tens of
      kg) need a higher VelocityGain; an in-flight "Mass is the cluster" theory was DISPROVEN by an on-screen
      leaf-mass diagnostic (both mass sources read the same ~52 kg). The chunks are not touched by the
      acoustic field (the field paths skip GCs) -> the throw is free-field. Test GCChunk_DirectionalLaunchVelocity.

AD-31 MULTI-BLAST: ONE SHARED GRID via SUBSYSTEM EAGER-JOIN (Phase 5 Steps 5a/5b).
      The FDTD is LINEAR, so its soft source is additive (Pressure[c] += ...) and N sources in one grid
      superpose for free -- 5a only had to give AdvanceBlast + the worker a SOURCE LIST (FBlastSource), with
      the single-source signature kept as a thin WRAPPER so the single blast stays bit-identical (the 6
      existing FDTD tests untouched). 5b chose EAGER-JOIN over a deferred/queued cluster: on detonate,
      StartSolverWorker asks UExplosionLabSubsystem::FindJoinableLead for a recent (~0.1s window) nearby
      (~10m radius, dev settings) active acoustic LEAD; NONE -> become a lead + build as before (single-blast
      path UNCHANGED -> low regression risk); ONE EXISTS -> hand it your source, the lead GROWS its grid to
      span the cluster (ComputeSharedGridBounds) + restarts its worker with all sources. Path B now defers
      in-grid bodies to ANY active grid (IsPointInActiveAcousticGrid) so a joiner does not double-push. WHY
      mostly architectural: linear forces already roughly SUM with separate overlapping grids; the shared
      grid's real payoff is one COHERENT combined field + correct shared-geometry diffraction + ~half the
      cells + the FOUNDATION for the nonlinear term (AD-33). Tests SharedGrid_ClusterBounds +
      FDTD_MultiSourceSuperposition (a midpoint probe between two equal sources reads ~2x). PIE-verified:
      "joined cluster -> 2 source(s)" + two wave systems in one grid.

AD-32 A LATER BLAST RE-PUSHES ALREADY-LOOSE DEBRIS (Phase 5 Step 5c).
      Neither force path moved debris a PRIOR blast already freed: Path B skips all GCs, and the GC throw
      (AD-30) only fires on FRESH break events (a fully-crumbled GC has no clusters left to release).
      PushLooseDebris (one pass at Detonate, after SubscribeToNearbyGCs) scans each nearby GC's LEAF
      transforms (RestCollection->Children empty; cluster nodes skipped -> an intact GC is never shoved
      whole, its disabled leaves no-op) and applies ApplyLinearVelocity per leaf -- which (unlike
      AddRadialImpulse, whose field SKIPS sleeping particles) sets the velocity directly AND wakes the
      settled chunk. Reuses the Step-3 launch math; gated by bPushLooseDebris (default on). PIE-verified.

AD-33 NONLINEAR SHOCK-ON-SHOCK AS AN OPT-IN, CLAMPED STIFFNESS TERM (Phase 5 Step 6).
      The linear FDTD only superposes; real overlapping shocks AMPLIFY (Mach stems). StepPressure gets a
      PER-CELL stiffness factor 1 + NonlinearStrength*clamp(p/P0) (ideal-gas adiabatic c^2 ~ (P0+p)/P0), so
      high-pressure regions propagate faster -> steepen + reinforce on overlap. OPT-IN (bNonlinear default
      OFF, a dev-setting) so the LINEAR solver stays the validated reference and every prior test stays
      green; CLAMPED so c_local stays CFL-stable. HONEST LIMITATION, validated BOTH ways by the test: the
      amplification is MODEST (~0.6% on a coarse grid) and NON-MONOTONIC -- too strong OVER-steepens into a
      grid-scale shock the FDTD numerically dissipates, REDUCING the peak (strength 1.0 made it worse). A
      weakly-nonlinear acoustic FDTD captures the tendency + steepening, NOT the full Mach-stem magnitude
      (shock-capturing on a finer grid is PARKED). Refs: Burgers / Westervelt; UFC 3-340-02 (Mach stem).
      Test FDTD_NonlinearAmplification.

AD-34 ONE THROW MODEL ACROSS THE GRID BOUNDARY: ANALYTICAL MAGNITUDE x VOXEL GEOMETRY (Phase 5).
      The analytical Path B (out-of-grid) threw by the PRESSURE IMPULSE i+ (LINEAR in Pso); the in-grid
      acoustic field threw by the voxel MOMENTUM FLUX (QUADRATIC, v~p). These scale differently with charge,
      so calibrating at one charge left a boundary jump at another (50 vs 500 kg). Two fixes were tried and
      retired: (1) add drag to BOTH paths so both are linear+quadratic, with one gain PER PATH -- still
      mismatched, because the LINEAR voxel field's amplitude spreads ~1/R from a fixed near-field seed and so
      grows FASTER with charge than the empirical model; no constant gain reconciles two different growth
      CURVES (diverged at 150 kg). FINAL DECISION: the in-grid throw takes its MAGNITUDE from the calibrated
      ANALYTICAL model (M = VelocityGain*(i_diff + i_drag), identical to Path B) and uses the voxel field ONLY
      for GEOMETRY -- the diffracted direction + a 0..1 SHIELDING factor (J_voxel normalized by the per-radius
      free-field envelope, interpolated to cancel the shell-max bias). in-grid == out-of-grid at EVERY charge
      BY CONSTRUCTION (an open body -> shield ~ 1), with the field still supplying shielding + diffraction.
      VelocityGain is the SINGLE throw knob; AcousticForceGain is deprecated-for-throw (cancels in the
      normalization). NO ShapeF on the in-grid magnitude -- the voxel directional source already carries the
      charge-shape lobe, so ShapeF would double-count it. i_drag = int p^2/(rho0 c0^2) dt (= the voxel
      momentum flux in free air; dynamic-pressure / blast-wind drag, genuinely quadratic -- physically
      complete, not a fudge). See 3.2c / S6. Refs: UFC 3-340-02; Baker (1973). Tests:
      DynamicPressureImpulse_Quadratic; FDTD_FieldImpulseOutward (green -- legacy field reproduced bit-for-bit).

AD-35 GPU ACOUSTIC SOLVER AS A SEPARATE, OPT-IN, PARITY-VALIDATED BACKEND (Phase 5 Theme 3).
      The voxel FDTD is the cost bottleneck for finer grids. DECISION: port it to compute shaders in a
      SEPARATE RealisticExplosionsGPU module (PostConfigInit so global shaders register; no UObjects) rather
      than Niagara, and keep the CPU solver the DEFAULT + the headless parity ORACLE. The GPU path is opt-in
      (bUseGPUAcousticSolver), inert under -nullrhi, and reached through an IAcousticFieldRunner interface so
      the throw/damage/probe consumers are backend-agnostic. Coefficients are passed CPU-side (no GPU
      re-derivation) -> bit-level parity, proven by RDG console harnesses before the gameplay path trusts it
      (proof-first). A full blast streams across frames on persistent pooled buffers with non-blocking
      readback (no game-thread hitch). See 3.5. Refs: Webb & Bilbao (2011); Savioja (2010).

AD-36 BOUNDED VOXELIZATION: ONLY TEST CELLS THAT CAN BE SOLID (Phase 5 Step 7f).
      Once the GPU could step a finer grid, the game-thread VOXELIZATION (one collision overlap PER CELL over
      the whole grid) became the detonation hitch (~1 s at 1M cells). DECISION (vs. straight to async/GPU
      voxelization): exploit that a cell can only be SOLID inside an in-grid collider's bounds -- ONE
      broadphase OverlapMulti gathers the in-grid colliders, then the per-cell test runs ONLY over each
      collider's padded cell-AABB; the mostly-air rest is never touched. STRICT optimization -- byte-identical
      mask (air cells were always 0), no accuracy change, on the game thread (no async complexity), ~7x faster
      on a clean 64k grid. HONEST LIMIT: the speedup scales with the AIR fraction, so a grid cluttered with
      scattered colliders (post-fracture debris) degrades toward the old full-grid cost (the floor, never
      worse). Heavier follow-ups (per-component cell test, async-worker, GPU voxelization) are parked behind
      this low-risk win. See 3.5. Refs: Nooruddin & Turk (2003) solid voxelization.


# 5. UNREAL ENGINE TOOLS / FUNCTIONALITIES USED (and where)

CHAOS GEOMETRY COLLECTIONS (module GeometryCollectionEngine)
  - Modeling Mode -> Fracture (Uniform Voronoi) authored GC_TestPillar (editor tool).
  - UGeometryCollectionComponent::CrumbleActiveClusters()  -- break trigger (DispatchStrainField).
  - UGeometryCollectionComponent::AddRadialImpulse(Origin, Radius, Strength, RIF_Constant, bVelChange)
    -- fragment launch (Step 7b). Internally dispatches a Field_LinearImpulse radial field.
  - OnChaosBreakEvent (FChaosBreakEvent) + SetNotifyBreaks(true) -- per-chunk break callback
    (SubscribeToNearbyGCs / HandleGCBreakEvent), used to spawn debris. NOTE: BreakEvent.Velocity
    is (0,0,0) for CrumbleActiveClusters-driven breaks; BreakEvent.Mass/Location are valid.

CHAOS FIELD SYSTEM (modules Chaos, ChaosCore, ChaosSolverEngine, FieldSystemEngine)
  - UExplosionSolverComponent still INHERITS UFieldSystemComponent (the base class), but as of Phase 4
    it dispatches NO field command -- Path A (the per-tick FFieldNode<FVector> / Field_LinearForce via
    UBlastFieldNode_Friedlander) was RETIRED (AD-8) and the node class deleted. Throw is impulse-based.
  - AVOIDED: Field_ExternalClusterStrain (documented dead end, AD-4).
  - FieldSystemEngine stays in Build.cs only for the UFieldSystemComponent base class (vestigial; could
    be dropped if the solver is reparented to UActorComponent -- not done, out of scope).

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
  - UWorld::OverlapMultiByObjectType + FCollisionObjectQueryParams -- Path B body discovery; also the
    voxel field-force / field-damage body+actor discovery inside the grid (Steps 7/7b).
  - UWorld::OverlapBlockingTestByChannel + FCollisionShape::MakeBox -- per-cell scene voxelization
    against WorldStatic (Step 5, VoxelizeScene::IsWorldPointSolid).
  - UPrimitiveComponent::AddImpulse / IsSimulatingPhysics -- Path B rigid-body throw (two arrival
    impulses, AD-20). UPrimitiveComponent::AddForce -- the voxel field-force rigid-body push (-grad p).
  - UGameplayStatics::ApplyRadialDamageWithFalloff (thermal, Step 8) + ApplyDamage (overpressure --
    free-field Step 8 and geometry-aware Step 7b) -- HP damage to actors.
  - AActor::FindComponentByClass -- the solver finds its sibling acoustic component to defer in-grid
    bodies/actors (Path B + Step-8 damage coordination, AD-17).
  - DrawDebugHelpers: DrawDebugSphere, DrawDebugCircle, DrawDebugLine, DrawDebugBox (debug viz, incl.
    the voxel-solid surface + the live pressure slice).
  - GEngine->AddOnScreenDebugMessage -- on-screen Path B / crumble / damage / acoustic diagnostics.

THREADING + VOXEL (Phase 3; modules Core/CoreUObject/Engine -- no new deps)
  - FRunnable + FRunnableThread::Create -- the async FDTD worker (FAcousticFDTDWorker), aborted+joined
    in EndPlay (AD-16).
  - FCriticalSection + FScopeLock + std::atomic<double>/<bool> -- double-buffered pressure snapshot
    publish/fetch and the elapsed-time clock between the worker and the game thread.
  - FExplosionVoxelGrid / FAcousticFDTDSolver -- plain C++ value types (no UObject) held by the
    component; the worker steps the solver while the game thread reads only the locked snapshot.
  - TFunctionRef -- the rasterizer delegates its inside/outside test (pure -> headless-testable).
  - PROBE (Step 8/8b): a TObjectPtr<AActor> ProbeActor marker -> Grid.WorldToCell resolves its cell
    once at detonation; the worker records that cell every FDTD step into a second locked buffer
    (FetchProbeHistory), and ReportProbe runs AnalyzeReverberation on it at blast end.

TOOLING (Phase 4; modules Engine + DeveloperSettings; reflection in CoreUObject)
  - UDeveloperSettings (module "DeveloperSettings") -- UExplosionLabDeveloperSettings; config=Game,
    defaultconfig; GetCategoryName "Plugins" -> the Project Settings page (Step 3).
  - UGameInstanceSubsystem (module Engine) -- UExplosionLabSubsystem; UGameInstance->GetSubsystem<>() (or
    the typed "Get ExplosionLabSubsystem" BP node). Holds the registry + perf ring (Steps 4/6).
  - UGameplayStatics::SetGlobalTimeDilation -- the slow-mo helper (Step 4).
  - Reflection (CoreUObject): TFieldIterator<FProperty>, CastField<FDouble/FInt/FBool/FEnum/FByte/
    FStructProperty>, FNumericProperty/FBoolProperty get-set, UEnum option names, FProperty::
    ContainerPtrToValuePtr -- the inspector walk (Step 5).
  - DuplicateObject<UExplosionProfile> -- the inspector's edit-a-copy isolation (Step 5, AD-27).
  - EDITOR MODULE (RealisticExplosionsEditor; modules UnrealEd + PropertyEditor + Slate/SlateCore):
    IDetailCustomization + FPropertyEditorModule::RegisterCustomClassLayout (profile "Derived" readouts),
    UFactory (new-profile asset), FComponentVisualizer + GUnrealEd->RegisterComponentVisualizer (the
    epicenter charge-axis arrow + fireball ring). Editor-only -> never cooked (Step 7, AD-28).

BLUEPRINT / EDITOR
  - UBlueprintFunctionLibrary (UExplosionMathLibrary) -- all formulas BlueprintPure + thread-safe.
  - Level Blueprint (L_TestPillar) -- F key calls AExplosionEpicenter.Detonate(); BeginPlay creates
    WBP_SandboxHUD (Step 8) and adds it to the viewport.
  - UMG widget Blueprints (Step 8): WBP_SandboxHUD (inspector + perf + Detonate + slow-mo) + WBP_InspectorRow
    (a Widget Switcher of typed controls); a Text-property Binding drives each perf label. No C++ UMG and
    no UMG module dep -- the C++ side is just the reflection model + the perf readout (BlueprintCallable).
  - Automation Test framework (IMPLEMENT_SIMPLE_AUTOMATION_TEST, EAutomationTestFlags) -- 85 tests.

BUILD / TOOLCHAIN
  - Terminal Build.sh (editor closed) for any structural change (new UCLASS/UPROPERTY/UFUNCTION/
    Build.cs / new file / file deletion); Live Coding only for function-body-only edits.
  - Headless test run: UnrealEditor -ExecCmds="Automation RunTests RealisticExplosions;Quit"
    -unattended -nopause -nullrhi -log ; authoritative tally in Saved/Logs/LearningExplosions.log.


# 6. BUILD DEPENDENCIES (RealisticExplosions.Build.cs)

Runtime module (RealisticExplosions.Build.cs):
Public:  Core, PhysicsCore, Chaos, ChaosCore, ChaosSolverEngine, FieldSystemEngine,
         GeometryCollectionEngine, Niagara, DeveloperSettings
Private: CoreUObject, Engine, Slate, SlateCore
Editor module (RealisticExplosionsEditor.Build.cs, Phase 4 Step 7 -- Editor type, never cooked):
         Core, CoreUObject, Engine, UnrealEd, PropertyEditor, Slate, SlateCore, RealisticExplosions
.uplugin: enables the Niagara plugin + declares BOTH modules (runtime + the editor one, Type "Editor",
LoadingPhase PostEngineInit). (Chaos / GeometryCollection / Field plugins ship enabled in UE5.)

Per-phase additions (audit trail): Phase 1 added the Chaos/Field/GeometryCollection set as the
solver/field-node/GC code was written; Phase 2 added only "Niagara" (MPC, ApplyRadialDamage,
UDamageType all live in Engine). Phase 3 added NO new module deps -- the voxel FDTD is plain C++ on
Core containers; threading (FRunnable/FRunnableThread/FCriticalSection/std::atomic) is in Core; scene
voxelization + field forces/damage use Engine collision/overlap and GeometryCollectionEngine (already
deps). Phase 4 added "DeveloperSettings" (the settings page) and a SECOND module
RealisticExplosionsEditor for the editor-only niceties (UnrealEd/PropertyEditor kept out of the runtime
module); the subsystem + reflection inspector needed no new deps (Engine + CoreUObject). Phase 5 Themes 1-2
(directional follow-ups + multi-blast) added NO new module deps -- all the directional math, multi-source
FDTD, shared-grid clustering, loose-debris re-push, and the opt-in nonlinear term are pure C++ on the
existing solver/Chaos/Engine surface. Phase 5 Theme 3's GPU voxel solver is the next expected dependency
change (RHI / compute).


# 7. EXPLOSION PROFILES -- creation and parameter meaning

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
    - The charge's physical shape, LIVE since Phase 4 Step 1 and now driving the WHOLE pipeline (Phase 5
      Theme 1): Cylinder (side-on for L/D>1, axial for L/D<1) + Plate (face-normal) make the Path-B throw,
      the per-chunk GC throw, the overpressure DAMAGE, AND the in-grid acoustic SOURCE directional via
      GetChargeShapeFactor / GetChargeSourceElongation (3.1 R, 3.4). Sphere = isotropic; Shaped is now a
      Munroe-effect FORWARD JET (Phase 5 Step 4 -- a von Mises-Fisher lobe). AxisDirection sets the lobe
      orientation; AspectRatio its strength (for Shaped, the cone half-angle in rad); LongestDimension_m is
      recorded but unused (near-field).

  NegativePhaseModel (EBlastNegativePhaseModel: Cubic / ExtendedFriedlanderTeich)
    - Chooses the suction-phase reconstruction in the ComputePathBWaveformPressure helper.
      Cubic (default): Granstrom/Rigby, preserves empirical negative impulse.
      ExtendedFriedlanderTeich: single smooth Teich curve; different suction shape.
    - NOTE: since the Phase-2D fix the LIVE Path B uses arrival IMPULSES (outward i+ then a 0.4*i+
      inward suction), not the per-tick waveform -- so this selector currently has no live effect on
      rigid-body motion. It still drives the tested ComputePathBWaveformPressure helper and is kept
      for that + future use.

  VelocityGain (double, Category "Calibration")
    - THE master force/throw calibration constant. It converts blast pressure/impulse (Pa or Pa.s)
      into the engine force/impulse magnitude, absorbing the unmodeled "exposed area / coupling /
      chunk mass" lumped factor.
    - Path B rigid bodies: outward arrival impulse i+(Z)*VelocityGain, then inward suction impulse
      0.4*i+(Z)*VelocityGain (two one-shot kicks; AD-20).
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

PHASE 3 NOTE: the voxel AcousticSolver also reads from the SAME Profile (single source of truth) at
detonation -- the charge (GetEffectiveTNTMass_kg, for its analytical source) and the damage params
(bApplyExplosionDamage, BaseBlastDamage, BlastDamageType, for the geometry-aware overpressure damage).
There is no separate charge field on the component (the earlier duplicate was removed). The acoustic
component's OWN settings (grid extent / cell size, force gain, the enable/draw/run toggles, and the
Step-8 probe: bRecordProbe + a ProbeActor marker reference) live on the component under "Acoustic
Solver" -- full consolidation into one inspector is Phase 4.


# 8. PHASES AND STEPS

Seven phases total. Phase 1 = analytical MVP [COMPLETE]; Phase 2 = Niagara + heat + realism, Steps
1-12 [COMPLETE] (+ Phase 2D backlog, incl. the Path-B impulse fix [DONE]); Phase 3 = voxel acoustic
hybrid [COMPLETE, through Step 9b]; Phase 4 = tooling/interactivity + directional charge shapes
[COMPLETE, Steps 1-8]; Phase 5 = advanced physics & perf; Phase 6 = VFX & presentation; Phase 7 =
showcase & comparison levels.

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
      [RETIRED in Phase 4 -- Path A removed + node class deleted; throw is now impulse-based, see AD-8.]
  7.  Geometry Collection break-event wiring (GeometryCollectionEngine dep; SetNotifyBreaks +
      OnChaosBreakEvent); first strain-field break attempt.
  8.  Pillar showcase + calibration. KEY FINDING (Step 8c): Field_ExternalClusterStrain dispatch is
      a dead end on UE 5.7 Linux Chaos -> switched to CrumbleActiveClusters timed by ArrivalTime;
      also documented the Karlos R1-Reflected polynomial instability.

--------------------------------------------------------------------------------
PHASE 2 -- Niagara VFX + heat + realism passes  [COMPLETE]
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
  PATH-B IMPULSE FIX [DONE 2026-06-08]: rigid-body throw converted from a frame-rate-dependent
  per-tick Friedlander force to TWO frame-rate-independent arrival impulses (outward i+ at Ta, inward
  0.4*i+ suction at Ta+T+; AD-20, 3.2b). New helper ComputeRadialSuctionImpulseStrength; test
  FRX_PathB_RigidBodyImpulseMomentum.
  ACOUSTIC-FIELD IMPULSE [DONE]: the voxel field force on in-grid bodies (formerly a per-tick
  -grad p AddForce, frame-rate-dependent) is now a worker-integrated MOMENTUM-FLUX impulse
  integral(p*v)/c, applied once via AddImpulse at blast end (gated on Worker->IsFinished()). Note
  integral(-grad p) dt cancels to ~0 once a linear pulse passes; the momentum flux is strictly outward.
  Test FRX_FDTD_FieldImpulseOutward.
  STILL PENDING: Step 10 (per-cluster smooth sweep, high-risk Chaos item-index work); drag /
  dynamic-pressure (Cd*q) impulse + per-chunk effective area; arrival-time-staggered damage.
  MOVED to Phase 6 (VFX): Step-5d DebugMode Niagara authoring (C++ done); scorch / blast decals;
  post-process distortion volume.

--------------------------------------------------------------------------------
PHASE 3 -- Voxel acoustic hybrid solver + confined/bunker scene   [COMPLETE]
--------------------------------------------------------------------------------
A CPU staggered-grid linear-acoustic FDTD that voxelizes the scene and propagates the analytical wave
through it for diffraction / reflection / shielding. Full per-step plan + per-step source links live in
the standalone plan file phase-3-voxel-acoustic-hybrid.md. User decisions: real-time async worker;
validate 2D first then 3D; forces+damage first (VFX later). Physics + sources detailed in section 3.3.

  1.  Voxel grid data structure (FExplosionVoxelGrid; dimension-generic indexing).          [DONE]
  2.  Acoustic FDTD core (staggered velocity-pressure leapfrog, free-field).                [DONE]
      (verify: plane wave at c; CFL stability; 2D point-source symmetry)
  3.  Boundaries: rigid wall (Neumann) + open-domain Mur 1st-order ABC.                     [DONE]
      (verify: in-phase reflection off a solid slab; energy absorbed at the open edge)
  4.  Hybrid source coupling: inject the analytical Friedlander wave as a soft source.      [DONE]
      (verify: acoustic arrival ~R/c with positive front; 1/r far-field decay)
  5.  Scene voxelization: collision -> solid mask + UExplosionAcousticSolverComponent       [DONE]
      + debug draw of the solid surface. (verify: bunker surface voxelized, doorway = gap)
  6.  Real-time async integration: FRunnable worker, double-buffered; pressure-slice draw.  [DONE]
      (verify: live field evolves, no hitching, clean stop)
  7.  Geometry-aware FORCES (F = -grad p * gain) + charge-from-Profile cleanup; Path B       [DONE]
      defers in-grid bodies. (verify: shielded behind a wall, amplified in a corner)
  7b. Geometry-aware DAMAGE (per-actor peak |p| -> overpressure damage at blast end) +      [DONE]
      detonation-synced acoustic run. (verify: behind-wall actor takes less blast damage)
  8.  Confined/bunker showcase + emergent SECONDARY SHOCK (reverberation) + doorway          [DONE]
      diffraction, measured at a probe. AnalyzeReverberation (direct + secondary peak); runtime
      probe via a placeable Probe Actor; tests FDTD_SecondaryShockEmerges / FDTD_DoorwayDiffraction.
      Also fixed the voxelization debug draw to spread its box budget over the whole shell (was
      exhausting it on the floor, hiding walls/ceiling).
  8b. Worker-side fine-resolution probe: record the probe cell every FDTD step (~0.1 ms) on the      [DONE]
      worker (game-frame sampling was too coarse to resolve the echo); AdvanceBlast optional probe
      params + FetchProbeHistory + ReportProbe; test FDTD_ProbeRecordsFineHistory.
  9.  3D scale-up (core was already 3D -> validated) + perf cap (MaxVoxelCells cell-budget that         [DONE]
      coarsens dx when exceeded + voxelization timing log) + rigid GROUND-PLANE reflection
      (downward WorldStatic trace -> mark sub-ground cells Solid; bReflectGround). Tests
      FDTD_SphericalSymmetry3D + FDTD_GroundPlaneReflects.
  9b. Absorbing OUTER grid boundary (Mur open-domain truncation; bOpenBoundaries) so open scenes        [DONE]
      stop ringing off the artificial grid box + AnalyzeReverberation SAME-SIGN tightening (a rigid
      reflection preserves polarity, so the direct pulse's own opposite-sign rarefaction is no longer
      mislabelled as a secondary -> no phantom free-field reverberation). Tests
      FDTD_OpenBoundaryDrainsEnergy3D + Field_ReverberationRejectsDirectRarefaction.
  10. VFX visualization of the pressure field / channelled effects.            [MOVED -> Phase 6]

Test count progression (Phase 3): 48 (end Phase 2) -> 50 (grid) -> 53 (FDTD core) -> 55 (boundaries)
  -> 57 (hybrid source) -> 58 (voxelization) -> 59 (async driver) -> 60 (field force) -> 61 (damage frac)
  -> 63 (Step 8: secondary shock + doorway) -> 64 (Step 8b: fine probe) -> 65 (Phase-2D Path-B impulse fix)
  -> 66 (colour-map slice draw) -> 67 (Phase-2D acoustic momentum-flux impulse) -> 69 (Step 9: 3D
  symmetry + ground-plane reflect) -> 70 (Step 9b: open-boundary drain) -> 71 (Step 9b: reverberation
  same-sign rejection) = 71 at end of Phase 3.
Test count progression (Phase 4): 71 -> 72 (Step 1: the GetChargeShapeFactor 1.0-stub test replaced by
  ChargeShapeFactor_Directional + _EnergyConserved) -> 71 (Path A retired: removed the
  FriedlanderNode_NewEvaluationGraph wiring test; Step 2 + the throw bug-fixes are config/world-glue, no
  delta) -> 72 (Step 3: DeveloperSettings_DefaultsSane) -> 73 (Step 4: PerfRing_RollingWindow) -> 74
  (Step 5: ProfileInspectorModel_WalkAndEdit -- walk + get/set + source-asset isolation) -> 75 (Step 6:
  PerfReadout_Formats). Steps 7-8 add no headless tests (editor-GUI / PIE verification). CURRENT TOTAL: 75.

--------------------------------------------------------------------------------
PHASE 4 -- Tooling + interactivity + directional charge shapes   [COMPLETE -- Steps 1-8]
--------------------------------------------------------------------------------
  Step 1 DIRECTIONAL CHARGE SHAPES [DONE]: GetChargeShapeFactor (energy-conserving P2 multipole --
        cylinder side-on for L/D>1 / axial for L/D<1, plate face-normal) scales the Path-B throw
        (3.1 R; AD-23). Tests ChargeShapeFactor_Directional + _EnergyConserved.
  Step 2 SETTINGS CENTRALIZATION [DONE]: one BlastDuration on the epicenter drives BOTH solvers (no
        desync; AD-26); each component's UPROPERTYs grouped into Grid/Field/Run/Debug (acoustic) +
        Tuning/Debug (solver) sub-categories.
  THROW BUG-FIX BATCH [DONE] (frame-rate-independent throw; done alongside Step 1):
        - Path A (per-tick Chaos Field_LinearForce) RETIRED + FriedlanderNode class deleted (AD-8).
        - Voxelizer excludes SIMULATING physics bodies so throwables don't self-voxelize into walls (AD-24).
        - Solver re-inits / re-voxelizes each detonation so repeat blasts re-run the FDTD (AD-25).
  Step 3 PROJECT DEVELOPER SETTINGS [DONE]: UExplosionLabDeveloperSettings (config=Game, "Plugins" ->
        "Real Explosion") -- DefaultProfile (epicenter fallback), MaxVoxelCellsCeiling (clamps each grid's
        budget), bMasterDebugEnable (gates ALL debug draws). +"DeveloperSettings" Build.cs dep. Test
        DeveloperSettings_DefaultsSane.
  Step 4 LAB SUBSYSTEM [DONE]: UExplosionLabSubsystem (UGameInstanceSubsystem) -- active-explosion registry
        (epicenter registers at Detonate, solver unregisters at blast end), a fixed-capacity perf ring
        (FExplosionPerfSample), SetBlastTimeDilation slow-mo. No new dep (Engine module). Test
        PerfRing_RollingWindow.
  Step 5 RUNTIME PARAMETER INSPECTOR [DONE]: UExplosionProfileInspectorModel -- DuplicateObject the profile
        (the on-disk asset is NEVER mutated), TFieldIterator<FProperty> walk into typed rows
        (Real/Int/Bool/Enum/Vector + struct recursion), BlueprintCallable get/set by row index,
        ApplyToEpicenter points Profile at the duplicate. C++ DATA + a Blueprint widget renders it (user
        decision; no runtime C++ UMG). No new dep. Test ProfileInspectorModel_WalkAndEdit (asserts the
        SOURCE asset stays unchanged -- the headline guarantee). (AD-27.)
  Step 6 PERFORMANCE MONITOR [DONE]: completed the perf buffer with REAL voxel-FDTD step timing (the worker
        publishes avg ms/step under its lock; the acoustic component reports it; PushPerfSample folds it
        into the solver's per-frame sample) + a pure FExplosionPerfReadout formatter (GetPerfReadout) the
        HUD binds. "field dispatches/sec" + "active LOD" omitted (Path A retired / no LOD yet). Test
        PerfReadout_Formats.
  Step 7 EDITOR MODULE [DONE]: a NEW editor-only module RealisticExplosionsEditor (Editor type,
        PostEngineInit) -- IDetailCustomization (a "Derived" category: live EffectiveTNT + fireball radius),
        a UFactory ("Explosion Profile" in the Add menu), an FComponentVisualizer drawing the charge-axis
        arrow + fireball ring on the epicenter. Commandlet-safe StartupModule (guarded by GUnrealEd); the
        mid-flight load check = headless 75/75 with the module loaded. (AD-28.)
  Step 8 SANDBOX HUD [DONE]: a one-screen Blueprint HUD (Detonate button, slow-mo slider, the reflection
        inspector via per-row WBP_InspectorRow widgets, perf readout via Text-property bindings) -- used to
        PIE-verify Steps 3-7 (inspector live-edit + source-asset isolation, perf numbers, registry/slow-mo,
        the Project Settings page, the editor-module GUI). All verified. (Multi-blast HUD control + an H-key
        toggle are deferred to Phase 6 -- see Phase 6.)

--------------------------------------------------------------------------------
PHASE 5 -- Advanced physics & perf   [Theme 1 DONE; Theme 2 DONE (Step 6 PIE pending); Theme 3 PLANNED]
--------------------------------------------------------------------------------
  Re-cut into THEMES: directional follow-ups, then multi-blast, then GPU/LOD.

  THEME 1 -- DIRECTIONAL PHYSICS FOLLOW-UPS (push the Phase-4 charge-shape lobe through the rest of the pipeline):
  Step 1 DIRECTIONAL OVERPRESSURE DAMAGE [DONE]: DirectionalDamageFraction = clamp(BaseFraction *
        GetChargeShapeFactor, 0,1) -- damage now broadside>axial for a rod, consistent with the throw
        (AD-29). Test DirectionalDamageFraction.
  Step 2 DIRECTIONAL ACOUSTIC SOURCE [DONE]: the in-grid source is an ELLIPSOIDAL (line/disc) Gaussian
        (AddSoftSourceEllipsoid + GetChargeSourceElongation) -- a rod injects as a LINE (broadside), a plate
        as a DISC (axial). The first attempt (a per-cell amplitude weight) FAILED its test (radiated the
        DUAL lobe); fixed via source GEOMETRY (3.4, AD-29). Tests ChargeSourceElongation + FDTD_Directional
        Source.
  Step 3 PER-CHUNK DIRECTIONAL GC THROW [DONE]: ComputeDirectionalChunkLaunchVelocity per freed chunk
        (ApplyLinearVelocity replaces the uniform whole-GC AddRadialImpulse); per-chunk mass via
        GetMassAndExtents. The "chunks just fall" symptom was CALIBRATION (dense chunks need a higher
        VelocityGain), not a mass bug (AD-30). Test GCChunk_DirectionalLaunchVelocity.
  Step 4 SHAPED-CHARGE JET [DONE]: EChargeShape::Shaped -> a Munroe-effect FORWARD JET (a vMF lobe in
        GetChargeShapeFactor; the throw/damage/GC consumers inherit it). The acoustic source stays isotropic
        for Shaped (parked). (3.1 R, AD-29.) Test ChargeShapeFactor_ShapedJet (+ Shaped in _EnergyConserved).

  THEME 2 -- MULTI-BLAST INTERACTION:
  Step 5a MULTI-SOURCE FDTD CORE [DONE]: FBlastSource list + a multi-source AdvanceBlast overload (the
        single-source one is a thin wrapper -> single-blast bit-identical). Test FDTD_MultiSourceSuperposition
        (two equal sources -> ~2x at the midpoint) (3.4, AD-31).
  Step 5b SHARED-GRID RUNTIME (eager-join) [DONE -- code+headless; PIE-verified clustering]: the subsystem
        clusters near-simultaneous nearby epicenters into ONE grid (FindJoinableLead / RegisterAcousticLead /
        IsPointInActiveAcousticGrid; ComputeSharedGridBounds spans the cluster); Path B defers in-grid bodies
        to any active grid. Dev settings AcousticClusterRadius_m / _Window_s. Test SharedGrid_ClusterBounds.
        PIE: "joined cluster -> 2 source(s)" + two waves in one grid (AD-31).
  Step 5c RE-PUSH LOOSE DEBRIS [DONE]: PushLooseDebris -- a later blast wakes + shoves a prior blast's
        already-freed GC chunks (per-leaf ApplyLinearVelocity). bPushLooseDebris flag. PIE-verified (AD-32).
  Step 6 NONLINEAR SHOCK-ON-SHOCK [DONE -- code+headless; PIE pending]: an OPT-IN per-cell stiffness term in
        StepPressure (default OFF = linear reference). Captures the amplification TENDENCY + steepening;
        magnitude modest + non-monotonic on a coarse grid (3.4, AD-33). Dev settings bNonlinearShockOnShock +
        NonlinearStrength. Test FDTD_NonlinearAmplification.

  THEME 3 -- GPU VOXEL SOLVER + LOD [PLANNED]: port StepVelocity/StepPressure to GPU compute (Niagara Sim
  Stages or an RHI compute pass) for larger/finer grids -- the hybrid-seam scale-up (bodies OUTSIDE the
  bounded grid are thrown wall-blind by analytical Path B; a bigger GPU grid makes more of the scene
  geometry-aware, LOS-occlusion Path B the cheap backup). Plus a distance/priority/active-blast-budget LOD
  policy. The CPU FAcousticFDTDSolver stays the reference oracle. (Networking is OUT of Phase 5 scope --
  user decision 2026-06-11.)

Test count progression (Phase 5): 75 (end Phase 4) -> 76 (Step 1) -> 78 (Step 2: +ChargeSourceElongation
  +FDTD_DirectionalSource) -> 79 (Step 3) -> 80 (Step 4: +ChargeShapeFactor_ShapedJet) -> 81 (5a) -> 82 (5b)
  -> 82 (5c -- no headless delta; the launch math is already covered, the scan is PIE-verified) -> 83 (6).
  CURRENT TOTAL: 83.

--------------------------------------------------------------------------------
PHASE 6 -- VFX & presentation   [PLANNED, names only]
--------------------------------------------------------------------------------
  Pressure-field / channelled-effect visualization (was Phase 3 Step 10); shrapnel emitter + NS_Shrapnel
  (was Phase 5); scorch / blast decals; post-process distortion volume; the deferred Step-5d DebugMode
  Niagara authoring (C++ side done); dust/fireball visual polish; audio + camera shake. NOTE: Phase-2
  VFX (NS_Shockwave / NS_Fireball / NS_DustMushroom + the MPC shock material) is already DONE in Phase
  2; this phase is the REMAINING / advanced presentation layer, separated so physics + tooling phases
  are not gated on cosmetics.
  HUD POLISH + MULTI-BLAST CONTROL (the Phase-4 sandbox HUD evolves into the showcase HUD): a cleaner
  inspector/perf layout with (a) an EPICENTER PICKER so the inspector + Detonate + perf can target ANY of
  several epicenters -- the Phase-4 HUD binds to ONE via Get Actor Of Class, so this is what enables
  driving multi-blast scenes from one screen; (b) per-epicenter perf instead of the single global
  voxel-ms slot; (c) a visibility TOGGLE on the H key (input action -> show/hide the HUD).

--------------------------------------------------------------------------------
PHASE 7 -- Showcase & comparison levels   [PLANNED, names only]
--------------------------------------------------------------------------------
  The single demonstration phase: show every feature and how outputs DIFFER. Consolidates the scenes
  built incrementally in earlier phases (pillar/bridge, wall L_Showcase_Wall, bunker L_BunkerRoom) and
  adds: a modular destructible building (was Phase 5), a projectile launched by an explosion, and
  side-by-side COMPARISON scenes varying one knob at a time -- explosion TYPE (relative effectiveness),
  charge SIZE (mass), charge SHAPE (sphere/cylinder/plate; needs Phase 4 directional shapes). Includes
  the per-scene editor authoring guide.


# 9. KNOWN ISSUES, LIMITATIONS, AND PARKED ITEMS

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

  - FRAME-RATE UNDER-SAMPLING of the ms-scale waveform (Path B FIXED): the old per-tick Path B force
    integrated the sharp waveform as force x dt, under-sampling the positive spike and over-sampling
    the suction -> frame-rate-dependent net-inward "suck-in". FIXED -- Path B (and GC fragments) now
    use one-shot arrival IMPULSES (AD-6, AD-20, 3.2b), identical at any framerate. The voxel field
    force on IN-grid bodies (formerly ApplyFieldForces, -grad p per tick -- same sensitivity) is now
    FIXED too: the worker integrates a per-cell MOMENTUM-FLUX impulse integral(p*v)/c at FDTD
    resolution and ApplyFieldImpulses applies it once at blast end -- frame-rate-independent.
    (integral(-grad p) dt would cancel to ~0 once a linear pulse fully passes; the momentum flux is
    strictly outward and geometry-aware. Test FRX_FDTD_FieldImpulseOutward.) Phase 4 then removed the
    LAST per-tick force -- Path A (the Friedlander Chaos Field_LinearForce, AD-8) -- so throw is now
    impulse-based EVERYWHERE.

  - THROWABLE BODIES SELF-VOXELIZED INTO WALLS (FIXED, AD-24): a simulating physics body that blocks the
    WorldStatic channel voxelized its OWN cell solid -> it sat inside a wall and the field skipped it
    (zero throw + zero damage at any gain). FIXED -- BuildAndVoxelize excludes simulating bodies from the
    solid mask. PARKED edge case: a body resting flush against a REAL wall/floor cell still samples that
    solid cell (zero) -> a nearest-air-cell sampling fallback is the planned follow-up.

  - IN-GRID THROW IS DELIVERED AT BLAST END, not at wave arrival: an in-grid body gets ONE momentum-flux
    impulse when the FDTD worker finishes the full BlastDuration, so there is a perceptible delay (worker
    wall-time ~1-2 s for a 40^3 grid). Out-of-grid bodies (Path B) get their kick at arrival
    (near-instant). Lower BlastDuration / grid size to shorten it; a streaming per-arrival in-grid impulse
    is a possible future refinement.

  - DIRECTIONAL CHARGE SHAPE applies ONLY to the Path-B throw (Phase 4 Step 1, AD-23): it does NOT yet
    modulate GC fragment throw (AddRadialImpulse is non-directional -> needs per-chunk impulses),
    overpressure DAMAGE, or the acoustic FDTD source; and Shaped (focused jet) falls back to isotropic.
    Documented Step-1 follow-ups (Phase 4/5).

  - PATH-B SUCTION IS A FRACTION OF i+, NOT THE RAW i-: the only empirical negative impulse (Rigby)
    is reflected-hemispherical basis and ~8x the incident i+ at Z~1, which would suck bodies in hard.
    The inward "implosion" impulse therefore uses a fixed SuctionImpulseFraction = 0.4 of the incident
    i+ (empirical near-to-mid-field i-/i+ ~ 0.2-0.5; Rigby 2014) -- a consistent-basis approximation
    pending a Z-dependent incident-basis i- (3.2b).

  - NET-IMPULSE LAUNCH rejected (AD-14): no incident-basis negative impulse available; launch uses
    positive impulse only.

  - PER-CHUNK DrawDebugString crashes the editor (~80 persistent text components per GC) -- removed;
    use the aggregate shock-front circle + per-chunk force lines instead. (The Phase-3 voxel + pressure
    debug draws are likewise capped at ~3000 boxes, surface-only / one-frame, for the same reason.)

  - ENVIRONMENT (this machine): NVIDIA 595.71.05 open kernel module + GTX 1660 causes UE Vulkan
    present crashes (Xid 109); Secure Boot rejects DKMS modules (use Canonical-signed precompiled
    linux-modules-nvidia-*). These are driver/system issues, not plugin issues. The same fault fires on
    Slate popups (the Details "Add Component" dropdown, the Niagara "add User Parameter" panel) -> the
    acoustic component is auto-created in C++ to avoid the dropdown (AD-19).

  - SECONDARY SHOCKWAVE deliberately not analytically injected -- it now EMERGES from the Phase 3 voxel
    solver (wall reverberation) and is MEASURED at a probe (Step 8/8b: AnalyzeReverberation reports the
    direct + secondary peak + reverberation delay; doorway channelling validated headless).

  - MULTIPLE EXPLOSIONS -- now PARTIALLY interacting (Phase 5 Theme 2, was a hard limitation): near-
    simultaneous (~0.1 s) nearby (~10 m) detonations EAGER-JOIN into ONE shared multi-source voxel grid so
    their fields COMBINE (AD-31); a later blast RE-PUSHES already-loose GC debris (AD-32); and an opt-in
    weakly-nonlinear term gives the overlap a shock-on-shock amplification TENDENCY (AD-33). REMAINING gaps:
    the nonlinear amplification is MODEST on a coarse real-time grid (full Mach-stem magnitude needs shock-
    capturing); blasts OUTSIDE the cluster window/radius still run as independent grids whose linear forces
    merely ADD; and the shared MPC shows only the latest blast's material refraction (Niagara is per-
    component, unaffected). Spatially separated / sequential blasts are fine.

  - PHASE 3 ACOUSTIC-REGIME / STAIRCASE CAVEATS: the voxel solver is LINEAR-ACOUSTIC (speed c, ~1/r),
    so it reproduces geometry-dependent SHAPE / arrival / shielding faithfully but NOT the supersonic
    near-field amplitude -- that stays the analytical model's job (Z ~ 20 transition, section 3.3 S5);
    relative shielding is the point, absolute force/damage calibration is analytical. Cartesian
    voxelization gives STAIRCASED boundaries (~O(dx); section 3.3 S4) -- finer dx or conformal/finite-
    volume fitting (Bilbao 2013) is the higher-accuracy alternative, parked. Voxelization runs N^3
    collision overlaps at detonation (a brief one-time cost; coarse grid for the preview).

  - RUNTIME INSPECTOR SCOPE (Phase 4 Step 5): the reflection walk handles only EDITABLE SCALARS
    (double/int/bool/enum + FVector) and recurses structs (FChargeGeometry). It deliberately SKIPS
    object/soft-object/class/text properties -- so VFX asset refs, damage-type classes, and DisplayName
    are NOT runtime-editable (they remain editable in the editor details panel). EditCondition meta is
    ignored (e.g. CustomRelativeEffectiveness shows even for non-Custom explosives). Upside: any NEW
    editable scalar added to the Profile in a later phase appears in the inspector automatically.

  - SANDBOX HUD = SINGLE-EPICENTER + always-on (Phase 4 Step 8): the HUD binds to ONE epicenter (Get
    Actor Of Class) and is always visible; perf is a single global slot (last reporter wins under
    concurrent blasts). Multi-blast HUD control (an epicenter picker + per-epicenter perf) and an H-key
    visibility toggle are DEFERRED to Phase 6 (see section 8 Phase 6). The underlying solvers already run
    multiple independent blasts (the Lab subsystem registry counts them); this is only a HUD limitation.


# 10. VERIFICATION

  - Headless math/solver tests (65, must stay green): see section 5 "BUILD / TOOLCHAIN".
    Tests call the exact production helpers (ComputePathBWaveformPressure, ComputeRadialImpulseStrength,
    ComputeRadialSuctionImpulseStrength, SampleFieldForce, AnalyzeReverberation, AdvanceBlast, the FDTD
    plane-wave/stability/symmetry checks, ...) and assert paper-quoted anchors, monotonicity, sign
    changes across phases, model-selectability, FDTD propagation at c / CFL stability / reflection +
    absorption / 1/r decay / force shielding / emergent secondary shock / doorway channelling /
    fine-probe resolution / i- < i+ (net-outward throw).
  - In-editor PIE (L_TestPillar / L_Showcase_Wall): press F to detonate; expanding shock shell +
    ground dust ring track the red debug sphere; fragments fly outward (VelocityGain controls speed) and
    rigid bodies are thrown OUT then tugged back, identically at normal speed and slomo (Path-B impulse
    fix); charge mass changes ring size and reach. Phase 3: the AcousticSolver draws the voxelized solid
    surface + a live pressure slice; objects behind a wall are shielded (less throw + less damage).
  - PIE bunker (L_BunkerRoom): a sealed voxelized room (Cell Size small enough that walls span >=3
    cells; Grid Extent enclosing the room) contains the field; with a Probe Actor inside + Record Probe
    on, the log reports the direct + SECONDARY peak (reverberation delay). A doorway lets the wave
    channel out. (Grid sizing: cells = (2*Extent/dx)^3; keep ~<=250k for smooth real-time.)
  - Per-step protocol: propose -> approve -> implement -> terminal Build.sh -> headless tests ->
    PIE confirm -> next step. Every step adds at least one test; nothing regresses.


# 11. SOURCE REFERENCES (locked thesis citation chain)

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
  - Bowen, Fletcher & Richmond (1968), DASA-2113 -- blast lung-injury curves (Step 8/7b thresholds).

  PHASE 3 -- VOXEL ACOUSTIC HYBRID (links; cited inline in section 3.3 and AD-15..AD-19):
  - Yee (1966), IEEE Trans. Antennas Propag. 14(3):302 -- original staggered-grid leapfrog (FDTD).
  - Virieux (1986), Geophysics 51(4):889 -- staggered velocity-stress FDTD (mechanical analogue).
  - Botteldooren (1995), J. Acoust. Soc. Am. 98(6):3302 -- canonical acoustic FDTD on a grid.
  - Strang, MIT 18.086 OCW, "Wave Equation and Staggered Leapfrog":
    https://ocw.mit.edu/courses/18-086-mathematical-methods-for-engineers-ii-spring-2006/8eaa23367474c809cc0816f24fdacc7f_am53.pdf
  - Schneider, "Understanding the FDTD Method" (free text): https://eecs.wsu.edu/~schneidj/ufdtd/
  - "Acoustic Wave Modeling Using 2D FDTD: Applications in Unreal Engine for Dynamic Sound Rendering,"
    arXiv:2507.09376 (2025): https://arxiv.org/html/2507.09376v1   (same update eqs + CFL; UE precedent)
  - Courant, Friedrichs & Lewy (1928) -- the CFL stability condition.
  - Mur (1981), IEEE Trans. EMC 23(4):377 -- 1st-order absorbing boundary; built on Engquist & Majda
    (1977) one-way wave eqs: https://en.wikipedia.org/wiki/Engquist%E2%80%93Majda_absorbing_boundary_condition
    (worked example: https://www.ece.mcmaster.ca/faculty/bakr/ECE757/FDTD-III.pdf)
  - Bilbao (2013), IEEE TASLP 21(7):1524 -- complex geometry / boundaries in FD-FV time-domain acoustics
    (staircase vs fitted); Cangellaris & Wright (1991), IEEE TAP 39(10):1518 -- staircase-error analysis.
  - Nooruddin & Turk (2003), IEEE TVCG 9(2):191 -- solid voxelization (inside/outside).
  - Berenger (1994) JCP 114:185; Yuan et al. (1997) -- PML acoustic absorber (parked):
    https://ieeexplore.ieee.org/document/655197/
  - Sheaffer & Fazenda (2012), DAFx -- physically-constrained / additive FDTD acoustic source:
    https://dafx12.york.ac.uk/papers/dafx12_submission_48.pdf
  - "Blast wave kinematics: theory, experiments, and applications," Shock Waves (Springer, 2022) /
    arXiv:2110.09488: https://arxiv.org/pdf/2110.09488   (shock->acoustic transition at Z ~ 20, 1/r)
  - Isaac, ... Rigby et al. (2022/2023), "Blast wave interaction with structures -- an overview,"
    Int. J. Prot. Struct.: https://journals.sagepub.com/doi/pdf/10.1177/20414196221118595 (barrier
    diffraction / shielding); "Volume Integral of the Pressure Gradient and Archimedes' Principle,"
    arXiv:1407.7562: https://arxiv.org/pdf/1407.7562 (net force = -integral grad p dV).
  - Savioja (2010), DAFx-10: https://www.dafx.de/paper-archive/2010/DAFx10/Savioja_DAFx10_P43.pdf
    (real-time 3D FDTD room acoustics); Webb & Bilbao (2011), IEEE ICASSP:
    https://ieeexplore.ieee.org/document/5946404/ (GPU FDTD ~80x); Raghuvanshi et al. (2010), ACM TOG:
    https://dl.acm.org/doi/10.1145/1778765.1778805 (precomputed wave acoustics for games).

  PHASE 4-5 -- DIRECTIONAL CHARGE SHAPES + MULTI-BLAST (cited inline in 3.1 R, 3.4, AD-23 + AD-29..33):
  - Held (1983); Knock & Davies (2015); "Blast loads ... cylindrical shells ... charge orientations,"
    Sci. Reports 13 (2023, the L/D<1 axial flip + ~2x contrast); Zhao et al. (2021); UFC 3-340-02 (plate
    broadside/edge; Mach-stem reflection) -- the directional charge-shape lobe (also listed above).
  - Birkhoff, MacDougall, Pugh & Taylor (1948), J. Appl. Phys. 19(6):563 -- shaped-charge JET formation
    theory (the Munroe effect; the Shaped forward jet, Step 4).
  - Walters & Zukas (1989), "Fundamentals of Shaped Charges," Wiley -- shaped-charge jet reference.
  - Fisher (1953), Proc. R. Soc. A 217:295 -- the von Mises-Fisher directional distribution on the sphere
    (the spherical analog of a Gaussian; the Shaped lobe f = kappa*exp(kappa*cos)/sinh(kappa)).
  - Kinsler, Frey, Coppens & Sanders, "Fundamentals of Acoustics" 4th ed., Wiley -- a coherent LINE source
    radiates a broadside lobe (the line/disc directional acoustic SOURCE, Step 2).
  - Hamilton & Blackstock (1998), "Nonlinear Acoustics," Academic Press; the Burgers / Westervelt equations
    -- pressure-dependent sound speed -> shock steepening + shock-on-shock amplification (Step 6 nonlinear
    term; the Mach-stem magnitude needs shock-capturing, parked).
