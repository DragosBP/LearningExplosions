"""Performanță vs. dimensiunea grilei de voxeli și dimensiunea celulei - suprafață 3D, CPU vs GPU.

Intrare:  data/bench_grid_<cpu|gpu>.csv  (coloane: cell_cm, grid_cells, fps, frame_ms, ...)
Ieșire:   graphs/performanta/perf_grila_3d.png
"""
from _common import load_perf, save
import matplotlib.pyplot as plt
import numpy as np
from mpl_toolkits.mplot3d import Axes3D  # noqa: F401 (înregistrează proiecția 3d)


def main():
    cpu = load_perf("grid", "cpu", require_acoustic=True)
    gpu = load_perf("grid", "gpu", require_acoustic=True)
    present = [(d, l) for d, l in [(cpu, "CPU"), (gpu, "GPU")] if d is not None]
    if not present:
        print("  grila 3D: lipsesc CSV-urile - rulează RX.Bench.Grid pe CPU și GPU")
        return

    fig = plt.figure(figsize=(6.5 * len(present), 5.5))
    for i, (df, lab) in enumerate(present, start=1):
        a = df.groupby(["cell_cm", "grid_cells"])["fps"].median().reset_index()
        ax = fig.add_subplot(1, len(present), i, projection="3d")
        ax.plot_trisurf(a["cell_cm"], a["grid_cells"], a["fps"], cmap="viridis", edgecolor="none", alpha=0.9)
        ax.set_xlabel("Dimensiune celulă (cm)")
        ax.set_ylabel("Număr de celule (grilă)")
        ax.set_zlabel("FPS")
        ax.set_title(f"Performanță grilă - {lab}")
    save(fig, "perf_grila_3d.png", section="performanta")


if __name__ == "__main__":
    print("Grafic performanta (grila 3D):")
    main()
