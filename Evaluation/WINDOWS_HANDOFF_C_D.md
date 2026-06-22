# Windows handoff — Steps C (GPU parity) & D (qualitative screenshots)

**Context:** the *performance* benchmarks (Section B) are done. Two things remain for the thesis Evaluation
chapter, and both need a real GPU + the editor renderer, so they run on the **Windows / DX12** box:
- **C — GPU↔CPU parity:** prove the GPU acoustic backend is *numerically equivalent* to the CPU reference.
  This backs the performance finding ("the GPU is ~faster at ≥10 blasts / large grids") with "and it's
  *correct*". **Turnkey:** run 5 console commands → one parser → one plot.
- **D — qualitative screenshots:** the visual demonstrations the numbers can't show (shielding behind a
  wall, directional lobes, multi-blast, near/far fracture, vs UE-native, charge size).

Prereqs (same as the perf handoff): project built with the `RX.*` commands (open the console, type `RX.`
— it should autocomplete), Python deps installed (`pip install -r scripts/requirements.txt`, interpreter
is `python` on Windows).

---

## Part C — GPU vs CPU parity  (≈ 5 min, turnkey)

**No PIE and no settings toggle needed.** These commands are global; each one runs the FDTD on **both** the
CPU and the GPU *inside the command* and logs the max relative error — so you do **not** toggle
`Use GPU Acoustic Solver`, and you do **not** need to press Play. The editor's renderer (DX12) is enough.

### C.1 — Run the commands
Open **Window → Output Log**, and type each into the **Cmd** box at the bottom (run no-arg; defaults are
fine). Run the smoke test first — it's the quick "is the GPU compute path alive?" check:
```
RX.GPUSmokeTest
RX.GPUParity
RX.GPUBlastParity
RX.GPUImpulseParity
```
Each logs one line per case plus an `... OVERALL: PASS/FAIL`. What they check:
| Command | Cases | Tolerance | Checks |
|---|---|---|---|
| `RX.GPUSmokeTest` | compute readback | — | a trivial GPU compute shader dispatch + readback works at all |
| `RX.GPUParity` | air, slab | 1e-2 | core FDTD leapfrog CPU vs GPU (slab exercises the rigid-wall/Solid mask) |
| `RX.GPUBlastParity` | sphere/cylinder × linear/nonlinear | 1e-3 lin / 1e-2 nonlin | full blast field injection |
| `RX.GPUImpulseParity` | sphere, cylinder | 1e-3 | momentum-flux impulse **and** the probe pressure |

> `RX.GPUStreamParity` (streamed vs single-graph) is intentionally **excluded** from the report — the parser
> skips it. You can still run it as a sanity check, but it won't appear in `gpu_parity.csv`.

> If any line says **"GPU dispatch failed"**, the RHI/compute path isn't available — make sure you're on
> the DX12 editor (it is by default here) and the GPU isn't disabled. On the working setup every case PASSes
> with the error orders of magnitude under tolerance.

### C.2 — Turn the log into the CSV + graph (automatic)
The commands' output is in the UE log file: `<Project>\Saved\Logs\LearningExplosions.log` (most recent).
From `Evaluation\scripts\`:
```
python make_gpu_parity_csv.py            # auto-finds the newest Saved\Logs\*.log
python plot_gpu_parity.py                # -> graph + LaTeX table
```
(If it can't find the log, pass the path: `python make_gpu_parity_csv.py "C:\path\to\Saved\Logs\LearningExplosions.log"`.)
Outputs:
- `data\gpu_parity.csv` — `test,case,steps,rel_error,tolerance,pass` (impulse/stream split into
  `... - impuls` / `... - presiune` rows).
- `graphs\acuratete\acuratete_paritate_gpu.png` — each case's `rel_error / tolerance` on a log axis with a
  dashed line at 1.0 (everything left of it = passes, with margin).
- `graphs\acuratete\tabel_paritate_gpu.tex` — thesis-ready LaTeX table (ASCII, comma decimals).

### C.3 — Sanity check
Every row should read `pass = 1` (DA) and the errors should sit **well below** their tolerances (typically
1e-3…1e-7). That's the claim for the chapter: *the GPU backend reproduces the CPU reference to numerical
precision*, so the GPU performance wins come with no accuracy cost.

**Deliverable C:** `data\gpu_parity.csv` + the two files in `graphs\acuratete\`.

---

## Part D — Qualitative screenshots  (≈ 30–45 min, manual)

Goal: one clean screenshot per phenomenon → `graphs\calitativ\qual_<name>.png`. These illustrate the
chapter; they don't need to be pixel-perfect, just clearly show the effect.

### D.0 — General procedure (every scene)
1. Open the suggested map (or start from `SimBlank` and place the actors yourself — it has a floor + pawn).
2. **Epicenter:** Place Actors → `ExplosionEpicenter`. In its Details set **`Profile`** (e.g.
   `DA_TNT_1kg`) and tick **`bDetonateOnBeginPlay`** (so it fires when you press Play).
3. **Destructibles:** drag in `GC_TestPillar` (or any Geometry Collection) at the listed coordinates.
   **Plain objects:** `/Engine/BasicShapes/Cube`, scale ~0.5, enable *Simulate Physics*.
4. Frame the shot: move the editor camera to a clear **side view** of the epicenter + targets.
5. Press **Play**. Capture at the telling moment:
   - `slomo 0.15` (console) before/just after Play to slow the blast so you can catch the wall breaking /
     objects flying.
   - `pause` to freeze, then for a crisp capture use **`HighResShot 2`** (console) — it writes a PNG to
     `<Project>\Saved\Screenshots\`. Rename/move it to `graphs\calitativ\qual_<name>.png`.
6. Stop PIE, next scene.

### D.1 — The six scenes (coordinates in UE cm; same table as README §D)
| # | File name | Scene | Placement (X,Y,Z cm) | What it should show |
|---|---|---|---|---|
| 1 | `qual_shielding.png` | Shielding (`L_Showcase_Wall` / `L_BunkerRoom`) | epicenter (0,0,100); GC wall (300,0,0); sheltered cube (600,0,50); exposed cube (0,400,50) | sheltered cube ~unmoved (wall protects it), exposed cube thrown |
| 2 | `qual_directional.png` | Directional throw | 3 epicenters with sphere / cylinder / shaped profiles; ring of cubes R≈400 around each | a different throw **lobe** per charge shape |
| 3 | `qual_multiblast.png` | Multi-blast | epicenters (0,0,100) and (700,0,100), both `bDetonateOnBeginPlay` | the two fields **combine/overlap** |
| 4 | `qual_fracture_nearfar.png` | Fracture near vs far | epicenter (0,0,100); GC walls at (300,0,0) and (1000,0,0) | near wall shatters fully/early, far wall partial/late |
| 5 | `qual_vs_native.png` | vs UE native | same scene twice: our epicenter **vs** a Blueprint calling `ApplyRadialImpulse` (same R, strength) | ours **shields behind the wall**; native pushes straight through it |
| 6 | `qual_charge_size.png` | Small vs large charge | profiles 0.1 kg and 50 kg; GC walls at (300,0,0) and (1500,0,0) | reach / severity difference between charges |

Notes:
- **Scene 5** (the money shot — "we're better than the built-in"): make a tiny Blueprint Actor whose
  BeginPlay calls **`Apply Radial Impulse`** (or `ApplyRadialDamage`) at the same location/radius/strength
  as the profile, place a wall between it and a target, and capture side-by-side with our epicenter in an
  identical layout. The contrast (our blast respects the wall, the native one ignores it) is the point.
- Scenes 1/3/4/6 work fine in `SimBlank` if the named maps aren't set up — just place the wall(s) + cubes
  at the coordinates.
- Keep the camera angle/zoom **consistent** within a comparison pair (scenes 5 and 6) so the difference,
  not the framing, reads.

**Deliverable D:** the six `qual_*.png` in `graphs\calitativ\`.

---

## Sending it back
Copy back to the main repo (or just commit from here):
- `Evaluation\data\gpu_parity.csv`
- `Evaluation\graphs\acuratete\acuratete_paritate_gpu.png` + `tabel_paritate_gpu.tex`
- `Evaluation\graphs\calitativ\qual_*.png`

That completes the Evaluation chapter's data: accuracy (Linux) + performance (Windows) + GPU parity +
qualitative. Full interpretation notes for every graph are in `Evaluation\README.md` → "How to read each
graph".
