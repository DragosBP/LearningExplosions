"""Comun pentru toate scripturile de grafice (etichete in romana, stil, incarcare CSV).

Schema CSV (contract intre harness-ul C++ si scripturile Python):

  PERFORMANTA  (data/bench_<scenariu>_<cpu|gpu>.csv) -- o linie per cadru esantionat:
    config,scenario,variant,n_explosions,n_objects,grid_cells,cell_cm,
    fps,frame_ms,mem_mb,solver_ms,voxel_ms,break_events,active_explosions

  ACURATETE:
    data/accuracy_curves.csv     : geometry,Z,Pso_kPa,tplus_ms,b,i_plus_kPa_ms,i_drag_kPa_ms,i_neg_kPa_ms
    data/fdtd_vs_analytical.csv   : radius_m,fdtd_kPa,analytical_kPa,rel_error
    data/throw_calibration.csv    : case,Z,computed,unit
    data/gpu_parity.csv           : test,case,steps,rel_error,tolerance,pass

  REFERINTA:
    reference/kingery_bulmash.csv : geometry,Z,Pso_kPa,i_plus_kPa_ms,tplus_ms   (linii '#' ignorate)
    reference/rigby_table2.csv    : case,Z,reference,unit,note                   (linii '#' ignorate)
"""
from pathlib import Path
import matplotlib
matplotlib.use("Agg")  # fara fereastra; salvam direct in fisier
import matplotlib.pyplot as plt
import pandas as pd

ROOT = Path(__file__).resolve().parent.parent          # Evaluation/
DATA = ROOT / "data"
REF = ROOT / "reference"
OUT = ROOT / "graphs"
OUT.mkdir(exist_ok=True)

DPI = 200  # rezolutie pentru lucrare
plt.rcParams.update({
    "figure.figsize": (8, 5),
    "font.size": 11,
    "axes.grid": True,
    "grid.alpha": 0.3,
    "axes.titlesize": 12,
    "legend.framealpha": 0.9,
})

# Culori consecvente pentru CPU/GPU si calculat/referinta
COL_CPU = "#1f77b4"
COL_GPU = "#d62728"
COL_CALC = "#1f77b4"
COL_REF = "#2ca02c"


def load_csv(path, comment="#"):
    """Incarca un CSV, ignorand liniile de comentariu. Intoarce None daca lipseste."""
    p = Path(path)
    if not p.exists():
        print(f"  [lipsa] {p.name} -- sari peste (ruleaza testul/benchmark-ul care il produce)")
        return None
    df = pd.read_csv(p, comment=comment, skipinitialspace=True)
    df.columns = [c.strip() for c in df.columns]
    return df


def save(fig, name, section=""):
    """Salveaza figura in graphs/<section>/ (sectiunea testata: acuratete, performanta...)."""
    folder = OUT / section if section else OUT
    folder.mkdir(parents=True, exist_ok=True)
    out = folder / name
    fig.tight_layout()
    fig.savefig(out, dpi=DPI, bbox_inches="tight")
    plt.close(fig)
    print(f"  -> {out.relative_to(ROOT)}")
