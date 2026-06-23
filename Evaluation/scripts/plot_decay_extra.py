"""Doua grafice suplimentare pentru coeficientul de decadere b(Z):

  (a) acuratete_decadere_ancore.png - cele 4 curbe Karlos implementate (sferic/emisferic x incident/
      reflectat) cu valorile de frontiera publicate suprapuse (sferice: citate in lucrare 2,49/2,42 si
      3,70/3,69; emisferice: calculate din Karlos Tab. 2).
  (b) acuratete_decadere_kb.png - b emisferic incident implementat (Karlos) vs. b DEDUS INDEPENDENT din
      datele Kingery-Bulmash: pentru fiecare Z se rezolva i+ = Pso*t+*(1/b - (1-e^-b)/b^2) folosind
      Pso/t+/i+ din reference/kingery_bulmash.csv (datele pe care Karlos le-a ajustat).

Portarea polinomului Karlos reproduce iesirea C++ (DecayCoefficient) la ~0,001%.
"""
from _common import save, load_csv
import matplotlib.pyplot as plt
import numpy as np

# Coeficienti Karlos 2016 (ordine ascendenta C0..Cn), din ExplosionMathLibrary.cpp.
K = {
 'S_Inc_R1': (-1.21918, -1.02211, [-48.18977,-149.9999,-98.92512,62.44699,30.85296,-37.17606,15.40019,10.37512,-9.26648,9.01084,1.86709,0.15419,5.08837,1.0771,2.46682,3.61837,1.10167]),
 'S_Inc_R2': (0.91029, -1.30156, [-0.09812,1.35537,0.3035,-1.25125,-2.43775,-2.88558,6.77186,5.93303,-11.10183,7.47192,15.76656,-17.02748,-16.90636]),
 'S_Ref_R2': (-0.81111, -0.79605, [36.02749,131.07634,149.9999,24.5694,-45.12465,-1.25611,15.84096,-0.979,-0.1457,4.87916,2.68134,0.41271]),
 'H_Inc_R1': (-1.207, -0.6075, [-80.82064,-149.9999,5.86418,70.33463,-39.78227,1.36248,23.70363,-15.88316,9.64966,4.18554,-2.36102,6.42156,0.85025,2.47613,3.0465,2.12009,2.88949,1.1488]),
 'H_Inc_R2': (-0.47633, -0.40484, [-20.49905,-86.59057,-130.60904,-81.27717,14.4792,41.6428,-26.25798,-10.67766,26.18665,-16.53561,15.2393,18.91375,-21.4657,6.92392,14.999,0.06951]),
 'H_Ref_R1': (-1.39431, -1.131, [-35.3029,-99.999,-69.1698,22.58236,21.11283,-10.2301,2.92917,6.19783,-0.07562,3.04334,3.38368,0.80842]),
 'H_Ref_R2': (-0.88388, -0.40506, [-85.67879,-149.999,-0.2713,65.50689,-31.6652,-13.82701,23.51511,-3.1931,-1.94955,7.25556,1.90496,-0.39521]),
}
Z_B_SPH, Z_B_HEMI = 2.0, 2.5
ZLABEL = "Distanța scalată Z (m/kg^(1/3))"


def _Y(key, Z):
    K0, K1, C = K[key]
    U = K0 + K1 * np.log10(Z)
    y = C[-1]
    for c in reversed(C[:-1]):
        y = y * U + c
    return y


def b_spec(geom, tgt, Z):
    """Reproduce UExplosionMathLibrary::DecayCoefficient (inclusiv corectia reflectat sferic)."""
    Z = min(max(Z, 0.4), 40.0)
    if geom == 'S' and tgt == 'Inc':
        y = _Y('S_Inc_R1' if Z < Z_B_SPH else 'S_Inc_R2', Z)
    elif geom == 'S':                              # reflectat sferic: tinut la frontiera R2 sub Z=2
        y = _Y('S_Ref_R2', Z_B_SPH if Z < Z_B_SPH else Z)
    elif tgt == 'Inc':
        y = _Y('H_Inc_R1' if Z < Z_B_HEMI else 'H_Inc_R2', Z)
    else:
        y = _Y('H_Ref_R1' if Z < Z_B_HEMI else 'H_Ref_R2', Z)
    return min(max(10.0 ** y, 0.01), 50.0)


def curve(geom, tgt, Z):
    return np.array([b_spec(geom, tgt, z) for z in Z])


def solve_b(ratio):
    """b a.i. 1/b - (1-e^-b)/b^2 = ratio (monoton descrescator: f(0+)=0.5, f(inf)=0)."""
    f = lambda b: 1.0 / b - (1.0 - np.exp(-b)) / (b * b)
    lo, hi = 1e-4, 100.0
    for _ in range(100):
        m = 0.5 * (lo + hi)
        if f(m) > ratio:
            lo = m
        else:
            hi = m
    return 0.5 * (lo + hi)


def plot_anchors():
    Z = np.logspace(np.log10(0.4), np.log10(40.0), 240)
    fig, ax = plt.subplots()
    ax.semilogx(Z, curve('S', 'Inc', Z), "-",  color="#1f77b4", lw=2, label="Sferic, incident")
    ax.semilogx(Z, curve('S', 'Ref', Z), "--", color="#1f77b4", lw=1.6, label="Sferic, reflectat")
    ax.semilogx(Z, curve('H', 'Inc', Z), "-",  color="#2ca02c", lw=2, label="Emisferic, incident")
    ax.semilogx(Z, curve('H', 'Ref', Z), "--", color="#2ca02c", lw=1.6, label="Emisferic, reflectat")
    # ancore: sferice citate in lucrare; emisferice calculate din Karlos Tab. 2
    anc_x = [1.999, 2.001, 1.999, 2.001, 2.499, 2.501, 2.499, 2.501]
    anc_y = [2.49, 2.42, 3.70, 3.69,
             b_spec('H', 'Inc', 2.499), b_spec('H', 'Inc', 2.501),
             b_spec('H', 'Ref', 2.499), b_spec('H', 'Ref', 2.501)]
    ax.semilogx(anc_x, anc_y, "o", color="#d62728", ms=7, zorder=5,
                label="Valori de frontieră Karlos")
    ax.set_xlabel(ZLABEL)
    ax.set_ylabel("Coeficient de decădere b")
    ax.set_title("Coeficientul de decădere b(Z): cele patru curbe Karlos și valorile de frontieră")
    ax.legend(fontsize=9)
    save(fig, "acuratete_decadere_ancore.png", section="acuratete")


def plot_kb():
    ref = load_csv("../reference/kingery_bulmash.csv")
    if ref is None:
        print("  decadere KB: lipseste reference/kingery_bulmash.csv")
        return
    su = ref[(ref["geometry"] == "surface") & ref["i_plus_kPa_ms"].notna() & ref["tplus_ms"].notna()]
    su = su[su["Z"] >= 0.4].sort_values("Z")           # domeniul valid al modelului (Karlos: caution < 0.4)
    if not len(su):
        print("  decadere KB: lipsesc tripletele Pso/t+/i+ pentru suprafata")
        return
    Zk = su["Z"].to_numpy(float)
    bkb = np.array([solve_b(i / (p * t)) for i, p, t in
                    zip(su["i_plus_kPa_ms"], su["Pso_kPa"], su["tplus_ms"])])
    bkar = curve('H', 'Inc', Zk)

    fig, (ax1, ax2) = plt.subplots(2, 1, figsize=(8, 7), height_ratios=[3, 1], sharex=True)
    Zc = np.logspace(np.log10(0.4), np.log10(40.0), 240)
    ax1.semilogx(Zc, curve('H', 'Inc', Zc), "-", color="#1f77b4", lw=2,
                 label="Implementat (Karlos, emisferic incident)")
    ax1.semilogx(Zk, bkb, "o", color="#2ca02c", ms=8,
                 label="Dedus din datele Kingery-Bulmash")
    ax1.set_ylabel("Coeficient de decădere b")
    ax1.set_title("Coeficientul de decădere b(Z): implementat (Karlos) vs. dedus din date Kingery-Bulmash")
    ax1.legend(fontsize=9)
    ax2.semilogx(Zk, 100.0 * (bkb - bkar) / bkar, "s-", color="#7f7f7f")
    ax2.axhline(0, color="k", lw=0.6)
    ax2.set_ylim(-25, 25)
    ax2.set_ylabel("Abatere\nb_KB vs Karlos (%)")
    ax2.set_xlabel(ZLABEL)
    save(fig, "acuratete_decadere_kb.png", section="acuratete")


def main():
    plot_anchors()
    plot_kb()


if __name__ == "__main__":
    print("Grafice suplimentare decadere (ancore + KB):")
    main()
