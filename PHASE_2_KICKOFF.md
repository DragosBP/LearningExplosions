# RealisticExplosions -- Phase 2 Kickoff

> Phase 1 closed 2026-06-05. This doc is the compressed context for starting Phase 2 in a fresh conversation.

---

## Project identity

- **Plugin:** `RealisticExplosions` (UE 5.7, plural -- wizard-generated name; the working name "RealExplosion" in older notes is the same project).
- **Host project:** [`LearningExplosions`](.) at `/home/dragos/Documents/Unreal Projects/LearningExplosions/`.
- **Engine:** UE 5.7 source build at `/home/dragos/UnrealEngine/`.
- **OS:** Linux (Ubuntu-flavoured, kernel 6.17). NOT Windows.
- **Thesis-grade target:** accuracy + validation > visual spectacle. Hybrid analytical (Kinney-Graham + Friedlander + Karlos + Rigby + Anderson) plus voxel acoustic solver (Phase 3).
- **Master plan file:** `/home/dragos/.claude/plans/ok-right-now-start-robust-sparrow.md` (only Phase 1 steps written; Phase 2 plan TBD).

## Phase 1 deliverables (DONE)

| Step | Output |
|---|---|
| 1 | `RealisticExplosions.uplugin` + module skeleton, plugin enabled in `.uproject` |
| 2 | [`Public/ExplosionTypes.h`](Plugins/RealisticExplosions/Source/RealisticExplosions/Public/ExplosionTypes.h) + [`ExplosionMathLibrary.h/.cpp`](Plugins/RealisticExplosions/Source/RealisticExplosions/Public/ExplosionMathLibrary.h) -- 19 BlueprintPure functions, double precision |
| 3 | [`Private/Tests/ExplosionMathLibraryTests.cpp`](Plugins/RealisticExplosions/Source/RealisticExplosions/Private/Tests/ExplosionMathLibraryTests.cpp) -- 32 automation tests, all passing |
| 4 | [`UExplosionProfile`](Plugins/RealisticExplosions/Source/RealisticExplosions/Public/ExplosionProfile.h) UDataAsset + [`DA_TNT_1kg.uasset`](Plugins/RealisticExplosions/Content/Profiles/DA_TNT_1kg.uasset) (calibrated `VelocityGain = 2.50`) |
| 5 | [`AExplosionEpicenter`](Plugins/RealisticExplosions/Source/RealisticExplosions/Public/ExplosionEpicenter.h) + [`UExplosionSolverComponent`](Plugins/RealisticExplosions/Source/RealisticExplosions/Public/ExplosionSolverComponent.h) inheriting `UFieldSystemComponent` (lazy `NewObject`, no per-tick UObject churn) |
| 6 | [`UBlastFieldNode_Friedlander`](Plugins/RealisticExplosions/Source/RealisticExplosions/Public/Field/BlastFieldNode_Friedlander.h) + file-private `FBlastFieldGraph_Friedlander : FFieldNode<FVector>` |
| 7 | [`UBlastFieldNode_Strain`](Plugins/RealisticExplosions/Source/RealisticExplosions/Public/Field/BlastFieldNode_Strain.h) (DEAD CODE -- kept for thesis traceability) + GC break-event subscription via `SetNotifyBreaks` + `OnChaosBreakEvent.AddDynamic(HandleGCBreakEvent)` |
| 8 | `GC_TestPillar.uasset` (80 Voronoi chunks, bottom row Anchored, DamageThreshold [100, 100, 100, 100]), `L_TestPillar.umap` (Floor + pillar + epicenter + F-key Level Blueprint), wave-arrival-timed crumble producing visible progressive collapse |

**Automation test status:** 32/32 pass. Karlos R1 Reflected coefficient regression noted via `AddInfo` (numerical instability in the paper's 5-decimal precision; workaround = `DecayCoefficientFromImpulse`; real fix deferred to Phase 2 Kingery-Bulmash).

## The 3-path architecture (what actually moves chunks)

Each tick during the active blast, [`UExplosionSolverComponent::TickComponent`](Plugins/RealisticExplosions/Source/RealisticExplosions/Private/ExplosionSolverComponent.cpp) calls:

1. **Path A -- `DispatchFriedlanderField()`**: builds a transient `FFieldSystemCommand(Field_LinearForce, FBlastFieldGraph_Friedlander)` and calls inherited `DispatchFieldCommand(Command, IsTransient=true)`. Per-particle Pso(R, t) Kinney-Graham + Karlos b(Z) + Friedlander waveform computed correctly. **Silently no-ops on Linux Chaos 5.7** -- field evaluation reaches our function (81 samples confirmed in Step 8c diagnostic) but the downstream consumer's `CastToClustered()` / `SetExternalStrain` chain fails to break or push particles. Kept as the canonical UE pattern + analytical traceability for the thesis.

2. **Path A2 -- `DispatchStrainField()`**: iterates `SubscribedGCs`, computes `Z`, `Pso(Z)`, `Ta(R, Pso)` per GC, and calls `GC->CrumbleActiveClusters()` exactly once when `SimTime >= Ta`. Tracked via `CrumbledGCs` set (reset at each `Detonate()`). **This is the break trigger.** Granularity is whole-GC, not per-chunk -- Phase 2 refinement should subscribe per-cluster for wave-pass timing across long structures.

3. **Path B -- `DispatchDirectImpulseToOverlaps()`**: `World->OverlapMultiByObjectType` (10 m sphere, all common object types), then `Prim->AddForce` on each `IsSimulatingPhysics()=true` overlap. Magnitude = `EffectiveCharge_kgTNT * 1e5 * VelocityGain * (1 - SimTime/MaxBlastDuration)`. **This is what visibly moves chunks** -- after Path A2 frees them from the GC, Path B's next overlap query catches them as rigid bodies. **Phase 1 simplification: 1e5 Pa fixed magnitude + linear decay** instead of per-chunk Pso(R, t) + Friedlander. `VelocityGain = 2.50` calibrates for visual.

**`OnChaosBreakEvent` -> `HandleGCBreakEvent`** -- fires per chunk when `CrumbleActiveClusters` separates it. Currently `UE_LOG` only; Phase 2 wires `SpawnSystemAtLocation(NiagaraDebris, BreakEvent.Location)`.

## What's already wired vs. library-only

| Math library function | Wired? | Used where |
|---|---|---|
| `TNTEquivalentMass`, `GroundReflectedMass` | yes | `Detonate()` for `EffectiveCharge_kgTNT` |
| `ScaledDistance`, `PeakOverpressure`, `ArrivalTime`, `ShockVelocity` | yes | `DispatchStrainField` per tick for wave-timing |
| `PositiveDuration`, `DecayCoefficient`, `FriedlanderPressure` | computed in Path A's Evaluate -- Path A is silent on this build | inside `FBlastFieldGraph_Friedlander::Evaluate` |
| `NegativePhasePressureCubic`, `ExtendedFriedlanderTeich` | **NOT WIRED** | library-only |
| `PeakUnderpressure`, `NegativeImpulse`, `NegativeDuration` (Rigby) | **NOT WIRED** | library-only |
| `PositiveImpulse`, `DecayCoefficientFromImpulse` | NOT in dispatch (used in tests) | library-only |
| `FireballRadius` (Brode) | **NOT WIRED** | Phase 2 Niagara fireball scale |
| `GetChargeShapeFactor` | stub returning 1.0 | Phase 4/5 directional charges |

## User preferences (CRITICAL -- apply every response)

- **Linux Ubuntu, UE 5.7 source build.** Never recommend Windows-only tools. Never recommend `Ctrl+Alt+F1..F12` (kernel TTY switch on Linux). Use editor GUI buttons or terminal `Build.sh`.
- **Thesis-grade target.** Cite papers; preserve analytical traceability; don't suggest "good enough" shortcuts that compromise math validity.
- **Step-by-step review.** Wait for confirmation after each step before proceeding. Explain WHY for non-obvious choices.
- **Editor-first instructions.** When both editor UI and a code path exist, instruct via editor UI first.
- **No new copyright comments** in generated/edited files. But **never strip wizard-generated copyright headers** -- leave them as-is.
- **`EAutomationTestFlags` is `enum class`** in 5.7 -- use `constexpr EAutomationTestFlags`, never `constexpr int32`.
- **Live Coding crashes** on new UCLASS / UPROPERTY / UFUNCTION / Build.cs changes. For those, recommend closing the editor and running terminal `Build.sh`. Body-only edits are Live-Coding-safe.
- **ASCII-only in plan / handoff files** -- the rendering pipeline mangles em-dashes / curly quotes / mojibake (visible as `â` characters in MEMORY.md).
- **Incremental per-phase Build.cs deps**: add modules only when the C++ that needs them is being written. Don't dump forward-looking deps upfront.

## Build / test commands

**Terminal build** (preferred for any structural change):

```bash
/home/dragos/UnrealEngine/Engine/Build/BatchFiles/Linux/Build.sh \
  LearningExplosionsEditor Linux Development \
  -Project="/home/dragos/Documents/Unreal Projects/LearningExplosions/LearningExplosions.uproject" \
  -WaitMutex -FromMsBuild
```

**Regenerate IDE files** (after Build.cs changes):

```bash
/home/dragos/UnrealEngine/Engine/Build/BatchFiles/Linux/GenerateProjectFiles.sh \
  -project="/home/dragos/Documents/Unreal Projects/LearningExplosions/LearningExplosions.uproject" \
  -game -engine
```

**Launch editor:**

```bash
/home/dragos/UnrealEngine/Engine/Binaries/Linux/UnrealEditor \
  "/home/dragos/Documents/Unreal Projects/LearningExplosions/LearningExplosions.uproject"
```

**Headless automation tests:**

```bash
/home/dragos/UnrealEngine/Engine/Binaries/Linux/UnrealEditor \
  "/home/dragos/Documents/Unreal Projects/LearningExplosions/LearningExplosions.uproject" \
  -ExecCmds="Automation RunTests RealisticExplosions;Quit" \
  -unattended -nopause -nullrhi -log
```

## Memory entries (already saved; preserved across conversations)

- `user_profile.md` -- Linux UE 5.7 dev, thesis-grade, step-by-step
- `project_realexplosion.md` -- 5-phase rollout, current Phase 2
- `project_karlos_r1_reflected_instability.md` -- numerical instability + workaround
- **`project_field_strain_dispatch_dead_end.md`** -- UE 5.7 Linux Chaos `Field_ExternalClusterStrain` dispatch silently no-ops; use `CrumbleActiveClusters` instead. **CRITICAL FOR PHASE 2.**
- `feedback_no_copyright_comments.md`
- `feedback_editor_first_instructions.md`
- `feedback_linux_ue_shortcuts.md`
- `feedback_ue57_automation_flags.md`
- `feedback_live_coding_limitations.md`

## Build.cs deps (current state)

Public: `Core, PhysicsCore, Chaos, ChaosCore, ChaosSolverEngine, FieldSystemEngine, GeometryCollectionEngine`
Private: `CoreUObject, Engine, Slate, SlateCore`

**Expected Phase 2 adds:** `Niagara, NiagaraCore, ChaosNiagara, RenderCore, RHI, Projects`.

## Phase 2 scope (high-level, from the master plan -- exact step list TBD)

- **Niagara shockwave system** -- visible spherical pressure shell expanding at `ShockVelocity(Pso)`.
- **Brode fireball** -- mesh / Niagara emitter sized by `FireballRadius(W_TNT_kg)`.
- **Dust mushroom column** -- vertical-rise Niagara emitter post-fireball.
- **Material shockwave distortion** -- post-process / world-position-offset driven by Pso(R, t).
- **Niagara debris on `OnChaosBreakEvent`** -- `HandleGCBreakEvent` body becomes `SpawnSystemAtLocation` parameterized by `BreakEvent.Location` / `Velocity` / `Mass`.
- **Per-chunk Pso(R) in Path B** -- upgrade the coarse magnitude formula to use `PeakOverpressure(Z(R))` per chunk so distance matters. ~10 lines.
- **Friedlander temporal waveform in Path B** -- replace `(1 - t/MaxBlastDuration)` linear with `(1 - tau) * exp(-b * tau)`.
- **Per-chunk wave-arrival timing for crumble** -- subscribe individual cluster handles; crumble per-cluster as the wave reaches each. Lets a long wall disintegrate left-to-right.
- **Cubic negative phase wiring** -- pull `PeakUnderpressure` + `NegativeDuration` into Path B's force computation for the suction phase. Default model: `EBlastNegativePhaseModel::Cubic`.
- **Thermal damage** -- `ApplyRadialDamage` from heat (fireball radius), separate from blast force.
- **Bridge or bunker scene** -- one Phase 2 showcase scene with multiple GCs to test per-chunk timing.
- **Calibration against Rigby 2014** -- replace the visual-only `VelocityGain = 2.50` with a value derived from arena-trial throw distances.

## Known gotchas (apply throughout Phase 2)

- Field-system dispatch routes (`DispatchFieldCommand`, `ApplyPhysicsField`, `ApplyExternalStrain`) all fail silently for cluster strain on Linux Chaos 5.7. **Do not retry these** -- direct-API path is the working pattern.
- `OnChaosBreakEvent` DOES fire for `CrumbleActiveClusters`-driven breaks (verified). Niagara debris hook can rely on it.
- `UFieldSystemComponent` defaults: `bIsChaosField = true` is inherited correctly (verified by reading Details panel during Step 8c).
- Adding any new `UPROPERTY` -> close editor + terminal `Build.sh`. Body edits inside existing functions -> Live Coding works.
- GC `Damage Threshold` is a `TArray<float>` -- one per cluster level. Index [0] is the root cluster; default values in 5.7 are large (500000+) and BLOCK strain-driven breaks. Set to 100 (or whatever calibrates) per level.
- Karlos b(Z) Region 1 Reflected coefficients diverge at small Z due to 5-decimal precision. Use `DecayCoefficientFromImpulse(Pso, T+, i+)` as the numerically-stable fallback.

## File inventory (compact)

```
Plugins/RealisticExplosions/
  Content/
    Profiles/DA_TNT_1kg.uasset           # VG=2.50 calibrated
    Meshes/GC_TestPillar.uasset          # 80 Voronoi, anchored bottom row
  Source/RealisticExplosions/
    RealisticExplosions.Build.cs         # deps listed above
    Public/
      ExplosionTypes.h                   # enums + Atmosphere namespace
      ExplosionMathLibrary.h             # 19 funcs
      ExplosionProfile.h                 # UDataAsset
      ExplosionEpicenter.h               # AActor
      ExplosionSolverComponent.h         # UFieldSystemComponent subclass
      Field/
        BlastFieldNode_Friedlander.h
        BlastFieldNode_Strain.h          # DEAD CODE (kept)
    Private/
      ExplosionMathLibrary.cpp           # impls + 8 Karlos coeff arrays
      ExplosionProfile.cpp
      ExplosionEpicenter.cpp
      ExplosionSolverComponent.cpp       # 3 paths + subscribe + handler
      Field/
        BlastFieldNode_Friedlander.cpp
        BlastFieldNode_Strain.cpp        # DEAD CODE (kept)
      Tests/
        ExplosionMathLibraryTests.cpp    # 32 tests

Content/Maps/L_TestPillar.umap           # smoke test level
PROJECT_HANDOFF.md                       # earlier mid-step handoff (Step 8a)
PHASE_2_KICKOFF.md                       # this file
```

## Calibrated values

- `DA_TNT_1kg.VelocityGain = 2.50` (visual-calibrated against L_TestPillar; NOT Rigby-derived)
- `DA_TNT_1kg.StrainGain = 0.01` (unused -- strain path is dead code)
- `GC_TestPillar.DamageThreshold = [100, 100, 100, 100]` (low -- never actually crossed since strain dispatch is dead; kept low to be permissive if API changes)
- `UExplosionSolverComponent.MaxBlastDuration_s = 0.5`
- `AExplosionEpicenter.SurfaceBurstHeightThreshold_m = 1.5`

---

## How to resume on the next conversation

Paste the **kickoff prompt** (below in the chat) into a new conversation. The assistant will:
1. Read this file + the memory entries.
2. Propose a Phase 2 step-by-step plan with paper citations.
3. Wait for your approval.
4. Execute Step 1 of Phase 2, then stop for review.
5. Repeat until Phase 2 is closed.
