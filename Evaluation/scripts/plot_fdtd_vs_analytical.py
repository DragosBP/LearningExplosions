"""Acuratețe: legea de atenuare a solverului FDTD vs. legea ideală de împrăștiere sferică (normalizat).

Se compară atenuarea NORMALIZATĂ a impulsului FDTD (flux de impuls) cu legea ideală de împrăștiere
sferică (1/R²) în funcție de rază. Normalizarea elimină scara arbitrară a câmpului de voxeli și arată
dacă solverul numeric reproduce împrăștierea sferică din câmp liber.

Intrare:  data/fdtd_vs_analytical.csv  (radius_m, fdtd_norm, analytical_norm, rel_error)
Ieșire:   graphs/acuratete/acuratete_fdtd_vs_analitic.png
"""
from _common import load_csv, save, COL_CALC, COL_REF
import matplotlib.pyplot as plt


def main():
    df = load_csv("../data/fdtd_vs_analytical.csv")
    if df is None:
        print("  FDTD vs analitic: lipsește data/fdtd_vs_analytical.csv - rulează Dump_FDTDvsAnalytical")
        return
    df = df.sort_values("radius_m")

    fig, (ax1, ax2) = plt.subplots(2, 1, figsize=(8, 7), height_ratios=[3, 1], sharex=True)
    ax1.plot(df["radius_m"], df["analytical_norm"], "o-", color=COL_REF, label="Lege de împrăștiere sferică (1/R²)")
    ax1.plot(df["radius_m"], df["fdtd_norm"], "s--", color=COL_CALC, label="FDTD (flux de impuls)")
    ax1.set_ylabel("Atenuare normalizată")
    ax1.set_title("FDTD: reproducerea împrăștierii sferice în câmp liber")
    ax1.set_yscale("log")
    ax1.legend()

    ax2.plot(df["radius_m"], df["rel_error"] * 100.0, "d-", color="#7f7f7f")
    ax2.axhline(0, color="k", lw=0.6)
    ax2.set_ylabel("Eroare (%)")
    ax2.set_xlabel("Rază (m)")
    save(fig, "acuratete_fdtd_vs_analitic.png", section="acuratete")


if __name__ == "__main__":
    print("Grafic acuratete (FDTD vs analitic):")
    main()
