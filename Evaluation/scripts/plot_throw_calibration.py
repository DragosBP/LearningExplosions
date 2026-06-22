"""Calibrarea aruncării: impulsul net (motorul aruncării) calculat vs. referința Rigby, în funcție de Z.

Intrare:  data/throw_calibration.csv (Z, i_plus_kPa_ms, i_net_kPa_ms), reference/rigby_table2.csv
Ieșire:   graphs/acuratete/calibrare_aruncare.png
"""
from _common import load_csv, save, COL_CALC, COL_REF
import matplotlib.pyplot as plt


def main():
    calc = load_csv("../data/throw_calibration.csv")
    ref = load_csv("../reference/rigby_table2.csv")
    if calc is None:
        print("  calibrare aruncare: lipsește data/throw_calibration.csv - rulează Dump_ThrowCalibration")
        return
    calc = calc.sort_values("Z")

    fig, ax = plt.subplots()
    ax.loglog(calc["Z"], calc["i_plus_kPa_ms"], "-", color="#7f7f7f", label="i+ (difracție)")
    ax.loglog(calc["Z"], calc["i_net_kPa_ms"], "-", color=COL_CALC, label="Impuls net (aruncare)")
    if ref is not None and "reference" in ref.columns:
        rr = ref[ref["reference"].notna()]
        if len(rr):
            ax.loglog(rr["Z"], rr["reference"], "o", color=COL_REF,
                      label="Rigby 2014, impuls negativ reflectat (ec.4)")
    ax.set_xlabel("Distanța scalată Z (m/kg^(1/3))")
    ax.set_ylabel("Impuls specific (kPa·ms)")
    ax.set_title("Calibrarea aruncării (model) și impulsul negativ de referință")
    ax.legend()
    # Avertisment de marime: referinta Rigby e impuls NEGATIV REFLECTAT (emisferic la sol), o marime
    # DIFERITA de impulsul incident in camp liber al modelului de aruncare - context de forma, nu validare.
    ax.text(0.5, -0.16,
            "Referința Rigby = impuls negativ REFLECTAT (emisferic la sol); modelul = impuls INCIDENT în "
            "câmp liber.\nMărimi diferite - curba Rigby e context de formă pentru termenul de sucțiune, nu o "
            "validare directă.",
            transform=ax.transAxes, ha="center", va="top", fontsize=8, color="#444444")
    save(fig, "calibrare_aruncare.png", section="acuratete")


if __name__ == "__main__":
    print("Grafic acuratete (calibrare aruncare):")
    main()
