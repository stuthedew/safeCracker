"""Precision of the load cell noise figure in the self-test, by window length.

The self-test reports the peak-to-peak range of the raw samples (machine.cpp,
tickResetting). For white noise of RMS sigma, the range of N samples has mean
d2(N)*sigma and a spread that falls with N. This prints both for the windows
in the evidence: 250 ms (this firmware), 5 s (Prusa MK4 self-test countdown),
10 s (Klipper LOAD_CELL_DIAGNOSTIC), at 80 samples/s.
"""
import numpy as np

rng = np.random.default_rng(1)
RATE = 80  # samples/s, HX711 at RATE high
for label, seconds in [("250 ms", 0.25), ("1 s", 1.0), ("5 s", 5.0), ("10 s", 10.0)]:
    n = int(round(seconds * RATE))
    x = rng.standard_normal((20000, n))
    r = x.max(axis=1) - x.min(axis=1)
    s = x.std(axis=1, ddof=1)
    print(f"{label:>6}: N={n:4d}  range mean {r.mean():.2f} sigma, "
          f"range CV {r.std()/r.mean()*100:4.1f}%, RMS estimate CV {s.std()/s.mean()*100:4.1f}%")
