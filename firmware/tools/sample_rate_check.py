"""Feasibility check: how many load cell samples a second do readings need?

Design: docs/firmware-architecture.md, "How many samples a second the robot
needs (8 Dec)". Run from the repository root:
    python3 firmware/tools/sample_rate_check.py [trials]
It prints, for each noise model, dial speed and contact slope, the standard
deviation and mean error (deg) of the fitted contact point at each rate.

Model (hardware-agnostic): a sigma-delta converter runs its modulator at FM
and decimates with a sinc^K filter to the output rate fs. Noise is white at the
modulator with a fixed density, set so that sinc4 at 80 SPS gives 0.11 mN.m RMS
per sample (the design's noise figure). Case "fixed" instead adds 0.11 mN.m to
every output sample whatever the rate (no white-noise trade-off).
Reading: free-running line, contact point, slope s; stop when the load is
`rise` above the mean of the first 1 deg, then `confirm` deg more; the
firmware's two-line fit (every split, least squares). Angle of each sample:
true angle at (sample time - group delay), i.e. latency calibrated (T9).
"""
import sys
import numpy as np

FM = 10240.0
NOISE80 = 0.11
rng = np.random.default_rng(7)


def fit_breakpoint(x, y, m=3):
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

    k = np.arange(m, n - m + 1)
    a1, b1, r1 = line(k, cx[k - 1], cy[k - 1], cxx[k - 1], cxy[k - 1], cyy[k - 1])
    a2, b2, r2 = line(n - k, cx[-1] - cx[k - 1], cy[-1] - cy[k - 1],
                      cxx[-1] - cxx[k - 1], cxy[-1] - cxy[k - 1], cyy[-1] - cyy[k - 1])
    i = np.nanargmin(r1 + r2)
    return (a1[i] - a2[i]) / (b2[i] - b1[i])


def sinc_decimate(x, D, K):
    y = x
    for _ in range(K):
        c = np.cumsum(np.concatenate(([0.0], y)))
        y = (c[D:] - c[:-D]) / D          # moving average, length D
    return y[::D], (K * (D - 1)) / 2.0     # output, group delay in fine samples


def density_for(K):
    # white density giving NOISE80 RMS at 80 SPS with sinc^K
    D = int(FM / 80)
    h = np.ones(D) / D
    g = h
    for _ in range(K - 1):
        g = np.convolve(g, h)
    sigma_fine = NOISE80 / np.sqrt((g * g).sum())
    return sigma_fine


def reading(fs, v, slope, free, rise=2.0, confirm=0.5, K=4, case="white",
            stair=False):
    D = int(round(FM / fs))
    travel = free + rise / slope + confirm + 3.0
    T = travel / v + K * D / FM + 0.5
    n = int(T * FM)
    t = np.arange(n) / FM
    theta = v * t - free                     # contact point at theta = 0
    if stair:                                # 3200 microsteps/rev
        d = 360.0 / 3200
        theta = np.floor((v * t) / d) * d - free
    tau = np.where(theta > 0, slope * theta, 0.0)
    if case == "white":
        tau = tau + rng.normal(0, SIGMA_FINE[K], n)
    y, gd = sinc_decimate(tau, D, K)
    # output j covers fine samples [j*D, j*D + K*(D-1)]; centre = j*D + gd
    idx = np.arange(len(y)) * D + gd
    keep = idx < n
    y, idx = y[keep], idx[keep]
    x = v * (idx / FM) - free                # angle at (time - group delay)
    if case == "fixed":
        y = y + rng.normal(0, NOISE80, len(y))
    # drop the first K outputs (filter fill), as the firmware's settling rule
    y, x = y[K:], x[K:]
    nb = max(1, int(np.searchsorted(x, x[0] + 1.0)))
    base = y[:nb].mean()
    over = np.nonzero(y[nb:] - base >= rise)[0]
    if len(over) == 0:
        return np.nan, 0
    stop_i = nb + over[0]
    end = np.searchsorted(x, x[stop_i] + confirm)
    end = min(end, len(x))
    if end - 0 < 8:
        return np.nan, 0
    return fit_breakpoint(x[:end], y[:end]), x[stop_i]


SIGMA_FINE = {k: density_for(k) for k in (3, 4)}

if __name__ == "__main__":
    trials = int(sys.argv[1]) if len(sys.argv) > 1 else 400
    rates = (20, 32, 40, 64, 80, 128, 160)
    print("model  deg/s  slope  rate:SD/mean error (deg)")
    for case in ("white", "fixed"):
        for v, slope in ((3.6, 0.6), (1.8, 0.45), (3.6, 2.0)):
            row = []
            for fs in rates:
                res = np.array([reading(fs, v, slope, 3.0, case=case)
                                for _ in range(trials)])
                ok = res[(res[:, 1] >= 0) & ~np.isnan(res[:, 0])][:, 0]
                row.append(f"{fs}:{ok.std():.3f}/{ok.mean():+.3f}")
            print(case, v, slope, " ".join(row), flush=True)
