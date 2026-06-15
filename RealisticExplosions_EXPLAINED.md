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
HOW TO READ THIS PROJECT (a guided path through the files)
================================================================================

The plugin is large, so read it in LAYERS, bottom-up: data -> pure math -> the analytical solver ->
the voxel solver -> the GPU backend -> tooling -> editor -> tests. Each layer only depends on the ones
below it, so by the time you reach a file, everything it uses is already familiar.

DEPENDENCY SKETCH (who uses whom; lower = more fundamental):

    Editor module        Tooling (settings, subsystem, inspector)      Tests
         |                          |                                     |
         +-------------+------------+-------------------+-----------------+
                       |                                |
              AExplosionEpicenter  (the placeable actor you detonate)
                       |
        +--------------+---------------------+
        |                                    |
  UExplosionSolverComponent          UExplosionAcousticSolverComponent
  (analytical free-field)            (voxel sound simulation) ---> GPU module (optional backend)
        |                                    |
        +--------------+---------------------+
                       |
        UExplosionMathLibrary  +  Voxel/* (grid, FDTD solver, voxelize, driver, sampling)
                       |
        ExplosionTypes.h (enums, structs, constants)  +  UExplosionProfile (the data recipe)

SUGGESTED READING ORDER (file by file):

  STEP 0 -- Concepts. Read Part 1 (Unreal crash course) and Part 2 (blast-physics crash course) of
            THIS document first. Nothing else will make sense without them.

  STEP 1 -- The vocabulary of the data.
            - Public/ExplosionTypes.h     : the enums (explosive type, charge shape, geometry...),
                                            the structs (FChargeGeometry, FBlastSource), and the
                                            physical constants (air density, sound speed, injury
                                            thresholds). Small file; read it fully.
            - Public/ExplosionProfile.h   : the "recipe" data asset (mass, type, shape, VFX, damage).
                                            This is what an artist fills in per explosive.

  STEP 2 -- The pure physics. (No engine, no state -- just formulas. The heart of the thesis.)
            - Public/ExplosionMathLibrary.h  : the list of ~two dozen formulas (read the comments).
            - Private/ExplosionMathLibrary.cpp : the actual equations. Cross-read with Part 4 here.

  STEP 3 -- The entry point.
            - Public/ExplosionEpicenter.h + Private/ExplosionEpicenter.cpp : the actor you place and
              Detonate(). Short. Shows how a blast STARTS and how the two solvers are launched.

  STEP 4 -- The analytical solver (the free-field "brain").
            - Public/ExplosionSolverComponent.h  : the state + the method list.
            - Private/ExplosionSolverComponent.cpp : the per-frame tick, the two throw paths
              (GC break + rigid-body impulses), and the damage. Cross-read with Part 5 here.

  STEP 5 -- The voxel sound layer concepts. Read Part 7 of THIS document, THEN the code, in this order:
            - Public/Voxel/ExplosionVoxelGrid.h   : the 3D grid bookkeeping (no physics).
            - Public/Voxel/AcousticFDTDSolver.h + .cpp : the sound-wave simulator on the grid.
            - Public/Voxel/VoxelizeScene.h        : turning scene walls into solid/air cubes.
            - Public/Voxel/BlastFDTDDriver.h      : stepping the solver while injecting the wave.
            - Public/Voxel/FieldSampling.h        : reading pressure + detecting echoes.

  STEP 6 -- The acoustic component (ties the voxel layer to the game).
            - Public/ExplosionAcousticSolverComponent.h + .cpp : the worker thread, the geometry-aware
              throw (an impulse applied once at blast end), the damage, and multi-blast joining.
              Cross-read with Part 8 here.

  STEP 7 -- The GPU backend (OPTIONAL -- only if you care about the compute-shader path).
            - Source/RealisticExplosionsGPU/Public/AcousticGPUSolver.h : the C++ API.
            - Shaders/Private/AcousticFDTD.usf : the 6 compute kernels (the GPU version of the solver).
            - Source/RealisticExplosionsGPU/Private/AcousticGPUSolver.cpp : how they are dispatched.
              See Part 8B here.

  STEP 8 -- The tooling (quality-of-life + multi-blast + performance).
            - Public/ExplosionLabDeveloperSettings.h : the project-wide settings page.
            - Public/ExplosionLabSubsystem.h         : the registry + perf monitor + multi-blast glue.
            - Public/ExplosionProfileInspectorModel.h : the live parameter editor. See Part 8C here.

  STEP 9 -- The editor-only niceties (not part of the running game).
            - Source/RealisticExplosionsEditor/* : the details panel readouts, the asset factory, and
              the in-viewport charge visualizer. See Part 8D here.

  STEP 10 -- The safety net. Read these ALONGSIDE the layer they test -- they are the clearest
             statement of "what each function is supposed to do":
            - Private/Tests/ExplosionMathTests.cpp     (the formulas)
            - Private/Tests/ExplosionSolverTests.cpp   (the analytical solver + profile)
            - Private/Tests/ExplosionVoxelTests.cpp    (the grid + FDTD + voxelization)
            - Private/Tests/ExplosionSettingsTests.cpp (settings + perf ring)
            - Private/Tests/ExplosionTestsCommon.h     (shared test flags + includes)

If you only have ten minutes: read Part 0, Part 3 (architecture), and Part 11 (one detonation end to
end). That is the whole system in three pages.


================================================================================
PART 0 -- WHAT THIS PROJECT IS, IN ONE PARAGRAPH
================================================================================

This is a "plugin" (an add-on) for Unreal Engine 5.7 -- a video-game engine. The plugin makes
explosions that behave the way real explosions behave, because every visible effect is computed from
published physics equations instead of being hand-animated. When you detonate a charge, the plugin
works out, from the explosive's mass, its SHAPE, and the geometry of the scene: how fast the blast
wave travels, how much pressure it carries at each distance and moment, how hard it throws nearby
debris (and in which direction, for a non-spherical charge), how it breaks structures, how much damage
it does to characters, and -- in confined spaces -- how it reflects off walls and bends around
corners. The wall/corner/doorway effects come from a small SOUND SIMULATION on a 3D grid that can run
on the CPU or, optionally, on the GPU. It is a university thesis project, so accuracy and traceability
to real science matter more than looking flashy.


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

1.5 PLUGIN AND MODULES
  - A PLUGIN is a self-contained folder of code + assets that can be dropped into any UE project.
    Ours is "Plugins/RealisticExplosions/".
  - A MODULE is a unit of C++ code that compiles into one library. Our plugin has THREE modules:
      * RealisticExplosions      -- the main runtime game logic (loads at "Default" time).
      * RealisticExplosionsGPU   -- the optional compute-shader sound solver (loads early, at
                                    "PostConfigInit", because shaders must be registered before the
                                    renderer starts). Pure rendering C++, no game objects.
      * RealisticExplosionsEditor -- editor-only conveniences (loads at "PostEngineInit", never ships
                                    in a packaged game).  
    
    Each module has a "Build.cs" file listing which other engine modules it depends on.

1.6 THE ENGINE SUBSYSTEMS WE USE
  - CHAOS: UE's physics + destruction system. It simulates rigid bodies (objects that fall, collide,
    get pushed) and "Geometry Collections" (meshes pre-fractured into chunks that can shatter).
  - NIAGARA: UE's particle/visual-effects (VFX) system. It draws the shock shell, fireball, dust,
    and debris sparks. Each effect is a "Niagara System" asset (e.g. NS_Fireball).
  - MATERIALS: how surfaces look. A "Material Parameter Collection" (MPC) is a small global bag of
    numbers that many materials can read at once (we use it to drive a shock-distortion material).
  - THE RENDERER / RDG (only for the GPU module): UE draws frames on a separate "render thread" using
    the "Render Dependency Graph" (RDG). A "compute shader" is a small program that runs on the GPU on
    thousands of data points at once -- perfect for stepping a grid of sound cells in parallel.
  - DEVELOPER SETTINGS + GAME-INSTANCE SUBSYSTEMS: standard UE places to put project-wide settings
    (a "Settings" page) and long-lived helper objects (one per running game). We use both for tooling.

1.7 BUILDING AND TESTING
  - "Building" = compiling the C++ into libraries the editor loads. On this Linux machine we run a
    script "Build.sh" from the terminal (with the editor closed) for any structural code change.
  - AUTOMATION TESTS are small programs that check the math/logic is correct without opening a 3D
    window. We run them headless (no graphics) and they print a pass/fail tally. The project has 86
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
  transition is why our voxel SOUND solver (which assumes sound-speed) is only used for the
  weakened/spreading part, while the strong near-field stays analytical.

2.4 FIREBALL, REFLECTION, AND INJURY
  - FIREBALL: the glowing ball of hot gas right at the centre. Its radius scales with W^(1/3).
  - REFLECTION: when the wave hits a hard surface it bounces and the reflected pressure can be much
    higher than the incident (because the wall stops the moving air). On the open ground a "surface
    burst" is modelled with dedicated hemispherical (Kingery-Bulmash) curves at the real charge mass (it reflects
    roughly like a 2x free-air sphere, but we use the dedicated curves, not a mass shortcut).
  - INJURY: living things are hurt mainly by the overpressure on the body (lung/ear damage). There
    are threshold curves (Bowen) -- below ~35 kPa overpressure injury is minor; ~300 kPa is near
    certainly lethal.

2.5 CONFINED SPACES
  In the open, the wave just spreads and weakens. INSIDE a room it reflects off every wall, so a
  point in the room feels the direct wave THEN a series of reflected waves (reverberation), and the
  pressure can build up. Openings (a doorway) let the wave channel out and bend (diffract) around
  edges. Capturing these geometry effects is exactly what the voxel sound solver adds.

2.6 DIRECTIONAL CHARGES (shape matters)
  A perfectly round charge throws equally in all directions. Real charges often are not round:
  - A CYLINDER (a stick) throws hardest SIDEWAYS (broadside) if it is long and thin, but along its
    ENDS if it is short and squat.
  - A PLATE throws hardest along its FACE NORMAL (straight out from the flat side).
  - A SHAPED charge (the "Munroe effect," as in armour-piercing warheads) focuses almost everything
    into a narrow FORWARD JET.
  We model this with a "directional factor" that is greater than 1 in the strong direction and less
  than 1 elsewhere, arranged so the AVERAGE over all directions is exactly 1 (it redistributes the
  energy, it does not invent extra). See ChargeShapeFactor in Part 4.

2.7 TWO WAYS A BLAST PUSHES AN OBJECT: DIFFRACTION + DRAG
  The push on an object is the sum of two effects:
  - DIFFRACTION loading: the pressure wave wraps around the object and squeezes it. This scales with
    the POSITIVE IMPULSE i+ (roughly LINEAR in peak pressure).
  - DRAG (dynamic-pressure) loading: the blast wind physically blows the object, like a gust. This
    scales with the DYNAMIC PRESSURE, which goes as pressure SQUARED (QUADRATIC). For strong blasts
    the drag term dominates; for weak ones the diffraction term does. We compute both and add them
    (the UFC 3-340-02 "total loading" idea). See PositiveImpulse + DynamicPressureImpulse in Part 4.


================================================================================
PART 3 -- THE ARCHITECTURE (how the pieces fit)
================================================================================

The plugin is built in layers so the physics can be tested on its own and reused.

  LAYER 1 -- PURE MATH (no state, no engine, just formulas)
    Class: UExplosionMathLibrary. About two dozen standalone functions, each implementing one blast
    equation in double precision. They take numbers in, return numbers out, touch nothing else.
    Because they are pure, they can be unit-tested deterministically AND called from any thread.

  LAYER 1.5 -- PURE VOXEL SOLVER (no engine objects)
    Plain C++ structs: FExplosionVoxelGrid (a 3D grid) and FAcousticFDTDSolver (a sound-wave
    simulator on that grid), plus helpers (VoxelizeScene, BlastFDTDDriver, FieldSampling). Also
    pure C++ (apart from the one collision query in VoxelizeScene), so also testable and thread-safe.

  LAYER 2 -- THE SOLVERS (stateful, per-explosion, tick every frame)
    UExplosionSolverComponent: the analytical free-field engine. It holds one detonation's live
    state and each frame drives Chaos (breaking + impulses), Niagara (VFX), and materials.
    UExplosionAcousticSolverComponent: the voxel engine. It voxelizes the scene, runs the sound-wave
    solver on a background thread (or the GPU), and applies geometry-aware throw + damage.

  LAYER 3 -- AUTHORING + PLACEMENT
    UExplosionProfile: a data asset -- the reusable "recipe" for one explosive (mass, type, SHAPE,
    VFX, damage numbers). One asset per preset (e.g. DA_TNT_1kg).
    AExplosionEpicenter: the placeable actor. You drop it in the level, point it at a profile, and
    call Detonate(). It owns BOTH solver components.

  THE GPU MODULE (optional backend for Layer 1.5)
    RealisticExplosionsGPU: the SAME sound simulation rewritten as GPU compute shaders, for much finer
    grids. It is opt-in (a project setting) and bit-for-bit checked against the CPU version.

  THE TOOLING + EDITOR LAYERS
    Project settings, a game-wide "lab" subsystem (registry, performance monitor, multi-blast glue,
    level-of-detail), a runtime parameter inspector, and editor-only niceties (asset factory, details
    readouts, a charge visualizer).

THE ONE BIG IDEA -- HOW THROW IS COMPUTED
  The throw MAGNITUDE always comes from the calibrated ANALYTICAL model, so it scales correctly with
  charge mass. The voxel field only supplies GEOMETRY: the DIRECTION the wave actually came from after
  bending around walls, and a 0..1 SHIELDING factor (1 = full exposure, 0 = fully shielded). Multiply
  them and you get a throw that is both physically scaled AND geometry-aware. The throw is delivered
  as one-shot IMPULSES (instant velocity kicks), never as a per-tick force, so it is identical at any
  frame rate.

DATA FLOW OF ONE DETONATION (short version; full walkthrough in Part 11):
  You press F -> the level Blueprint calls Epicenter.Detonate() -> the analytical solver starts
  ticking (computing the wave, breaking things, spawning VFX, throwing bodies, damaging actors) and
  the acoustic solver voxelizes the scene and starts its background sound-wave simulation. Each frame
  both solvers advance; at the wave's arrival each exposed object gets its impulse; when the blast
  duration elapses the acoustic solver applies its geometry-aware throw + damage in one pass.


================================================================================
PART 4 -- LAYER 1: THE MATH LIBRARY, EVERY FUNCTION
================================================================================

File: ExplosionMathLibrary.h / .cpp. All functions are "static" (no object needed) and
"BlueprintPure" (callable from Blueprint, no side effects). Inputs/outputs are SI (m, s, Pa, kg).
Each entry below: WHAT it returns, the EQUATION, PLAIN meaning, SOURCE, and WHERE it is used.

CHARGE / ENERGY
4.1 GetRelativeEffectiveness(EExplosiveType) -> double
  WHAT: a unitless factor saying how strong an explosive is compared to TNT.
  VALUES: TNT 1.00, ANFO 0.74, C-4 1.34, RDX 1.60, PETN 1.66, HMX 1.70, Black Powder 0.55.
  PLAIN: 1 kg of C-4 packs the punch of 1.34 kg of TNT. This lets every later formula work in one
  common currency: "TNT-equivalent kilograms." (EExplosiveType also has a "Custom" value, where the
  profile supplies its own factor.)
  SOURCE: standard TNT-equivalence tables.

4.2 TNTEquivalentMass(ChargeMass_kg, EExplosiveType) -> double
  WHAT: converts a real charge mass to TNT-equivalent: W = ChargeMass_kg x RE(type).
  USED: by the profile to produce the "W" that feeds everything.

4.3 GroundReflectedMass(W, bIsSurfaceBurst) -> double  [LEGACY -- Blueprint convenience only]
  WHAT: W x 1.8 for a surface burst, else W unchanged.
  PLAIN: an OLD shortcut -- treat a ground burst as a 1.8x bigger free-air charge. The LIVE solver no longer
  uses this; surface bursts now use dedicated hemispherical curves at the real charge mass (see 4.8).
  SOURCE: UFC 3-340-02 (US DoD blast design manual).  

DIRECTIONAL CHARGE SHAPE (these are LIVE, not placeholders)  
4.4 GetChargeShapeFactor(FChargeGeometry, ReceiverDirectionFromCharge) -> double
  WHAT: the directional multiplier f for the push/damage in a given direction (Part 2.6).
  THE CORE IDEA: a sphere blasts equally everywhere; a non-spherical charge pushes the SAME total
  energy out unevenly. f multiplies the blast in ONE direction, built so its AVERAGE over all
  directions is EXACTLY 1 -- the shape REDISTRIBUTES energy, it never adds any. phi = the angle between
  the charge AXIS and the receiver direction; in code cos(phi) = Dot(axis, receiver) and
  sin^2(phi) = 1 - Dot^2.

  CYLINDER / PLATE -- the P2 (quadrupole) lobe:
    f = 1 + Q x (sin^2(phi) - 2/3)
    The (sin^2 - 2/3) part is the 2nd Legendre polynomial P2 in disguise (sin^2 - 2/3 = -(2/3) x P2).
    These shapes look the same from +axis and -axis (front/back symmetric), so the first allowed
    correction beyond "isotropic" is this quadrupole (the dipole term is zero by that symmetry).
    Two facts make it energy-conserving: the average of P2 over a sphere is 0, and the average of
    sin^2 over a sphere is 2/3 -- so the "-2/3" makes the whole term average to 0, hence <f> = 1 exactly.
    Q sets the lobe:  Q>0 -> strongest at phi=90 (SIDE-ON / equatorial);  Q<0 -> strongest at phi=0/180
    (AXIAL / polar);  Q=0 -> sphere. The two ends are 2:1 weighted (there is twice as much sphere near
    the equator), so:  equator f = 1 + Q/3,   pole f = 1 - 2Q/3.

    Cylinder: Q = clamp(0.9 x (1 - 1/Ar), -0.9, +0.9),  Ar = L/D.
      Ar=1 (stubby) -> Q=0 (~sphere); Ar>1 (rod) -> Q>0 SIDE-ON (vents perpendicular to the long axis;
      ~2x side-vs-axial at L/D=3, saturating ~3.25x for long rods); Ar<1 (coin) -> Q<0 AXIAL (out the
      flat faces). The disc (Ar<1) branch is deliberate -- no max(Ar,1).
    Plate: Q = -clamp(1.2 x (1 - 1/Ar), 0, 1.2),  Ar floored at 1.
      The leading minus -> ALWAYS AXIAL: AxisDirection is the face NORMAL, and a slab blasts hardest
      broadside (out its big flat faces) and weakly off its thin edges. Up to ~3x broadside-vs-edge.

  SHAPED CHARGE -- the von Mises-Fisher forward jet (front/back ASYMMETRIC, so P2 cannot do it):
    f = kappa x exp(kappa x cos phi) / sinh(kappa)            (the sphere's analog of a Gaussian bump)
    The kappa/sinh(kappa) prefactor again makes <f> = 1 exactly. Forward (phi=0) gain ~ 2 x kappa;
    backward (phi=180) ~ 0 -- a one-sided jet. kappa = clamp(1/Ar^2, 0.5, 20), with Ar = the cone
    half-angle in radians: a tighter cone -> bigger kappa -> sharper, stronger jet (capped at ~40x forward).

  FLOOR: the P2 term can drive f negative in the weak direction, so max(..., 0.05) keeps a little
  loading everywhere (overpressure cannot go negative). Sphere returns 1.0 (isotropic).
  SOURCE: Held (1983), Knock & Davies (2015), Sci. Reports 13 (2023), Zhao (2021), UFC 3-340-02 for
  cylinder/plate; Birkhoff/MacDougall/Pugh/Taylor (1948) + Fisher (1953) for the shaped jet.
  USED: scales the Path-B rigid-body impulse, the per-chunk debris launch, and the overpressure
  damage -- so a stick of explosive throws and damages broadside more than end-on.

4.5 DirectionalDamageFraction(BaseFraction, FChargeGeometry, ReceiverDirectionFromCharge) -> double
  WHAT: clamp(BaseFraction x GetChargeShapeFactor, 0, 1). Applies the SAME directional lobe (4.4) to the
  injury fraction so damage and throw agree (one model, not two). The strong lobe saturates at full
  damage (1.0); the weak lobe reduces it. Sphere / degenerate -> unchanged.

4.6 GetChargeSourceElongation(FChargeGeometry) -> double
  WHAT: how stretched the voxel sound SOURCE should be: E = sigma_parallel / sigma_perp. This is a
  SEPARATE mechanism from 4.4 -- 4.4 steers the analytical throw/damage, while THIS shapes the IN-GRID
  FDTD source so the DIFFRACTED voxel field inherits the directivity too.
  EQUATION: Cylinder -> E = clamp(L/D, 0.5, 2.5) (rod = prolate/line E>1; coin = oblate E<1, the same
  sign flip as 4.4); Plate -> E = clamp(1/aspect, 0.5, 2.5) (oblate, flattened along the normal);
  Sphere and Shaped -> 1.0 (round). The 0.5..2.5 clamp keeps the ellipsoid a few cells wide -- resolved
  on a coarse grid, neither a sliver nor spanning the whole domain. (Note: the shaped jet's directivity
  lives entirely in 4.4, so its acoustic SOURCE is deliberately left round here.)
  PLAIN: instead of weighting cells (which back-fires for a finite source), we make the injected blob
  an ELLIPSOID. A stretched (prolate) blob radiates broadside like a rod; a flattened (oblate) blob
  radiates along the axis like a plate. See Part 7.9.

SCALING + FRONT
4.7 ScaledDistance(Distance_m, ChargeMass_kgTNT) -> double
  WHAT: Z = R / W^(1/3). The master scaling variable (Part 2.2). USED: by almost every formula.

4.8 PeakOverpressure(Z) -> double (Pa)
  WHAT: the peak side-on overpressure Pso at scaled distance Z (the central pressure number).
  EQUATION (Kinney-Graham):
    Pso = P0 x 808 x (1 + (Z/4.5)^2)
          / [ sqrt(1+(Z/0.048)^2) x sqrt(1+(Z/0.32)^2) x sqrt(1+(Z/1.35)^2) ]
    where P0 = 101325 Pa (atmospheric). Large near the charge (small Z), falls off with distance.
  SOURCE: Kinney & Graham, "Explosive Shocks in Air" (1985).
  SURFACE: PeakOverpressure(Z, Surface) uses the dedicated Kingery-Bulmash / Swisdak (1994) HEMISPHERICAL
  fit instead (real mass, no 1.8x shortcut); PositiveDuration + TimeOfArrival have the same surface option.
  USED: shock-front speed, break timing, waveform height, impulse, damage, the voxel source, VFX
  intensity. The single most-used number.

4.9 ShockVelocity(Pso_Pa) -> double (m/s)
  WHAT: how fast the shock front is moving, given its current overpressure.
  EQUATION (Rankine-Hugoniot): Us = c0 x sqrt( 1 + ((gamma+1)/(2 gamma)) x (Pso/P0) )
    c0 = 343 m/s, gamma = 1.4 (air). When Pso is large, Us > c0 (supersonic); when Pso -> 0,
    Us -> c0 (sound speed). SOURCE: Anderson, "Modern Compressible Flow," Ch.7.
  USED: integrating the shock-front position each frame; arrival time.

4.10 ArrivalTime(Distance_m, Pso_Pa) -> double (s)  [DORMANT -- superseded by TimeOfArrival; tests only]
  WHAT: Ta = R / Us(Pso). The time for the wave to reach distance R.
  USED: nothing live -- the live solver uses TimeOfArrival (geometry-aware) to decide WHEN a structure
  breaks and WHEN a body feels the wave. This simpler form is kept only for the unit tests.

4.11 PositiveDuration(Z, ChargeMass_kgTNT) -> double (s)
  WHAT: T+ , how long the positive (push) phase lasts at a point.
  EQUATION (Zhou-Wang-Li fit): a ratio formula in Z, then multiplied by W^(1/3) and 1e-3 to convert
  ms/kg^(1/3) to seconds. Bigger charges -> longer pushes. USED: the waveform width, the impulse.

DECAY + IMPULSE
4.12 DecayCoefficient(Z, EBlastGeometry, EWaveTarget) -> double  ("b")
  WHAT: how sharply the positive phase decays -- the "b" in the Friedlander exponential. Larger b =
  faster decay (sharper spike).
  EQUATION: b = 10^(polynomial in log10(Z)). Coefficient sets exist for (spherical free-air vs
  hemispherical surface) x (incident vs reflected), split into near/far regions in Z.
  SOURCE: Karlos, Solomos & Larcher (2016), Tables 1 & 2.
  USED: the Friedlander waveform and the impulse. The live throw uses the INCIDENT version (the wave
  acting on a free-flying object), which is also numerically well-behaved (see the "scoped fix" in
  Part 13).

4.14 PositiveImpulse(Pso, T+, b) -> double (Pa.s)
  WHAT: i+ = the area under the positive lobe = Pso x T+ x (1/b - (1 - exp(-b))/b^2).
  PLAIN: the total DIFFRACTION push per unit area during the positive phase (linear in Pso).
  SOURCE: Rigby (2014) Eq.6 (exact integral of the Friedlander curve).
  USED: the fragment-launch impulse strength and the outward Path-B impulse.

4.15 DynamicPressureImpulse(Pso, T+, b) -> double (Pa.s)
  WHAT: i_drag = the DRAG (blast-wind) impulse = integral of p^2 / (rho0 c0^2) over the positive
  phase (QUADRATIC in pressure; Simpson numerical integration). Part 2.7.
  PLAIN: for strong blasts this dominates the push; for weak ones it is small. Added to i+ for the
  total object loading (UFC 3-340-02). SOURCE: UFC 3-340-02 dynamic-pressure loading.
  USED: the outward Path-B impulse (combined with i+).

NEGATIVE (SUCTION) PHASE  
[REMOVED] PeakUnderpressure, NegativeImpulse, NegativeDuration, NegativePhasePressureCubic and
  ExtendedFriedlanderTeich were deleted together with the per-tick waveform path (see the note below).
  The live negative phase is now IncidentNegativeImpulse (4.18b) only.

4.18b IncidentNegativeImpulse(Pso, T+, Z) -> double (Pa.s)
  WHAT: the INCIDENT negative (suction) impulse i- -- the closed-form integral of the Extended-Friedlander
  (Teich) suction tail: i- = C_r-(Z) x Pso x T+ x exp(-alpha) / alpha^2, with alpha/C_r- still computed by
  the TeichAlpha / TeichNegativeFactor helpers.
  PLAIN: unlike the raw REFLECTED-basis i- (~2.5-3x too big to compare with the incident i+), this rides on
  the same incident Pso as i+, so it can be subtracted from the push to give a real net throw. i-/i+ grows
  with distance and passes 1 in the far field, so the throw CAPS it at half the push (Part 5.6).
  SOURCE: Teich & Gebbeken (2010) / Rigby (2014) Eq.10, integrated analytically.
  USED: the inward "suction" impulse on rigid bodies (Path B) and subtracted from GC chunk launches (Path A2).

WAVEFORMS (pressure vs time)  
4.19 FriedlanderPressure(TimeSinceArrival, Pso, T+, b) -> double (Pa)
  WHAT: the POSITIVE-phase pressure at a given time after the wave arrived:
      P(t) = Pso x (1 - t/T+) x exp(-b x t/T+),  for 0 <= t <= T+, else 0.
  PLAIN: starts at the full peak the instant the wave arrives, then decays to zero over T+.
  SOURCE: Karlos (2016) Eq.1. USED: the voxel/acoustic source injection (the former per-body waveform
  sampling was removed -- see the note below).

  --------------------------------------------------------------------------------
  WHY THE NEGATIVE-PHASE WAVEFORM WAS REMOVED (impulse vs waveform, and is it accurate?)
  --------------------------------------------------------------------------------
  DID WE USE THESE? Yes. PeakUnderpressure, NegativeImpulse, NegativeDuration, the cubic suction lobe
  (NegativePhasePressureCubic) and the Teich curve (ExtendedFriedlanderTeich) once drove the LIVE throw:
  every tick the solver sampled a signed pressure-vs-time curve (ComputePathBWaveformPressure) at each
  body's arrival time and applied AddForce(P_signed x area). That per-tick waveform path was later retired
  for the throw, kept only as a test reference, and has now been DELETED -- along with the per-profile
  NegativePhaseModel selector, which no longer affected anything.

  WHY WE MOVED OFF IT: a blast's positive phase lasts ~milliseconds, far shorter than one game frame.
  Integrating it as per-tick force x physics-dt UNDER-samples the tall, brief positive spike (the
  push) and OVER-samples the long, shallow negative trough (the suction). The result was
  frame-rate-dependent AND suction-dominated -- objects got sucked IN instead of thrown out.

  WHAT MODELS THE NEGATIVE PHASE NOW: the suction is still here, delivered as an IMPULSE rather than a
  waveform -- IncidentNegativeImpulse (4.18b), the closed-form integral of that same Teich suction
  tail. It is applied as one inward kick at arrival+T+, capped at half the outward push (Part 5.6). So
  the negative phase is fully modelled; only its tick-by-tick SHAPE is no longer reconstructed.

  IS IT PHYSICALLY ACCURATE? Yes -- more so, for throwing rigid bodies. A body's velocity change is
  dv = (integral F dt)/m = J/m (impulse-momentum). When the force transient is far shorter than the
  sampling step, the IMPULSE is the physically exact quantity; the per-tick force was just a coarse,
  mis-weighted approximation of that same integral. The impulse form uses the SAME physics (Friedlander
  positive lobe + Teich suction tail), integrated analytically instead of sampled, and the SAME
  incident basis as i+ (the old reflected-basis i- was ~2.5-3x too big -> the suck-in artefact). What it
  gives up is the time-resolved curve (two discrete kicks vs a continuous push-then-pull) -- invisible at
  game scale, which is exactly why it could be removed with no visible change.

FIREBALL  
4.22 FireballRadius(W) -> double (m)
  WHAT: Rf = 0.28 x W^(1/3). The glowing-ball radius. SOURCE: Brode (1959).
  USED: sizes the fireball VFX; the shock front starts at Rf (not a single point); the inner radius
  of thermal damage.

Also on the profile:
  UExplosionProfile::GetEffectiveTNTMass_kg() -> double
    Custom type -> ChargeMass_kg x CustomRelativeEffectiveness; else ChargeMass_kg x RE(type).


================================================================================
PART 5 -- LAYER 2a: THE ANALYTICAL SOLVER COMPONENT, EVERY METHOD
================================================================================

File: ExplosionSolverComponent.h / .cpp. This is the "brain" of a free-field explosion. It still
inherits from UFieldSystemComponent (a Chaos base class) for historical reasons, but it sends NO
per-tick field command -- all throw is now impulse-based (see Part 13 for the retired field path).

5.1 STATE IT HOLDS (set at Detonate, updated each tick)
  ActiveProfile (the recipe), DetonationLocation (where), BurstGeometry (free-air or surface),
  EffectiveCharge_kgTNT (W after type; surface uses hemispherical curves, not a mass factor), SimTime_s (seconds since detonation),
  ShockFrontRadius_m (the integrated front position), bActive (is a blast running), MaxBlastDuration_s
  (when to stop), per-body impulse-stage bookkeeping (which bodies have had their outward/inward kick),
  the sets of Geometry Collections already broken / subscribed, and the cached sibling acoustic
  component.

5.2 Detonate(Profile, WorldLocation, Geometry)
  Sets up the state above; computes W (real mass; surface bursts use dedicated hemispherical curves); sets the
  shock front to start at the fireball radius; finds the sibling acoustic component (so the throw/
  damage paths can defer to it); applies the one-shot DAMAGE (thermal + overpressure, see 5.8-5.9);
  spawns the held Niagara systems (shock shell, ground dust) and the one-shot fireball; caches the
  ground height; registers with the lab subsystem; and switches bActive on so TickComponent runs.

5.3 TickComponent(DeltaTime) -- the per-frame heartbeat
  While bActive:
    - SimTime_s += DeltaTime.
    - Integrate the shock front: ShockFrontRadius_m += ShockVelocity(Pso at the current radius) x
      DeltaTime. Because Pso falls with distance, the front naturally DECELERATES -- like a real blast.
    - Publish numbers to the Material Parameter Collection (shock radius, intensity, origin) so
      materials can react.
    - Push per-tick "User parameters" into the held Niagara systems (radius, intensity, normalized
      time, debug mode) so the VFX track the live physics.
    - Run the two throw/break PATHS (5.5-5.6).
    - Draw debug shapes if enabled.
    - When SimTime_s passes MaxBlastDuration_s, deactivate the Niagara systems and stop ticking.

5.4 GetCurrentShockRadius_m() / GetNormalizedBlastTime()
  Small accessors: the current front radius, and SimTime_s / MaxBlastDuration_s clamped to [0,1]
  (used to fade VFX and as a generic "how far through the blast are we" value).

5.5 PATH A2 -- break Geometry Collections + launch their chunks
  For each nearby Geometry Collection (a pre-fractured mesh):
    - Compute its distance R, scaled distance Z, peak overpressure, and arrival time Ta.
    - If the wave has arrived (SimTime >= Ta) AND the local overpressure is strong enough to fail the
      structure (IsCrumbleTriggered, 5.10), call CrumbleActiveClusters() to shatter it, and queue it
      for a launch on the NEXT tick.
    - At the top of each tick it applies the queued launch as a PER-CHUNK directional kick: each freed
      chunk flies along ITS OWN outward radial direction (from the blast to that chunk). The speed is the
      NET impulse / chunk-mass x charge-shape-factor, where NET = the drag-inclusive push (i+ + i_drag) minus
      the capped incident suction i- (so chunks feel the negative phase too, but always launch outward at
      >= 50% of the push). Same throw model as Path B (5.6). The one-tick delay is essential: applying the
      kick the same tick as the break misses, because Chaos releases the chunks AFTER the field step
      (a hard-won lesson; see Part 13).
  It also prints an on-screen line and a per-reference-chunk launch-speed readout for tuning.

5.6 PATH B -- push plain rigid bodies (two arrival impulses)
  For ordinary physics objects (a crate with "Simulate Physics" on): find everything overlapping a
  search sphere, and give each body TWO one-shot impulses, tracked per body so each fires once:
    - OUTWARD, at the wave's arrival (SimTime >= Ta for that body): magnitude = (diffraction i+(Z) +
      drag i_drag(Z)) x VelocityGain, applied as AddImpulse outward, scaled by the charge-shape factor.
    - INWARD, at arrival + T+ (the suction phase): magnitude = the INCIDENT negative impulse
      IncidentNegativeImpulse(Z) x VelocityGain (4.18b), CAPPED at half the outward push so the net throw
      always stays outward. (The raw measured NegativeImpulse is reflected-basis and would over-suck; the
      cap also bounds the model's far-field over-estimate.)
  Both impulses are frame-rate-independent (an instant velocity change, not a per-frame force).
  Geometry Collections are skipped here (Path A2 owns them). Bodies INSIDE the voxel grid are skipped
  too, so the geometry-aware acoustic solver drives them instead (Part 9).

5.7 SubscribeToNearbyGCs() / HandleGCBreakEvent(BreakEvent)
  Subscribe = find Geometry Collections within range and turn on their break notifications. Handle =
  the callback Chaos fires for each chunk that breaks; we use the chunk's location + mass to spawn a
  debris particle burst (NS_Debris). (We do NOT trust the break event's velocity field -- it is zero
  for crumble-driven breaks.) An optional per-chunk on-screen line is gated behind a toggle (it is
  off by default because ~80 chunks per collection would flood the screen and once crashed the editor).

5.8-5.9 DAMAGE (applied once at Detonate)
  THERMAL: UGameplayStatics::ApplyRadialDamageWithFalloff -- full damage inside the fireball radius,
  fading with an inverse-square falloff out to fireball x a factor. Uses a custom damage type
  (UExplosionThermalDamageType) so receivers can tell burn from blast.
  OVERPRESSURE: a custom per-actor pass -- find actors within the "injury radius," and for each apply
  damage scaled by how far its local overpressure sits between the injury threshold (35 kPa -> 0
  damage) and the lethal level (300 kPa -> full damage), times the directional shape factor. Uses
  UExplosionBlastDamageType. Actors inside the voxel grid are skipped so the geometry-aware acoustic
  damage (Part 9) handles them.

5.10-5.11 THE PURE STATIC HELPERS (used by the paths AND directly by the tests)
  These are the "exact production math" the automation tests call so a regression cannot hide:
  - ComputePathBImpulseMagnitude(R, W, gain, falloff): Pso(Z(R)) x gain x falloff. [DORMANT -- tests
    only; the "retained spatial-only milestone".]
  - ComputeRadialImpulseStrength(R, W, geom, gain): PositiveImpulse(Z) x gain (the diffraction-only i+ part).
    [DORMANT -- tests only; superseded by ComputeRadialPushImpulseStrength (adds drag i_drag).]
  - ComputeRadialPushImpulseStrength(R, W, geom, gain): (i+ + i_drag) x gain -- the full outward push (the
    live outward kick; shared by Path B, the GC launch, and the suction cap).
  - ComputeRadialSuctionImpulseStrength(R, W, geom, gain): min(IncidentNegativeImpulse(Z) x gain, 0.5 x push)
    -- the capped incident inward suction strength.
  - ComputeDirectionalChunkLaunchVelocity(ChunkPos, BlastPos, W, geom, gain, mass, shape) -> FVector:
    the per-chunk launch velocity (cm/s) along the chunk's radial direction, scaled by the shape factor.
  - ComputeChunkLaunchSpeed(R, W, geom, gain, mass): impulse / mass = the speed a chunk gets.
    VelocityGain plays the role of the chunk's effective area.
  - IsCrumbleTriggered(R, W, threshold_Pa): true when Pso(Z(R)) >= the wall-failure threshold (so a
    weak charge only knocks down nearby structures).
  - ComputeThermalInnerRadius_m / ComputeThermalOuterRadius_m / ComputeThermalDamageScale: the
    thermal-damage radii and falloff (the last EXACTLY mirrors the engine's own falloff math).
    [ComputeThermalDamageScale is DORMANT -- a test mirror of the engine's GetDamageScale, no runtime caller.]
  - ComputeOverpressureDamageFractionFromPressure(p, thr, lethal): clamp((p-thr)/(lethal-thr),0,1) --
    the injury fraction from a local overpressure. ComputeOverpressureDamageFraction(R,W,...) feeds it
    the analytical Pso. ComputeOverpressureInjuryRadius_m: the radius where Pso = the threshold.


================================================================================
PART 6 -- LAYER 3: PROFILE, EPICENTER, DAMAGE TYPES, TYPES
================================================================================

6.1 UExplosionProfile (data asset -- the recipe)
  Fields (each editable in the editor):
  - DisplayName, Description: label + free-text notes (calibration provenance, etc.).
  - ChargeMass_kg, ExplosiveType (+ CustomRelativeEffectiveness if type = Custom): give W.
  - Geometry (FChargeGeometry): the charge SHAPE -- Shape (Sphere/Cylinder/Plate/Shaped),
    LongestDimension_m, AspectRatio, AxisDirection. Drives all the directional math.
  - VelocityGain: the master throw calibration knob -- it converts blast pressure/impulse into the
    engine's velocity/impulse units, absorbing the unmodelled "exposed area / mass" factor. Default
    1.0e-4; expected range about 1e-5..1e-3.
  - DebrisSystem / ShockwaveSystem / FireballSystem / DustSystem: the four Niagara references.
  - BlastMPC: the Material Parameter Collection to publish shock radius / intensity / origin into.
  - bApplyExplosionDamage + BaseThermalDamage + ThermalOuterRadiusFactor + BaseBlastDamage +
    ThermalDamageType + BlastDamageType: the damage section.
  A profile is reusable across many epicenters and scenes.

6.2 AExplosionEpicenter (the placeable actor)
  Holds a Profile reference and OWNS the two solver components (both created in C++ in the
  constructor -- the acoustic one is auto-created to dodge an editor crash; see Part 13). Fields:
  Profile, Solver, AcousticSolver, BlastDuration_s (one duration pushed to BOTH solvers = a single
  source of truth), bDetonateOnBeginPlay, SurfaceBurstHeightThreshold_m (default 1.5 m).
  - Detonate(): detects the burst geometry, then starts BOTH solvers synced to the same blast.
  - DetectBurstGeometry(): a downward ray (up to 5 m); if the height-of-burst is below the threshold
    it is a Surface burst (hemispherical), else FreeAir (spherical).
  bDetonateOnBeginPlay auto-fires on Play; otherwise a Blueprint key press calls Detonate.

6.3 UExplosionThermalDamageType / UExplosionBlastDamageType
  Two empty "damage type" classes. They carry no logic -- their only purpose is to let a damaged
  actor tell WHICH kind of damage it took (burn vs blast) and react differently.

6.4 ExplosionTypes.h (the shared vocabulary)
  - Enums: EExplosiveType {TNT, ANFO, C4, RDX, PETN, HMX, BlackPowder, Custom};
    EBlastGeometry {FreeAir, Surface}; EWaveTarget {Incident, Reflected};
    EChargeShape {Sphere, Cylinder, Plate, Shaped}; EBlastNegativePhaseModel {Cubic,
    ExtendedFriedlanderTeich} (this enum type is retained but currently UNUSED -- the waveform path and
    the profile selector that consumed it were removed).
  - Structs: FExplosiveProperties (the Custom RE factor); FChargeGeometry (Shape, LongestDimension_m,
    AspectRatio, AxisDirection).
  - Constants: an Atmosphere namespace (P0 = 101325 Pa, c0 = 343 m/s, gamma = 1.4, rho = 1.225
    kg/m^3) and a BlastInjury namespace (injury threshold 35 kPa, lethal 300 kPa).

(There is no longer any Chaos "field node" object -- the old per-tick Friedlander field was retired
and its node class deleted; see Part 13.)


================================================================================
PART 7 -- THE VOXEL SOUND LAYER: CONCEPTS (from scratch)
================================================================================

The analytical layer assumes open air. To get walls, corners, doorways, and echoes, we add a small
physics SIMULATION of the air itself, on a 3D grid. Here is the idea, built up from nothing.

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

7.8 VOXELIZATION (turning the 3D scene into solid/air cubes), done the FAST way
  Before simulating, we need to know, for each cube, "is there solid geometry here?" The naive way --
  one collision query per cube over the whole grid -- is far too slow (about 50 ms at 64k cubes, ~1 s
  at a million). Instead we do it BOUNDED: ONE broadphase query gathers all the colliders that
  overlap the grid, and then we only test cubes that fall inside one of those colliders' bounding
  boxes. The vast mostly-empty-air remainder is never tested. Same result, about 7x faster on a clean
  grid. A flat grid can only approximate slanted/curved walls as a stair-step ("staircasing"); thin
  walls need small cubes or they get holes.

7.9 THE HYBRID COUPLING (analytical wave -> grid), and making it DIRECTIONAL
  We do NOT re-derive the explosion inside the grid. Instead we INJECT the already-computed analytical
  Friedlander wave as a gentle "soft source" at the blast cube each step, and let the grid carry it
  onward through the geometry. "Soft" means additive/transparent -- it does not block reflections
  coming back through it (a hard overwrite would). This is the classic "analytical source + numerical
  propagation" hybrid.
  For a non-round charge we make the injected blob an ELLIPSOID (AddSoftSourceEllipsoid): a stretched
  (prolate) blob radiates broadside (a rod/cylinder), a flattened (oblate) blob radiates along the
  axis (a plate). The stretch comes from GetChargeSourceElongation, and the widths are arranged to
  preserve the injected energy. (A focused shaped-charge JET cannot be made by a symmetric ellipsoid,
  so in-grid it stays round for that shape; the jet still shows in the free-field throw -- Part 13.)

7.10 WHAT THE FIELD DRIVES -- geometry, not magnitude
  - THROW: as the wave passes each cube, the solver accumulates a small "momentum-flux" impulse there
    (proportional to pressure x air-velocity / c). Summed over the whole blast, this gives a per-cell
    impulse field whose DIRECTION is the way the wave actually travelled (bent around walls) and whose
    SIZE encodes how exposed that cube was. We then NORMALIZE it per radius into a 0..1 shielding
    factor, multiply by the ANALYTICAL NET throw magnitude (the push minus the capped suction -- the same
    net the out-of-grid Path B and the GC chunks use, so it scales correctly with charge and stays consistent
    across the grid boundary), and apply ONE impulse per body at the end of the blast. A body behind a wall gets a near-zero shielding
    factor (shielded); one in a corner gets a larger one (amplified). Why not the raw field size? The
    voxel solver is linear, so its absolute amplitude does not scale with charge the way the real
    blast does -- using it only for geometry (a 0..1 factor) sidesteps that entirely.
  - DAMAGE: we track the highest overpressure each actor experienced in the field, then apply
    overpressure damage from that peak. A shielded actor saw a lower peak, so it takes less damage.

7.11 OPTIONAL: WEAKLY-NONLINEAR SHOCK-ON-SHOCK
  Plain linear acoustics cannot make two overlapping shocks reinforce into a stronger "Mach stem."
  There is an opt-in term that makes the local stiffness depend (mildly, clamped for stability) on
  pressure, so overlapping strong waves steepen and amplify a little. It is OFF by default (the linear
  solver is the validated reference); it captures the TENDENCY, not the full magnitude (Part 13).

7.12 RUNNING IT IN REAL TIME (threads, or the GPU)
  The grid has thousands of cubes updated thousands of times over a half-second blast. To avoid
  freezing the game, the CPU simulation runs on a separate "worker thread" (a parallel line of
  execution). It periodically copies its pressure picture into a shared buffer (guarded by a lock so
  the two threads never clash); the game thread reads that copy to apply effects and draw debug. When
  the level ends, the game thread tells the worker to stop and waits for it before freeing memory.
  For much finer grids there is an OPTIONAL GPU backend (Part 8B) that runs the same simulation as
  compute shaders, streamed across frames so it never hitches.

7.13 MULTIPLE BLASTS SHARING ONE GRID
  If several charges go off close together in space and time, making a separate grid each would be
  wasteful and they would not interact. Instead the first blast registers itself as a "lead" with the
  lab subsystem; a later nearby blast (within a radius + time window) JOINS it, handing over its
  source. They then share ONE grid with MULTIPLE sources that add together (linear superposition), so
  their waves genuinely overlap and reflect through the same geometry. See Part 8C + Part 9.


================================================================================
PART 8 -- THE VOXEL SOUND LAYER: CODE, EVERY FUNCTION
================================================================================

8.1 FExplosionVoxelGrid  (Voxel/ExplosionVoxelGrid.h)
  Pure geometry/bookkeeping for the grid. No physics.
  - Init(Origin, CellSize_cm, Nx, Ny, Nz): set the grid corner, cube size, and cube counts (Nz=1
    makes a flat 2D slice for cheap testing).
  - NumCells() = Nx x Ny x Nz; IsValid().
  - Index(i,j,k) = i + Nx*(j + Ny*k): turn a 3D cube address into a single array index (i fastest,
    for cache-friendliness). IndexChecked returns INDEX_NONE if out of range. Deindex reverses it.
  - CellCenterToWorld(i,j,k): the world position (cm) of a cube's centre.
  - WorldToCell(worldPos, i,j,k): which cube a world point is in (false if outside the grid).
    WorldToCellClamped: same but clamped to the nearest valid cube.
  - WorldBounds(): the grid's full bounding box. AllocateScalar(array): make a zeroed value-per-cube
    array. At(field,i,j,k): read/write a cube's value.

8.2 FAcousticFDTDSolver  (Voxel/AcousticFDTDSolver.h)
  The sound-wave simulator on a grid. Holds the grid, the pressure array, three velocity arrays
  (one per axis, stored on cube faces), a "solid" mask, air density, sound speed, the computed time
  step dt, and the nonlinear/boundary settings. Two weights ImpulseDiffGain / ImpulseDragGain control
  how the diffraction and drag terms contribute to the per-cell impulse the driver integrates.
  - Init(grid, rho, c, courantSafety): allocate the field arrays + the solid mask; work out how many
    real dimensions there are (Nz=1 -> 2D); set dt from the CFL limit (Part 7.5).
  - StepVelocity(): update every face velocity from the pressure slope across it; a face touching a
    solid cube is forced to 0 (the rigid-wall rule).
  - StepPressure(): update every air cube's pressure from how much its velocities converge; solid
    cubes are skipped. If the nonlinear option is on, the stiffness gets a small clamped pressure-
    dependent bump (Part 7.11).
  - Step(): one StepVelocity then one StepPressure (the leapfrog), applying the Mur absorbing boundary
    afterwards if enabled.
  - AddPressure(i,j,k,dP): add to one cube. AddSoftSource(centre, sigmaCells, amplitude): add a round
    Gaussian "blob" of pressure (additive/transparent). AddSoftSourceEllipsoid(centre, sigmaParallel,
    sigmaPerp, axis, amplitude): a STRETCHED blob for a directional charge (Part 7.9).
  - SamplePressure(i,j,k): read a cube's pressure. MaxAbsPressure(): the biggest |pressure| (tests use
    it to detect a blow-up). CourantNumber(): the realized c*dt/dx (must stay under the CFL limit).
  - SetSolid(i,j,k,bool) / IsSolid(...): mark/query wall cubes.
  - SetAbsorbingBoundaries(bool): switch the outer edges between rigid (reflect) and Mur (absorb).
    ApplyMurABC(): overwrite the 1-cube boundary layer using Mur's formula so outgoing ripples leave.
  - SetNonlinear(bool, strength): enable/disable the weakly-nonlinear stiffness term.
  - AcousticEnergy(): total sound energy (pressure + motion). Conserved in a sealed rigid box; near
    zero after the wave leaves an absorbing box. Tests use it to prove reflection vs absorption.

8.3 VoxelizeScene  (Voxel/VoxelizeScene.h) -- the BOUNDED voxelizer (Part 7.8)
  - RasterizeSolidMask(grid, outSolid, predicate): for every cube, ask the supplied predicate "is
    this point solid?" and set the mask. Pure (the predicate is supplied), so a test can pass a fake
    box-shaped predicate.
  - IsWorldPointSolid(world, point, channel, halfExtent, params): does a small box at that point
    overlap static scene geometry? (a real engine collision query.)
  - VoxelizeSceneIntoMask(world, grid, outSolid, channel, ignoreActors): the real one -- ONE broadphase
    overlap gathers the in-grid colliders, then the per-cube test runs ONLY inside each collider's
    bounding box. This is what turns your bunker walls into solid cubes, fast.

8.4 BlastFDTDDriver  (Voxel/BlastFDTDDriver.h) -- stepping + injecting
  - AdvanceBlast(solver, sources, targetTime, probeCell, outProbe, outImpulse): step the solver
    forward to a target sim time, injecting ALL the given sources (each a Friedlander soft source)
    each step; optionally record a probe time-series and accumulate the per-cell momentum-flux impulse
    field. Deterministic and thread-free, so it is BOTH the test harness AND the per-slice routine the
    worker thread / GPU runner call. (A single-source convenience overload wraps one source.)
  - FBlastSource: one source = {Cell, ChargeMass_kgTNT, Geometry, Shape}. Multiple sources are how
    a multi-blast cluster shares one grid (Part 7.13).
  - FPreparedBlastSource + PrepareBlastSource(): precompute each source's Friedlander coefficients +
    directional widths ONCE, so the CPU worker and the GPU runner inject IDENTICAL waves (no drift).

8.5 FieldSampling  (Voxel/FieldSampling.h) -- reading the field
  - SamplePressureAt(grid, pressure, worldPos): the pressure at a world point (for damage/probe).
    Returns zero outside the grid.
  - AnalyzeReverberation(series, outDirectPeak, outDirectIdx, outSecondaryPeak, outSecondaryIdx):
    given a pressure-over-time recording, find the FIRST big peak (the direct wave) and the LARGEST
    later same-sign peak after the field settles (a wall reflection = the "secondary shock"). Used to
    prove echoes in confined spaces.
  - PressureToDebugColor(pressure, scale, bSigned): map a pressure to a debug colour (a diverging
    red/blue map for signed pressure, or a magnitude map for the peak-hold reach picture).
  (The old SampleFieldForce / -grad p force helper was removed -- the throw is now the integrated
  momentum-flux impulse described in Part 7.10, not a per-tick pressure-gradient force.)

8.6 UExplosionAcousticSolverComponent  (the voxel component on the epicenter)
  Ties it all together at runtime.
  - Editable settings, grouped:
      Grid:  GridExtent_m (half-size, m), CellSize_cm (cube size), MaxVoxelCells (CPU budget; coarsen
             if exceeded).
      Field: bReflectGround (rigid ground plane), bOpenBoundaries (Mur absorbing outer box).
      Run:   bEnableAcousticSolver (master switch), bRunOnBeginPlay (auto build + start),
             bDriveForces (apply the geometry-aware throw to in-grid bodies), bApplyFieldDamage (apply
             the geometry-aware damage).
      Debug: bDrawVoxelization (the solid wall surface), bDrawPressureField (a live signed slice),
             bDrawPressurePeakHold (the per-cell peak |p| "reach map").
      Probe: bRecordProbe + ProbeActor (drag a marker where you want to measure the echo).
      Advanced: BlastDuration_s (a fallback; the epicenter's duration overrides it).
    (There is NO AcousticForceGain knob anymore -- the magnitude comes from the analytical model. The
    GPU on/off switch + GPU budgets live in the project settings, not here; see Part 8C.)
  - BuildAndVoxelize(centre): build a cube grid centred on the owner, Init the solver, and
    VoxelizeSceneIntoMask the scene into the solid mask. Logs how many solid cubes were found.
  - StartSolverWorker(centre): read the charge + damage numbers from the epicenter's Profile, reset
    per-run state, register as a multi-blast "lead," and launch the field RUNNER -- either the CPU
    worker thread or (if the project setting is on) the GPU runner.
  - StopSolverWorker(): tell the runner to stop, wait for it, and free it (called in EndPlay --
    memory-safe shutdown).
  - TickComponent: advance the runner's "elapsed target" to the real blast time; fetch the latest
    pressure snapshot; from it accumulate each actor's peak overpressure (AccumulatePeakOverpressure),
    record the probe, and draw the debug slice. When the runner reports finished, apply the
    geometry-aware THROW (ApplyFieldImpulses) and DAMAGE (ApplyFieldDamage) ONCE, and report the probe.
  - ApplyFieldImpulses(): the geometry-aware throw (Part 7.10). For each in-grid simulating body
    (Geometry Collections excluded): take the per-cell impulse field's DIRECTION + a per-radius 0..1
    SHIELDING factor, multiply by the ANALYTICAL NET throw magnitude (the drag-inclusive push minus the
    capped incident suction -- same net as Path B / the GC chunks), and apply ONE AddImpulse. Done once at blast end.
  - AccumulatePeakOverpressure(): each tick, overlap the grid for damageable actors and remember the
    highest |p| each one experiences.
  - ApplyFieldDamage(): at blast end, for each tracked actor apply blast damage scaled by its peak |p|
    through the injury curve. Shielded actors took a lower peak -> less damage.
  - JoinCluster(pos, time, shape) + RebuildSharedGrid() + ComputeSharedGridBounds(): the multi-blast
    machinery -- absorb a joining blast's source and rebuild one shared grid spanning all of them.
  - IsActiveAndContains(worldPos): true if the runner is running and the point is inside the grid. The
    analytical solver calls this to DEFER in-grid bodies/actors to the geometry-aware path.
  - RecordProbeSample() / ReportProbe(): sample the pressure at the Probe Actor over the blast, then
    at the end run AnalyzeReverberation and log the direct + secondary peak.
  - DrawVoxelizationDebug() / DrawPressureSliceDebug(): the debug pictures (capped, one-frame).

8.7 FAcousticFDTDWorker + FAcousticGPURunner + IAcousticFieldRunner
  IAcousticFieldRunner is a small INTERFACE (SetElapsedTarget, FetchSnapshot, FetchImpulseField,
  FetchProbeHistory, FetchAvgStepMs, IsFinished, Stop) so the component does not care WHICH backend
  it is using.
  - FAcousticFDTDWorker (CPU): an FRunnable (a background thread). Its Run() loop advances the solver
    (via AdvanceBlast) up to the game thread's current elapsed target in small slices, publishing a
    copy of the pressure array under a lock after each slice, and sleeping when caught up. It only
    touches the pure C++ solver -- never engine objects -- which is what makes it thread-safe.
  - FAcousticGPURunner (GPU): NO thread; each tick it pumps a few steps of the GPU streaming job
    (Part 8B) and polls for completion. It serves the peak field for damage and a static peak reach
    map. Same interface, so the component code is identical.


================================================================================
PART 8B -- THE GPU SOUND SOLVER (the RealisticExplosionsGPU module)
================================================================================

This is the SAME finite-difference sound simulation as the CPU solver, rewritten to run on the
graphics card so it can handle MUCH finer grids. It is OPT-IN (a project setting) and proven to match
the CPU version bit-for-bit. It is a separate module with NO game objects -- pure rendering C++.

8B.1 WHY A SEPARATE MODULE, LOADED EARLY
  Compute shaders must be registered with the renderer before it starts, so this module loads at
  "PostConfigInit" (very early). Its StartupModule maps the plugin's Shaders/ folder to a virtual
  path (/Plugin/RealisticExplosions) so the engine can find and compile the .usf shader file. Build
  deps: Core + RenderCore + RHI + Projects (no UObject/Engine).

8B.2 THE 6 COMPUTE KERNELS  (Shaders/Private/AcousticFDTD.usf)
  Each kernel is a tiny program the GPU runs on every cube in parallel:
  1. MainVelocityCS -- update face velocities from the pressure slope (faces touching solid -> 0).
  2. MainPressureCS -- update cube pressure from velocity convergence (+ the optional nonlinear bump).
  3. MainSourceCS   -- inject the soft (optionally ellipsoidal/directional) Gaussian sources.
  4. MainMurCS      -- apply the Mur absorbing boundary on the outer faces.
  5. MainImpulseAccumCS -- accumulate the per-cell throw impulse (drag = quadratic p.v; diffraction =
                           the positive-pressure part along the flow), i.e. the UFC total loading.
  6. MainPeakProbeCS -- track each cube's peak |p| (for damage) and record the probe cube each step.

8B.3 THE C++ API  (Public/AcousticGPUSolver.h)
  - DispatchLeapfrogBlocking / DispatchBlastBlocking / DispatchBlastFull: run a whole blast in one go
    and read back the final pressure (and, for "Full," the peak field + impulse field + probe history).
    Blocking -- used offline / by the parity tests.
  - The STREAMING job (used in-game so it never hitches): BeginBlastJob() sets up persistent
    cross-frame GPU buffers; AdvanceBlastJob() steps it K steps per frame; PollBlastJob() / 
    JobIsResolved() check (non-blocking) whether the readback is ready; then accessors fetch the
    snapshot / peak / impulse / probe. A full 0.5 s blast is thousands of steps -- doing them a few
    per frame keeps the game smooth.

8B.4 PARITY (why we trust it)
  The Friedlander coefficients are computed once on the CPU and handed to the shaders (so both inject
  identical waves), and the kernels mirror the CPU solver's arithmetic. Console commands (RX.GPUParity,
  RX.GPUBlastParity, RX.GPUImpulseParity, RX.GPUStreamParity) run in PIE and compare the GPU output to
  the CPU output -- they match to floating-point tolerance. (These need a real GPU, so they are PIE
  commands, not headless tests.)


================================================================================
PART 8C -- THE TOOLING LAYER (settings, subsystem, inspector)
================================================================================

8C.1 UExplosionLabDeveloperSettings  (Project Settings -> Plugins -> "Real Explosion")
  Project-wide defaults and switches:
  - DefaultProfile: the profile to use if an epicenter has none.
  - MaxVoxelCellsCeiling: a hard cap on the CPU grid's cube count (coarsens the cube size to fit).
  - The acoustic LOD knobs: MaxConcurrentAcousticGrids (cap on how many voxel grids run at once -- new
    blasts beyond it fall back to analytical-only), AcousticLODNearDistance_m / AcousticLODFarDistance_m
    / AcousticLODMinFraction (a far-away blast gets a smaller cube budget).
  - The GPU switches: bUseGPUAcousticSolver (CPU worker vs GPU runner), GPUVoxelCellBudget,
    GPUMaxVoxelCellsCeiling, GPUChunkSteps (steps dispatched per frame).
  - The multi-blast knobs: AcousticClusterRadius_m + AcousticClusterWindow_s (how close in space/time
    two blasts must be to share a grid).
  - The nonlinear knobs: bNonlinearShockOnShock + NonlinearStrength (Part 7.11).
  - bMasterDebugEnable: one master gate for ALL debug drawing.

8C.2 UExplosionLabSubsystem  (a GameInstance subsystem -- one per running game)
  The central registry + helper:
  - Active-explosion registry: RegisterExplosion / UnregisterExplosion / GetActiveExplosions /
    GetActiveExplosionCount.
  - Multi-blast acoustic clustering: RegisterAcousticLead / UnregisterAcousticLead /
    FindJoinableLead(pos) (the most recent lead within the cluster radius+window, so a new blast can
    join it), IsPointInActiveAcousticGrid(pos) (so the analytical solver defers in-grid bodies),
    GetActiveAcousticGridCount.
  - Level of detail: ResolveAcousticLODForBlast(pos, budget) (and a pure static ResolveAcousticLOD)
    decide whether a new blast gets a voxel grid at all and how big a cube budget, from the
    concurrent-grid cap + distance to the camera.
  - Performance monitor: a rolling ring buffer of samples (PushPerfSample, GetLatest/AveragePerfSample,
    SetLatestVoxelStepMs) and a HUD formatter (FormatReadout, GetPerfReadout) reporting solver-tick ms,
    voxel-step ms, break count, and active-explosion count.
  - SetBlastTimeDilation: a global slow-mo helper (handy to watch a blast frame by frame).
  - Get(worldContext): a static helper to fetch the subsystem from anywhere.

8C.3 UExplosionProfileInspectorModel  (the runtime parameter inspector)
  Lets you tweak a profile's numbers live in PIE WITHOUT editing the saved asset:
  - BuildFromProfile(source): DUPLICATE the profile, then "reflection-walk" it (TFieldIterator over
    its UPROPERTYs) into a list of typed rows (each row: index, name, label, group, type, enum options,
    tooltip).
  - Typed get/set per row (GetRowReal/Int/Bool/EnumIndex/Vector + the Set... counterparts) -- safe
    no-ops on a type/index mismatch.
  - ApplyToEpicenter(target): point the epicenter at the edited DUPLICATE, so the NEXT detonation uses
    your edits. CreateForEpicenter(target): build + apply in one call.
  Because it edits a copy, the on-disk asset is never mutated. A Blueprint widget renders the rows.


================================================================================
PART 8D -- THE EDITOR MODULE (RealisticExplosionsEditor)
================================================================================

Editor-only conveniences. This module is type "Editor" and never ships in a packaged game. Build
deps: the runtime module + UnrealEd / PropertyEditor / Slate / SlateCore / InputCore.

  - ExplosionProfileDetails (an IDetailCustomization): adds a read-only "Derived" section to a
    profile's Details panel showing computed values (effective TNT mass, Brode fireball radius) so you
    can sanity-check a recipe without running it.
  - ExplosionProfileFactory (a UFactory): puts "Explosion Profile" in the content browser's Add menu,
    so you can create a profile asset like any built-in type.
  - ExplosionEpicenterVisualizer (an FComponentVisualizer): when you select an epicenter in the
    viewport, draws the charge-axis arrow (from the directional geometry) and an orange fireball-size
    ring, so the charge's shape/size is visible at edit time.
  - The module's StartupModule registers these (and is headless-safe: it skips the visualizer when the
    editor UI is not present).


================================================================================
PART 9 -- HOW THE TWO SOLVERS COOPERATE (no double-counting)
================================================================================

Both solvers can push objects, so they coordinate. The analytical solver's Path B (rigid-body
impulses) and its overpressure-damage pass SKIP any body/actor that is INSIDE an active voxel grid --
checked via the sibling acoustic component's IsActiveAndContains AND the subsystem's
IsPointInActiveAcousticGrid (which also covers OTHER blasts' shared grids). Inside a grid, the
geometry-aware acoustic solver is in charge (so a body behind a wall is correctly shielded). Outside
every grid, the free-field analytical path handles it. Geometry Collections are always handled by the
analytical break path (Path A2) and skipped by both rigid-body paths. This split is why shielding
actually shows instead of being overridden by a straight-line free-field push. When several blasts
cluster, they share ONE grid with multiple additive sources, so their waves genuinely overlap there.


================================================================================
PART 10 -- THE UNREAL ENGINE FEATURES WE USE, EXPLAINED
================================================================================

10.1 CHAOS GEOMETRY COLLECTIONS
  A Geometry Collection is a mesh that was pre-cut into chunks in the editor ("Fracture" tool). At
  runtime it sits intact until "broken."
  - CrumbleActiveClusters(): the engine call that shatters it into its chunks. We trigger it when the
    blast wave arrives (timed by ArrivalTime) and the overpressure is high enough.
  - Per-chunk launch: one tick AFTER the break we set each freed chunk's velocity outward (impulse /
    mass), made directional by the charge shape. (The one-tick delay is essential -- Part 13.)
  - OnChaosBreakEvent + SetNotifyBreaks(true): a callback the engine fires per chunk when it breaks;
    we use it to spawn debris particles.

10.2 CHAOS RIGID BODIES + IMPULSES
  - UPrimitiveComponent::AddImpulse / IsSimulatingPhysics: give a rigid body an instant velocity kick
    / check whether it is simulating. Path B uses two AddImpulse calls (outward then inward) per body.
  - We deliberately AVOID Field_ExternalClusterStrain (a Chaos field that silently does nothing on
    this engine build) and any per-tick force field -- see Part 13.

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
  - OverlapMultiByObjectType / OverlapMultiByChannel: find what geometry/bodies are in a region (Path
    B body discovery, the per-actor damage pass, and the broadphase gather for bounded voxelization).
  - UGameplayStatics::ApplyRadialDamageWithFalloff / ApplyDamage: deal HP damage to actors.

10.6 RENDERING / COMPUTE (the GPU module)
  - FGlobalShader + the Render Dependency Graph (RDG) + FComputeShaderUtils: declare and dispatch the
    6 compute kernels. FRHIGPUBufferReadback: read results back from the GPU without blocking. Shader
    source directory mapping: make .usf files compilable from the plugin folder.

10.7 THREADING (Core)
  - FRunnable + FRunnableThread::Create: run code on a background thread (the CPU FDTD worker).
  - FCriticalSection + FScopeLock: a lock so the worker and the game thread never touch the shared
    pressure snapshot at the same time. std::atomic<...>: lock-free single values (the elapsed-time
    target and the stop flag) shared between threads.

10.8 SETTINGS / SUBSYSTEMS / REFLECTION
  - UDeveloperSettings: the project-wide "Real Explosion" settings page.
  - UGameInstanceSubsystem: the long-lived lab subsystem (registry, perf, multi-blast, LOD).
  - TFieldIterator<FProperty> + DuplicateObject: the runtime inspector reflection-walks a duplicated
    profile into editable rows without touching the asset.

10.9 EDITOR EXTENSION (editor module)
  - IDetailCustomization (derived readouts), UFactory (the asset's Add-menu entry), FComponentVisualizer
    (the in-viewport charge arrow + fireball ring).

10.10 DEBUG DRAWING + DATA ASSETS + BLUEPRINT
  - DrawDebugSphere/Circle/Line/Box: throwaway shapes for visualizing the physics (shock sphere,
    ground circle, voxel surface, pressure slice, probe). UDataAsset (the profile): an editable
    data-only asset. Level Blueprint: the tiny visual script mapping the F key to Detonate().
  - Automation Test framework: the 87 headless checks.

10.11 BUILD / TEST TOOLCHAIN
  - Build.sh (terminal, editor closed) compiles the modules after any structural change; Live Coding
    can hot-reload function-body-only edits but NOT changes that add UCLASS/UPROPERTY/UFUNCTION or
    touch a Build.cs (those need a terminal build with the editor closed).
  - The headless test command runs all tests with no graphics and writes a pass/fail tally to a log.


================================================================================
PART 11 -- ONE DETONATION, END TO END
================================================================================

1. You place an AExplosionEpicenter, set its Profile to DA_TNT_1kg, and (optionally) build a room
   around it; the auto-attached AcousticSolver has already (on BeginPlay) sized a grid and voxelized
   the scene into solid/air cubes.
2. You press F. The Level Blueprint calls Epicenter.Detonate().
3. Detonate() ray-casts down to decide free-air vs surface, then:
   a. The analytical solver: computes W (real mass; surface = hemispherical curves), sets the shock front to the fireball
      radius, applies one-shot thermal + overpressure damage (skipping in-grid actors, directional),
      spawns the Niagara shell/dust/fireball, registers with the subsystem, and starts ticking.
   b. The acoustic solver: (re)reads the charge from the profile, resets its per-run state, joins a
      nearby cluster lead if one exists (else becomes a lead), and launches the field runner (CPU
      worker thread, or the GPU runner if the project setting is on), injecting the analytical wave --
      shaped into an ellipsoid for a directional charge -- at the centre cube.
4. Every frame, for ~0.5 s:
   - Analytical: advance SimTime, push the shock front outward (decelerating), publish MPC + Niagara
     parameters, break any reached Geometry Collections and (next tick) launch their chunks directionally,
     give plain rigid bodies OUTSIDE every voxel grid their outward (then later inward) impulse, draw debug.
   - Acoustic runner (in parallel / on the GPU): keep stepping the sound field up to the elapsed time,
     reflecting off the voxelized walls and channelling through openings, accumulating the per-cell
     throw-impulse field and each actor's peak overpressure; publish snapshots.
   - Acoustic game-thread tick: read the latest snapshot, track peak overpressure, record the probe,
     draw the pressure slice.
5. When the blast duration elapses: the analytical solver fades the Niagara systems and stops; the
   acoustic solver applies its geometry-aware THROW (one impulse per in-grid body = analytical
   magnitude x the field's direction x a 0..1 shielding factor) and geometry-aware DAMAGE (shielded
   actors take less), and logs the probe's direct + secondary (reverberation) peak. Ending PIE stops
   and joins the worker (or tears down the GPU job).


================================================================================
PART 12 -- HOW TO BUILD, RUN, AND VERIFY
================================================================================

  BUILD (after a code change, editor closed):
    /home/dragos/UnrealEngine/Engine/Build/BatchFiles/Linux/Build.sh LearningExplosionsEditor Linux
    Development -Project=".../LearningExplosions.uproject" -WaitMutex -FromMsBuild
  RUN THE 87 HEADLESS TESTS (no graphics):
    /home/dragos/UnrealEngine/Engine/Binaries/Linux/UnrealEditor ".../LearningExplosions.uproject"
    -ExecCmds="Automation RunTests RealisticExplosions;Quit" -unattended -nopause -nullrhi
    -abslog=/tmp/rx_tests.log
    (read the written log for the true tally -- piped stdout can drop the final test's line at Quit.)
  CHECK GPU PARITY (needs a real GPU; in PIE): run the console commands RX.GPUParity / RX.GPUBlastParity
    / RX.GPUImpulseParity / RX.GPUStreamParity and confirm the CPU/GPU difference is at float tolerance.
  TRY IT VISUALLY (PIE): open a level with an epicenter, press F (or enable Detonate On Begin Play),
    and watch the shell/fireball/dust, the thrown debris, and -- with the acoustic debug toggles on --
    the voxelized walls + the live pressure field.

  WHAT THE TESTS CHECK (a flavour): the math anchors match the published papers; the waveform is
  positive then negative at the right times; the chunk launch speed follows impulse/mass; the directional
  factor averages to 1; the FDTD propagates at the speed of sound; it stays stable under the CFL limit
  and blows up above it; a point source stays symmetric; waves reflect off rigid walls and are absorbed
  at open edges; the field matches the analytical wave in free space and decays as 1/r; a confined box
  produces a secondary (reflected) peak; a doorway lets the wave through; the bounded voxelizer makes
  the same mask as the brute-force one; the settings defaults and the perf ring behave.
  The tests live in four files by area: ExplosionMathTests (the formulas), ExplosionSolverTests (the
  analytical solver + profile), ExplosionVoxelTests (grid/FDTD/voxelization), ExplosionSettingsTests
  (settings + perf), sharing ExplosionTestsCommon.h (the test flags + includes).


================================================================================
PART 13 -- KNOWN LIMITATIONS AND HARD-WON LESSONS
================================================================================

  THINGS THAT WORK NOW (were once limitations):
  - MULTIPLE EXPLOSIONS PARTIALLY INTERACT. Near-simultaneous nearby blasts share ONE voxel grid with
    additive sources, so their waves overlap and reflect through the same geometry. (Far-apart or
    well-separated-in-time blasts are independent, which is correct.) An opt-in weakly-nonlinear term
    adds shock-on-shock amplification TENDENCY. What is still approximate: the shared MPC shows only
    the latest blast's material effect, and the full Mach-stem MAGNITUDE needs a shock-capturing scheme
    (the nonlinear term captures the tendency, not the full size).
  - DIRECTIONAL CHARGES ARE LIVE. Cylinder/plate/shaped charges throw, fragment, and damage
    directionally (energy-conserving), and the in-grid acoustic source is shaped to match -- except a
    focused SHAPED-charge jet cannot be made by a symmetric ellipsoidal source, so in-grid that shape
    stays round (the jet still shows in the free-field throw/damage + the GC throw).

  PERMANENT MODELLING LIMITS:
  - THE VOXEL SOLVER IS LINEAR-ACOUSTIC. It carries the wave at sound speed with 1/r spreading, so it
    reproduces SHAPE, arrival, shielding, reflection, and channelling -- but NOT the supersonic
    near-field amplitude (that stays the analytical model's job). This is exactly why the in-grid throw
    uses the field only for GEOMETRY (direction + a 0..1 factor) and takes its MAGNITUDE from the
    analytical model.
  - STAIRCASED WALLS. A cube grid approximates slanted/thin walls as stair-steps; walls thinner than a
    couple of cubes can leak. Fix: smaller cube size (Cell Size Cm), or thicker walls.
  - THE RUNTIME PROBE IS COARSE. It samples once per game frame -- the headless test proves
    reverberation at full FDTD resolution.

  HARD-WON LESSONS (what was tried and abandoned -- the full list is in the technical design's
  "Things tried that did not work" appendix):
  - PER-TICK FORCE THROW (the old "Path A": a Chaos Field_LinearForce from a Friedlander field node).
    A force integrates as force x dt, so at game frame rates it under-sampled the millisecond pressure
    spike -> frame-rate-dependent, net-inward "suck-in" (only looked right in slow motion). RETIRED;
    the field-node class was deleted. Throw is impulse-based everywhere now.
  - THE -GRAD P PER-TICK FIELD FORCE for in-grid bodies. The integral of -grad p over a passing linear
    pulse returns to ~0, so it produced no net throw. Replaced by the integrated momentum-flux impulse,
    and ultimately by the analytical-magnitude x voxel-geometry model. (Its helper SampleFieldForce was
    removed.)
  - USING THE VOXEL FIELD's MAGNITUDE as the throw, or per-path gains, or an AcousticForceGain knob.
    The voxel solver is linear so its amplitude does not scale with charge like a real blast -- the
    throw was right at one charge and wrong at another. FINAL FIX: the field supplies only geometry; the
    magnitude is analytical. (The AcousticForceGain knob then cancelled out and was removed.)
  - A CHUNK LAUNCH applied the SAME tick as the break does nothing (Chaos releases the chunks after the
    field step) -- apply it ONE tick later.
  - Field_ExternalClusterStrain silently does nothing here -- we break via CrumbleActiveClusters timed
    by arrival instead.
  - Niagara cannot read an MPC here -- drive it via User parameters.
  - PER-CHUNK on-screen debug text (~80 labels/break) crashed the editor -- use one aggregate draw.
  - ENGINE/DRIVER: on this machine the NVIDIA 595 open driver can crash the editor on certain Slate
    popups (the "Add Component" dropdown), which is why the acoustic component is auto-created in C++
    rather than added through the UI.


================================================================================
PART 14 -- GLOSSARY (quick reference)
================================================================================

  Actor            a placeable thing in the level.
  Component        a behaviour attached to an actor.
  Tick             the per-frame update call.
  PIE              Play In Editor (running the game inside the editor).
  Module           one compiled unit of C++ (this plugin has three: runtime, GPU, editor).
  Chaos            UE's physics + destruction system.
  Geometry Collection  a mesh pre-fractured into chunks.
  Niagara          UE's particle/VFX system.
  MPC              Material Parameter Collection (shared numbers materials can read).
  FDTD             Finite-Difference Time-Domain (grid-based wave simulation).
  Compute shader   a GPU program run on many data points at once (the GPU FDTD kernels).
  Voxel            a little cube of the simulation grid.
  Overpressure     pressure above normal atmospheric (the damaging quantity), Pa.
  Pso              peak side-on overpressure (the height of the wave's initial jump).
  Z                scaled distance, R / W^(1/3) -- the universal blast variable.
  Friedlander      the standard pressure-vs-time shape of a blast (spike then suction).
  Impulse          pressure integrated over time (Pa.s) -- the total push that throws objects.
  Diffraction load the squeeze of the wave wrapping an object (linear in pressure).
  Drag load        the blast-wind push (dynamic pressure, quadratic in pressure).
  Momentum flux    p x v / c -- what the voxel solver integrates to get the throw DIRECTION.
  Shielding factor a 0..1 number from the voxel field: 1 = fully exposed, 0 = fully behind a wall.
  CFL              the time-step speed limit for a stable grid simulation.
  Neumann / Mur    rigid-wall (reflect) / absorbing (open) grid boundary conditions.
  Charge shape factor  the directional multiplier (>1 in the strong direction, average 1).
  Shaped charge    a charge focused into a forward jet (the Munroe effect).
  Soft source      an additive, transparent way to inject a wave into the grid.
  Ellipsoidal source  a stretched/flattened soft source that radiates directionally.
  LOD              Level Of Detail (far/too-many blasts get a smaller or no voxel grid).
  VelocityGain     the single calibration knob converting blast pressure/impulse into engine velocity.

(For the exact equations, sources, and citation links, see RealisticExplosions_TECHNICAL_DESIGN.md
sections 3 and 11. For the engineer-facing architecture and decision records, see its sections 1-9.)
