# Windows handoff — performance benchmarks for the RealisticExplosions thesis

**You (Claude on Windows) are running the PERFORMANCE benchmarks for a UE5.7 explosion plugin.** The
accuracy data is already done on Linux (it's platform-independent — pure math — so don't redo it). We
moved the *performance* runs to Windows for two reasons: (1) the Linux box couldn't reliably uncap its
frame rate, and (2) its GTX 1660 + NVIDIA 595 *open* driver crashes UE 5.7 Vulkan in PIE. **Windows uses
the DX12 RHI here, so the GPU runs should just work.**

The deliverable is **12 CSV files** (6 scenarios × CPU/GPU) in `Evaluation/data/`, from which Python
scripts generate the thesis graphs. Below is everything you need.

---

## 0. What this measures & why
The plugin simulates explosions with a hybrid model: a cheap **analytical** blast (always on) plus an
optional **acoustic FDTD** voxel field (geometry-aware; CPU worker thread *or* GPU compute shader). The
thesis needs to show **performance scaling** (FPS / frame-time / memory vs load) and the **CPU-vs-GPU**
trade-off. A built-in console harness spawns the scenarios, samples every frame, and writes one CSV per
run. **No manual scene-building** — the harness spawns its own cubes + explosions.

## 1. Prerequisites
- The whole project synced to this machine, **including** these (they may be newly added — confirm they
  exist, and that the repo is up to date):
  - `Plugins/RealisticExplosions/Source/RealisticExplosions/Private/ExplosionBenchmarkConsole.cpp` (the harness)
  - `Evaluation/` (scripts + this doc + the existing accuracy CSVs/graphs)
- **Unreal Engine 5.7** installed (Epic Launcher build at e.g. `C:\Program Files\Epic Games\UE_5.7`, or a
  source build). Find it; you'll need its `Build.bat`.
- **Python 3** + deps: from `Evaluation/scripts/` run `pip install -r requirements.txt`.
  (On Windows the interpreter is usually `python`, not `python3`.)

## 2. Build the editor (editor CLOSED)
The harness adds console commands, so a full rebuild is required (Live Coding can't add console commands).
Close the editor, then either:
- **Visual Studio:** right-click `LearningExplosions.uproject` → *Generate Visual Studio project files* →
  open the `.sln` → set config **Development Editor / Win64** → Build.
- **Command line** (adjust both paths):
  ```
  "C:\Program Files\Epic Games\UE_5.7\Engine\Build\BatchFiles\Build.bat" ^
    LearningExplosionsEditor Win64 Development ^
    -Project="C:\path\to\LearningExplosions\LearningExplosions.uproject" -waitmutex
  ```
Then open the project. **Sanity check:** open the console (`` ` ``) and type `RX.Bench` — it must
autocomplete `RX.Bench.Objects/Explosions/Both/Grid/Hybrid`. If not, the binary is stale.

## 3. The frame-rate cap is already disabled in the project
`Config/DefaultEngine.ini` now sets `bSmoothFrameRate=False`, `bUseFixedFrameRate=False`, `r.VSync=False`.
That removes UE's default ~120 FPS smoothing cap. **Still verify it took:** in PIE type `stat fps` at idle
(nothing detonating) — it should read **well above 144** (a few hundred on a bare scene). If it pins to
exactly 120 or 144:
- Re-apply in the PIE console: `t.MaxFPS 0` then `r.VSync 0`.
- Turn **VSync OFF** in the NVIDIA Control Panel (Manage 3D Settings → Vertical sync → Off) for UnrealEditor.
- Double-check **Project Settings → Engine → General → Framerate**: "Smooth Frame Rate" unchecked, "Use
  Fixed Frame Rate" off, "Frame Rate Limit" = 0.

## 4. Run the benchmarks (CPU pass first)
1. **Project Settings → Plugins → "Real Explosion"** → make sure **`Use GPU Acoustic Solver` is
   UNCHECKED** (this is read at detonation and is read-only at runtime → it stamps `cpu` into the filename).
2. The startup map is already `SimBlank` (a bare floor + pawn — exactly what we want; no sky/clouds to eat
   the GPU). Press **Play** (Alt+P).
3. Open the console (`` ` ``) or use **Window → Output Log** → the `Cmd` box. Run these **one at a time**,
   and **wait for the `RX Bench: wrote ...\Evaluation\data\bench_<scenario>_cpu.csv` log line before
   starting the next** (the CSV is written only at the very end of each sweep; each run cleans up its own
   actors, so you can stay in the same PIE session):
   ```
   RX.Bench.Objects 1000 100
   RX.Bench.Explosions 16 2
   RX.Bench.Both 8 800
   RX.Bench.Grid
   RX.Bench.Hybrid
   ```
   - `Objects 1000 100` → 11 levels (0…1000 cubes): rigid-body physics scaling.
   - `Explosions 16 2` → explosion-count scaling (acoustic grids). **See Known Issue A.**
   - `Both 8 800` → (1,4,8 expl) × (0,400,800 obj) FPS heatmap.
   - `Grid` → acoustic cell size (50→15 cm) × extent (4/8 m): the heaviest path, biggest CPU↔GPU gap.
   - `Hybrid` → analytic-only vs analytic+acoustic (the "cost of realism").
4. Stop PIE (`Esc`).

## 5. Run the GPU pass
1. **Project Settings → Plugins → "Real Explosion"** → **tick `Use GPU Acoustic Solver`**.
2. **Restart the editor** (the setting bakes at detonation; a restart is required).
3. Reopen `SimBlank`, Play, repeat the same five commands → produces `bench_*_gpu.csv`.

You should end with 12 files in `Evaluation/data/`: `bench_{objects,explosions,both,grid,hybrid}_{cpu,gpu}.csv`.

## 6. Generate the graphs
```
cd Evaluation\scripts
python run_all.py
```
→ writes PNGs into `Evaluation\graphs\performanta\`. Missing-CSV graphs are skipped with a message.
(The accuracy graphs in `graphs\acuratete\` are already done — `run_all.py` will just regenerate them
from the existing CSVs, which is fine.)

## 7. Known issues to expect (and how the pipeline already handles them)

**A. CPU acoustic "skip" beyond ~3 concurrent blasts.** The plugin caps concurrent acoustic grids at
`MaxConcurrentAcousticGrids = 3` (Project Settings → Plugins → "Real Explosion", Performance). Beyond that,
extra blasts gracefully fall back to **analytical-only** → `voxel_ms = 0` on CPU. So the CPU explosion
sweep's *acoustic* cost stops growing past a few explosions. Two valid options:
   - **Keep it** and document it as an intentional **LOD / graceful-degradation** feature (a selling point).
   - **Raise it** (e.g. `MaxConcurrentAcousticGrids = 16`, and `MaxVoxelCellsCeiling` higher) for a fuller
     acoustic-scaling curve, then re-run Explosions. Heavier, but shows the raw scaling.
   The Python cleaning **already drops** these skipped CPU levels from the acoustic curves, so the graphs
   stay honest either way. Pick one and note it; ask the user if unsure.

**B. `voxel_ms ≈ 0 on GPU is EXPECTED, not a bug.** The acoustic step runs on the GPU, off the game
thread, so the CPU-side `voxel_ms` timer can't see it — the cost shows up in `frame_ms` instead. The plots
already account for this (the frame-time breakdown reads the GPU acoustic cost from `frame_ms` and
annotates it; the hybrid plot uses total `frame_ms`). Don't "fix" the zero.

**C. The Python plots auto-clean the data** (`scripts/_common.py`): they drop frames pinned to a refresh
cap (`frame_ms ≈ 1000/Hz`) and CPU levels where the acoustic solver was skipped. This is a safety net —
**it does not replace** actually uncapping the frame rate (Section 3). If `stat fps` shows a real uncap,
there should be little/nothing to clean.

## 8. Sanity checks before you trust the data
- `stat fps` at idle **> 144** → cap is truly off (the single most important check).
- `bench_grid_cpu.csv`: `voxel_ms` should clearly **climb as `cell_cm` shrinks** (50→15) — acoustic cost
  scaling with resolution.
- `bench_*_gpu.csv` exist and PIE didn't crash → DX12 GPU path works (the Linux blocker is gone).
- Each CSV has ~24 rows per level (8 warm-up frames are excluded, 24 sampled).

## 9. What to send back
Either copy the 12 `Evaluation/data/bench_*.csv` files back to the main (Linux) repo, **or** just run
`python run_all.py` here and send the PNGs from `Evaluation/graphs/performanta/`. If you changed
`MaxConcurrentAcousticGrids`, say so (it changes how to interpret the explosion sweep).

> Full background, the CSV schema, and the "how to read each graph" notes are in
> `Evaluation/README.md` (sections **B** = performance, plus the cleaning rules under "How to read each
> graph → Performance"). This handoff is the condensed run-book.
