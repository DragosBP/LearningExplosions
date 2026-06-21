# Evaluation harness — RealisticExplosions (Chapter 6)

Reproducible data, scripts and graphs for the thesis Evaluation chapter: **accuracy** (vs reference data
+ FDTD spherical-spreading), **performance** (FPS / memory scaling, CPU vs GPU), and **qualitative**
demonstrations.

```
Evaluation/
  data/        CSV outputs from the runs
  reference/   reference datasets (Kingery-Bulmash, Rigby Table 2) -- FILL from the cited sources
  scripts/     Python (matplotlib/pandas) -- one plot per graph, Romanian labels
  graphs/      generated PNGs (copy these into the thesis), grouped per tested section:
    acuratete/   accuracy graphs + the LaTeX comparison table
    performanta/ performance / scaling graphs (CPU vs GPU)
    calitativ/   qualitative screenshots (you save these here)
```

## Test machine (this box — update if you run elsewhere)
| | |
|---|---|
| CPU | AMD Ryzen 7 3700X, 8C/16T |
| RAM | 16 GB |
| GPU | NVIDIA GeForce GTX 1660 (6 GB), driver 595.71.05 |
| OS  | Ubuntu 24.04.4 LTS, kernel 6.17 |
| Engine | Unreal Engine 5.7 |

> **GPU caveat on this machine:** the GTX 1660 + 595.71.05 *open* driver is known to crash UE 5.7 Vulkan
> (Xid 109) in PIE. If GPU PIE runs crash, run the GPU benchmarks on a box with the proprietary/production
> driver. The **headless accuracy dumps run with `-nullrhi` and are unaffected.**

## Prerequisites
- Python deps: `pip install -r scripts/requirements.txt`
- The plugin is already built. If you change the C++, rebuild **with the editor CLOSED** (Live Coding
  cannot handle new console commands / UFUNCTIONs / tests):
  ```
  /home/dragos/UnrealEngine/Engine/Build/BatchFiles/Linux/Build.sh LearningExplosionsEditor Linux Development \
    -Project="/home/dragos/Documents/Unreal Projects/LearningExplosions/LearningExplosions.uproject" -waitmutex
  ```

## CSV schemas
See the header of `scripts/_common.py`. Performance CSVs share:
`config,scenario,variant,n_explosions,n_objects,grid_cells,cell_cm,fps,frame_ms,mem_mb,solver_ms,voxel_ms,break_events,active_explosions`.

---

## A. Accuracy (headless, automated — already runnable)
Produces `accuracy_curves.csv`, `fdtd_vs_analytical.csv`, `throw_calibration.csv`:
```
/home/dragos/UnrealEngine/Engine/Binaries/Linux/UnrealEditor \
  "/home/dragos/Documents/Unreal Projects/LearningExplosions/LearningExplosions.uproject" \
  -ExecCmds="Automation RunTests RealisticExplosions.DataDump;Quit" -unattended -nopause -nullrhi \
  -abslog=/tmp/rx_dump.log
```
Graphs: `plot_accuracy_curves.py`, `plot_fdtd_vs_analytical.py`, `plot_throw_calibration.py`.

The free-air overpressure graph compares the implemented model (Kinney-Graham) against **several published
correlations** (Mills, Brode, Sadovsky — in `scripts/blast_models.py`) for a multi-reference comparison.
`make_comparison_table.py` emits a thesis-ready LaTeX table (`graphs/acuratete/tabel_pso_modele.tex`) + CSV of Pso at
Z = 1,2,5,10 across all four models with the inter-model spread. Add citations: `mills1987design`,
`sadovskiy2004geophysics` (Brode/Kinney already in your bib).

**Honesty note (state this in the chapter):** the analytical method *implements* Kinney-Graham / Kingery-
Bulmash, so "computed vs Kingery-Bulmash" is **implementation validation**. The **FDTD-vs-analytical**
graph validates the *numerical solver* against the **ideal 1/R^2 spherical-spreading law** (which a linear
acoustic solver should reproduce — it does, to ~2%). The empirical Kinney-Graham curve decays *faster* in
the near/mid field (a nonlinear effect a linear solver does not capture); that is a documented limitation,
not a solver bug.

## B. Performance (PIE — you run it)
Each command writes `data/bench_<scenario>_<config>.csv` and logs the path. The harness auto-spawns the
scenario (physics cubes + epicenters), so **no manual scene building** is needed.

### Step 1 in full detail — your first benchmark run (CPU, object sweep)
Do this once end-to-end; every other run is the same with a different command.

1. **Open the editor with the current build.** Launch the project; the editor must be the build that
   includes the `RX.Bench.*` commands (the rebuild you did with the editor closed). Sanity check: open the
   console (step 6) and type `RX.Bench` — autocomplete should list `RX.Bench.Objects`, etc. If it doesn't,
   the editor is running an old binary — close it and rebuild.

2. **Select the CPU configuration.** `Edit → Project Settings → Plugins → "Real Explosion"`. Make sure
   **`Use GPU Acoustic Solver` is UNCHECKED**. This setting is read *at detonation* and is **read-only at
   runtime**, so it must be set **before** you press Play. (With it unchecked, the harness stamps `cpu` into
   the rows and names the file `bench_objects_cpu.csv`.)

3. **Open a MINIMAL level, and use the SAME one for every run.** The harness spawns the test actors
   itself (cubes around the origin at `z = 60 cm`, epicenters at `z = 100 cm`) — you never place those. But
   the level's own rendering cost is a **baseline that lowers your FPS**, so use a *bare* level for clean
   explosion-cost numbers, and the **same** level for CPU and GPU so that baseline cancels in the
   comparison. It needs only three things:
   - **a static floor at/under the world origin** — a Cube scaled flat (e.g. `50 × 50 × 0.2`) at `(0,0,0)`,
     Mobility = **Static**. Not optional: the spawned cubes rest/interact on it instead of free-falling, the
     epicenter ray-traces **down** to classify the burst (floor within 1.5 m → surface, else free-air), and
     the acoustic solver reflects off the ground.
   - **a PlayerStart or camera** placed back/above the origin (e.g. `(-800, 0, 300)` aimed at the origin) so
     PIE runs and you can watch — **not at the origin** (don't spawn inside the cube cluster).
   - **a light** (Directional Light + Sky Light / SkyAtmosphere) so you can see it working.
   **Avoid everything else** (other physics actors, Niagara, heavy meshes, foliage, heavy post-process) — it
   only adds FPS noise. `SimBlank` already has a floor + flying pawn, so it's a fine ready-made choice.

4. **Uncap the frame rate — critical, or the FPS data is meaningless.** With VSync / frame smoothing on,
   FPS is pinned to your monitor (≈ 60) and the scaling curve flatlines until load finally drops below it.
   Disable it in three places (the console route is the most reliable):
   - **Project Settings** (`Edit → Project Settings`, use the **search bar** at the top): search
     **"Smooth Frame Rate"** → uncheck; **"Frame Rate Limit"** → set **0**; **"VSync"** → uncheck
     **Use VSync**. (These live under *Engine → General → Framerate* and *Engine → Rendering*; the search
     bar is faster and version-proof.)
   - **Editor Preferences** — NOTE: a *different window* from Project Settings (`Edit → Editor
     Preferences`, under General → Performance, or use its search bar): **"Use Less CPU when in
     Background"** → uncheck — otherwise PIE throttles FPS whenever the window loses focus. (Optional if you
     simply keep the PIE window focused during the run.)
   - **In the PIE console (every session):** `t.MaxFPS 0` then `r.VSync 0`. Verify with `stat fps` — if it
     now sits well above 60 at low load, the cap is off.

5. **Press Play (PIE).** Use the **Play** button (or `Alt+P`) for "Selected Viewport" / "New Editor Window".
   Wait until the level is running and you can see the floor.

6. **Open the in-PIE console.** Press the **`~` / `` ` ``** key (key left of `1`). If it doesn't open on
   your keyboard/Linux layout, use the editor's **Output Log** panel (`Window → Output Log`) and type into
   its **`Cmd`** box at the bottom — it runs console commands in the running PIE world too.

7. **Run the benchmark.** Type **`RX.Bench.Objects`** and press Enter (defaults: max 80 objects, step 10 →
   levels 0,10,…,80). On start the log prints `RX Bench: started 'objects' (cpu), 9 levels.` The harness
   then, per level, spawns the cubes + detonates one explosion and samples ~32 frames (8 warm-up + 24
   recorded). The whole sweep takes **~5–10 seconds**; you'll see cubes appear and get thrown.

8. **Wait for the write line.** Do **not** stop PIE until the log shows
   `RX Bench: wrote .../Evaluation/data/bench_objects_cpu.csv` — the CSV is written **only at the very end**
   (after all 9 levels). Then stop PIE (`Esc`).

9. **Verify the output.** Confirm `Evaluation/data/bench_objects_cpu.csv` exists and has ~216 data rows
   (9 levels × 24 frames). Quick check: `column -s, -t Evaluation/data/bench_objects_cpu.csv | head`.

**Common pitfalls:** running the command *outside* PIE logs `RX Bench: no world (run in PIE)`; a file named
`…_gpu.csv` means the GPU setting was still on; flat FPS across all loads means the frame-rate cap is still
active (redo step 4); zero throw / no cubes moving usually means `DA_TNT_1kg` didn't load — confirm it
exists at `Content/Profiles/`.

Once this works, the remaining commands are identical (see table). For the **GPU** copy of each CSV, re-tick
`Use GPU Acoustic Solver` (step 2), **restart the editor**, and run the same commands again.

| Command | Sweeps | Graph |
|---|---|---|
| `RX.Bench.Objects [Mmax=80] [step=10]` | object count, 1 explosion | `plot_perf_scaling.py` |
| `RX.Bench.Explosions [Nmax=12] [step=2]` | explosion count, fixed objects | `plot_perf_scaling.py` |
| `RX.Bench.Both [Nmax=8] [Mmax=80]` | grid of (explosions, objects) | `plot_perf_scaling.py` (heatmap) + `plot_frametime_breakdown.py` |
| `RX.Bench.Grid` | acoustic cell size x grid extent | `plot_grid_surface.py` |
| `RX.Bench.Hybrid` | analytic-only vs analytic+acoustic | `plot_hybrid_tradeoff.py` |

**CPU vs GPU = two runs each.** `bUseGPUAcousticSolver` is read-only at runtime, so:
1. Project Settings -> Plugins -> "Real Explosion" -> `bUseGPUAcousticSolver` = **off**, restart editor,
   run the commands -> `bench_*_cpu.csv`.
2. Set it **on**, restart, re-run the same commands -> `bench_*_gpu.csv`.
The harness stamps `cpu`/`gpu` into the rows and filename automatically.

## C. GPU vs CPU parity (PIE — accuracy of the GPU backend)
Run in PIE, read `relErr` from the log, and fill `data/gpu_parity.csv`
(`test,case,steps,rel_error,tolerance,pass`):
`RX.GPUParity`, `RX.GPUBlastParity`, `RX.GPUImpulseParity`, `RX.GPUStreamParity`, `RX.GPUSmokeTest`.

## D. Qualitative screenshots (PIE — you capture)
Place the actors at these coordinates (UE cm), Play, screenshot, save to `graphs/calitativ/qual_<name>.png`.
Epicenters: add an `AExplosionEpicenter`, set `Profile` (e.g. `DA_TNT_1kg`), tick `bDetonateOnBeginPlay`
(or call `Detonate`). Destructibles: `GC_TestPillar` (or any Geometry Collection).

| # | Scene | Placement (X,Y,Z cm) | Capture |
|---|---|---|---|
| 1 | Shielding (`L_Showcase_Wall`/`L_BunkerRoom`) | epicenter (0,0,100); GC wall (300,0,0); sheltered cube (600,0,50); exposed cube (0,400,50) | sheltered ~unmoved, exposed thrown |
| 2 | Directional throw | 3 epicenters (sphere / cylinder / shaped profile), ring of cubes R~400 | per-shape lobe |
| 3 | Multi-blast | epicenters (0,0,100) and (700,0,100), both `bDetonateOnBeginPlay` | combined/overlapping field |
| 4 | Fracture near vs far | epicenter (0,0,100); GC walls at (300,0,0) and (1000,0,0) | near shatters fully/early, far partial/late |
| 5 | vs UE native | same scene: our epicenter vs a BP calling `ApplyRadialImpulse` | ours shields behind wall; native pushes through |
| 6 | Small vs large charge | profiles 0.1 kg and 50 kg; GC walls at (300,0,0) and (1500,0,0) | reach/severity difference |

## E. Generate all graphs
```
cd scripts
python3 run_all.py        # skips any graph whose CSV is missing
```
(`make_synthetic_data.py` writes fake CSVs to preview the graphs before real runs — it OVERWRITES real
data, so only use it on an empty `data/`.)

---

## How to read each graph (interpretation for the chapter)
Use the *"este de preferat … deoarece …"* style: state what the graph shows, then what it means.
Files are grouped by section: **Accuracy** graphs live in `graphs/acuratete/`, **Performance** graphs in
`graphs/performanta/`, qualitative screenshots in `graphs/calitativ/`.

**Accuracy** (`graphs/acuratete/`)
- `acuratete_pso_freeair.png` — peak overpressure, **implemented Kinney-Graham vs. 4 published correlations**
  (Mills, Brode, Sadovsky, Henrych). *Read:* the curves **cluster in the mid/far field (Z ≈ 1–20)** and fan
  out in the near field; the lower panel is each model's % deviation from yours. *Takeaway:* the implemented
  model sits **within the literature consensus**; the wide near-field spread is the known strong-shock
  uncertainty, not an implementation error. Pair with `tabel_pso_modele.tex`.
- `tabel_pso_modele.tex` / `pso_model_comparison.csv` — the same comparison as numbers at Z = 1,2,5,10 with
  the inter-model spread (≈ 89% at Z=1 → ≈ 17% at Z=10). *Takeaway:* quantifies the agreement.
- `acuratete_pso_surface.png` — surface (Kingery-Bulmash) curve through the KB **reference anchors**. *Read:*
  the curve passes through the anchors → the implementation reproduces the standard. Densify
  `reference/kingery_bulmash.csv` for a fuller check.
- `acuratete_fdtd_vs_analitic.png` — FDTD momentum-flux decay vs the **ideal 1/R² spherical-spreading law**;
  error ≤ ~2.3%. *Takeaway:* the **numerical solver reproduces spherical spreading** (it is accurate for
  linear propagation). It is NOT compared to Kinney-Graham on purpose (the faster near-field decay there is
  nonlinear — a stated limitation, not a solver bug).
- `acuratete_impuls.png` — diffraction impulse **i+(Z), implemented (Friedlander integral) vs.
  Kinney-Graham, NORMALIZED** decay shape (anchored at Z≈5). *Why normalized:* the Kinney-Graham impulse
  *constant/units* could not be authoritatively verified, so normalizing cancels that constant and compares
  only the **decay shape** (which depends on the confirmed structural terms) — robust to the unit
  uncertainty. *Read:* the shapes **overlap in the far field** (the Friedlander-integral i+ reproduces the
  Kinney-Graham decay trend); the **near-field divergence (Z ≈ 0.5–2) is the implemented i+'s non-monotonic
  bump**, which tracks the Karlos b(Z) bump — note it honestly (near field = least-reliable strong-shock
  regime). If you later verify the Kinney-Graham constant from `kinney2013explosive`, an absolute version
  can replace this.
- `acuratete_decadere.png` — decay coefficient **b(Z), implemented (Karlos) vs. published Karlos anchors**.
  *Read:* the curve passes through the Karlos 2016 boundary value (b ≈ 2.49/2.42 at Z=2) → the
  implementation reproduces its cited source (validation, since the code *implements* Karlos). Reflected-b
  anchors (3.70/3.69) could be added with a rebuild if you want them too.
- `calibrare_aruncare.png` — **calibration, not accuracy validation**: i+ vs the net throw impulse i_net.
  The **Rigby reference points appear only once you fill `reference/rigby_table2.csv`.** *Read:* near field
  the quadratic drag dominates (i_net ≫ i+); they converge far field. Calibration legitimately uses one
  dataset, so a single reference is fine here — say so.

**Performance** (`graphs/performanta/`, after the PIE runs)

> **Data cleaning the plots apply automatically** (in `scripts/_common.py`):
> 1. **Capped frames are dropped.** Frames pinned to a refresh/VSync cap (`frame_ms ≈ 1000/Hz`, e.g.
>    8.333 ms = 120 Hz) are not real load. If a *level* is majority-capped it is dropped entirely (so a
>    median isn't computed from a few stray frames). This only targets caps **above** any real load here,
>    so genuine ~60 FPS data is never touched. **This does not replace killing the cap** — re-run with the
>    cap truly off; cleaning is a safety net, not a fix.
> 2. **Skipped-acoustic CPU levels are dropped** from the scaling/grid/heatmap curves: when an explosion is
>    present but `voxel_ms = 0` on **CPU**, the acoustic solver hit its voxel-cell budget and was **skipped**
>    — that level is not a valid full-sim sample (its FPS would be lower if the solver had run), so it is
>    excluded. **GPU is exempt:** there `voxel_ms ≈ 0` *by design* (the acoustic step runs on the card, off
>    the game thread), so GPU keeps all levels and its acoustic cost is read from `frame_ms` instead.
> Consequence with the current run: the **CPU** acoustic curves are short (explosions ≈ 1–5; the budget
> skips kick in past that) while **GPU** spans the full sweep. Re-run after raising the per-run voxel budget
> (or document the skip as a CPU scalability limit) to extend the CPU curves.

- `perf_obiecte.png` / `perf_explozii.png` — FPS + memory vs object / explosion count, **CPU vs GPU**, with
  the 60 FPS line. *Read:* where a curve crosses 60 FPS = the **max load sustainable in real time**. *Note:*
  the CPU explosion curve is shorter (acoustic budget skip, see above); compare CPU vs GPU only over the
  shared range.
- `perf_ambele_fps.png` — heatmap of FPS over (explosions × objects). *Read:* the green region = real-time
  envelope.
- `perf_grila_3d.png` — FPS vs voxel grid size × cell size (CPU & GPU surfaces). *Read:* finer cells / bigger
  grids cost FPS. *Note:* the GPU frame cost here is roughly **flat ~39 ms** regardless of grid — a fixed
  per-detonation dispatch/readback overhead that dominates at these sizes, so **CPU beats GPU in this
  regime** (GPU only pays off at much larger grids — a legitimate finding to state).
- `perf_defalcare_cadru.png` — frame-time split (analytic solver / voxel step / rest), busiest level.
  *Read:* on **CPU** the red "voxel" slice is the acoustic cost on the game thread. On **GPU there is no
  voxel slice** — the acoustic step runs on the card, so its cost is folded into `frame_ms` ("restul"); the
  annotation says so, and **bars are comparable by total height**.
- `perf_compromis_hibrid.png` — analytic-only vs analytic+acoustic **total frame time** (so GPU acoustic is
  included). *Takeaway:* **the middle-ground thesis in numbers** — the ms the acoustic method adds for the
  realism it buys (the `full − analytic_only` gap). *Caveat:* the current CPU A/B is within noise (the
  harness perf-sample doesn't cleanly separate the two variants when explosions cluster) — trust the GPU
  gap, and re-run after the per-variant attribution fix for a clean CPU number.

## Citations for the comparison models (add to the .bib)
`kinney2013explosive`, `brode1959blast` (already present); plus:
```bibtex
@inproceedings{mills1987design, author={Mills, C. A.},
  title={The design of concrete structures to resist explosions and weapon effects},
  booktitle={Proc. 1st Int. Conf. on Concrete for Hazard Protection}, year={1987}, pages={61--73}}
@book{sadovskiy2004geophysics, author={Sadovskiy, M. A.},
  title={Geophysics of Explosions: Selected Works}, publisher={Nauka}, year={2004}}
@book{henrych1979dynamics, author={Henrych, J.},
  title={The Dynamics of Explosion and Its Use}, publisher={Elsevier}, address={Amsterdam}, year={1979}}
```

## Results (fill after the runs)
### Accuracy
| Metric | Result |
|---|---|
| FDTD vs 1/R^2 spherical spreading (max rel. error) | ~2% |
| Computed Pso vs Kingery-Bulmash anchors | … |

### Performance (state config)
| Scenario | CPU | GPU |
|---|---|---|
| Max objects at >=60 FPS (1 explosion) | … | … |
| Max explosions at >=60 FPS | … | … |
| Acoustic cost (hybrid, ms/frame) | … | … |
