"""Paritate GPU vs CPU: backend-ul GPU reproduce solverul CPU (de referință) sub toleranță?

Grafic: eroarea relativă a fiecărui caz raportată la toleranța lui (sub 1 = trece) - o singură axă
compară teste cu toleranțe diferite (leapfrog 1e-2, blast 1e-3/1e-2, impuls 1e-3, streaming 1e-5).
Tabel LaTeX (ASCII, pentru lucrare) cu erorile brute.

Intrare:  data/gpu_parity.csv  (test,case,steps,rel_error,tolerance,pass) - generat de make_gpu_parity_csv.py
Ieșire:   graphs/acuratete/acuratete_paritate_gpu.png + graphs/acuratete/tabel_paritate_gpu.tex
"""
from _common import load_csv, save, ROOT
import matplotlib.pyplot as plt
import numpy as np


def _fmt(x):
    return f"{x:.1e}".replace(".", ",") if x == x else "-"   # 1,2e-03 ; NaN -> '-'


def write_table(df):
    out = ROOT / "graphs" / "acuratete"
    out.mkdir(parents=True, exist_ok=True)
    lines = [
        r"\begin{table}[th]", r"\footnotesize\centering",
        r"\caption{Paritatea backend-ului acustic GPU fata de solverul CPU de referinta: eroarea "
        r"relativa pe caz, toleranta si rezultatul.}",
        r"\label{tab:paritate-gpu}",
        r"\begin{tabular}{@{}l l r r r c@{}}", r"\toprule",
        r"\textbf{Test} & \textbf{Caz} & \textbf{Pasi} & \textbf{Eroare rel.} & \textbf{Toleranta} & \textbf{Trece} \\",
        r"\midrule",
    ]
    for _, r in df.iterrows():
        s = r.get("steps", "")
        steps = f"{int(s)}" if str(s).strip() not in ("", "nan") else ""
        trece = "DA" if int(r["pass"]) == 1 else "NU"
        lines.append(rf"{r['test']} & {r['case']} & {steps} & {_fmt(r['rel_error'])} & {_fmt(r['tolerance'])} & {trece} \\")
    lines += [r"\bottomrule", r"\end{tabular}", r"\end{table}", ""]
    (out / "tabel_paritate_gpu.tex").write_text("\n".join(lines))
    print("  -> graphs/acuratete/tabel_paritate_gpu.tex")


def main():
    df = load_csv("../data/gpu_parity.csv")
    if df is None:
        print("  paritate GPU: lipseste data/gpu_parity.csv - ruleaza comenzile RX.GPU* in PIE + make_gpu_parity_csv.py")
        return
    write_table(df)

    # graficul foloseste doar cazurile cu eroare/toleranta numerice (smoke test n-are eroare)
    g = df.dropna(subset=["rel_error", "tolerance"]).copy()
    g = g[g["tolerance"] > 0]
    if not len(g):
        print("  paritate GPU: niciun caz cu eroare numerica pentru grafic (doar tabelul a fost scris)")
        return
    g["ratio"] = g["rel_error"] / g["tolerance"]
    g["label"] = g["test"].astype(str) + ": " + g["case"].astype(str)
    g = g.iloc[::-1]  # primul caz sus

    colors = ["#2ca02c" if int(p) == 1 else "#d62728" for p in g["pass"]]
    fig, ax = plt.subplots(figsize=(8, 0.42 * len(g) + 1.6))
    y = np.arange(len(g))
    ax.barh(y, g["ratio"], color=colors)
    ax.axvline(1.0, color="k", ls="--", lw=1.2, label="Toleranță")
    ax.set_xscale("log")
    ax.set_yticks(y); ax.set_yticklabels(g["label"], fontsize=8)
    ax.set_xlabel("Eroare relativă / toleranță  (sub 1 = trece)")
    ax.set_title("Paritate GPU vs CPU: marja față de toleranță")
    ax.legend(loc="lower right")
    save(fig, "acuratete_paritate_gpu.png", section="acuratete")


if __name__ == "__main__":
    print("Grafic acuratete (paritate GPU):")
    main()
