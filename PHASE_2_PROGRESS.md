# RealisticExplosions -- Phase 2 Progress Handoff (Steps 1-5)

A self-contained record of everything done in the Phase 2 working session, written so a fresh
Claude chat on another device (with access to this repo) can continue without re-deriving context.
Pairs with PROJECT_HANDOFF.md (Phase 1) and PHASE_2_KICKOFF.md (Phase 2 kickoff). ASCII-only.

Status at time of writing: Phase 2 Steps 1-4 COMPLETE; Step 5 = C++ done (5a), editor authoring
in progress (5b). Automation tests 36/36 passing. Next up after 5b: Step 6.

---

## 0. How to use this doc

- Read sections 1 (gotchas) and 8 (current state) first.
- The other device HAS the code, so exact implementation can be read from the source files named
  below; the code snippets here capture intent + the wiring that matters.
- The full 12-step plan is embedded in section 9 (the canonical plan lives at
  ~/.claude/plans/i-m-resuming-work-on-swift-blum.md on the original machine, which does NOT
  travel with the repo -- hence it is reproduced here).

---

## 1. CRITICAL corrections / gotchas (read first)

1. ENGINE PATH (machine-specific). On the original machine the working UE 5.7.4 engine is at
   /home/dragos/Downloads/Linux_Unreal_Engine_5.7.4/  (NOT /home/dragos/UnrealEngine/, which only
   contains UnrealTrace/). The PROJECT_HANDOFF.md / PHASE_2_KICKOFF.md build commands use the wrong
   path. ON ANOTHER DEVICE the engine will be somewhere else -- substitute your own engine root in
   every Build.sh / GenerateProjectFiles.sh / UnrealEditor command. The .uproject EngineAssociation
   is "5.7".

2. NIAGARA dependency is now declared (Step 1): RealisticExplosions.uplugin has a Plugins array
   with { "Name": "Niagara", "Enabled": true }, and RealisticExplosions.Build.cs has "Niagara" in
   PublicDependencyModuleNames. This was REQUIRED -- the project did not previously reference
   Niagara at all.

3. ChaosNiagara is NOT used and was deliberately NOT added. Debris/VFX are spawned imperatively
   from C++ (UNiagaraFunctionLibrary::SpawnSystemAtLocation), which needs only the "Niagara"
   module. NiagaraCore is transitive. RenderCore/RHI/Projects are NOT needed (MPC + damage are in
   the Engine module, already a dependency). This corrects the kickoff doc's "expected adds" list.

4. CrumbleActiveClusters break events report |v| = 0. FChaosBreakEvent.Velocity is (0,0,0) at the
   instant a chunk is freed by CrumbleActiveClusters (Path B accelerates it on later ticks). So
   debris CANNOT inherit chunk velocity from the break payload; the dust drives its own motion.
   BreakEvent.Mass IS valid. If a future step needs ejecta direction, derive it geometrically
   (normalize(BreakEvent.Location - DetonationLocation)).

5. Build mode rule (unchanged from Phase 1): any new UCLASS/UPROPERTY/UFUNCTION/Build.cs/.uplugin
   change or new file -> CLOSE the editor and run terminal Build.sh (Live Coding crashes on these).
   Function-body-only edits are Live-Coding-safe. Every structural step this session used Build.sh.

6. Headless test log truncation: the "tee" of the -ExecCmds run gets cut off when the editor Quits.
   For the authoritative pass/fail tally, read the editor's own flushed log:
   <Project>/Saved/Logs/LearningExplosions.log  (grep 'Result={Success}' / 'Result={Fail').

---

## 2. What was accomplished (Steps 1-5)

| Step | Title | C++ status | Editor assets | Tests |
|---|---|---|---|---|
| 1 | Enable Niagara + dep | DONE (Build.cs + .uplugin) | (none) | 32 (baseline) |
| 2 | Niagara debris on chunk break | DONE | NS_Debris | +1 = 33 |
| 3 | Shockwave shell (integrated front) | DONE | NS_Shockwave | +1 = 34 |
| 4 | Brode fireball + dust mushroom | DONE | NS_Fireball, NS_DustMushroom, M_FireballEmissive | +1 = 35 |
| 5 | Material distortion via MPC | 5a DONE (C++) | 5b: MPC_BlastGlobals + M_ShockShell (in progress) | +1 = 36 |

All 32 Phase 1 tests remain green through every step. Each structural step was built with terminal
Build.sh (editor closed) and verified headless.

---

## 3. C++ changes in detail

All paths under Plugins/RealisticExplosions/Source/RealisticExplosions/.

### RealisticExplosions.Build.cs
- Added "Niagara" to PublicDependencyModuleNames (Step 1).

### RealisticExplosions.uplugin (plugin root)
- Added: "Plugins": [ { "Name": "Niagara", "Enabled": true } ]  (Step 1).

### Public/ExplosionProfile.h
- Forward decls added: class UNiagaraSystem;  class UMaterialParameterCollection;
- New UPROPERTYs, all under Category = "Visual Effects":
    TSoftObjectPtr<UNiagaraSystem> DebrisSystem;            // Step 2
    TSoftObjectPtr<UNiagaraSystem> ShockwaveSystem;         // Step 3
    TSoftObjectPtr<UNiagaraSystem> FireballSystem;          // Step 4
    TSoftObjectPtr<UNiagaraSystem> DustSystem;              // Step 4
    TObjectPtr<UMaterialParameterCollection> BlastMPC;      // Step 5 (hard ref)

### Public/ExplosionSolverComponent.h
- Forward decl added: class UNiagaraComponent;
- New state UPROPERTY (Solver State category, VisibleInstanceOnly, Transient):
    double ShockFrontRadius_m = 0.0;   // Step 3 -- integrated Rankine-Hugoniot front radius
- New private UPROPERTY(Transient):
    TObjectPtr<UNiagaraComponent> ActiveShockwave;          // Step 3 -- held shell component

### Private/ExplosionSolverComponent.cpp
Includes added: NiagaraFunctionLibrary.h, NiagaraComponent.h, NiagaraSystem.h (Step 2);
Materials/MaterialParameterCollection.h, Materials/MaterialParameterCollectionInstance.h (Step 5).

HandleGCBreakEvent (Step 2) -- replaced the UE_LOG body with a debris spawn (kept the gated
on-screen diagnostic):
    if (ActiveProfile && !ActiveProfile->DebrisSystem.IsNull())
    {
        if (UNiagaraSystem* DebrisFX = ActiveProfile->DebrisSystem.LoadSynchronous())
        {
            if (UNiagaraComponent* Burst = UNiagaraFunctionLibrary::SpawnSystemAtLocation(
                    this, DebrisFX, BreakEvent.Location))
            {
                Burst->SetVariableVec3(TEXT("DebrisVelocity"), BreakEvent.Velocity);   // cm/s (=0, see gotcha 4)
                Burst->SetVariableFloat(TEXT("ChunkMass"), static_cast<float>(BreakEvent.Mass));
            }
        }
    }

Detonate (Steps 3+4) -- after EffectiveCharge_kgTNT is computed and CrumbledGCs.Reset(), before
bActive = true:
    // Step 3: front starts at the Brode fireball surface; (re)spawn the held shockwave shell.
    ShockFrontRadius_m = UExplosionMathLibrary::FireballRadius(EffectiveCharge_kgTNT);
    if (ActiveShockwave) { ActiveShockwave->DestroyComponent(); ActiveShockwave = nullptr; }
    if (!ActiveProfile->ShockwaveSystem.IsNull()) {
        if (UNiagaraSystem* ShockFX = ActiveProfile->ShockwaveSystem.LoadSynchronous())
            ActiveShockwave = UNiagaraFunctionLibrary::SpawnSystemAtLocation(
                this, ShockFX, DetonationLocation, FRotator::ZeroRotator, FVector(1.0),
                /*bAutoDestroy=*/false, /*bAutoActivate=*/true);
    }
    // Step 4: one-shot fireball (Brode radius set ONCE) + rising dust column (fire-and-forget).
    const double FireballR_cm = UExplosionMathLibrary::FireballRadius(EffectiveCharge_kgTNT) * 100.0;
    if (!ActiveProfile->FireballSystem.IsNull()) {
        if (UNiagaraSystem* FireFX = ActiveProfile->FireballSystem.LoadSynchronous())
            if (UNiagaraComponent* Fireball = UNiagaraFunctionLibrary::SpawnSystemAtLocation(this, FireFX, DetonationLocation))
                Fireball->SetVariableFloat(TEXT("Radius_cm"), static_cast<float>(FireballR_cm));
    }
    if (!ActiveProfile->DustSystem.IsNull()) {
        if (UNiagaraSystem* DustFX = ActiveProfile->DustSystem.LoadSynchronous())
            UNiagaraFunctionLibrary::SpawnSystemAtLocation(this, DustFX, DetonationLocation);
    }

TickComponent (Steps 3+5) -- after SimTime_s += DeltaTime, the shock-front integration block:
    {
        const double Z_front   = UExplosionMathLibrary::ScaledDistance(ShockFrontRadius_m, EffectiveCharge_kgTNT);
        const double Pso_front = UExplosionMathLibrary::PeakOverpressure(Z_front);
        ShockFrontRadius_m += UExplosionMathLibrary::ShockVelocity(Pso_front) * DeltaTime;   // decelerates as Pso decays
        const double Intensity = FMath::Clamp(Pso_front / UE::RealisticExplosions::Atmosphere::P0_Pa, 0.0, 1.0);

        if (ActiveShockwave) {                                   // Step 3 -- drive the shell
            ActiveShockwave->SetVariableFloat(TEXT("Radius_cm"),  static_cast<float>(ShockFrontRadius_m * 100.0));
            ActiveShockwave->SetVariableFloat(TEXT("Intensity"), static_cast<float>(Intensity));
        }
        if (ActiveProfile->BlastMPC) {                           // Step 5 -- publish blast globals
            if (UWorld* World = GetWorld())
                if (UMaterialParameterCollectionInstance* MPCI = World->GetParameterCollectionInstance(ActiveProfile->BlastMPC)) {
                    MPCI->SetScalarParameterValue(TEXT("ShockRadius_cm"), static_cast<float>(ShockFrontRadius_m * 100.0));
                    MPCI->SetScalarParameterValue(TEXT("Intensity"),      static_cast<float>(Intensity));
                    MPCI->SetVectorParameterValue(TEXT("Origin_World"),   DetonationLocation);
                }
        }
    }
- End-of-blast block (SimTime_s >= MaxBlastDuration_s): added ActiveShockwave->Deactivate().

GetCurrentShockRadius_m (Step 3) -- body replaced (was the crude ShockVelocity(1e5)*SimTime):
    return bActive ? ShockFrontRadius_m : 0.0;   // debug sphere + shell share the real front

### Engine APIs used (verified against UE 5.7.4 source)
- UNiagaraFunctionLibrary::SpawnSystemAtLocation(WorldContext, System, Loc, Rot, Scale,
  bAutoDestroy, bAutoActivate, Pool, bPreCull) -> UNiagaraComponent*.
- UNiagaraComponent::SetVariableFloat(FName, float) / SetVariableVec3(FName, FVector). User-param
  names are passed WITHOUT the "User." prefix (the component's FNiagaraUserRedirectionParameterStore
  redirects the bare name).
- UWorld::GetParameterCollectionInstance(const UMaterialParameterCollection*) ->
  UMaterialParameterCollectionInstance*; then SetScalarParameterValue(FName,float) /
  SetVectorParameterValue(FName, const FVector&).

---

## 4. Content assets authored (Plugins/RealisticExplosions/Content/)

All Niagara systems live in RealisticExplosions Content/VFX/. The C++ reads them by soft/hard ref
from DA_TNT_1kg (Content/Profiles/DA_TNT_1kg). User-parameter names MUST match the C++ strings.

- NS_Debris (Step 2): User params DebrisVelocity (Vector), ChunkMass (float). One-shot dust burst:
  Spawn Burst, sprites, In-Cone velocity, gravity, short life, grey-tan low-alpha. NOTE: DebrisVelocity
  is fed 0 (gotcha 4), so motion comes from the In-Cone velocity, not the chunk velocity.
- NS_Shockwave (Step 3): User params Radius_cm (float), Intensity (float). Single mesh particle,
  Mesh = /Engine/BasicShapes/Sphere, Initialize Particle Mesh Scale Mode = Uniform, Uniform Mesh
  Scale = User.Radius_cm * 0.02 (engine sphere is 50 cm radius). Material -> M_ShockShell (Step 5b).
- NS_Fireball (Step 4): User param Radius_cm (float). Same mesh-sphere recipe as NS_Shockwave but
  Lifetime ~0.4-0.6 s and an emissive ORANGE material (M_FireballEmissive: Unlit, Blend Additive,
  Constant3Vector ~ (8,2.8,0.4) into Emissive Color). C++ sets Radius_cm once = FireballRadius*100.
- NS_DustMushroom (Step 4): duplicate of NS_Debris retuned to rise as a column -- In-Cone axis
  (0,0,1), moderate speed, narrow cone, low/negative gravity, Curl Noise, longer life, grow-over-life.
  No User params (fire-and-forget).
- M_FireballEmissive (Step 4): tiny custom Unlit/Additive emissive material (HDR orange).
  (NOTE: the engine material M_Emissive_Color exposes NO parameters, so a Material Instance of it
  is a dead end -- that is why a custom material was made.)

Step 5b (IN PROGRESS -- author these next):
- MPC_BlastGlobals (UMaterialParameterCollection): Scalars ShockRadius_cm, Intensity; Vector
  Origin_World. Assign to DA_TNT_1kg -> Visual Effects -> Blast MPC.
- M_ShockShell (Material): Blend Translucent, Shading Unlit, Two Sided, Refraction Method = Index
  Of Refraction. Graph: Fresnel(exp~5)=Rim; CollectionParameter(MPC_BlastGlobals, Intensity)=I;
  RimI=Rim*I; Refraction = 1 + RimI*0.3; Opacity = RimI*0.5. Assign to NS_Shockwave Mesh Renderer
  Override Materials. (Physically: refraction localized to the thin shock front, scaled by
  overpressure -- a Schlieren-like effect.)

DA_TNT_1kg assignments (set as each asset is authored): DebrisSystem=NS_Debris,
ShockwaveSystem=NS_Shockwave, FireballSystem=NS_Fireball, DustSystem=NS_DustMushroom,
BlastMPC=MPC_BlastGlobals. (Phase 1 calibration retained: VelocityGain=2.50, StrainGain=0.01.)

Smoke-test level: Content/Maps/L_TestPillar.umap (Floor + GC_TestPillar + AExplosionEpicenter,
F-key Level Blueprint calls Detonate). Has a GlobalPostProcessVolume.

---

## 5. Automation tests (32 -> 36)

In Private/Tests/ExplosionMathLibraryTests.cpp (IMPLEMENT_SIMPLE_AUTOMATION_TEST, RX_TEST_FLAGS =
constexpr EAutomationTestFlags). New tests added this session (all pure-math / headless-safe):
- FRX_Profile_DebrisSystemDefaultsUnset      (Step 2) -- DebrisSystem soft ref defaults null.
- FRX_ShockFront_DeceleratesWithDistance     (Step 3) -- Us(Pso(Z(R))) positive, strictly decreasing
                                                          with R, >= c0 weak-shock limit.
- FRX_Solver_FireballRadiusFromCharge        (Step 4) -- fireball cm = FireballRadius(W)*100 (28 cm
                                                          for 1 kg TNT free-air).
- FRX_Profile_BlastMPCDefaultsUnset          (Step 5) -- BlastMPC defaults null.

Headless run (substitute your engine path):
  <ENGINE>/Engine/Binaries/Linux/UnrealEditor \
    "<PROJECT>/LearningExplosions.uproject" \
    -ExecCmds="Automation RunTests RealisticExplosions;Quit" -unattended -nopause -nullrhi -log
Authoritative tally: grep Result={Success}/Result={Fail} in <PROJECT>/Saved/Logs/LearningExplosions.log.

---

## 6. Build / test / editor commands

Substitute <ENGINE> with your engine root and <PROJECT> with the .uproject path.
On the original machine: <ENGINE> = /home/dragos/Downloads/Linux_Unreal_Engine_5.7.4,
<PROJECT> = "/home/dragos/Documents/Unreal Projects/LearningExplosions".

Build (editor CLOSED, for any structural change):
  <ENGINE>/Engine/Build/BatchFiles/Linux/Build.sh \
    LearningExplosionsEditor Linux Development \
    -Project="<PROJECT>/LearningExplosions.uproject" -WaitMutex -FromMsBuild

Regenerate VS Code IntelliSense (after Build.cs/.uplugin dep changes, fixes "cannot open source
file" red squiggles -- IDE-only, the build itself is unaffected):
  <ENGINE>/Engine/Build/BatchFiles/Linux/GenerateProjectFiles.sh \
    -project="<PROJECT>/LearningExplosions.uproject" -game -VSCode
  (then Reload Window in VS Code).

Launch editor:
  <ENGINE>/Engine/Binaries/Linux/UnrealEditor "<PROJECT>/LearningExplosions.uproject"

---

## 7. Memory entries created this session

Stored at ~/.claude/projects/.../memory/ on the original machine (NOT in the repo). Reproduced for
the other device:
- project_engine_path_correction: engine is in ~/Downloads, not ~/UnrealEngine (machine-specific;
  see gotcha 1).
- project_crumble_break_zero_velocity: CrumbleActiveClusters break events report |v|=0;
  FChaosBreakEvent.Velocity unusable for direction; Mass is fine (see gotcha 4).
(Pre-existing Phase 1 memory referenced by the handoff docs -- field strain dispatch dead end,
Karlos R1 instability, user prefs -- did not travel to this machine; PROJECT_HANDOFF.md carries
the same content.)

---

## 8. Current state + immediate next actions

DONE: Steps 1-4 fully; Step 5a (C++) built + 36/36 tests green.

NEXT (Step 5b, editor authoring -- see section 4): author MPC_BlastGlobals (3 params) + assign to
DA_TNT_1kg.BlastMPC; author M_ShockShell refraction material + assign to the NS_Shockwave sphere.
Then PIE L_TestPillar (press F) and confirm: the expanding shockwave sphere refracts the background
at its rim (a thin shimmer sweeping outward, strongest early, fading as it expands).

THEN Step 6 (next coding step): per-chunk spatial Pso(R) falloff in Path B. Pure C++ body edit in
DispatchDirectImpulseToOverlaps -- replace the fixed 1.0e5 magnitude term with
Pso = PeakOverpressure(ScaledDistance(R, W)) per overlapping chunk, so near chunks are pushed
harder than far ones. + a monotonic-falloff test. See section 9/10.

Workflow reminders (user preferences): editor-first instructions; one step at a time with a
"works / doesn't work" confirmation before the next; cite papers; never add copyright comments
(never strip wizard ones); ASCII-only in docs; never recommend Ctrl+Alt+F1..F12 on Linux;
EAutomationTestFlags is enum class (use constexpr EAutomationTestFlags); do NOT retry field-system
cluster-strain dispatch (dead end -- use CrumbleActiveClusters + Path B AddForce).

---

## 9. Phase 2 master plan (12 steps)

Locked decisions: showcase scene = LONG FRACTURED WALL (Step 9; Modeling+Fracture, no Megascans);
per-cluster wave timing = discrete droppable late step (Step 10). Dependency delta for the whole
phase = exactly one module ("Niagara") + the .uplugin ref (Step 1); nothing else.

1.  Enable Niagara + add the single dep.                                  [DONE]
2.  Niagara debris on chunk break (wire HandleGCBreakEvent).              [DONE]
3.  Shockwave shell driven by the integrated Rankine-Hugoniot front.      [DONE]
4.  Brode fireball + rising dust mushroom column.                         [DONE]
5.  Material distortion via MPC (shell refraction, MPC-driven).           [5a DONE / 5b in progress]
6.  Per-chunk spatial Pso(R) falloff in Path B.                           [planned]
7.  Full Friedlander temporal waveform + cubic negative phase in Path B.  [planned]
8.  Thermal damage component + UExplosionThermalDamageType.               [planned]
9.  L_Showcase_Wall: long fractured wall (multi-GC scene).                [planned]
10. Per-cluster wave-arrival crumble timing (DISCRETE, DROPPABLE).        [planned]
11. Calibration against Rigby 2014.                                       [planned]
12. Kingery-Bulmash 1984 fix for the Karlos R1 reflected instability.     [planned]

Per-step fields (Delivers / Math wired / Niagara-Material-Render / Build.cs / editor-vs-C++-vs-test
/ pass criteria / parked) for ALL 12 are in the canonical plan file; sections 3-4 above already
capture the AS-BUILT detail for Steps 1-5. Section 10 details the remaining steps.

---

## 10. Execution details for remaining steps (6-12)

INVARIANT: all automation tests stay green at the end of every step (currently 36; new steps add
tests, none regress). Build.cs/.uplugin: NO further changes (MPC, ApplyRadialDamage, UDamageType
all live in the Engine module, already a dependency).

### Step 6 -- Per-chunk spatial Pso(R) in Path B
- Math: ScaledDistance(R_m, W) + PeakOverpressure(Z) (Kinney-Graham 1985), replacing the fixed
  1.0e5 term in DispatchDirectImpulseToOverlaps. Per overlap: R from the existing Delta, Z =
  ScaledDistance, Pso = PeakOverpressure(Z); Magnitude = Pso * VelocityGain * Falloff.
- C++: function-body-only edit in DispatchDirectImpulseToOverlaps (no header change). Test:
  FRX_PathB_PsoFalloffMonotonic (per-chunk magnitude decreases with R, fixed W,t). Build: terminal
  Build.sh (to land code + new test together).
- Pass: near chunks fly markedly faster than far chunks (visible spatial gradient).
- Parked: temporal waveform (Step 7), per-cluster crumble timing (Step 10).

### Step 7 -- Full Friedlander temporal waveform + cubic negative phase in Path B
- Math: ArrivalTime(R,Pso) (per-chunk Ta), PositiveDuration(Z,W), DecayCoefficient(Z) (Karlos 2016;
  DecayCoefficientFromImpulse as the numerically stable small-Z fallback), FriedlanderPressure for
  the positive lobe; PeakUnderpressure(Z), NegativeDuration(Z,W), NegativePhasePressureCubic
  (Granstrom/Rigby 2014 Eq.12) for the suction lobe; gated by EBlastNegativePhaseModel (Cubic
  default; ExtendedFriedlanderTeich alt). Replace the linear (1 - SimTime/MaxBlastDuration) falloff
  with the signed waveform value.
- Test: FRX_PathB_WaveformSignChangesAcrossPhases + FRX_Solver_NegativePhaseModelSelectable.
- Pass: chunks accelerate on the front, then get tugged back during the negative phase; switching
  the model changes the suction profile.

### Step 8 -- Thermal damage component + UExplosionThermalDamageType
- New files: UExplosionThermalDamageType (UDamageType subclass) + UThermalDamageComponent
  (UActorComponent) -- or fold the call into the solver. In Detonate, call
  UGameplayStatics::ApplyRadialDamageWithFalloff with inner = FireballRadius*100 cm, outer =
  inner*factor. May also push a "scorch" scalar to MPC_BlastGlobals for a decal/material darkening
  (reuses the Step 5 MPC channel).
- Tests: FRX_Thermal_InnerRadiusFromFireball, FRX_Thermal_FalloffMonotonic.
- Pass: a damageable test actor inside the fireball logs full damage; in the falloff band, partial;
  outside, none.

### Step 9 -- L_Showcase_Wall (long fractured wall, multi-GC)
- Editor authoring: new level; long box mesh (~6 x 0.4 x 2.5 m) -> Modeling Mode -> Fracture
  (Uniform Voronoi ~120-160 sites); bottom row Initial Dynamic State = Anchored (NOT Kinematic);
  GC Damage Threshold low/permissive; AExplosionEpicenter near ONE END with a DA_* profile
  referencing all four Niagara systems + MPC; F-key Level Blueprint (reuse L_TestPillar pattern);
  PPV with M_BlastDistortion if the post-process alt is ever used.
- Pass: detonation at one end produces all VFX; near chunks fly hardest; wall collapses
  (whole-GC timed until Step 10 makes it progressive).

### Step 10 -- Per-cluster wave-arrival crumble timing (DISCRETE, DROPPABLE)
- C++ (HIGH RISK): in DispatchStrainField, replace the single whole-GC CrumbleActiveClusters at Ta
  with per-cluster release timed by ArrivalTime(R_chunk). Use ONLY direct Chaos APIs reachable from
  UGeometryCollectionComponent. DO NOT use field-system strain dispatch (documented dead end).
- IF THE CHAOS API FIGHTS US: drop this step (revert to whole-GC), document the second dead end in
  memory, proceed to Step 11. No earlier deliverable depends on it.
- Test: FRX_PerCluster_ArrivalOrderingMonotonic. Pass: collapse sweeps end-to-end over visible ms.

### Step 11 -- Calibration against Rigby 2014
- Tune DA_TNT_1kg VelocityGain (and the Step 6 unit re-taring) to a Rigby 2014 arena data point
  within a stated tolerance; record the procedure. Test: FRX_Calibration_RigbyImpulseAnchor
  (per-chunk impulse over [Ta, Ta+T+] matches PositiveImpulse + a Rigby reference).

### Step 12 -- Kingery-Bulmash 1984 fix (Karlos R1 reflected instability)
- Embed Kingery-Bulmash 1984 log-log polynomial fits in ExplosionMathLibrary.cpp; switch/guard the
  near-field reflected/overpressure branch where Karlos R1 underflows; keep Karlos for the
  well-conditioned regions; keep DecayCoefficientFromImpulse as the stable cross-check.
- Tests: FRX_KingeryBulmash_Anchors (vs published KB / UFC 3-340-02 values); convert
  FRX_Karlos_Boundary_SphericalReflected from an AddInfo marker to a hard assertion.
- Refs: Kingery & Bulmash 1984 (ARBRL-TR-02555); Swisdak 1994; UFC 3-340-02 (2008); Karlos 2016.

---

## 11. Source paper references (locked thesis-citation chain)

- Kinney & Graham (1985), Explosive Shocks in Air, 2nd ed. -- peak overpressure Pso(Z).
- Karlos, Solomos & Larcher (2016), IJPS 7(3):409-429 -- decay coefficient b(Z), Friedlander form.
- Rigby, Tyas, Bennett, Clarke, Fay (2014), IJPS 5(1):1-19 -- negative phase, extended Friedlander,
  arena calibration dataset.
- Anderson (2003), Modern Compressible Flow, 3rd ed., Ch.7 -- Rankine-Hugoniot shock velocity.
- Brode (1959), Phys. of Fluids 2(2):217 -- fireball radius Rf ~ 0.28 * W^(1/3) m.
- UFC 3-340-02 (DoD 2008) -- surface-burst 1.8x Mach reflection factor; KB cross-check.
- Kingery & Bulmash (1984), ARBRL-TR-02555 + Swisdak (1994) -- KB airblast polynomials (Step 12).

---

## 12. To resume on another device

1. Pull the repo (the four Niagara assets + MPC + materials live in
   Plugins/RealisticExplosions/Content/VFX/ and the profile in Content/Profiles/DA_TNT_1kg).
2. Substitute YOUR engine root in all commands (gotcha 1). Confirm Niagara is enabled.
3. Build (editor closed) with Build.sh, run the headless tests -> expect 36/0.
4. Finish Step 5b (author MPC_BlastGlobals + M_ShockShell per section 4), PIE-verify the rim
   refraction, then continue at Step 6 (section 10) one step at a time.
