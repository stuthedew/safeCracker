"""Feasibility check: where should a reading stop?

A reading turns the dial at the measurement feed rate from inside the contact
region toward a contact point. Free-running torque is flat; past the contact
point it rises. The robot fits two lines and takes their intersection.

This script asks: if the reading stops when the torque has risen by `rise`
above the baseline measured at the start of that reading, how repeatable is
the fitted contact point? It uses the same fit as the firmware (every split
tried, two least-squares lines, smallest residual sum of squares).

Inputs (design document, "Feasibility calculations" and test T4):
  noise   0.11 mN.m RMS per sample (HX711 at 80 SPS on the 82 mm arm)
  step    0.045 deg between samples (1 number/s, 100 graduations, 80 SPS)
  slope   0.55 mN.m/deg, the gentlest contact slope the design accepts
  pass    standard deviation of the contact point <= 0.13 deg (test T3)
Assumptions (mine): 5 deg of free-running travel before the contact point;
baseline = mean of the first 1 deg; noise is white.
"""
import numpy as np

rng = np.random.default_rng(1)
NOISE, STEP, FREE_DEG, BASE_DEG, MIN_PER_LINE = 0.11, 0.045, 5.0, 1.0, 3


def fit_breakpoint(x, y):
    n = len(x)
    cx, cy = np.cumsum(x), np.cumsum(y)
    cxx, cxy, cyy = np.cumsum(x * x), np.cumsum(x * y), np.cumsum(y * y)

    def line(n_, sx, sy, sxx, sxy, syy):
        vxx = sxx - sx * sx / n_
        vxy = sxy - sx * sy / n_
        vyy = syy - sy * sy / n_
        with np.errstate(divide="ignore", invalid="ignore"):
            b = vxy / vxx
        a = (sy - b * sx) / n_
        return a, b, np.maximum(vyy - b * vxy, 0.0)

    k = np.arange(MIN_PER_LINE, n - MIN_PER_LINE + 1)  # points 0..k-1 left
    a1, b1, r1 = line(k, cx[k - 1], cy[k - 1], cxx[k - 1], cxy[k - 1], cyy[k - 1])
    a2, b2, r2 = line(n - k, cx[-1] - cx[k - 1], cy[-1] - cy[k - 1],
                      cxx[-1] - cxx[k - 1], cxy[-1] - cxy[k - 1], cyy[-1] - cyy[k - 1])
    i = np.nanargmin(r1 + r2)
    return (a1[i] - a2[i]) / (b2[i] - b1[i])


def one_reading(slope, rise):
    """Returns (fitted contact point, degrees turned past the true one)."""
    n_free = int(FREE_DEG / STEP)
    n_max = n_free + int((rise / slope + 10.0) / STEP)
    x = np.arange(n_max) * STEP - FREE_DEG          # contact point at x = 0
    y = np.where(x > 0, slope * x, 0.0) + rng.normal(0, NOISE, n_max)
    n_base = int(BASE_DEG / STEP)
    base = y[:n_base].mean()
    over = np.nonzero(y[n_base:] - base >= rise)[0]
    stop = n_base + over[0] + 1
    return fit_breakpoint(x[:stop], y[:stop]), x[stop - 1]


print("slope   rise    SD of contact point   early stops   mean travel past contact")
print("mN.m/deg mN.m   deg                   of 2000       deg")
for slope in (0.55, 2.0):
    for rise in (0.5, 1.0, 1.5, 2.0, 2.5, 3.0, 4.0):
        res = np.array([one_reading(slope, rise) for _ in range(2000)])
        early = int((res[:, 1] < 0).sum())  # stopped before the contact point
        ok = res[res[:, 1] >= 0]
        print(f"{slope:5.2f}   {rise:4.1f}    {ok[:, 0].std():6.3f}                {early:5d}"
              f"         {ok[:, 1].mean():5.2f}")
