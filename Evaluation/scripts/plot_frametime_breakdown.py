"""Defalcarea timpului pe cadru pe etape (solver analitic / pas voxel acustic / restul). CPU vs GPU.

Folosește cel mai încărcat nivel dintr-un CSV de performanță disponibil (preferință: bench_both).
IMPORTANT (CPU vs GPU): pe CPU pasul acustic e cronometrat pe firul de joc (voxel_ms). Pe GPU el
rulează pe placa video, în afara firului de joc, deci voxel_ms ≈ 0 - costul acustic GPU e cuprins în
frame_ms (apare în 'restul cadrului'). De aceea bara GPU NU are o felie 'voxel' separată; comparați
înălțimea totală a barelor (= frame_ms).

Intrare:  data/bench_both_<cpu|gpu>.csv  (sau bench_objects_* dacă lipsește)
Ieșire:   graphs/performanta/perf_defalcare_cadru.png
"""
from _common import load_perf, valid_acoustic, save
import matplotlib.pyplot as plt
import numpy as np


def _busiest(df, label):
    """(solver, voxel, other) la nivelul cel mai încărcat. Pe CPU alegem doar nivele cu o
    măsurătoare acustică reală (voxel_ms>0); pe GPU costul acustic e în frame_ms, nu în voxel_ms."""
    d = df.copy()
    if label == "CPU":
        va = valid_acoustic(d)
        if va is not None and len(va):
            d = va
    d["load"] = d.get("n_explosions", 0) + d.get("n_objects", 0)
    top = d[d["load"] == d["load"].max()]
    solver = float(top["solver_ms"].median())
    voxel = float(top["voxel_ms"].median())
    frame = float(top["frame_ms"].median())
    other = max(0.0, frame - solver - voxel)
    return solver, voxel, other


def _pick(stem):
    return load_perf(stem, "cpu"), load_perf(stem, "gpu")


def main():
    stem = "both"
    cpu, gpu = _pick(stem)
    if (cpu is None or not len(cpu)) and (gpu is None or not len(gpu)):
        stem = "objects"
        cpu, gpu = _pick(stem)
    present = [(d, l) for d, l in [(cpu, "CPU"), (gpu, "GPU")] if d is not None and len(d)]
    if not present:
        print("  defalcare cadru: lipsesc CSV-urile de performanță")
        return

    labels = [l for _, l in present]
    parts = [_busiest(d, l) for d, l in present]
    solver = [p[0] for p in parts]
    voxel = [p[1] for p in parts]
    other = [p[2] for p in parts]

    x = np.arange(len(labels))
    fig, ax = plt.subplots()
    ax.bar(x, solver, label="Solver analitic", color="#1f77b4")
    ax.bar(x, voxel, bottom=solver, label="Pas voxel acustic (fir de joc, doar CPU)", color="#d62728")
    ax.bar(x, other, bottom=np.array(solver) + np.array(voxel),
           label="Restul cadrului (inclusiv acustic GPU)", color="#7f7f7f")
    ax.set_xticks(x); ax.set_xticklabels(labels)
    ax.set_ylabel("Timp pe cadru (ms)")
    ax.set_title(f"Defalcarea timpului pe cadru (încărcare maximă, scenariu '{stem}')")
    ax.legend()

    # Adnotare: pe GPU pasul acustic nu apare în voxel_ms (rulează în afara firului de joc).
    if any(l == "GPU" for _, l in present):
        ax.text(0.5, -0.18,
                "Pe GPU pasul acustic rulează pe placa video (în afara firului de joc): costul e "
                "cuprins în frame_ms\n(felia „restul cadrului”), nu în voxel_ms. Comparați înălțimea "
                "totală a barelor.",
                transform=ax.transAxes, ha="center", va="top", fontsize=8, color="#444444")
    save(fig, "perf_defalcare_cadru.png", section="performanta")


if __name__ == "__main__":
    print("Grafic performanta (defalcare cadru):")
    main()
