"""The live trace before and after the load cell is calibrated."""
from __future__ import annotations

from safecracker_dashboard.robot import Robot
from safecracker_dashboard.ui import charts


def _robot_with_samples(n: int, period_us: int, bad_from: int | None = None) -> Robot:
    r = Robot(lambda: None)
    for i in range(n):
        f = 32 | (4 if bad_from is not None and i >= bad_from else 0)
        r._handle({"t": "d", "s": 1000 + i, "us": 5_000_000 + i * period_us, "st": 0, "a": 0.0,
                   "raw": 8388607 if f & 4 else 400 + i % 7, "f": f})
    return r


def test_without_calibration_the_trace_draws_counts():
    r = _robot_with_samples(200, 11_677)
    opts = charts.trace_options(r)
    assert opts["yAxis"][0]["name"] == "Load cell (counts, not calibrated)"
    assert opts["series"][0]["data"][-1][1] == 400 + 199 % 7


def test_with_calibration_the_trace_draws_torque():
    r = _robot_with_samples(200, 11_677)
    r._handle({"t": "set", "k": "lc_cnt_per_mnm", "v": 3758, "u": "counts/mN.m", "layer": "robot"})
    r._handle({"t": "set", "k": "lc_ref_tare", "v": 400, "u": "counts", "layer": "robot"})
    opts = charts.trace_options(r)
    assert opts["yAxis"][0]["name"] == "Torque (mN·m)"
    assert abs(opts["series"][0]["data"][-1][1] - (199 % 7) / 3758) < 1e-4


def test_the_title_gives_the_sample_rate_over_10_s_and_the_bad_samples():
    r = _robot_with_samples(1000, 12_500, bad_from=990)  # 80 a second, 12.5 s
    text = charts.trace_options(r)["title"]["text"]
    assert text == "80.0 samples/s over the last 10 s, 10 bad"
