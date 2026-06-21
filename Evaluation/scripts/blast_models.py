"""Modele empirice publicate de suprapresiune de varf (free-air, sferic), in functie de Z (m/kg^(1/3)).
Toate intorc suprapresiunea in kPa. Folosite pentru a compara modelul implementat (Kinney-Graham) cu
celelalte corelatii acceptate din literatura -- o comparatie cu mai multe referinte, nu una singura.

Surse (de citat in lucrare):
  Kinney-Graham : Kinney & Graham, "Explosive Shocks in Air", 2nd ed., Springer 1985  (= modelul implementat)
  Mills         : Mills (1987), "The design of concrete structures to resist explosions and weapon effects"
  Brode         : Brode (1959), "Blast wave from a spherical charge", Phys. Fluids 2(2):217
  Sadovsky      : Sadovskiy (2004 / orig. 1952), correlatia clasica (valida ~ 1 <= Z <= 15)
  Henrych       : Henrych (1979), "The Dynamics of Explosion and Its Use", Elsevier (piecewise, 0.05<=Z<=10)
"""
import numpy as np

P0_kPa = 101.325


def kinney_graham(Z):
    Z = np.asarray(Z, float)
    num = 1.0 + (Z / 4.5) ** 2
    den = (np.sqrt(1.0 + (Z / 0.048) ** 2) * np.sqrt(1.0 + (Z / 0.32) ** 2)
           * np.sqrt(1.0 + (Z / 1.35) ** 2))
    return P0_kPa * 808.0 * num / den


def mills(Z):
    Z = np.asarray(Z, float)
    return 1772.0 / Z ** 3 - 114.0 / Z ** 2 + 108.0 / Z


def brode(Z):
    Z = np.asarray(Z, float)
    near = 6.7 / Z ** 3 + 1.0                                   # bar, pentru Pso > 10 bar
    far = 0.975 / Z + 1.455 / Z ** 2 + 5.85 / Z ** 3 - 0.019    # bar, 0.1 < Pso < 10 bar
    return np.where(near > 10.0, near, far) * 100.0             # bar -> kPa


def sadovsky(Z):
    Z = np.asarray(Z, float)
    return (0.084 / Z + 0.27 / Z ** 2 + 0.7 / Z ** 3) * 1000.0  # MPa -> kPa


def kinney_graham_impulse(Z):
    # Scaled positive (specific) impulse i_s/W^(1/3), Kinney & Graham (1985). Returns kPa*ms (for W = 1 kg).
    # VERIFY formula + units against Kinney & Graham, "Explosive Shocks in Air" (kinney2013explosive):
    # the coefficients (0.067 / 0.23 / 1.55) are confirmed, but an authoritative verbatim form was not
    # available online, so the exact structure + the bar*ms -> kPa*ms unit factor are cross-checked only
    # against the code's own i+ (same order of magnitude). Adjust the constant/units if your source differs.
    Z = np.asarray(Z, float)
    bar_ms = 0.067 * np.sqrt(1.0 + (Z / 0.23) ** 4) / (Z ** 2 * (1.0 + (Z / 1.55) ** 3) ** (1.0 / 3.0))
    return bar_ms * 100.0  # bar*ms -> kPa*ms


def henrych(Z):
    # Piecewise (Henrych 1979), result in bar (x10^5 Pa); ranges are continuous at Z=0.3 and Z=1.
    Z = np.asarray(Z, float)
    bar = np.where(
        Z < 0.3,
        14.0717 / Z + 5.5397 / Z ** 2 - 0.3572 / Z ** 3 + 0.00625 / Z ** 4,
        np.where(Z < 1.0,
                 6.1938 / Z - 0.3262 / Z ** 2 + 2.1324 / Z ** 3,
                 0.662 / Z + 4.05 / Z ** 2 + 3.288 / Z ** 3))
    return bar * 100.0  # bar -> kPa


# Modele de referinta pentru comparatie (eticheta -> functie). Kinney-Graham e modelul implementat.
MODELS = {
    "Mills (1987)": mills,
    "Brode (1959)": brode,
    "Sadovsky": sadovsky,
    "Henrych (1979)": henrych,
}
