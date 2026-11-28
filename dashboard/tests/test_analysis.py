from __future__ import annotations

import random

import pytest

from safecracker_dashboard import analysis


def rows_with_contact(bp_deg: float, n: int = 300, noise: float = 20.0):
    rng = random.Random(4)
    rows = []
    for i in range(n):
        a = 50.0 + i * 0.1
        raw = 100000 + 5 * a + (17000 * 0.9 * (a - bp_deg) if a > bp_deg else 0) + rng.gauss(0, noise)
        rows.append((i, i * 12500, i, a, raw, 0))
    return rows


def test_fit_finds_the_breakpoint():
    pytest.importorskip("piecewise_regression")
    fit = analysis.fit_reading(rows_with_contact(72.0), number=lambda a: a * 100 / 360)
    assert fit["status"] == "ok"
    assert abs(fit["bp_deg"] - 72.0) < 0.05
    assert abs(fit["cp"] - 20.0) < 0.02


def test_samples_not_for_fit_are_left_out():
    rows = [(r[0], r[1], r[2], r[3], r[4], 1) for r in rows_with_contact(72.0)]
    assert analysis.fit_reading(rows)["status"] == "too_few_points"
