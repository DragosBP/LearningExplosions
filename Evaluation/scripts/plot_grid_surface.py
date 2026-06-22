"""Performanta grilei acustice: FPS in functie de dimensiunea celulei si extinderea grilei -
harta de caldura CPU vs GPU (mai lizibila decat o suprafata 3D rara).

Axele sunt cei doi parametri reglati de sweep (dimensiune celula x extindere grila); numarul de celule
de voxeli (costul real) e adnotat in fiecare casuta. Celula goala = pasul acustic a fost sarit pe CPU
(bugetul de celule depasit) -> GPU o ruleaza, CPU nu.

Intrare:  data/bench_grid_<cpu|gpu>.csv  (cell_cm, grid_cells, fps, ...)
Iesire:   graphs/performanta/perf_grila_3d.png
"""
from _common import load_perf, save
import matplotlib.pyplot as plt
import numpy as np


def _kfmt(n):
    """Numar de celule compact: 4k, 262k, 1.2M."""
    if n >= 1e6:
        return f"{n / 1e6:.1f}M"
    if n >= 1e3:
        return f"{n / 1e3:.0f}k"
    return f"{n:.0f}"


def _extent_m(grid_cells, cell_cm):
    """Extinderea grilei (m) din numarul de celule si dimensiunea celulei (celule_pe_axa = N^(1/3))."""
    cpa = round(grid_cells ** (1.0 / 3.0))
    return round(cpa * cell_cm / 200.0 * 2) / 2.0   # rotunjit la 0.5 m


def main():
    cpu = load_perf("grid", "cpu", require_acoustic=True)
    gpu = load_perf("grid", "gpu", require_acoustic=True)
    present = [(d, l) for d, l in [(cpu, "CPU"), (gpu, "GPU")] if d is not None and len(d)]
    if not present:
        print("  grila: lipsesc CSV-urile - ruleaza RX.Bench.Grid pe CPU si GPU")
        return

    cells = sorted({float(c) for d, _ in present for c in d["cell_cm"].unique()})
    exts = sorted({_extent_m(int(gc), float(cc))
                   for d, _ in present for gc, cc in zip(d["grid_cells"], d["cell_cm"])})
    allfps = np.concatenate([d["fps"].to_numpy(float) for d, _ in present])
    vmin, vmax = float(np.nanmin(allfps)), float(np.nanmax(allfps))
    rng = (vmax - vmin) or 1.0
    cmap = plt.cm.viridis.copy()
    cmap.set_bad("#e8e8e8")   # casute fara date (sarit pe CPU) -> gri deschis

    fig, axes = plt.subplots(1, len(present), figsize=(5.9 * len(present), 4.6), squeeze=False)
    im = None
    # lasam loc in dreapta pentru bara de culoare (nu peste subgrafice)
    fig.subplots_adjust(left=0.06, right=0.87, bottom=0.12, top=0.91, wspace=0.16)
    for ax, (df, lab) in zip(axes[0], present):
        a = df.copy()
        a["ext"] = [_extent_m(int(gc), float(cc)) for gc, cc in zip(a["grid_cells"], a["cell_cm"])]
        g = a.groupby(["ext", "cell_cm"]).agg(fps=("fps", "median"),
                                              cells=("grid_cells", "median")).reset_index()
        M = np.full((len(exts), len(cells)), np.nan)
        Ncel = {}
        for r in g.itertuples():
            ei, ci = exts.index(r.ext), cells.index(float(r.cell_cm))
            M[ei, ci] = r.fps
            Ncel[(ei, ci)] = int(r.cells)

        im = ax.imshow(np.ma.masked_invalid(M), origin="lower", aspect="auto",
                       cmap=cmap, vmin=vmin, vmax=vmax)
        ax.set_xticks(range(len(cells))); ax.set_xticklabels([f"{c:.0f}" for c in cells])
        ax.set_yticks(range(len(exts))); ax.set_yticklabels([f"{e:.0f}" for e in exts])
        ax.set_xlabel("Dimensiune celulă (cm)")
        ax.set_ylabel("Extindere grilă (m)")
        ax.set_title(f"Performanță grilă - {lab}")
        for ei in range(len(exts)):
            for ci in range(len(cells)):
                v = M[ei, ci]
                if np.isnan(v):
                    ax.text(ci, ei, "sărit\n(buget)", ha="center", va="center",
                            fontsize=8, color="#888888")
                    continue
                tc = "white" if (v - vmin) / rng < 0.55 else "black"
                ax.text(ci, ei, f"{v:.0f} FPS\n{_kfmt(Ncel[(ei, ci)])} cel.",
                        ha="center", va="center", fontsize=8.5, color=tc)

    cbar_ax = fig.add_axes([0.90, 0.12, 0.015, 0.79])   # [stanga, jos, latime, inaltime] in fractiuni
    fig.colorbar(im, cax=cbar_ax, label="FPS (median)")
    save(fig, "perf_grila_3d.png", section="performanta", tight=False)


if __name__ == "__main__":
    print("Grafic performanta (grila - harta de caldura):")
    main()
