"""Compromisul hibrid: costul metodei doar-analitice vs. analitic + acustic. CPU vs GPU.

Intrare:  data/bench_hybrid_<cpu|gpu>.csv  (coloana 'variant': analytic_only | full)
Ieșire:   graphs/performanta/perf_compromis_hibrid.png
"""
from _common import load_csv, save, COL_CPU, COL_GPU
import matplotlib.pyplot as plt
import numpy as np

VAR_RO = {"analytic_only": "doar analitic", "full": "analitic + acustic"}


def main():
    cpu = load_csv("../data/bench_hybrid_cpu.csv")
    gpu = load_csv("../data/bench_hybrid_gpu.csv")
    present = [(d, l, c) for d, l, c in [(cpu, "CPU", COL_CPU), (gpu, "GPU", COL_GPU)] if d is not None]
    if not present:
        print("  compromis hibrid: lipsesc CSV-urile - rulează RX.Bench.Hybrid pe CPU și GPU")
        return

    variants = ["analytic_only", "full"]
    x = np.arange(len(variants))
    width = 0.8 / max(1, len(present))
    fig, ax = plt.subplots()
    for i, (df, lab, col) in enumerate(present):
        vals = [df[df["variant"] == v]["frame_ms"].median() for v in variants]
        ax.bar(x + i * width, vals, width, label=lab, color=col)
    ax.set_xticks(x + width * (len(present) - 1) / 2)
    ax.set_xticklabels([VAR_RO[v] for v in variants])
    ax.set_ylabel("Timp pe cadru (ms)")
    ax.set_title("Compromis realism / performanță: costul metodei acustice")
    ax.legend()
    save(fig, "perf_compromis_hibrid.png", section="performanta")


if __name__ == "__main__":
    print("Grafic performanta (compromis hibrid):")
    main()
