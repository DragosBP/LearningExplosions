"""Acuratețe: suprapresiunea de vârf și impulsul calculate vs. mai multe referințe, în funcție de Z.

Free-air: modelul implementat (Kinney-Graham) e suprapus peste mai multe corelații publicate
(Mills, Brode, Sadovsky) - o comparație cu mai multe referințe, nu una singură. Surface: comparat cu
punctele de referință Kingery-Bulmash din reference/kingery_bulmash.csv.

Intrare:  data/accuracy_curves.csv (calculat), reference/kingery_bulmash.csv, scripts/blast_models.py
Ieșire:   graphs/acuratete/acuratete_pso_freeair.png, acuratete_pso_surface.png, acuratete_impuls.png,
          acuratete_decadere.png
"""
from _common import load_csv, save, COL_CALC, COL_REF
import blast_models as bm
import matplotlib.pyplot as plt
import numpy as np

GEOM_RO = {"freeair": "aer liber (sferică)", "surface": "la sol (emisferică)"}
ZLABEL = "Distanța scalată Z (m/kg^(1/3))"
# Karlos 2016, free-air incident, valori publicate la limita Z=2 (din suita de teste)
KARLOS_FA_INCIDENT = [(1.999, 2.49), (2.001, 2.42)]


def plot_freeair(fa):
    fig, (ax1, ax2) = plt.subplots(2, 1, figsize=(8, 7), height_ratios=[3, 1], sharex=True)
    Z = fa["Z"].to_numpy(float)
    Pc = fa["Pso_kPa"].to_numpy(float)
    ax1.loglog(Z, Pc, "-", color=COL_CALC, lw=2.2, label="Implementat (Kinney-Graham)")
    for name, fn in bm.MODELS.items():
        ax1.loglog(Z, fn(Z), "--", lw=1.2, label=name)
    ax1.set_ylabel("Suprapresiune de vârf (kPa)")
    ax1.set_title("Suprapresiunea de vârf - aer liber: implementat vs. corelații publicate")
    ax1.legend()

    for name, fn in bm.MODELS.items():
        ax2.semilogx(Z, 100.0 * (fn(Z) - Pc) / Pc, "-", lw=1.2, label=name)
    ax2.axhline(0, color="k", lw=0.6)
    ax2.set_ylim(-60, 60)
    ax2.set_ylabel("Abatere vs.\nimplementat (%)")
    ax2.set_xlabel(ZLABEL)
    save(fig, "acuratete_pso_freeair.png", section="acuratete")


def plot_surface(su, ref):
    fig, (ax1, ax2) = plt.subplots(2, 1, figsize=(8, 7), height_ratios=[3, 1], sharex=True)
    ax1.loglog(su["Z"], su["Pso_kPa"], "-", color=COL_CALC, lw=2.2, label="Implementat (Kingery-Bulmash)")
    rr = None
    if ref is not None and "geometry" in ref.columns:
        rr = ref[(ref["geometry"] == "surface") & ref["Pso_kPa"].notna()]
        if len(rr):
            ax1.loglog(rr["Z"], rr["Pso_kPa"], "o", color=COL_REF, ms=8, label="Referință Kingery-Bulmash")
    ax1.set_ylabel("Suprapresiune de vârf (kPa)")
    ax1.set_title("Suprapresiunea de vârf - la sol (emisferică)")
    ax1.legend()
    if rr is not None and len(rr):
        interp = np.interp(rr["Z"], su["Z"], su["Pso_kPa"])
        ax2.plot(rr["Z"], 100.0 * (interp - rr["Pso_kPa"]) / rr["Pso_kPa"], "s-", color=COL_REF)
    ax2.axhline(0, color="k", lw=0.6)
    ax2.set_ylabel("Eroare (%)")
    ax2.set_xlabel(ZLABEL)
    save(fig, "acuratete_pso_surface.png", section="acuratete")


def plot_impuls(calc):
    # Comparatie NORMALIZATA: forma atenuarii i+(Z), implementat vs. Kinney-Graham. Normalizarea la o raza
    # de referinta din camp indepartat (Z ~ 5) elimina constanta de scara/unitati a formulei Kinney-Graham
    # (neverificata), lasand doar forma atenuarii - care depinde de termenii structurali confirmati.
    fa = calc[calc["geometry"] == "freeair"].sort_values("Z")
    if not len(fa):
        return
    Z = fa["Z"].to_numpy(float)
    ic = fa["i_plus_kPa_ms"].to_numpy(float)      # implementat (integrala Friedlander, Rigby 2014 Eq.6)
    ik = bm.kinney_graham_impulse(Z)              # referinta Kinney-Graham
    iref = int(np.argmin(np.abs(Z - 5.0)))        # raza de normalizare (camp indepartat)
    icn, ikn = ic / ic[iref], ik / ik[iref]

    fig, (ax1, ax2) = plt.subplots(2, 1, figsize=(8, 7), height_ratios=[3, 1], sharex=True)
    ax1.loglog(Z, icn, "-", color=COL_CALC, lw=2.2, label="Implementat (i+ Friedlander)")
    ax1.loglog(Z, ikn, "--", color=COL_REF, lw=1.6, label="Kinney-Graham (impuls)")
    ax1.set_ylabel("Impuls de difracție (normalizat)")
    ax1.set_title(f"Impulsul de difracție - aer liber: forma atenuării (normalizat la Z≈{Z[iref]:.0f})")
    ax1.legend()
    ax2.semilogx(Z, 100.0 * (icn - ikn) / ikn, "-", color="#7f7f7f")
    ax2.axhline(0, color="k", lw=0.6)
    ax2.set_ylim(-100, 100)
    ax2.set_ylabel("Abatere de formă\nvs. Kinney-Graham (%)")
    ax2.set_xlabel(ZLABEL)
    save(fig, "acuratete_impuls.png", section="acuratete")


def plot_decay(calc):
    fig, ax = plt.subplots()
    for geom, lab in [("freeair", "aer liber"), ("surface", "la sol")]:
        c = calc[calc["geometry"] == geom].sort_values("Z")
        if len(c):
            ax.semilogx(c["Z"], c["b"], "-", label=f"Implementat (Karlos) - {lab}")
    zs = [z for z, _ in KARLOS_FA_INCIDENT]
    bs = [b for _, b in KARLOS_FA_INCIDENT]
    ax.semilogx(zs, bs, "o", color=COL_REF, ms=9, label="Karlos 2016 (aer liber, ancore)")
    ax.set_xlabel(ZLABEL)
    ax.set_ylabel("Coeficient de decădere b")
    ax.set_title("Coeficientul de decădere b(Z): implementat (Karlos) vs. valori publicate")
    ax.legend()
    save(fig, "acuratete_decadere.png", section="acuratete")


def main():
    calc = load_csv("../data/accuracy_curves.csv")
    ref = load_csv("../reference/kingery_bulmash.csv")
    if calc is None:
        print("  acuratete: lipsește data/accuracy_curves.csv - rulează testul Dump_AnalyticalCurves")
        return

    fa = calc[calc["geometry"] == "freeair"].sort_values("Z")
    if len(fa):
        plot_freeair(fa)
    su = calc[calc["geometry"] == "surface"].sort_values("Z")
    if len(su):
        plot_surface(su, ref)

    plot_impuls(calc)   # i+ vs Kinney-Graham
    plot_decay(calc)    # b(Z) vs Karlos anchors


if __name__ == "__main__":
    print("Grafic acuratete (Pso multi-model, impuls):")
    main()
