# Project sendoff — continuing on a different device

A self-contained handoff for picking this project up on another machine (or with a fresh Claude session).
Read this first, then the authoritative design docs and the per-task run-books linked below.

**Project:** `RealisticExplosions` — a UE 5.7 plugin for real-time, physically-motivated explosion
simulation, built as a **UPB diploma thesis** deliverable (Romanian, LaTeX `report` template).
**Positioning (the thesis statement):** a *middle ground* between real-time performance and physical
realism — vs tools that are either offline-realistic (Houdini, ANSYS Autodyn, LS-DYNA, blastFoam) or
real-time-but-shallow (engine-native radial impulse + canned VFX).

---

## 1. Where things stand (2026-06-27)

| Area | State |
|---|---|
| **Plugin C++** | **Near feature-complete.** Phases 1–5 done: analytical free-field (Kinney-Graham / modified Friedlander / Karlos b(Z) / Rigby neg-phase) + voxel-acoustic FDTD hybrid (CPU worker + opt-in GPU compute solver) + directional charge shapes + multi-blast shared grid + tooling (dev settings / lab subsystem / runtime inspector / perf monitor) + editor module. **82 headless tests.** |
| **Remaining plugin work** | EDITOR-ONLY: Phase 6 (VFX & presentation) + Phase 7 (showcase/comparison levels). Not started; not blocking the thesis. |
| **Evaluation harness (Ch.6)** | **DATA FULLY COMPLETE.** Accuracy (Linux, headless) + performance (Windows, DX12) + GPU↔CPU parity (14 cases pass) + 16 qualitative screenshots + densified reference datasets + bib. `python3 Evaluation/scripts/run_all.py` regenerates every graph, nothing skipped. |
| **Thesis writing** | **In progress — current focus.** Ch.3 (Studiu de Piață) largely drafted; Ch.6 (Evaluare) data ready to write up. Conclusion drafted. Intro written last by convention. The LaTeX source is **NOT in this repo** (lives on the other device / Overleaf). |

Authoritative current-state docs (in repo root, prefer these over old plan/roadmap files):
- [RealisticExplosions_TECHNICAL_DESIGN.md](RealisticExplosions_TECHNICAL_DESIGN.md)
- [RealisticExplosions_EXPLAINED.md](RealisticExplosions_EXPLAINED.md) — includes a "things tried that did not work" appendix.

---

## 2. Machine-specific gotchas (these bite on a new device)

These are environment facts, not code facts — they will differ on the new machine and must be re-checked:

- **Engine path.** On *this* box the engine is `/home/dragos/UnrealEngine` (NOT the `~/Downloads` path some
  handoff docs claim). On the new device, find your actual UE 5.7 install and use it everywhere below.
- **GPU / driver (Linux).** This box (GTX 1660 + NVIDIA 595 *open* driver) **crashes UE 5.7 on Vulkan
  Present** (Xid 109 CTX SWITCH TIMEOUT) — a driver fault, not the plugin. Consequence: **all rendering work
  (PIE perf, GPU parity, screenshots) was moved to Windows / DX12.** Accuracy stayed on Linux (`-nullrhi`,
  pure math, platform-independent). On a new Linux box with a working proprietary driver this restriction
  may not apply.
- **Secure Boot + NVIDIA.** Secure Boot ON rejects DKMS-built nvidia modules ("unavailable key") → no GPU →
  "Vulkan device could not be created". Fix = Canonical-signed *precompiled* `linux-modules-nvidia-*-generic-hwe-24.04`,
  not `nvidia-dkms-*`.
- **Live Coding is unsafe for structural changes.** It crashes on new `UCLASS`/`UPROPERTY`/`UFUNCTION`/
  `Build.cs`/new console-command/new-test changes. For any of those: **close the editor and rebuild from the
  terminal** (see §3).
- **Linux key warning:** never use Ctrl+Alt+F1..F12 (switches kernel TTY). Use GUI buttons / terminal build.

---

## 3. Build & verify (terminal, editor CLOSED)

```bash
# adjust the engine path to the NEW machine
"<ENGINE>/Engine/Build/BatchFiles/Linux/Build.sh" \
  LearningExplosionsEditor Linux Development \
  -Project="$(pwd)/LearningExplosions.uproject" -waitmutex
```
(On Windows use `Engine\Build\BatchFiles\Build.bat ... Win64`.)

Run the full test suite headless and read the **`-abslog` file**, not piped stdout (piping drops the last
test's result line at Quit → phantom miscount):
```bash
"<ENGINE>/Engine/Binaries/Linux/UnrealEditor" "$(pwd)/LearningExplosions.uproject" \
  -ExecCmds="Automation RunTests RealisticExplosions;Quit" \
  -unattended -nopause -nullrhi -abslog=/tmp/rx_tests.log
```
Expect **82 tests**.

Re-generate the evaluation graphs:
```bash
cd Evaluation/scripts && pip install -r requirements.txt && python3 run_all.py
# graphs land in Evaluation/graphs/{acuratete,performanta,calitativ}/
```

---

## 4. The Evaluation harness (Ch.6) — how to re-run if needed

Data is complete, but if the new device needs to reproduce it:
- **Accuracy (headless, Linux OK):** `Automation RunTests RealisticExplosions.DataDump;Quit` → CSVs in
  `Evaluation/data/`. Honesty framing baked into README: computed-vs-Kingery-Bulmash is *implementation
  validation* (the method implements KB); the **FDTD-vs-analytical** graph validates the solver against the
  ideal **1/R² spherical-spreading law** (~2%), NOT Kinney-Graham (whose faster nonlinear near-field decay a
  linear acoustic solver legitimately can't match — documented limitation, not a bug).
- **Performance (PIE, needs rendering → Windows here):** `RX.Bench.{Objects,Explosions,Both,Grid,Hybrid}`.
  **CPU vs GPU = two separate runs** (`bUseGPUAcousticSolver` is read-only at runtime → toggle Project
  Settings → Plugins → "Real Explosion", restart). Run-book: [Evaluation/WINDOWS_HANDOFF.md](Evaluation/WINDOWS_HANDOFF.md).
- **GPU parity + qualitative:** `RX.GPU{SmokeTest,Parity,BlastParity,ImpulseParity}` from the editor Output
  Log Cmd box (each runs CPU+GPU internally and compares — no PIE, no toggle). Run-book:
  [Evaluation/WINDOWS_HANDOFF_C_D.md](Evaluation/WINDOWS_HANDOFF_C_D.md).
- Per-graph Romanian interpretations: [Evaluation/INTERPRETARI_CANTITATIV.md](Evaluation/INTERPRETARI_CANTITATIV.md);
  full run guide + results tables: [Evaluation/README.md](Evaluation/README.md).

**Key findings already written up:** objects scale clean (138→66 FPS at 1000 objects, CPU≈GPU since it's
physics-bound); **CPU↔GPU crossover ≈10 concurrent explosions** (CPU faster below, GPU above); GPU wins at
the largest grid (1.2M cells, 60 vs 45 FPS); acoustic step is cheap (~0.3 ms CPU / ~0.65 ms GPU for 2
blasts); GPU costs more VRAM. GPU parity passes all 14 cases (errors orders of magnitude under tolerance) →
"faster **and** numerically correct". Test rig = ONE dual-boot PC: Ryzen 7 3700X / GTX 1660 6GB / 16GB.

---

## 5. Thesis help contract (IMPORTANT — how to assist with the writing)

When helping on the thesis, **only** provide: (a) sources/citations (Google Scholar for science, official
docs for tooling; flag any claim that can't be cited), (b) structure/text suggestions, (c) fact-checking.
**Never write thesis prose unless the user explicitly asks in that same message.** Conventions:
- Thesis body uses **Romanian**; recent chapters use diacritics (graphs always use diacritics). Match the
  surrounding text.
- Tables that need bottom captions / float control use `[H]` or `[th]` (`\usepackage{float}`).
- **Footnotes do NOT work inside `\caption`** with the caption package — move them to body text or inline
  parenthetical.
- Bibliography: `\bibliographystyle{plain}` sorts alphabetically; for appearance-order numbering use
  **`unsrt`** and re-run bibtex (full recompile). There must be no `Bibliografie` *chapter* — only `Anexe`
  and `Concluzii` are chapters; the bibliography is generated, no `\input`.
- Bib entries to copy into the thesis `.bib` (not committed to repo):
  [Evaluation/references_to_add.bib](Evaluation/references_to_add.bib).
- Physics claims must map to the locked sources: Kinney-Graham 1985 (via Karlos 2016 for Friedlander + b(Z)),
  Kavický 2020, Rigby 2014 (neg-phase + calibration), UFC 3-340-02 / Kingery-Bulmash 1984 / Swisdak 1994
  (surface = hemispherical), Brode 1959 (fireball radius).

Thesis chapter state (target grade "Bine"): Ch.3 largely drafted but still **missing the explicit
"Justificarea soluției alese" section + a comparison TABLE** (Bine needs tables/graphs); Ch.6 data ready to
write up; Ch.1 Intro written last.

---

## 6. Hard-won correctness facts (don't re-break these)

- **Throw is impulse-based everywhere.** Never reintroduce a per-tick Chaos force field for throw — it's
  frame-rate-dependent (worked at slomo, not normal speed). Suction = capped INCIDENT negative impulse.
- **Acoustic in-grid throw = momentum flux** (integrate p·v/c), NOT ∫(−∇p) which cancels to ~0 after a
  linear pulse passes. Worker-integrated, applied once at blast end.
- **Chaos radial impulse must defer 1 tick** — applying it the same tick as `CrumbleActiveClusters` doesn't
  launch chunks (impulse runs before cluster release). Queue the GC at crumble, apply impulse next tick.
- **Surface bursts = dedicated Kingery-Bulmash hemispherical curves at the REAL mass** (1.8× equivalent-mass
  is retired/legacy). KB form is `exp(Σ Cn·(ln Z)^n)` — **natural** log, not log10 (~10× error if wrong).
- **Karlos R1 Reflected polynomial diverges** (paper's 5-decimal precision); fix deferred to Phase 2
  (Kingery-Bulmash); workaround = `DecayCoefficientFromImpulse`.
- **Niagara MPC data interface is write-only** in 5.7.4 → drive emitters via per-tick User params on a held
  `UNiagaraComponent`, not MPC reads.
- **No per-chunk `DrawDebugString`** in break handlers (crashes editor ~80 breaks × persistent text); use one
  aggregate draw or capped `AddOnScreenDebugMessage`.
- `EAutomationTestFlags` is an `enum class` in 5.7 → use `constexpr EAutomationTestFlags` for flag combos.
- **Do not add `// Copyright` to new files; do not strip wizard-generated ones either.**

---

## 7. Git / what to copy to the new device

Working tree is currently **clean** (everything committed). To continue elsewhere: clone the repo + bring
the UE 5.7 engine (or Epic Games Launcher install) + Python deps (`Evaluation/scripts/requirements.txt`).
The thesis LaTeX source is separate — bring it from wherever it currently lives (Overleaf / the other box).
`DefaultEngine.ini` already has the FPS-smoothing uncap (`bSmoothFrameRate=False`, `bUseFixedFrameRate=False`,
`r.VSync=False`) needed for honest benchmark numbers.
