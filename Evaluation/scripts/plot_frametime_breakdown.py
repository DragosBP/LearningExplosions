"""Defalcarea timpului pe cadru pe etape (solver analitic / pas voxel acustic / restul). CPU vs GPU.

Folosește cel mai încărcat nivel dintr-un CSV de performanță disponibil (preferință: bench_both).
Intrare:  data/bench_both_<cpu|gpu>.csv  (sau bench_objects_* dacă lipsește)
Ieșire:   graphs/performanta/perf_defalcare_cadru.png
"""
from _common import load_csv, save
import matplotlib.pyplot as plt
import numpy as np


def _busiest(df):
    df = df.copy()
    df["load"] = df.get("n_explosions", 0) + df.get("n_objects", 0)
    top = df[df["load"] == df["load"].max()]
    solver = top["solver_ms"].median()
    voxel = top["voxel_ms"].median()
    frame = top["frame_ms"].median()
    other = max(0.0, frame - solver - voxel)
    return solver, voxel, other


def _pick(stem):
    return load_csv(f"../data/bench_{stem}_cpu.csv"), load_csv(f"../data/bench_{stem}_gpu.csv")


def main():
    stem = "both"
    cpu, gpu = _pick(stem)
    if cpu is None and gpu is None:
        stem = "objects"
        cpu, gpu = _pick(stem)
    present = [(d, l) for d, l in [(cpu, "CPU"), (gpu, "GPU")] if d is not None]
    if not present:
        print("  defalcare cadru: lipsesc CSV-urile de performanță")
        return

    labels = [l for _, l in present]
    solver = [_busiest(d)[0] for d, _ in present]
    voxel = [_busiest(d)[1] for d, _ in present]
    other = [_busiest(d)[2] for d, _ in present]

    x = np.arange(len(labels))
    fig, ax = plt.subplots()
    ax.bar(x, solver, label="Solver analitic", color="#1f77b4")
    ax.bar(x, voxel, bottom=solver, label="Pas voxel (acustic)", color="#d62728")
    ax.bar(x, other, bottom=np.array(solver) + np.array(voxel), label="Restul cadrului", color="#7f7f7f")
    ax.set_xticks(x); ax.set_xticklabels(labels)
    ax.set_ylabel("Timp pe cadru (ms)")
    ax.set_title(f"Defalcarea timpului pe cadru (încărcare maximă, scenariu '{stem}')")
    ax.legend()
    save(fig, "perf_defalcare_cadru.png", section="performanta")


if __name__ == "__main__":
    print("Grafic performanta (defalcare cadru):")
    main()
