"""The laptop's own fit of a reading: two straight lines and their breakpoint.

piecewise-regression (Pilgrim 2021, https://doi.org/10.21105/joss.03859),
the package the dashboard design names and firmware/host/tests/sil_test.py
compares with the robot's fit. Load cell counts against dial angle; the
samples the robot leaves out of its own fit (not for fit, unpaired) are left
out here too (machine.cpp, the reading's sample filter).
"""
from __future__ import annotations

import threading
import warnings

from . import protocol

# Imported with this module, when the dashboard starts, not at the first fit.
# The first import of piecewise-regression runs about 1.7 s of Python. Run
# inside the first fit, it ran in the fit's thread during a Manual cycle and
# held Python's global interpreter lock, which lets one thread run Python at a
# time (https://docs.python.org/3/glossary.html#term-global-interpreter-lock).
# The event loop then sent no ping for up to 0.4 s, and the robot ended the
# cycle with `heartbeat` (tests/test_simulator.py, the Manual cycles test,
# run 8 at a time on a 4-core machine, 11 Dec 2026).
try:
    import numpy as np
    import piecewise_regression
except ImportError:  # the fit reports no_package
    np = None
    piecewise_regression = None

MIN_POINTS = 12
_lock = threading.Lock()  # the package draws its start value from numpy's global generator


def fit_reading(rows: list[tuple], number=None) -> dict:
    """rows are (s, us, st, a, raw, f), `a` in degrees. `number` turns an
    angle into a dial number, or is None when the dial zero is not known."""
    keep = [r for r in rows if r[5] & (protocol.F_NOT_FOR_FIT | protocol.F_UNPAIRED) == 0]
    if len(keep) < MIN_POINTS:
        return {"status": "too_few_points", "n": len(keep)}
    if piecewise_regression is None:
        return {"status": "no_package", "n": len(keep)}
    x = np.array([r[3] for r in keep], dtype=float)
    y = np.array([r[4] for r in keep], dtype=float)
    if np.ptp(x) <= 0:
        return {"status": "no_travel", "n": len(keep)}
    with _lock, warnings.catch_warnings():
        warnings.simplefilter("ignore")  # the package's Davies test warns on short, clean lines
        np.random.seed(1)
        try:
            fit = piecewise_regression.Fit(x, y, n_breakpoints=1, n_boot=0)
            res = fit.get_results()
        except Exception as e:  # noqa: BLE001 - a fit that fails is a result
            return {"status": "no_breakpoint", "n": len(keep), "error": str(e)}
    est = res.get("estimates")
    if not res.get("converged") or not est:
        return {"status": "no_breakpoint", "n": len(keep)}
    bp = float(est["breakpoint1"]["estimate"])
    const = float(est["const"]["estimate"])
    a1 = float(est["alpha1"]["estimate"])
    b1 = float(est["beta1"]["estimate"])
    rms = float(np.sqrt(res["rss"] / len(keep)))
    out = {"status": "ok", "n": len(keep), "bp_deg": round(bp, 4), "const": const, "alpha1": a1,
           "alpha2": a1 + b1, "rms_counts": rms, "x0": float(x.min()), "x1": float(x.max())}
    cp = number(bp) if number else None
    out["cp"] = None if cp is None else round(cp, 3)
    return out


def line_at(fit: dict, x_deg: float) -> float:
    """The fitted load cell counts at an angle in degrees."""
    bp = fit["bp_deg"]
    return fit["const"] + fit["alpha1"] * x_deg + (fit["alpha2"] - fit["alpha1"]) * max(x_deg - bp, 0.0)
