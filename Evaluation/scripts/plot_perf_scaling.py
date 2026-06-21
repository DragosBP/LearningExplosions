"""Performanță: FPS și memorie la creșterea numărului de obiecte / explozii / ambele. CPU vs GPU.

Intrare:  data/bench_objects_<cpu|gpu>.csv, bench_explosions_<cpu|gpu>.csv, bench_both_<cpu|gpu>.csv
Ieșire:   graphs/performanta/perf_obiecte.png, perf_explozii.png, perf_ambele_fps.png
"""
from _common import load_perf, save, COL_CPU, COL_GPU
import matplotlib.pyplot as plt
import numpy as np

REALTIME_FPS = 60.0  # pragul de timp real


def _agg(df, by):
    return df.groupby(by).agg(fps=("fps", "median"),
                              frame_ms=("frame_ms", "median"),
                              mem_mb=("mem_mb", "median")).reset_index()


def line_scenario(stem, xcol, xlabel, title, out):
    cpu = load_perf(stem, "cpu", require_acoustic=True)
    gpu = load_perf(stem, "gpu", require_acoustic=True)
    if cpu is None and gpu is None:
        print(f"  {stem}: lipsesc CSV-urile - rulează RX.Bench.{stem} pe CPU și GPU")
        return
    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(11, 4.5))
    for df, lab, col in [(cpu, "CPU", COL_CPU), (gpu, "GPU", COL_GPU)]:
        if df is None:
            continue
        a = _agg(df, xcol)
        ax1.plot(a[xcol], a["fps"], "o-", color=col, label=lab)
        ax2.plot(a[xcol], a["mem_mb"], "s-", color=col, label=lab)
    ax1.axhline(REALTIME_FPS, color="k", ls=":", lw=1, label=f"{int(REALTIME_FPS)} FPS (timp real)")
    ax1.set_xlabel(xlabel); ax1.set_ylabel("Cadre pe secundă (FPS)"); ax1.set_title(f"FPS - {title}"); ax1.legend()
    ax2.set_xlabel(xlabel); ax2.set_ylabel("Memorie (MB)"); ax2.set_title(f"Memorie - {title}"); ax2.legend()
    save(fig, out, section="performanta")


def heatmap_both():
    cpu = load_perf("both", "cpu", require_acoustic=True)
    gpu = load_perf("both", "gpu", require_acoustic=True)
    present = [(d, l) for d, l in [(cpu, "CPU"), (gpu, "GPU")] if d is not None]
    if not present:
        print("  ambele: lipsesc CSV-urile - rulează RX.Bench.Both pe CPU și GPU")
        return
    fig, axes = plt.subplots(1, len(present), figsize=(5.5 * len(present), 4.5), squeeze=False)
    for ax, (df, lab) in zip(axes[0], present):
        piv = df.groupby(["n_explosions", "n_objects"])["fps"].median().unstack()
        im = ax.imshow(piv.values, origin="lower", aspect="auto", cmap="viridis",
                       extent=[piv.columns.min(), piv.columns.max(), piv.index.min(), piv.index.max()])
        ax.set_xlabel("Număr de obiecte"); ax.set_ylabel("Număr de explozii")
        ax.set_title(f"FPS (median) - {lab}")
        fig.colorbar(im, ax=ax, label="FPS")
    save(fig, "perf_ambele_fps.png", section="performanta")


def main():
    line_scenario("objects", "n_objects", "Număr de obiecte", "o explozie", "perf_obiecte.png")
    line_scenario("explosions", "n_explosions", "Număr de explozii", "obiecte constante", "perf_explozii.png")
    heatmap_both()


if __name__ == "__main__":
    print("Grafice performanta (scalare):")
    main()
