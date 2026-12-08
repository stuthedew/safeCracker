"""The Final-turn stop rise rule (stop_rise.py) on known numbers."""
from __future__ import annotations

import json
import math

import numpy as np
import pytest

from safecracker_dashboard import stop_rise as sr


def test_k1_matches_the_nist_examples():
    # NIST e-Handbook 7.2.6.3: N 43, p 0.90, confidence 0.99 gives 1.8740 from
    # the noncentral t and 1.8752 from Natrella's formulas; N 6 gives 4.4111
    # and 5.2808.
    assert sr.k1_factor(43, 0.90, 0.99) == pytest.approx(1.8740, abs=5e-4)
    assert sr.k1_factor(6, 0.90, 0.99) == pytest.approx(4.4111, abs=5e-4)
    assert sr.k1_natrella(43, 0.90, 0.99) == pytest.approx(1.8752, abs=5e-4)
    assert sr.k1_natrella(6, 0.90, 0.99) == pytest.approx(5.2808, abs=5e-4)


def test_the_coverage_is_one_false_opening_in_twenty_runs_of_96_turns():
    assert sr.COVERAGE == pytest.approx(0.99947, abs=1e-5)
    assert sr.COVERAGE ** 96 == pytest.approx(0.95)
    # The dialing-procedure note's figures (Natrella) and the exact ones.
    for n, natrella in ((10, 5.45), (20, 4.54), (40, 4.07), (80, 3.80)):
        assert sr.k1_natrella(n) == pytest.approx(natrella, abs=0.05)
        assert sr.k1_factor(n) >= sr.k1_natrella(n)  # the approximation is the lower one here


def test_the_limit_covers_the_share_p_with_the_stated_confidence():
    """Monte Carlo: of many samples of 20 normal values, about 95% give a
    limit above the population's p quantile."""
    rng = np.random.default_rng(1)
    q = 3.2719  # the standard normal quantile at p = 0.99947 (z_p)
    assert q == pytest.approx(float(sr.stats.norm.ppf(sr.COVERAGE)), abs=1e-3)
    k1 = sr.k1_factor(20)
    x = rng.standard_normal((20000, 20))
    covered = (x.mean(axis=1) + k1 * x.std(axis=1, ddof=1)) >= q
    assert covered.mean() == pytest.approx(0.95, abs=0.005)


def test_too_few_turns_give_no_limit():
    r = sr.upper_limit([5000] * 10 + [6000] * 9)
    assert r.limit_unm is None and "19 turns" in r.why_none


def test_normal_rises_give_mean_plus_k1_sd_rounded_up():
    rng = np.random.default_rng(7)
    x = np.round(rng.normal(5000, 400, 30))
    r = sr.upper_limit(x)
    assert r.box_cox is None and r.shapiro_p >= sr.NORMAL_ALPHA
    expect = x.mean() + sr.k1_factor(30) * x.std(ddof=1)
    assert r.limit_unm == math.ceil(expect)


def test_skewed_rises_are_transformed_and_the_limit_turned_back():
    rng = np.random.default_rng(3)
    x = np.round(np.exp(rng.normal(np.log(5000), 0.6, 40)))  # lognormal: Box-Cox lambda near 0
    r = sr.upper_limit(x)
    assert r.shapiro_p_raw < sr.NORMAL_ALPHA  # this seed is clearly skewed
    assert r.box_cox is not None and abs(r.box_cox) < 0.4
    assert r.shapiro_p >= sr.NORMAL_ALPHA
    gm = math.exp(np.log(x).mean())
    y = sr.special.boxcox(x / gm, r.box_cox)
    back = sr.special.inv_boxcox(y.mean() + sr.k1_factor(40) * y.std(ddof=1), r.box_cox) * gm
    assert r.limit_unm == math.ceil(back)
    assert r.limit_unm > x.max()


def test_a_box_cox_lambda_at_the_end_of_the_range_gives_no_limit():
    """Rises with a small spread beside their level and one high value, as the
    simulator's wheel pack gave on 7 Dec 2026: the plot straightens a little
    more with every lower lambda, so the best one is the end of the range."""
    x = [3188, 3196, 3273, 3282, 3305, 3310, 3337, 3339, 3343, 3346, 3349, 3360, 3361, 3364, 3380, 3386, 3387,
         3390, 3407, 3440, 3440, 3619]
    r = sr.upper_limit(x)
    assert r.shapiro_p_raw < sr.NORMAL_ALPHA
    assert r.box_cox == -2 and r.limit_unm is None and "end of the range" in r.why_none


def test_two_groups_of_turns_give_no_limit():
    x = [3000] * 15 + [3010, 2990, 3005, 2995] + [9000] * 15 + [9010, 8990, 9005, 8995]
    r = sr.upper_limit(x)
    assert r.limit_unm is None and "not normal" in r.why_none


def _result(limit_unm, watch_mnps=750, grad=100, run_cur_ma=None):
    r = sr.Result(sr.Group(watch_mnps, grad, run_cur_ma), 20, 0)
    r.limit_unm = limit_unm
    return r


def test_the_overshoot_is_the_notes_13_mnm_per_sample():
    # dialing-procedure.md: 0.38 N·m/° x 0.034° per 12.5 ms sample at 0.75 number/s.
    r = sr.ceiling(_result(20000), base_unm=30000, torque_lim_unm=300000, latency_us=0)
    assert r.overshoot_unm == pytest.approx(13000, rel=0.01)
    assert r.ceiling_ok is True
    # 50 ms of load cell latency: 5 times as long.
    r = sr.ceiling(_result(20000), base_unm=30000, torque_lim_unm=300000, latency_us=50000)
    assert r.overshoot_unm == pytest.approx(65000, rel=0.01)


def test_a_limit_without_room_names_the_watch_speed_that_fits():
    r = sr.ceiling(_result(260000), base_unm=30000, torque_lim_unm=300000, latency_us=0)
    assert r.ceiling_ok is False and r.fastest_mnps is not None
    # At that speed the overshoot just fits.
    fits = sr.ceiling(_result(260000, watch_mnps=r.fastest_mnps), 30000, 300000, 0)
    assert fits.ceiling_ok is True
    assert sr.ceiling(_result(260000, watch_mnps=r.fastest_mnps + 2), 30000, 300000, 0).ceiling_ok is False
    # A lower run current makes the motor softer: less overshoot.
    half = sr.ceiling(_result(20000, run_cur_ma=840), 30000, 300000, 0)
    assert half.overshoot_unm == pytest.approx(6500, rel=0.01)


def test_older_firmware_without_base_unm_is_not_checked():
    r = sr.ceiling(_result(20000), base_unm=None, torque_lim_unm=300000, latency_us=0)
    assert r.ceiling_ok is None and "base_unm" in r.ceiling_why


def _wire(folder, lines):
    folder.mkdir(parents=True)
    with open(folder / "wire.jsonl", "w") as f:
        for m in lines:
            f.write(json.dumps({"ts": 0, "dir": "rx", "msg": m}) + "\n")


def _trial(s, peak, n=(10, 20, 30), base=30000):
    return {"t": "evt", "code": "trial", "s": s, "ph": 8, "n": list(n), "opened": False, "peak_unm": peak,
            "base_unm": base}


def test_turns_are_grouped_by_their_settings_and_counted_once(tmp_path):
    sets = [{"t": "set", "k": k, "v": v} for k, v in
            (("grad", 100), ("feed_mnps", 750), ("fin_mnps", None), ("run_cur_ma", 1200),
             ("torque_lim_unm", 300000), ("lc_latency_us", 0))]
    turns = [_trial(i, 5000 + 37 * (i % 7) - 23 * (i % 5)) for i in range(24)]
    _wire(tmp_path / "a", sets + [{"t": "evt", "code": "run_file", "ok": True, "run": 4}] + turns)
    # The same run seen again in a second folder, and one turn at another watch speed.
    _wire(tmp_path / "b", sets + turns[:5] + [{"t": "set", "k": "fin_mnps", "v": 500}, _trial(99, 4000)])
    got, problems = sr.collect([tmp_path])
    assert problems == [] and len(got) == 25
    results = sr.analyse(got)
    assert [r.n for r in results] == [24, 1]
    main = results[0]
    assert main.group == sr.Group(750, 100, 1200)
    assert main.limit_unm is not None and main.ceiling_ok is True
    assert results[1].group.watch_mnps == 500 and results[1].limit_unm is None
    text = sr.report(results)
    assert f"Set fin_stop_unm to {main.limit_unm}" in text and "1 turns met no stop" in text


def test_the_command_writes_the_turns_and_the_plot(tmp_path, capsys):
    rng = np.random.default_rng(5)
    sets = [{"t": "set", "k": "grad", "v": 100}, {"t": "set", "k": "feed_mnps", "v": 750}]
    _wire(tmp_path / "runs" / "x", sets + [_trial(i, int(v)) for i, v in enumerate(rng.normal(5000, 300, 22))])
    assert sr.main([str(tmp_path / "runs"), "--out", str(tmp_path / "out")]) == 0
    assert "Set fin_stop_unm to" in capsys.readouterr().out
    assert len((tmp_path / "out" / "turns.csv").read_text().splitlines()) == 23
    assert (tmp_path / "out" / "normal-plot-1.png").stat().st_size > 1000
