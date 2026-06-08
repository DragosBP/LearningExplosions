# RealisticExplosions -- Complete From-Scratch Explanation

ASCII-only. A full walkthrough of EVERYTHING in this plugin, written for a reader who knows nothing
about the project AND nothing about Unreal Engine 5. It explains the engine concepts, the blast
physics, every formula, every C++ function, and every Unreal feature used, and how each works.

If you want the terse engineer-facing version instead, read RealisticExplosions_TECHNICAL_DESIGN.md.
This document is the long, teach-me-everything version.

Notation note (ASCII): "->" is an arrow, "x" is multiply, "^" is power, "sqrt" is square root,
"grad" is the gradient operator, "rho" is the Greek letter rho (air density), "Pso" is peak side-on
overpressure, "Z" is scaled distance. Angles/units are written out (m = metre, s = second,
Pa = Pascal, kg = kilogram, cm = centimetre).


================================================================================
PART 0 -- WHAT THIS PROJECT IS, IN ONE PARAGRAPH
================================================================================

This is a "plugin" (an add-on) for Unreal Engine 5.7 -- a video-game engine. The plugin makes
explosions that behave the way real explosions behave, because every visible effect is computed from
published physics equations instead of being hand-animated. When you detonate a charge, the plugin
works out, from the explosive's mass and the geometry of the scene: how fast the blast wave travels,
how much pressure it carries at each distance and moment, how hard it throws nearby debris, how it
breaks structures, how much damage it does to characters, and -- in confined spaces -- how it
reflects off walls and bends around corners. It is a university thesis project, so accuracy and
traceability to real science matter more than looking flashy.


================================================================================
PART 1 -- UNREAL ENGINE 5 CRASH COURSE (for total beginners)
================================================================================

You do not need any of this if you already know UE5. Skip to Part 2.

1.1 WHAT UNREAL ENGINE IS
  Unreal Engine (UE) is a program for making 3D games and simulations. You build a "level" (a 3D
  scene), put objects in it, and the engine draws it 60+ times per second ("frames") while running
  game logic. UE5 is the 5th major version; we use 5.7. The thing you click around in is the EDITOR.
  Pressing "Play" runs the game inside the editor -- this is called PIE ("Play In Editor").

1.2 ACTORS, COMPONENTS, AND THE LEVEL
  - An ACTOR is anything you can place in a level (a wall, a light, a character, our explosion
    point). Think of it as a "thing in the world" with a position/rotation/scale ("transform").
  - A COMPONENT is a reusable piece of behaviour you attach to an actor. One actor can own several
    components. For example our explosion actor owns two solver components (one analytical, one
    voxel). Components are where most of the per-object logic lives.
  - "Tick" means "the function the engine calls every frame." A component that ticks gets a
    TickComponent(DeltaTime) call each frame, where DeltaTime is the seconds since the last frame.

1.3 CLASSES, C++, AND BLUEPRINT
  - A CLASS is a blueprint-in-the-programming-sense: a template that defines what data an object
    holds and what functions it can run. "U..." prefixes a UObject class (engine-managed object),
    "A..." prefixes an Actor class, "F..." prefixes a plain C++ struct/class (not engine-managed).
    So UExplosionSolverComponent is a component, AExplosionEpicenter is an actor, FExplosionVoxelGrid
    is a plain data structure.
  - We write logic in C++ (a compiled programming language). UE also has BLUEPRINT, a visual
    node-based scripting language. Most of our code is C++; tiny bits (like "press F to detonate")
    are Blueprint. A function marked "BlueprintCallable" can be called from Blueprint too.
  - "UPROPERTY" marks a class field so the editor can show/edit it and the engine can save it. That
    is why our settings appear in the Details panel when you select the actor.
  - "UFUNCTION" marks a function so Blueprint/the engine can see it.

1.4 UNITS AND COORDINATES
  - UE measures distance in CENTIMETRES. 1 metre = 100 units. Our physics works in metres/seconds
    (SI units), so the code multiplies/divides by 100 at the boundary between physics and the engine.
  - Positions are 3D vectors (X, Y, Z). Z is up. A vector type is "FVector" (three doubles).

1.5 PLUGIN AND MODULE
  - A PLUGIN is a self-contained folder of code + assets that can be dropped into any UE project.
    Ours is "Plugins/RealisticExplosions/".
  - A MODULE is a unit of C++ code that compiles into one library. Our plugin has one module, also
    called RealisticExplosions. "Build.cs" lists which other engine modules ours depends on.

1.6 THE THREE ENGINE SUBSYSTEMS WE USE
  - CHAOS: UE's physics + destruction system. It simulates rigid bodies (objects that fall, collide,
    get pushed) and "Geometry Collections" (meshes pre-fractured into chunks that can shatter).
  - NIAGARA: UE's particle/visual-effects (VFX) system. It draws the shock shell, fireball, dust,
    and debris sparks. Each effect is a "Niagara System" asset (e.g. NS_Fireball).
  - MATERIALS: how surfaces look. A "Material Parameter Collection" (MPC) is a small global bag of
    numbers that many materials can read at once (we use it to drive a shock-distortion material).

1.7 BUILDING AND TESTING
  - "Building" = compiling the C++ into a library the editor loads. On this Linux machine we run a
    script "Build.sh" from the terminal (with the editor closed) for any structural code change.
  - AUTOMATION TESTS are small programs that check the math/logic is correct without opening a 3D
    window. We run them headless (no graphics) and they print a pass/fail tally. The project has 63
    of them; they are the safety net -- if a change breaks the physics, a test goes red.


================================================================================
PART 2 -- BLAST PHYSICS CRASH COURSE (for total beginners)
================================================================================

To understand the code you need a mental model of what an explosion actually does to the air.

2.1 WHAT A BLAST WAVE IS
  A high-explosive detonation suddenly turns solid explosive into very hot, very high-pressure gas.
  That gas slams into the surrounding air and creates a SHOCK WAVE: a thin shell of compressed air
  that races outward faster than sound. At any point in space, as the shell arrives, the air pressure
  jumps almost instantly from normal (atmospheric) to a high "peak overpressure," then decays back
  down, then actually dips BELOW normal (a suction phase) before recovering. That pressure-vs-time
  shape is the famous "Friedlander waveform."

  - OVERPRESSURE = pressure ABOVE normal atmospheric pressure (Pa). The damaging quantity.
  - "Pso" = Peak Side-On Overpressure = the height of that initial jump (side-on = measured by a
    surface parallel to the wave, i.e. the incident wave, not a wall facing the blast).
  - POSITIVE PHASE = the part above normal pressure (pushes outward). NEGATIVE PHASE = the suction
    dip below normal (pulls back inward).
  - IMPULSE = pressure integrated over time (Pa.s). It measures the total "push" delivered, which is
    what actually accelerates objects (more on this in the impulse-momentum part).

2.2 SCALED DISTANCE Z -- THE ONE TRICK THAT MAKES IT ALL WORK
  Blast scientists discovered that two explosions of different size produce the SAME wave parameters
  at the SAME "scaled distance":
      Z = R / W^(1/3)              [units: m / kg^(1/3)]
  where R is the distance from the blast (m) and W is the charge mass expressed in TNT-equivalent
  kilograms. W^(1/3) is the cube root of the mass. This is the Hopkinson-Cranz scaling law. It means
  one set of curves (Pso vs Z, duration vs Z, etc.) works for ANY charge size -- you just plug in Z.
  Intuition: a charge 8x bigger reaches the same pressure at 2x the distance (because 8^(1/3) = 2).

2.3 SHOCK SPEED VS SOUND SPEED
  Near the charge the wave is a strong shock and travels FASTER than the speed of sound (c0 = 343
  m/s). The stronger the overpressure, the faster it goes (Rankine-Hugoniot relation). As it spreads
  out and weakens, it slows down and eventually becomes an ordinary sound wave travelling at c0.
  Rule of thumb: beyond about Z = 20 m/kg^(1/3) it is essentially acoustic (a sound wave). This
  transition is why our Phase-3 voxel solver (which assumes sound-speed) is only used for the
  weakened/spreading part, while the strong near-field stays analytical.

2.4 FIREBALL, REFLECTION, AND INJURY
  - FIREBALL: the glowing ball of hot gas right at the centre. Its radius scales with W^(1/3).
  - REFLECTION: when the wave hits a hard surface it bounces and the reflected pressure can be much
    higher than the incident (because the wall stops the moving air). On the open ground a "surface
    burst" behaves like a bigger free-air charge (a ~1.8x equivalent-mass shortcut).
  - INJURY: living things are hurt mainly by the overpressure on the body (lung/ear damage). There
    are threshold curves (Bowen) -- below ~35 kPa overpressure injury is minor; ~300 kPa is near
    certainly lethal.

2.5 CONFINED SPACES
  In the open, the wave just spreads and weakens. INSIDE a room it reflects off every wall, so a
  point in the room feels the direct wave THEN a series of reflected waves (reverberation), and the
  pressure can build up. Openings (a doorway) let the wave channel out and bend (diffract) around
  edges. Capturing these geometry effects is exactly what the Phase-3 voxel solver adds.


================================================================================
PART 3 -- THE ARCHITECTURE (how the pieces fit)
================================================================================

The plugin is built in layers so the physics can be tested on its own and reused.

  LAYER 1 -- PURE MATH (no state, no engine, just formulas)
    Class: UExplosionMathLibrary. About 19 standalone functions, each implementing one blast
    equation in double precision. They take numbers in, return numbers out, touch nothing else.
    Because they are pure, they can be unit-tested deterministically AND called from any thread.

  LAYER 1.5 -- PURE VOXEL SOLVER (Phase 3; no engine objects)
    Plain C++ structs: FExplosionVoxelGrid (a 3D grid) and FAcousticFDTDSolver (a sound-wave
    simulator on that grid), plus helpers (VoxelizeScene, BlastFDTDDriver, FieldSampling). Also
    pure C++, so also testable and thread-safe.

  LAYER 2 -- THE SOLVERS (stateful, per-explosion, tick every frame)
    UExplosionSolverComponent: the analytical free-field engine. It holds one detonation's live
    state and each frame drives Chaos (forces/breaking), Niagara (VFX), and materials.
    UExplosionAcousticSolverComponent: the Phase-3 voxel engine. It voxelizes the scene, runs the
    sound-wave solver on a background thread, and applies geometry-aware forces + damage.

  LAYER 3 -- AUTHORING + PLACEMENT
    UExplosionProfile: a data asset -- the reusable "recipe" for one explosive (mass, type, VFX,
    damage numbers). One asset per preset (e.g. DA_TNT_1kg).
    AExplosionEpicenter: the placeable actor. You drop it in the level, point it at a profile, and
    call Detonate(). It owns BOTH solver components.

DATA FLOW OF ONE DETONATION (short version; full walkthrough in Part 11):
  You press F -> the level Blueprint calls Epicenter.Detonate() -> the analytical solver starts
  ticking (computing the wave, breaking things, spawning VFX, damaging actors) and the acoustic
  solver voxelizes the scene and starts its background sound-wave simulation. Each frame both solvers
  advance and apply their effects until the blast duration elapses.


================================================================================
PART 4 -- LAYER 1: THE MATH LIBRARY, EVERY FUNCTION
================================================================================

File: ExplosionMathLibrary.h / .cpp. All functions are "static" (no object needed) and
"BlueprintPure" (callable from Blueprint, no side effects). Inputs/outputs are SI (m, s, Pa, kg).
Each entry below: WHAT it returns, the EQUATION, PLAIN meaning, SOURCE, and WHERE it is used.

4.1 GetRelativeEffectiveness(EExplosiveType) -> double
  WHAT: a unitless factor saying how strong an explosive is compared to TNT.
  VALUES: TNT 1.00, ANFO 0.74, C-4 1.34, RDX 1.60, PETN 1.66, HMX 1.70, Black Powder 0.55.
  PLAIN: 1 kg of C-4 packs the punch of 1.34 kg of TNT. This lets every later formula work in one
  common currency: "TNT-equivalent kilograms."
  SOURCE: standard TNT-equivalence tables.

4.2 TNTEquivalentMass(ChargeMass_kg, EExplosiveType) -> double
  WHAT: converts a real charge mass to TNT-equivalent: W = ChargeMass_kg x RE(type).
  USED: by the profile to produce the "W" that feeds everything.

4.3 GroundReflectedMass(W, bIsSurfaceBurst) -> double
  WHAT: W x 1.8 for a surface burst, else W unchanged.
  PLAIN: a charge ON the ground reflects off it immediately, behaving like a bigger free-air charge.
  1.8 (rather than the ideal 2.0) accounts for energy lost to cratering/dust/ground heating.
  SOURCE: UFC 3-340-02 (US DoD blast design manual).

4.4 ScaledDistance(Distance_m, ChargeMass_kgTNT) -> double
  WHAT: Z = R / W^(1/3). The master scaling variable (Part 2.2).
  USED: by almost every other formula.

4.5 PeakOverpressure(Z) -> double (Pa)
  WHAT: the peak side-on overpressure Pso at scaled distance Z (the central pressure number).
  EQUATION (Kinney-Graham):
    Pso = P0 x 808 x (1 + (Z/4.5)^2)
          / [ sqrt(1+(Z/0.048)^2) x sqrt(1+(Z/0.32)^2) x sqrt(1+(Z/1.35)^2) ]
    where P0 = 101325 Pa (atmospheric). It is large near the charge (small Z) and falls off with
    distance.
  SOURCE: Kinney & Graham, "Explosive Shocks in Air" (1985).
  USED: shock-front speed, break timing, waveform height, impulse, damage, the voxel source, VFX
  intensity. The single most-used number.

4.6 ShockVelocity(Pso_Pa) -> double (m/s)
  WHAT: how fast the shock front is moving, given its current overpressure.
  EQUATION (Rankine-Hugoniot): Us = c0 x sqrt( 1 + ((gamma+1)/(2 gamma)) x (Pso/P0) )
    c0 = 343 m/s, gamma = 1.4 (air). When Pso is large, Us > c0 (supersonic); when Pso -> 0,
    Us -> c0 (sound speed).
  SOURCE: Anderson, "Modern Compressible Flow," Ch.7.
  USED: integrating the shock-front position each frame; arrival time.

4.7 ArrivalTime(Distance_m, Pso_Pa) -> double (s)
  WHAT: Ta = R / Us(Pso). The time for the wave to reach distance R.
  USED: deciding WHEN a structure breaks and WHEN a body feels the wave.

4.8 PositiveDuration(Z, ChargeMass_kgTNT) -> double (s)
  WHAT: T+ , how long the positive (push) phase lasts at a point.
  EQUATION (Zhou-Wang-Li fit): a ratio formula in Z, then multiplied by W^(1/3) and 1e-3 to convert
  ms/kg^(1/3) to seconds. Bigger charges -> longer pushes.
  USED: the Friedlander waveform width, the positive impulse.

4.9 DecayCoefficient(Z, EBlastGeometry, EWaveTarget) -> double  ("b")
  WHAT: how sharply the positive phase decays -- the "b" in the Friedlander exponential. Larger b =
  faster decay (sharper spike).
  EQUATION: b = 10^(polynomial in log10(Z)). Four coefficient sets exist (spherical free-air vs
  hemispherical surface) x (incident vs reflected), split into near/far regions at Z = 2.0 (spherical)
  / 2.5 (hemispherical).
  SOURCE: Karlos, Solomos & Larcher (2016), Tables 1 & 2.
  USED: the Friedlander waveform and the impulse. Forces use the INCIDENT version (the wave acting on
  a free-flying chunk), which is also numerically well-behaved (see the "scoped fix" in Part 13).

4.10 DecayCoefficientFromImpulse(Pso, T+, i+) -> double
  WHAT: the inverse of the above -- given a measured impulse, solve for b by bisection.
  USED: a numerically-stable fallback and a cross-check; not on the live hot path.

4.11 PositiveImpulse(Pso, T+, b) -> double (Pa.s)
  WHAT: i+ = the area under the positive lobe = Pso x T+ x (1/b - (1 - exp(-b))/b^2).
  PLAIN: the total push per unit area during the positive phase. This is what launches debris.
  SOURCE: Rigby (2014) Eq.6 (exact integral of the Friedlander curve).
  USED: the fragment-launch impulse strength.

4.12 PeakUnderpressure(Z) -> double (Pa)
  WHAT: the depth of the suction dip (negative phase amplitude). A piecewise fit in Z.
  SOURCE: Rigby et al. (2014).
  USED: the negative-phase waveform + its duration.

4.13 NegativeImpulse(Z, W) -> double (Pa.s)  and  4.14 NegativeDuration(Z, W) -> double (s)
  WHAT: the area and length of the suction phase. NegativeDuration is chosen so the cubic suction
  curve reproduces the measured negative impulse (T- = 16 i_neg / (9 |p_min|)).
  SOURCE: Rigby (2014).
  USED: the negative-phase waveform.

4.15 FriedlanderPressure(TimeSinceArrival, Pso, T+, b) -> double (Pa)
  WHAT: the POSITIVE-phase pressure at a given time after the wave arrived:
      P(t) = Pso x (1 - t/T+) x exp(-b x t/T+),  for 0 <= t <= T+, else 0.
  PLAIN: starts at the full peak the instant the wave arrives, then decays to zero over T+.
  SOURCE: Karlos (2016) Eq.1.
  USED: the per-frame force on rigid bodies (Path B), the Chaos field node (Path A), the voxel source.

4.16 NegativePhasePressureCubic(TimeAfterPositiveEnd, |p_min|, T-) -> double (Pa)
  WHAT: the SUCTION-phase pressure: a cubic curve that dips negative then recovers.
      P(s) = -|p_min| x 6.75 x s x (1-s)^2,  s = t/T-,  reaching -|p_min| at s = 1/3.
  SOURCE: Granstrom/Rigby (the ConWep/SBEDS cubic model).
  USED: the inward "pull-back" portion of the Path-B force.

4.17 ExtendedFriedlanderTeich(...) -> double (Pa)
  WHAT: an ALTERNATIVE single smooth curve covering both the positive and suction phases (selectable
  per profile via NegativePhaseModel). SOURCE: Teich & Gebbeken (2010) via Rigby (2014).

4.18 FireballRadius(W) -> double (m)
  WHAT: Rf = 0.28 x W^(1/3). The glowing-ball radius. SOURCE: Brode (1959).
  USED: sizes the fireball VFX; the shock front is treated as starting at Rf (not a single point);
  the inner radius of thermal damage.

4.19 ChargeShapeFactor(...) -> double
  WHAT: returns 1.0 today (spherical). A placeholder for future directional-charge math (Phase 4).

Also on the profile:
  UExplosionProfile::GetEffectiveTNTMass_kg() -> double
    Custom type -> ChargeMass_kg x CustomRelativeEffectiveness; else ChargeMass_kg x RE(type).


================================================================================
PART 5 -- LAYER 2a: THE ANALYTICAL SOLVER COMPONENT, EVERY METHOD
================================================================================

File: ExplosionSolverComponent.h / .cpp. This is the "brain" of a free-field explosion. It inherits
from UFieldSystemComponent (a Chaos component that can send "field commands" into the physics).

5.1 STATE IT HOLDS (set at Detonate, updated each tick)
  ActiveProfile (the recipe), DetonationLocation (where), BurstGeometry (free-air or surface),
  EffectiveCharge_kgTNT (W after type + surface factor), SimTime_s (seconds since detonation),
  ShockFrontRadius_m (the integrated front position), bActive (is a blast running), MaxBlastDuration_s
  (when to stop), plus bookkeeping sets (which Geometry Collections it already broke / subscribed to)
  and the cached sibling acoustic component.

5.2 Detonate(Profile, WorldLocation, Geometry)
  Sets up the state above; computes W (with the x1.8 surface factor if on the ground); sets the
  shock front to start at the fireball radius; finds the sibling acoustic component (so the force/
  damage paths can defer to it); applies the one-shot DAMAGE (thermal + overpressure, see 5.9-5.10);
  spawns the held Niagara systems (shock shell, ground dust) and the one-shot fireball; caches the
  ground height; and switches bActive on so TickComponent starts running.

5.3 TickComponent(DeltaTime) -- the per-frame heartbeat
  While bActive:
    - SimTime_s += DeltaTime.
    - Integrate the shock front: ShockFrontRadius_m += ShockVelocity(Pso at the current radius) x
      DeltaTime. Because Pso falls with distance, the front naturally DECELERATES -- exactly like a
      real blast.
    - Publish numbers to the Material Parameter Collection (shock radius, intensity, origin) so
      materials can react.
    - Push per-tick "User parameters" into the held Niagara systems (radius, intensity, normalized
      time, debug mode) so the VFX track the live physics.
    - Run the three force/break PATHS (5.5-5.7).
    - Draw debug shapes if enabled.
    - When SimTime_s passes MaxBlastDuration_s, deactivate the Niagara systems and stop ticking.

5.4 GetCurrentShockRadius_m() / GetNormalizedBlastTime()
  Small accessors: the current front radius, and SimTime_s / MaxBlastDuration_s clamped to [0,1]
  (used to fade VFX and as a generic "how far through the blast are we" value).

5.5 PATH A -- DispatchFriedlanderField()  (the Chaos field force)
  The "correct" Chaos way to push particles: it builds a vector force field (a native
  FFieldNode<FVector>) whose value at any sample point is the Friedlander pressure for that point's
  distance and the current time, pointed radially outward, and dispatches it as a Field_LinearForce
  command. Chaos evaluates it on the physics thread for every affected particle.

5.6 PATH A2 -- DispatchStrainField()  (break Geometry Collections + launch chunks)
  Despite the name, this is the LIVE breaking path. For each nearby Geometry Collection (a
  pre-fractured mesh):
    - Compute its distance R, scaled distance Z, peak overpressure, and arrival time Ta.
    - If the wave has arrived (SimTime >= Ta) AND the local overpressure is strong enough to fail the
      structure (IsCrumbleTriggered, see 5.13), call CrumbleActiveClusters() to shatter it, and queue
      it for a launch impulse on the NEXT tick.
    - At the top of each tick it applies the queued launch: AddRadialImpulse with strength =
      PositiveImpulse(Z) x VelocityGain, radially outward, mass-scaled. The one-tick delay is
      essential -- applying the impulse the same tick as the break misses, because Chaos runs the
      field before it releases the chunks (a hard-won lesson; see Part 13).
  It also prints an on-screen line and a per-reference-chunk launch-speed readout for tuning.

5.7 PATH B -- DispatchDirectImpulseToOverlaps()  (push plain rigid bodies)
  For ordinary physics objects (a crate with "Simulate Physics" on): find everything overlapping a
  search sphere, and each frame apply a force = signed Friedlander pressure (positive push then
  suction pull) x VelocityGain, in the outward radial direction. Geometry Collections are skipped
  here (Path A2 owns them). Bodies INSIDE the voxel grid are skipped too, so the geometry-aware
  acoustic solver can drive them instead (Part 9).

5.8 SubscribeToNearbyGCs() / HandleGCBreakEvent(BreakEvent)
  Subscribe = find Geometry Collections within range and turn on their break notifications. Handle =
  the callback Chaos fires for each chunk that breaks; we use the chunk's location + mass to spawn a
  debris particle burst (NS_Debris). (We do NOT trust the break event's velocity field -- it is zero
  for crumble-driven breaks.) An optional per-chunk on-screen line is gated behind a toggle (it is
  off by default because ~80 chunks per collection would flood the screen).

5.9-5.10 DAMAGE (applied once at Detonate)
  THERMAL: UGameplayStatics::ApplyRadialDamageWithFalloff -- full damage inside the fireball radius,
  fading with an inverse-square falloff out to fireball x a factor. Uses a custom damage type
  (UExplosionThermalDamageType) so receivers can tell burn from blast.
  OVERPRESSURE: a custom per-actor pass -- find actors within the "injury radius," and for each apply
  damage scaled by how far its local overpressure sits between the injury threshold (35 kPa -> 0
  damage) and the lethal level (300 kPa -> full damage). Uses UExplosionBlastDamageType. Actors
  inside the voxel grid are skipped so the geometry-aware acoustic damage (Part 9) handles them.

5.11-5.18 THE PURE STATIC HELPERS (used by the paths AND directly by the tests)
  These are the "exact production math" that the automation tests call so a regression cannot hide:
  - ComputePathBImpulseMagnitude(R, W, gain, falloff): Pso(Z(R)) x gain x falloff (Path B spatial).
  - ComputePathBWaveformPressure(R, t, W, geom, model): the full signed Friedlander-then-suction
    pressure at distance R, time t (Path B temporal).
  - ComputeRadialImpulseStrength(R, W, geom, gain): PositiveImpulse(Z) x gain (chunk launch).
  - ComputeChunkLaunchSpeed(R, W, geom, gain, mass): the above / mass = the velocity a chunk gets
    (impulse-momentum: v = J/m). VelocityGain plays the role of the chunk's effective area.
  - IsCrumbleTriggered(R, W, threshold_Pa): true when Pso(Z(R)) >= the wall-failure threshold (so a
    weak charge only knocks down nearby structures).
  - ComputeThermalInnerRadius_m / ComputeThermalOuterRadius_m / ComputeThermalDamageScale: the
    thermal-damage radii and falloff.
  - ComputeOverpressureDamageFractionFromPressure(p, thr, lethal): clamp((p-thr)/(lethal-thr),0,1) --
    the injury fraction from a local overpressure. ComputeOverpressureDamageFraction(R,W,...) feeds
    it the analytical Pso. ComputeOverpressureInjuryRadius_m: the radius where Pso = the threshold.


================================================================================
PART 6 -- LAYER 3: PROFILE, EPICENTER, FIELD NODE, DAMAGE TYPES
================================================================================

6.1 UExplosionProfile (data asset -- the recipe)
  Fields (each editable in the editor): Charge mass + explosive type (-> W); negative-phase model
  choice; VelocityGain (the master force/throw calibration knob -- it converts blast pressure/impulse
  into the engine's force/impulse units, absorbing the unmodelled "exposed area / mass" factor);
  the four Niagara system references + the MPC; and the damage section (apply toggle, base thermal HP,
  thermal outer-radius factor, base blast HP, damage-type classes). A profile is reusable across many
  epicenters and scenes.

6.2 AExplosionEpicenter (the placeable actor)
  Holds a Profile reference and owns the two solver components. Detonate() detects the burst geometry
  (a downward line trace decides free-air vs surface based on height-of-burst), then calls the
  analytical solver's Detonate AND starts the acoustic solver -- so both run, synced to the blast.
  bDetonateOnBeginPlay auto-fires on Play; otherwise a Blueprint key press calls Detonate.

6.3 UBlastFieldNode_Friedlander (the Chaos field node)
  A small engine object that carries the Friedlander parameters and, on demand, builds a native
  per-sample force field (used by Path A). It is allocated once and reused each tick (so the engine's
  garbage collector is not churned).

6.4 UExplosionThermalDamageType / UExplosionBlastDamageType
  Two empty "damage type" classes. They carry no logic -- their only purpose is to let a damaged
  actor tell WHICH kind of damage it took (burn vs blast) and react differently.


================================================================================
PART 7 -- PHASE 3 CONCEPTS: SIMULATING SOUND ON A GRID (from scratch)
================================================================================

The analytical layer assumes open air. To get walls, corners, doorways, and echoes, Phase 3 adds a
small physics SIMULATION of the air itself, on a 3D grid. Here is the idea, built up from nothing.

7.1 A VOXEL GRID
  Imagine slicing the region around the blast into a 3D stack of little cubes ("voxels" = volume
  pixels), like a Rubik's cube but finer. Each cube holds numbers describing the air there (its
  pressure, and how fast the air is moving). FExplosionVoxelGrid is just the bookkeeping for this:
  where the grid sits in the world, how big each cube is, how many cubes, and how to convert between
  a world position and a cube index.

7.2 THE WAVE EQUATION (what sound obeys)
  Sound is tiny pressure ripples. Two simple laws govern them:
    (a) Air accelerates from high pressure toward low pressure:   dv/dt = -(1/rho) grad p
    (b) Where air piles up (converges), pressure rises:           dp/dt = -rho c^2 div v
  Here p is pressure, v is the air's velocity, rho is air density, c is sound speed, "grad" is the
  spatial slope of pressure, "div" is how much the velocity is converging. Together they make ripples
  travel at speed c. That is literally all sound is.

7.3 FINITE DIFFERENCES (turning calculus into arithmetic)
  A computer cannot do continuous calculus, so we APPROXIMATE the slopes with subtraction between
  neighbouring cubes: the pressure slope across a face is just (pressure on one side - pressure on
  the other side) / (cube size). Do that everywhere, step time forward in tiny ticks, and the ripples
  emerge. This family of methods is called FDTD (Finite-Difference Time-Domain).

7.4 STAGGERED GRID + LEAPFROG (the clever bookkeeping)
  For accuracy and stability we store pressure at cube CENTRES and velocity on cube FACES (they are
  "staggered" by half a cube), and we update them alternately in time ("leapfrog"): update all the
  velocities a half-step, then all the pressures a full step, repeat. This is the same scheme used
  for simulating electromagnetism (Yee's method, 1966) and earthquakes (Virieux, 1986) and room
  acoustics (Botteldooren, 1995).

7.5 THE SPEED LIMIT (CFL stability)
  You cannot take a time step so big that a ripple would cross more than one cube per step, or the
  simulation explodes into garbage. The safe step is dt <= dx / (c x sqrt(D)) where dx is the cube
  size, c the sound speed, D the number of dimensions (2 or 3). This is the Courant-Friedrichs-Lewy
  (CFL) condition -- a fundamental law of grid-based wave simulation. We pick dt at half this limit.

7.6 NUMERICAL DISPERSION (a known imperfection)
  On a grid, very short ripples travel slightly too slowly and slightly differently in different
  directions. The cure is to keep the cubes small relative to the wavelength (rule of thumb: at least
  10 cubes per wavelength). We document this rather than hide it.

7.7 BOUNDARIES
  - A RIGID WALL (concrete) reflects sound: the air cannot move INTO it, so the velocity across a
    wall face is forced to zero (a "Neumann" boundary). The pressure bounces back in-phase. We mark
    wall cubes "solid" and zero the velocity on their faces.
  - The EDGE OF THE GRID is artificial -- we do not want fake echoes off it. So we apply an
    ABSORBING boundary (Mur's 1st-order condition) that lets outgoing ripples leave with little
    reflection. (It is imperfect at low Courant numbers -- a known limitation.)

7.8 VOXELIZATION (turning the 3D scene into solid/air cubes)
  Before simulating, we ask the engine, for each cube: "is there solid geometry here?" (a small
  collision query). Cubes that hit a wall become "solid"; the rest are "air." A flat grid can only
  approximate slanted/curved walls as a stair-step ("staircasing"); thin walls need small cubes or
  they get holes.

7.9 THE HYBRID COUPLING (analytical wave -> grid)
  We do NOT re-derive the explosion inside the grid. Instead we INJECT the already-computed
  analytical Friedlander wave as a gentle "soft source" at the blast cube each step, and let the grid
  carry it onward through the geometry. "Soft" means additive/transparent -- it does not block
  reflections coming back through it (a hard overwrite would). This is the classic "analytical source
  + numerical propagation" hybrid.

7.10 WHAT THE FIELD DRIVES
  - FORCES: the net pressure force on a small object equals minus the pressure gradient times its
    volume (F = -grad p x V -- a result of the divergence theorem). We sample -grad p at the object's
    cube and push it. Because the field has bent around walls, an object behind a wall feels almost
    nothing (shielded) and one in a corner feels more (amplified).
  - DAMAGE: we track the highest overpressure each actor experienced in the field, then apply
    overpressure damage from that peak. A shielded actor saw a lower peak, so it takes less damage.

7.11 RUNNING IT IN REAL TIME (threads)
  The grid has thousands of cubes updated thousands of times over a half-second blast. To avoid
  freezing the game, the simulation runs on a separate "worker thread" (a parallel line of
  execution). It periodically copies its pressure picture into a shared buffer (guarded by a lock so
  the two threads never clash); the game thread reads that copy to apply forces and draw debug. When
  the level ends, the game thread tells the worker to stop and waits for it to finish before freeing
  memory (so nothing dangles).


================================================================================
PART 8 -- PHASE 3 CODE, EVERY FUNCTION
================================================================================

8.1 FExplosionVoxelGrid  (Voxel/ExplosionVoxelGrid.h)
  Pure geometry/bookkeeping for the grid. No physics.
  - Init(Origin, CellSize_cm, Nx, Ny, Nz): set the grid corner, cube size, and cube counts (Nz=1
    makes a flat 2D slice for cheap testing).
  - NumCells() = Nx x Ny x Nz; IsValid(); InBounds(i,j,k).
  - Index(i,j,k) = i + Nx*(j + Ny*k): turn a 3D cube address into a single array index (i fastest,
    for cache-friendliness). IndexChecked returns -1 if out of range. Deindex reverses it.
  - CellCenterToWorld(i,j,k): the world position (cm) of a cube's centre.
  - WorldToCell(worldPos, i,j,k): which cube a world point is in (false if outside the grid).
    WorldToCellClamped: same but clamped to the nearest valid cube.
  - WorldBounds(): the grid's full bounding box. AllocateScalar(array): make a zeroed value-per-cube
    array. At(field,i,j,k): read/write a cube's value.

8.2 FAcousticFDTDSolver  (Voxel/AcousticFDTDSolver.h)
  The sound-wave simulator on a grid. Holds the grid, the pressure array, three velocity arrays
  (one per axis, stored on cube faces), air density, sound speed, the cube size in metres, the
  computed time step dt, and a "solid" mask (which cubes are walls).
  - Init(grid, rho, c, courantSafety): allocate the field arrays + the solid mask; work out how many
    real dimensions there are (Nz=1 -> 2D); set dt from the CFL limit (Part 7.5).
  - StepVelocity(): update every face velocity from the pressure slope across it
    (v -= (dt/(rho dx)) x (p_here - p_neighbour)); a face touching a solid cube is forced to 0 (the
    rigid-wall rule).
  - StepPressure(): update every air cube's pressure from how much its velocities converge
    (p -= (rho c^2 dt/dx) x divergence); solid cubes are skipped (they hold no sound).
  - Step(): one StepVelocity then one StepPressure (the leapfrog), and if absorbing boundaries are on
    it copies the pressure (for the Mur formula) and calls ApplyMurABC afterwards.
  - AddPressure(i,j,k,dP): add to one cube. AddSoftSource(centre, sigmaCells, amplitude): add a small
    Gaussian "blob" of pressure (additive/transparent) -- this is how the analytical wave is injected.
  - SamplePressure(i,j,k): read a cube's pressure. MaxAbsPressure(): the biggest |pressure| (used by
    tests to detect a blow-up). CourantNumber(): the realized c*dt/dx (must stay under the CFL limit).
  - SetSolid(i,j,k,bool) / IsSolid(...): mark/query wall cubes.
  - SetAbsorbingBoundaries(bool): switch the outer edges between rigid (reflect) and Mur (absorb).
  - ApplyMurABC(): overwrite the 1-cube boundary layer using Mur's formula so outgoing ripples leave.
  - AcousticEnergy(): total sound energy (pressure + motion). Conserved in a sealed rigid box; near
    zero after the wave leaves an absorbing box. Used by tests to prove reflection vs absorption.

8.3 VoxelizeScene  (Voxel/VoxelizeScene.h)
  - RasterizeSolidMask(grid, outSolid, predicate): for every cube, ask the supplied predicate "is
    this point solid?" and set the mask. Pure (the predicate is supplied), so a test can pass a fake
    box-shaped predicate.
  - IsWorldPointSolid(world, point, channel, halfExtent): does a small box at that point overlap
    static scene geometry? (a real engine collision query.)
  - VoxelizeSceneIntoMask(world, grid, outSolid, channel): combine the two -- fill the mask from real
    scene collision. This is what turns your bunker walls into solid cubes.

8.4 BlastFDTDDriver  (Voxel/BlastFDTDDriver.h)
  - AdvanceBlast(solver, sourceCell, W, geometry, targetTime): step the solver forward to a target
    sim time, injecting the analytical Friedlander wave at the source cube each step. Deterministic
    and thread-free, so it is both the test harness AND the per-slice routine the worker thread calls.

8.5 FieldSampling  (Voxel/FieldSampling.h)
  - SampleFieldForce(grid, pressure, worldPos, gain): F = -grad p x gain at a world point (the
    geometry-aware push; Part 7.10). Returns zero outside the grid.
  - SamplePressureAt(grid, pressure, worldPos): the pressure at a world point (for damage/probe).
  - AnalyzeReverberation(series, outDirectPeak, outDirectIdx, outSecondaryPeak, outSecondaryIdx):
    given a pressure-over-time recording, find the FIRST big peak (the direct wave) and the LARGEST
    later peak after the field dips (a wall reflection = the "secondary shock"). Used to prove echoes.

8.6 UExplosionAcousticSolverComponent  (the Phase-3 component on the epicenter)
  Ties it all together at runtime.
  - Editable settings: grid half-size + cube size; enable master switch; run-on-begin-play (for
    standalone preview); the force gain; the damage toggle; the debug-draw toggles (voxelization,
    pressure slice); a Probe Actor (drag a marker where you want to measure) + record-probe toggle.
  - BuildAndVoxelize(centre): build a cube grid centred on the owner, Init the solver, and
    VoxelizeSceneIntoMask the scene into the solid mask. Logs how many solid cubes were found.
  - StartSolverWorker(centre): read the charge + damage numbers from the epicenter's Profile, reset
    the per-run state, and launch the background worker (FAcousticFDTDWorker, an FRunnable) that runs
    the FDTD in time slices and publishes pressure snapshots under a lock.
  - StopSolverWorker(): tell the worker to stop, wait for it, and free it (called in EndPlay --
    memory-safe shutdown).
  - TickComponent: advance the worker's "target time" to the real elapsed blast time; fetch the
    latest pressure snapshot; from it apply field FORCES (ApplyFieldForces), accumulate per-actor peak
    overpressure (AccumulatePeakOverpressure), record the probe (RecordProbeSample), and draw the
    pressure slice. When the blast window ends, apply the geometry-aware DAMAGE (ApplyFieldDamage)
    and report the probe (ReportProbe) once.
  - ApplyFieldForces(): overlap the grid for simulating rigid bodies (skipping Geometry Collections)
    and AddForce(-grad p x gain) on each.
  - AccumulatePeakOverpressure(): overlap the grid for damageable actors and remember the highest |p|
    each one experiences.
  - ApplyFieldDamage(): at blast end, for each tracked actor apply blast damage scaled by its peak |p|
    through the injury curve. Shielded actors took a lower peak -> less damage.
  - IsActiveAndContains(worldPos): true if the worker is running and the point is inside the grid.
    The analytical solver calls this to DEFER in-grid bodies/actors to the geometry-aware path.
  - RecordProbeSample() / ReportProbe(): sample the pressure at the Probe Actor each tick, then at the
    end run AnalyzeReverberation and log the direct + secondary peak (the reverberation readout).
  - DrawVoxelizationDebug(): draw the solid wall surface as cyan boxes (spread evenly across the whole
    shell, capped, one-frame). DrawPressureSliceDebug(): draw one horizontal layer of the live
    pressure coloured blue->red by magnitude, so you can watch the wave move/reflect/channel.

8.7 FAcousticFDTDWorker (the background thread, defined inside the component .cpp)
  An FRunnable (a runnable thread object). Its Run() loop advances the solver (via AdvanceBlast) up
  to the game thread's current "elapsed target" in small slices, publishing a copy of the pressure
  array under a critical-section lock after each slice, and sleeping when it has caught up to real
  time. It only touches the pure C++ solver -- never engine objects -- which is what makes running it
  off the game thread safe.


================================================================================
PART 9 -- HOW THE TWO SOLVERS COOPERATE (no double-counting)
================================================================================

Both solvers can push objects, so they coordinate: the analytical solver's Path B (forces) and its
overpressure-damage pass SKIP any body/actor that is INSIDE the active voxel grid (checked via the
acoustic component's IsActiveAndContains). Inside the grid, the geometry-aware acoustic solver is in
charge (so a body behind a wall is correctly shielded). Outside the grid, the free-field analytical
path handles it. Geometry Collections are always handled by the analytical break path (Path A2), and
are skipped by both force paths. This is why the shielding actually shows instead of being overridden
by a straight-line free-field push.


================================================================================
PART 10 -- THE UNREAL ENGINE FEATURES WE USE, EXPLAINED
================================================================================

10.1 CHAOS GEOMETRY COLLECTIONS
  A Geometry Collection is a mesh that was pre-cut into chunks in the editor ("Fracture" tool). At
  runtime it sits intact until "broken."
  - CrumbleActiveClusters(): the engine call that shatters it into its chunks. We trigger it when the
    blast wave arrives (timed by ArrivalTime) and the overpressure is high enough.
  - AddRadialImpulse(origin, radius, strength, falloff, bVelChange): the engine call that gives the
    freed chunks an outward kick. We use it (one tick after the break) to launch debris with a
    strength derived from the analytical positive impulse.
  - OnChaosBreakEvent + SetNotifyBreaks(true): a callback the engine fires per chunk when it breaks;
    we use it to spawn debris particles.

10.2 CHAOS FIELD SYSTEM
  A way to apply forces to physics particles via a "field" evaluated on the physics thread. Our
  component inherits UFieldSystemComponent to reach DispatchFieldCommand, and Path A sends a
  Field_LinearForce whose vectors come from a native Friedlander field node. (We deliberately AVOID
  one field type, Field_ExternalClusterStrain, because it silently does nothing on this engine build
  -- see Part 13.)

10.3 NIAGARA (VFX)
  - SpawnSystemAtLocation: create a particle system in the world (held for ongoing effects like the
    shock shell/dust, or fire-and-forget for the fireball/debris).
  - SetVariableFloat / SetVariableVec3: push "User parameters" into a running system each tick (e.g.
    the live shock radius and intensity) so the visuals follow the physics. IMPORTANT: in this engine
    version Niagara cannot READ a Material Parameter Collection, so we drive emitters via these User
    parameters instead.

10.4 MATERIALS + MATERIAL PARAMETER COLLECTION (MPC)
  An MPC is a small shared set of numbers (shock radius, intensity, origin). The solver writes it
  each tick; materials (like the shock-distortion shell) read it to bend/brighten. (Only materials
  can read an MPC -- hence the Niagara workaround above.)

10.5 COLLISION + PHYSICS QUERIES (Engine)
  - LineTraceSingleByChannel: shoot a ray (we use a downward ray to decide free-air vs surface burst,
    and to find the ground height).
  - OverlapMultiByObjectType / OverlapBlockingTestByChannel: find/test what geometry is in a region
    (Path B body discovery, the per-actor damage pass, and the per-cube voxelization).
  - UPrimitiveComponent::AddForce / IsSimulatingPhysics: push a rigid body / check if it simulates.
  - UGameplayStatics::ApplyRadialDamageWithFalloff / ApplyDamage: deal HP damage to actors.

10.6 THREADING (Core)
  - FRunnable + FRunnableThread::Create: run code on a background thread (the FDTD worker).
  - FCriticalSection + FScopeLock: a lock so the worker and the game thread never touch the shared
    pressure snapshot at the same time. std::atomic<...>: lock-free single values (the elapsed-time
    target and the stop flag) shared between threads.

10.7 DEBUG DRAWING + DATA ASSETS + BLUEPRINT
  - DrawDebugSphere/Circle/Line/Box: throwaway shapes for visualizing the physics (shock sphere,
    ground circle, force lines, voxel surface, pressure slice, probe).
  - UDataAsset (the profile): an editable data-only asset.
  - Level Blueprint: the tiny visual script that maps the F key to Detonate().
  - Automation Test framework: the 63 headless checks.

10.8 BUILD / TEST TOOLCHAIN
  - Build.sh (terminal, editor closed) compiles the module after any structural change; Live Coding
    can hot-reload function-body-only edits.
  - The headless test command runs all tests with no graphics and writes a pass/fail tally to a log.


================================================================================
PART 11 -- ONE DETONATION, END TO END
================================================================================

1. You place an AExplosionEpicenter, set its Profile to DA_TNT_1kg, and (optionally) build a room
   around it; the auto-attached AcousticSolver has already (on BeginPlay) sized a grid and voxelized
   the scene into solid/air cubes.
2. You press F. The Level Blueprint calls Epicenter.Detonate().
3. Detonate() ray-casts down to decide free-air vs surface, then:
   a. The analytical solver: computes W (x1.8 if surface), sets the shock front to the fireball
      radius, applies one-shot thermal + overpressure damage (skipping in-grid actors), spawns the
      Niagara shell/dust/fireball, and starts ticking.
   b. The acoustic solver: (re)reads the charge from the profile, resets its per-run state, and
      launches the background FDTD worker, injecting the analytical wave at the centre cube.
4. Every frame, for ~0.5 s:
   - Analytical: advance SimTime, push the shock front outward (decelerating), publish MPC + Niagara
     parameters, break any reached Geometry Collections and launch their chunks, push plain rigid
     bodies that are OUTSIDE the voxel grid, draw debug.
   - Acoustic worker (in parallel): keep stepping the sound field up to the elapsed time, reflecting
     off the voxelized walls and channelling through openings; publish snapshots.
   - Acoustic game-thread tick: read the latest snapshot, push rigid bodies INSIDE the grid by
     -grad p (shielded/amplified by geometry), track each actor's peak overpressure, record the
     probe, draw the pressure slice.
5. When the blast duration elapses: the analytical solver fades the Niagara systems and stops; the
   acoustic solver applies the geometry-aware overpressure damage (shielded actors take less) and
   logs the probe's direct + secondary (reverberation) peak. Ending PIE stops + joins the worker.


================================================================================
PART 12 -- HOW TO BUILD, RUN, AND VERIFY
================================================================================

  BUILD (after a code change, editor closed):
    /home/dragos/UnrealEngine/Engine/Build/BatchFiles/Linux/Build.sh LearningExplosionsEditor Linux
    Development -Project=".../LearningExplosions.uproject" -WaitMutex -FromMsBuild
  RUN THE 63 HEADLESS TESTS (no graphics):
    /home/dragos/UnrealEngine/Engine/Binaries/Linux/UnrealEditor ".../LearningExplosions.uproject"
    -ExecCmds="Automation RunTests RealisticExplosions;Quit" -unattended -nopause -nullrhi -log
    (the pass/fail tally is in Saved/Logs/LearningExplosions.log).
  TRY IT VISUALLY (PIE): open a level with an epicenter, press F (or enable Detonate On Begin Play),
    and watch the shell/fireball/dust, the thrown debris, and -- with the acoustic debug toggles on --
    the voxelized walls + the live pressure field.

  WHAT THE TESTS CHECK (a flavour): the math anchors match the published papers; the waveform is
  positive then negative at the right times; the chunk launch speed follows impulse/mass; the FDTD
  propagates at the speed of sound; it stays stable under the CFL limit and blows up above it; a point
  source stays symmetric; waves reflect off rigid walls and are absorbed at open edges; the field
  matches the analytical wave in free space and decays as 1/r; the force points down the pressure
  gradient; a confined box produces a secondary (reflected) peak; a doorway lets the wave through.


================================================================================
PART 13 -- KNOWN LIMITATIONS AND HARD-WON LESSONS
================================================================================

  - SEPARATE EXPLOSIONS DO NOT TRULY INTERACT. Each detonation is its own solver. Where two overlap,
    their forces/damage simply ADD (linear superposition); there is no nonlinear shock-on-shock
    amplification (Mach stems), the two voxel fields do not interfere (each grid is single-source),
    and the shared MPC shows only the latest blast's material effect. Spatially separated or
    sequential explosions are fine; near-simultaneous overlapping ones are approximate. A central
    "explosion subsystem" (Phase 4) + a shared multi-source grid would address this.
  - THE VOXEL SOLVER IS LINEAR-ACOUSTIC. It carries the wave at sound speed with 1/r spreading, so it
    reproduces SHAPE, arrival, shielding, reflection, and channelling -- but NOT the supersonic
    near-field amplitude (that stays the analytical model's job). Relative geometry effects are the
    point; absolute near-field force/damage is analytical.
  - STAIRCASED WALLS. A cube grid approximates slanted/thin walls as stair-steps; walls thinner than
    a couple of cubes can leak. Fix: smaller cube size (Cell Size Cm), or thicker walls.
  - THE RUNTIME PROBE IS COARSE. It samples once per frame, too coarse to always resolve the echo;
    the headless test proves reverberation at full resolution. (A finer worker-side probe is planned.)
  - CHAOS LESSONS: (1) Field_ExternalClusterStrain silently does nothing here -- we break via
    CrumbleActiveClusters timed by arrival instead. (2) A chunk launch impulse must be applied ONE
    tick AFTER the break, or it hits the still-intact body and nothing flies.
  - ENGINE LESSONS: Niagara cannot read an MPC here (drive it via User parameters); and on this
    machine the NVIDIA 595 open driver crashes the editor on certain Slate popups (the "Add
    Component" dropdown, the Niagara parameter panel) -- which is why the acoustic component is
    auto-created in C++ rather than added through the UI.


================================================================================
PART 14 -- GLOSSARY (quick reference)
================================================================================

  Actor            a placeable thing in the level.
  Component        a behaviour attached to an actor.
  Tick             the per-frame update call.
  PIE              Play In Editor (running the game inside the editor).
  Chaos            UE's physics + destruction system.
  Geometry Collection  a mesh pre-fractured into chunks.
  Niagara          UE's particle/VFX system.
  MPC              Material Parameter Collection (shared numbers materials can read).
  FDTD             Finite-Difference Time-Domain (grid-based wave simulation).
  Voxel            a little cube of the simulation grid.
  Overpressure     pressure above normal atmospheric (the damaging quantity), Pa.
  Pso              peak side-on overpressure (the height of the wave's initial jump).
  Z                scaled distance, R / W^(1/3) -- the universal blast variable.
  Friedlander      the standard pressure-vs-time shape of a blast (spike then suction).
  Impulse          pressure integrated over time (Pa.s) -- the total push that throws objects.
  CFL              the time-step speed limit for a stable grid simulation.
  Neumann / Mur    rigid-wall (reflect) / absorbing (open) grid boundary conditions.
  VelocityGain     the single calibration knob converting blast pressure/impulse into engine force.
  Soft source      an additive, transparent way to inject a wave into the grid.

(For the exact equations, sources, and citation links, see RealisticExplosions_TECHNICAL_DESIGN.md
sections 3 and 11.)
