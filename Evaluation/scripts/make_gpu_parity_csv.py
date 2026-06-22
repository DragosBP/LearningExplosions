"""Extrage rezultatele de paritate GPU vs CPU din log-ul UE -> data/gpu_parity.csv.

Ruleaza in PIE comenzile (vezi WINDOWS_HANDOFF_C_D.md):
  RX.GPUParity   RX.GPUBlastParity   RX.GPUImpulseParity   RX.GPUSmokeTest
apoi da log-ul acestui script. Fara argument, cauta cel mai recent <Proiect>/Saved/Logs/*.log.
(Paritatea de streaming, RX.GPUStreamParity, nu e inclusa in raport.) Etichetele cazurilor sunt in romana.

  python make_gpu_parity_csv.py [cale/catre/log.log]

Schema iesirii (vezi si _common.py):  test,case,steps,rel_error,tolerance,pass
Liniile cu DOUA erori (impuls + presiune) devin DOUA randuri ('... - impuls' / '... - presiune').
"""
import sys
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent          # Evaluation/
PROJECT = ROOT.parent                                   # radacina proiectului UE
NUM = r"[-+]?[0-9]*\.?[0-9]+(?:[eE][-+]?[0-9]+)?"       # numar (inclusiv 1.2e-05)

# (regex, test_label, tolerance_or_None_if_in_log, are_two_errors)
PATTERNS = [
    (re.compile(rf"RX GPU parity \[(?P<case>[^\]]+)\] (?P<pass>PASS|FAIL): (?P<dim>\d+)\^3 grid, "
                rf"(?P<steps>\d+) steps -> peak={NUM} Pa, maxAbsErr={NUM}, relErr=(?P<rel>{NUM})"),
     "Leapfrog FDTD", 1e-2, False),
    (re.compile(rf"RX GPU blast parity \[(?P<case>[^\]]+)\] (?P<pass>PASS|FAIL): (?P<dim>\d+)\^3, "
                rf"(?P<steps>\d+) steps, nonlin=\d+ -> peak={NUM} Pa, maxAbsErr={NUM}, "
                rf"relErr=(?P<rel>{NUM}) \(tol (?P<tol>{NUM})\)"),
     "Camp de blast", None, False),
    (re.compile(rf"RX GPU impulse parity \[(?P<case>[^\]]+)\] (?P<pass>PASS|FAIL): (?P<dim>\d+)\^3, "
                rf"(?P<steps>\d+) steps -> impulse peakJ={NUM} relErr=(?P<relJ>{NUM}) \| "
                rf"probe peak={NUM} relErr=(?P<relP>{NUM})"),
     "Impuls + presiune", 1e-3, True),
    (re.compile(r"RX GPU smoke test: (?P<pass>PASS|FAIL)"),
     "Smoke test", None, "smoke"),
]
# (Paritatea de streaming, RX.GPUStreamParity, e exclusa intentionat din raport.)

# Etichete de caz in romana (logul UE le emite in engleza).
CASE_RO = {
    "air": "aer", "slab": "perete rigid",
    "sphere": "sferic", "cylinder": "cilindric",
    "sphere-linear": "sferic-liniar", "cylinder-linear": "cilindric-liniar",
    "sphere-nonlinear": "sferic-neliniar", "cylinder-nonlinear": "cilindric-neliniar",
}


def newest_log():
    logs = sorted((PROJECT / "Saved" / "Logs").glob("*.log"), key=lambda p: p.stat().st_mtime)
    return logs[-1] if logs else None


def main():
    log = Path(sys.argv[1]) if len(sys.argv) > 1 else newest_log()
    if not log or not log.exists():
        print(f"  [eroare] log negasit: {log}. Da calea: python make_gpu_parity_csv.py <log>")
        return
    text = log.read_text(errors="ignore")
    rows = []  # (test, case, steps, rel, tol, pass)
    for rx, test, tol_fixed, mode in PATTERNS:
        for m in rx.finditer(text):
            g = m.groupdict()
            passed = g["pass"] == "PASS"
            if mode == "smoke":
                rows.append((test, "compute readback", "", "", "", passed)); continue
            steps = g["steps"]
            tol = tol_fixed if tol_fixed is not None else float(g["tol"])
            case_ro = CASE_RO.get(g["case"], g["case"])
            if mode is True:  # doua erori -> doua randuri
                for suffix, key in [("impuls", "relJ"), ("presiune", "relP")]:
                    rel = float(g[key])
                    rows.append((test, f"{case_ro} - {suffix}", steps, rel, tol, rel < tol))
            else:
                rel = float(g["rel"])
                rows.append((test, case_ro, steps, rel, tol, rel < tol))

    if not rows:
        print(f"  [atentie] nicio linie de paritate gasita in {log.name}. Ai rulat comenzile RX.GPU* in PIE?")
        return

    out = ROOT / "data" / "gpu_parity.csv"
    lines = ["test,case,steps,rel_error,tolerance,pass"]
    for test, case, steps, rel, tol, ok in rows:
        rel_s = "" if rel == "" else repr(float(rel))
        tol_s = "" if tol == "" else repr(float(tol))
        lines.append(f"{test},{case},{steps},{rel_s},{tol_s},{int(bool(ok))}")
    out.write_text("\n".join(lines) + "\n")
    npass = sum(1 for r in rows if r[5])
    print(f"  -> {out.relative_to(ROOT)}  ({len(rows)} cazuri, {npass} trec)")
    print("     Acum: python plot_gpu_parity.py")


if __name__ == "__main__":
    print("Extrag paritatea GPU din log:")
    main()
