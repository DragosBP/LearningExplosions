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


# --- Curatarea datelor de performanta -------------------------------------------------------------
# Plafoane de refresh/VSync de respins: cadrele fixate la 1000/Hz sunt artefact (FPS plafonat), nu
# incarcare reala. Listam doar plafoane PESTE orice incarcare reala de aici (~80 FPS la gol), ca sa
# nu stergem din greseala cadre legitime de ~60 FPS.
PERF_CAPS_HZ = (120.0, 144.0, 240.0)

# Coloanele care identifica un NIVEL (toate randurile unui nivel le impart); restul sunt masuratori.
LEVEL_KEYS = ["config", "scenario", "variant", "n_explosions", "n_objects", "grid_cells", "cell_cm"]


def capped_mask(df, eps=0.06):
    """Masca booleana: cadrele fixate la un plafon de refresh (frame_ms ~ 1000/Hz)."""
    m = pd.Series(False, index=df.index)
    if "frame_ms" in df.columns:
        for hz in PERF_CAPS_HZ:
            m |= (df["frame_ms"] - 1000.0 / hz).abs() < eps
    return m


def drop_capped(df, eps=0.06):
    """Elimina cadrele individuale fixate la un plafon de refresh (frame_ms ~ 1000/Hz)."""
    if df is None or "frame_ms" not in df.columns:
        return df
    return df[~capped_mask(df, eps)]


def clean_perf(df, max_capped_frac=0.5, min_frames=6):
    """Curatare SIGURA pentru orice metrica. Elimina cadrele plafonate, dar e CONSTIENTA DE NIVEL:
      - daca un nivel e plafonat MAJORITAR (peste max_capped_frac), eliminam tot nivelul (altfel
        mediana ar fi calculata din cateva cadre rebele - inselator);
      - altfel eliminam doar cadrele plafonate;
      - eliminam si nivelele ramase cu prea putine cadre valide (min_frames).
    FPS/memorie/frame_ms raman valide chiar daca pasul acustic a fost sarit -> NU le eliminam aici."""
    if df is None:
        return None
    capped = capped_mask(df)
    keys = [k for k in LEVEL_KEYS if k in df.columns]
    if keys and len(df):
        # dropna=False: 'variant' e gol (NaN) la scenariile non-hibrid; altfel acele randuri ar
        # capata NaN la transform si ar fi eliminate toate.
        frac = df.assign(_c=capped).groupby(keys, dropna=False)["_c"].transform("mean")
        keep = (frac <= max_capped_frac) & (~capped)
        df = df[keep]
        if len(df):
            cnt = df.groupby(keys, dropna=False)["frame_ms"].transform("size")
            df = df[cnt >= min_frames]
    else:
        df = df[~capped]
    return df.reset_index(drop=True)


def valid_acoustic(df):
    """Pastreaza doar randurile cu o masuratoare acustica reala pe firul de joc (CPU, voxel_ms>0).
    De folosit DOAR pentru graficele de cost acustic (defalcare pe etape), nu pentru FPS/memorie.
    GPU e exceptat: pasul acustic ruleaza pe placa video (in afara firului de joc), deci voxel_ms
    e ~0 prin constructie - costul apare in frame_ms."""
    if df is None:
        return df
    cfg = str(df["config"].iloc[0]) if ("config" in df.columns and len(df)) else ""
    if cfg == "cpu" and {"voxel_ms", "n_explosions"} <= set(df.columns):
        df = df[~((df["n_explosions"] > 0) & (df["voxel_ms"] <= 0.0))]
    return df.reset_index(drop=True)


def load_perf(scenario, config, require_acoustic=False):
    """Incarca + curata (plafon eliminat) un CSV de performanta: bench_<scenario>_<config>.csv.
    require_acoustic=True pastreaza doar nivelele cu pas acustic real masurat (vezi valid_acoustic);
    pe GPU e no-op (acolo voxel_ms e ~0 prin constructie), deci GPU pastreaza toate nivelele."""
    df = clean_perf(load_csv(DATA / f"bench_{scenario}_{config}.csv"))
    return valid_acoustic(df) if require_acoustic else df


def save(fig, name, section="", tight=True):
    """Salveaza figura in graphs/<section>/ (sectiunea testata: acuratete, performanta...).
    tight=False: sare peste tight_layout + crop-ul bbox 'tight' (care taie etichetele 3D, ex. axa z) -
    in acel caz controlezi marginile manual prin subplots_adjust inainte de apel."""
    folder = OUT / section if section else OUT
    folder.mkdir(parents=True, exist_ok=True)
    out = folder / name
    if tight:
        fig.tight_layout()
    fig.savefig(out, dpi=DPI, bbox_inches="tight" if tight else None)
    plt.close(fig)
    print(f"  -> {out.relative_to(ROOT)}")
