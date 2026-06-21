"""Genereaza date SINTETICE in data/ pentru a testa intregul lant de grafice INAINTE de rularile reale.
NU sunt rezultate reale -- doar verifica faptul ca scripturile produc graficele corect.
Ruleaza:  python make_synthetic_data.py   (apoi run_all.py).  Suprascrie fisierele reale daca exista!
"""
from pathlib import Path
import numpy as np
import pandas as pd

DATA = Path(__file__).resolve().parent.parent / "data"
DATA.mkdir(exist_ok=True)
rng = np.random.default_rng(0)
NOTE = "# DATE SINTETICE (doar pentru testarea graficelor) -- inlocuieste cu rezultate reale\n"


def write(name, df):
    p = DATA / name
    with open(p, "w") as f:
        f.write(NOTE)
        df.to_csv(f, index=False)
    print(f"  scris {name} ({len(df)} linii)")


# --- acuratete ---
Z = np.geomspace(0.1, 40, 60)
for geom, k in [("freeair", 1.0), ("surface", 1.35)]:
    pso = k * 1000.0 / (Z ** 1.5)
    write("accuracy_curves.csv" if geom == "freeair" else "_tmp", pd.DataFrame()) if False else None
acc = []
for geom, k in [("freeair", 1.0), ("surface", 1.35)]:
    pso = k * 1000.0 / (Z ** 1.5)
    acc.append(pd.DataFrame({"geometry": geom, "Z": Z, "Pso_kPa": pso,
                             "tplus_ms": 0.5 * Z ** 0.4, "b": 1.2 + 0.3 * np.log(Z + 1),
                             "i_plus_kPa_ms": 300 / Z, "i_drag_kPa_ms": 120 / Z ** 1.8,
                             "i_neg_kPa_ms": 80 / Z ** 0.6}))
write("accuracy_curves.csv", pd.concat(acc, ignore_index=True))

r = np.arange(2, 9)
ana = (r / r[0]) ** -2.0
fdtd = ana * (1 + rng.normal(0, 0.05, len(r)))
write("fdtd_vs_analytical.csv", pd.DataFrame({"radius_m": r, "fdtd_norm": fdtd,
      "analytical_norm": ana, "rel_error": (fdtd - ana) / ana}))

Zt = np.geomspace(0.2, 40, 50)
write("throw_calibration.csv", pd.DataFrame({"Z": Zt, "i_plus_kPa_ms": 300 / Zt,
      "i_net_kPa_ms": 300 / Zt * 0.7}))

write("gpu_parity.csv", pd.DataFrame({"test": ["GPUParity", "GPUBlastParity", "GPUImpulseParity"],
      "case": ["air", "sphere-linear", "sphere"], "steps": [60, 80, 80],
      "rel_error": [1e-2, 1e-3, 1e-4], "tolerance": [1e-2, 1e-3, 1e-3], "pass": [1, 1, 1]}))


# --- performanta ---
def perf_rows(config, scenario, levels, frames=15, **fixed):
    base = 120 if config == "gpu" else 90
    rows = []
    for lev in levels:
        ne = fixed.get("n_explosions", lev if scenario == "explosions" else 1)
        no = fixed.get("n_objects", lev if scenario == "objects" else 50)
        if scenario == "both":
            ne, no = lev
        load = ne * 4 + no * 0.4
        for _ in range(frames):
            fps = max(8, base - load + rng.normal(0, 3))
            frame_ms = 1000.0 / fps
            solver = 0.02 * no + 0.1 * ne + rng.normal(0, 0.05)
            voxel = (0.5 if config == "cpu" else 0.15) * ne + rng.normal(0, 0.02)
            rows.append(dict(config=config, scenario=scenario, variant="",
                             n_explosions=ne, n_objects=no,
                             grid_cells=fixed.get("grid_cells", 64**3), cell_cm=fixed.get("cell_cm", 25),
                             fps=fps, frame_ms=frame_ms, mem_mb=400 + 2 * no + 30 * ne + rng.normal(0, 5),
                             solver_ms=max(0, solver), voxel_ms=max(0, voxel),
                             break_events=int(no * 0.3), active_explosions=ne))
    return pd.DataFrame(rows)


for cfg in ("cpu", "gpu"):
    write(f"bench_objects_{cfg}.csv", perf_rows(cfg, "objects", range(0, 101, 10)))
    write(f"bench_explosions_{cfg}.csv", perf_rows(cfg, "explosions", range(1, 17, 2)))
    write(f"bench_both_{cfg}.csv", perf_rows(cfg, "both", [(ne, no) for ne in (1, 4, 8) for no in (0, 40, 80)]))
    # grid sweep
    grows = []
    for cell in (50, 35, 25, 15):
        for ext in (4, 8, 12):
            cells = int((ext * 100 / cell) ** 3)
            fps = max(6, (140 if cfg == "gpu" else 80) - cells / (5e4 if cfg == "gpu" else 1e4) + rng.normal(0, 2))
            for _ in range(8):
                grows.append(dict(config=cfg, scenario="grid", variant="", n_explosions=1, n_objects=20,
                                  grid_cells=cells, cell_cm=cell, fps=fps, frame_ms=1000/fps,
                                  mem_mb=400 + cells * 2e-3, solver_ms=0.5, voxel_ms=cells / (2e5 if cfg == "gpu" else 4e4),
                                  break_events=0, active_explosions=1))
    write(f"bench_grid_{cfg}.csv", pd.DataFrame(grows))
    # hybrid
    hrows = []
    for variant, vox in [("analytic_only", 0.0), ("full", 3.0 if cfg == "cpu" else 1.0)]:
        for _ in range(15):
            solver = 1.2 + rng.normal(0, 0.1)
            frame = solver + vox + 8 + rng.normal(0, 0.3)
            hrows.append(dict(config=cfg, scenario="hybrid", variant=variant, n_explosions=2, n_objects=40,
                              grid_cells=64**3, cell_cm=25, fps=1000/frame, frame_ms=frame, mem_mb=500,
                              solver_ms=solver, voxel_ms=vox, break_events=12, active_explosions=2))
    write(f"bench_hybrid_{cfg}.csv", pd.DataFrame(hrows))

print("Date sintetice generate in data/. Ruleaza: python run_all.py")
