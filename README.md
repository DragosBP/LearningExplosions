# Realistic Real-Time Explosions (Unreal Engine 5 Plugin)

A configurable, physically-grounded, and real-time explosion simulation plugin for **Unreal Engine 5** (compatible with UE 5.7) based on a **hybrid analytical + acoustic (FDTD) approach**.

## Key Features

- **Hybrid Simulation Architecture:**
  - **Analytical Solver (CPU):** Evaluates closed-form empirical equations (Kinney-Graham, Kingery-Bulmash, Friedlander) across the entire scene in free-field conditions at near-zero cost.
  - **Acoustic Solver (CPU Async / GPU Compute):** Uses a 3D voxelized grid and a **Finite-Difference Time-Domain (FDTD)** leapfrog solver to simulate shockwave **reflection, diffraction, and shielding** in complex or enclosed geometries.
- **Physically-Grounded Blast Model:**
  - TNT equivalence with Relative Effectiveness (`RE`) factors (TNT, C-4, RDX, PETN, HMX, ANFO, etc.).
  - Automatic detection of **spherical** (free-air) vs. **hemispherical** (ground-level) detonation geometry.
  - Positive phase (peak overpressure, shock front velocity via Rankine-Hugoniot, Karlos decay coefficient, diffraction & drag impulse) and capped negative phase (suction impulse).
- **Directional Charge Shapes:**
  - Supports **Spherical** (isotropic), **Cylindrical** (prolate/rod or oblate/disc), **Planar** (plate), and **Shaped Charge** (Munroe effect via von Mises-Fisher distribution) energy redistribution.
- **Multi-Blast Interaction:**
  - Simultaneous or staggered explosions share the same acoustic voxel grid (linear superposition of wave fields) within configurable radius/time clustering windows.
- **UE5 Ecosystem Integration:**
  - **Chaos Destruction:** Fractures `Geometry Collection` assets when local overpressure exceeds configurable material failure thresholds ($p_{so} \ge p_{fail}$), with frame-deferred impulse application.
  - **Niagara VFX:** Drives fireball, smoke, debris, and shockwave particle systems using physical blast parameters.
  - **Dual-Channel Damage:** Applies thermal damage (inverse-square radiative attenuation from the fireball) and directional overpressure damage (Bowen-based injury/lethality ramp).
- **GPU Acceleration (RDG):**
  - Optional GPU backend running the FDTD solver via Unreal's **Render Dependency Graph (RDG)** and compute shaders, achieving parity ($< 1\%$ relative error) with the CPU reference solver.
- **Configurable Editor & Runtime Tooling:**
  - Reusable `UExplosionProfile` Data Assets.
  - Global `Developer Settings` (`Project Settings -> Plugins -> Real Explosion`) with voxel budgets, acoustic LOD distances, and GPU toggles.
  - `Game Instance Subsystem` for active blast tracking, grid clustering, performance metrics, and slow-motion inspection.

---

## Architecture

The plugin follows a strict **layered architecture**, split across three Unreal Engine modules:

1. **`RealisticExplosions`** *(Runtime)* — Core physics, data assets, solvers, actor, and runtime subsystem.
2. **`RealisticExplosionsGPU`** *(Runtime/Render)* — Optional RDG compute-shader backend for the FDTD acoustic solver.
3. **`RealisticExplosionsEditor`** *(Editor)* — Details panel customizations, editor utilities, and debug visualizers.

### Layer Breakdown

```text
┌────────────────────────────────────────────────────────────────┐
│  Top Layer: Editor Module, Tooling, Settings, Unit Tests       │
├────────────────────────────────────────────────────────────────┤
│  Actor Layer: AExplosionEpicenter (placeable detonation hub)   │
├───────────────────────────┬────────────────────────────────────┤
│  Solver Components        │                                    │
│  UExplosionSolverComponent│  UExplosionAcousticSolverComponent │
│  (Analytical Free-Field)  │  (Voxel FDTD + Optional GPU Mod)   │
├───────────────────────────┼────────────────────────────────────┤
│  Compute Layer            │                                    │
│  UExplosionMathLibrary    │  Voxel/* (Grid, Voxelizer, FDTD)   │
├───────────────────────────┴────────────────────────────────────┤
│  Data Layer: ExplosionTypes.h, UExplosionProfile (Data Asset)  │
└────────────────────────────────────────────────────────────────┘
```

---

## Quick Start

1. **Install the Plugin:**
   - Copy the `RealisticExplosions` folder into your UE 5.7 project's `Plugins/` directory.
   - Regenerate project files, compile, and enable the plugin under **Edit → Plugins**.
2. **Create an Explosion Profile:**
   - Right-click in the Content Browser → **Miscellaneous → Data Asset → `ExplosionProfile`**.
   - Configure charge mass (`kg`), explosive type (`TNT`, `C-4`, etc.), shape (`Sphere`, `Cylinder`, `Plate`, `Shaped`), Niagara VFX systems, and damage parameters.
3. **Place & Trigger in a Scene:**
   - Drag an **`AExplosionEpicenter`** actor into your level.
   - Assign your `ExplosionProfile` asset.
   - Configure the Acoustic Solver settings (grid extent, cell size, voxel budget) in the Details panel.
   - Call **`Detonate()`** from Blueprints or C++ (e.g., on a key press or gameplay event).
4. **Global Tuning (Optional):**
   - Navigate to **Project Settings → Plugins → Real Explosion** to toggle **`bUseGPUAcousticSolver`**, adjust **`MaxVoxelCellsCeiling`**, configure **Acoustic LOD**, or set **Multi-Blast clustering** windows.

---

## Performance & Validation

Tested on **AMD Ryzen 7 3700X (8C/16T)**, **16 GB RAM**, **NVIDIA GeForce GTX 1660 (6 GB)** in **Unreal Engine 5.7**:

- **Real-Time Frame Rate:** Maintains **> 60 FPS** for single explosions with up to 1,000 rigid-body objects on both CPU and GPU backends.
- **Multi-Blast & High-Res Grids:** CPU async excels at low grid resolutions and few simultaneous blasts; GPU RDG scales significantly better at high voxel counts (e.g., 1.2M cells at ~60 FPS) and heavy multi-blast scenarios.
- **Empirical Accuracy:**
  - Hemispherical peak overpressure matches Kingery-Bulmash reference points within **0.4%** max error.
  - FDTD solver reproduces ideal spherical free-field spreading ($1/R^2$) within **2.3%** max error.
  - GPU vs. CPU parity remains under **1%** relative error across all validated test cases.
