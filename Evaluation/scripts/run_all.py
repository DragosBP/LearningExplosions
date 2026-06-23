"""Ruleaza toate scripturile de grafice. Lipsa unui CSV => acel grafic e sarit (cu mesaj), restul continua.
Ruleaza din folderul scripts/:  python run_all.py
"""
import importlib
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

MODULES = [
    "make_comparison_table",
    "plot_accuracy_curves",
    "plot_fdtd_vs_analytical",
    "plot_throw_calibration",
    "plot_decay_extra",
    "plot_gpu_parity",
    "plot_perf_scaling",
    "plot_grid_surface",
    "plot_frametime_breakdown",
    "plot_hybrid_tradeoff",
]


def main():
    for name in MODULES:
        print(f"\n== {name} ==")
        try:
            importlib.import_module(name).main()
        except Exception as e:  # un grafic care esueaza nu opreste restul
            print(f"  EROARE in {name}: {e}")
    print("\nGata. Graficele sunt grupate pe sectiuni in Evaluation/graphs/"
          " (acuratete/, performanta/, calitativ/).")


if __name__ == "__main__":
    main()
