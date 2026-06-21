"""Tabel comparativ: suprapresiunea de varf (kPa) data de modelul implementat (Kinney-Graham) si de
alte corelatii publicate (Mills, Brode, Sadovsky) la Z = 1, 2, 5, 10, plus abaterea (spread) intre modele.

Iesire:  data/pso_model_comparison.csv  +  graphs/acuratete/tabel_pso_modele.tex  (snippet LaTeX, ASCII)
Tabelul LaTeX e in ASCII (fara diacritice), ca sa se potriveasca cu textul tezei; graficele au diacritice.
"""
from pathlib import Path
import numpy as np
import pandas as pd
import blast_models as bm

ROOT = Path(__file__).resolve().parent.parent
ZS = [1.0, 2.0, 5.0, 10.0]
# eticheta -> functie; primul e modelul implementat
MODELS = {"Kinney-Graham (implementat)": bm.kinney_graham,
          "Mills (1987)": bm.mills,
          "Brode (1959)": bm.brode,
          "Sadovsky": bm.sadovsky,
          "Henrych (1979)": bm.henrych}


def fmt(x):
    s = f"{x:.0f}" if abs(x) >= 100 else f"{x:.1f}"
    return s.replace(".", ",")   # zecimale cu virgula (conventie romaneasca)


def main():
    rows = {name: [float(fn(np.array([z]))[0]) for z in ZS] for name, fn in MODELS.items()}
    df = pd.DataFrame(rows, index=[f"Z={z:g}" for z in ZS]).T   # modele pe randuri, Z pe coloane
    # abaterea intre modele la fiecare Z: (max - min) / medie * 100
    spread = [(df[c].max() - df[c].min()) / df[c].mean() * 100.0 for c in df.columns]

    df.to_csv(ROOT / "data" / "pso_model_comparison.csv")
    print(df.round(1).to_string())
    print("Abatere (%):", [round(s, 1) for s in spread])

    # --- snippet LaTeX (ASCII) ---
    head = " & ".join([f"$Z={z:g}$" for z in ZS])
    lines = [
        r"\begin{table}[th]",
        r"\footnotesize\centering",
        r"\caption{Suprapresiunea de varf (kPa) prezisa de modelul implementat si de alte corelatii "
        r"publicate, la cateva distante scalate (aer liber, sferic).}",
        r"\label{tab:pso-modele}",
        r"\begin{tabular}{@{}l r r r r@{}}",
        r"\toprule",
        rf"\textbf{{Model}} & {head} \\",
        r"\midrule",
    ]
    for name in MODELS:
        vals = " & ".join(fmt(v) for v in df.loc[name])
        lines.append(rf"{name} & {vals} \\")
    lines += [
        r"\midrule",
        r"\textbf{Abatere intre modele (\%)} & " + " & ".join(fmt(s) for s in spread) + r" \\",
        r"\bottomrule",
        r"\end{tabular}",
        r"\end{table}",
    ]
    tex = "\n".join(lines) + "\n"
    out_dir = ROOT / "graphs" / "acuratete"
    out_dir.mkdir(parents=True, exist_ok=True)
    (out_dir / "tabel_pso_modele.tex").write_text(tex)
    print("\n-> data/pso_model_comparison.csv\n-> graphs/acuratete/tabel_pso_modele.tex")


if __name__ == "__main__":
    print("Tabel comparativ Pso (4 modele):")
    main()
