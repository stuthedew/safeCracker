"""The review panel's situations (review_panel.py): empty, opening, showing,
failed, and what the panels show, mark and say in each."""
from __future__ import annotations

import asyncio
from pathlib import Path
from types import SimpleNamespace

import pytest

from safecracker_dashboard import review
from safecracker_dashboard.review_panel import Empty, Failed, Opening, ReviewPanel, Showing

ONE, TWO = Path("/x/run-1-a.scr"), Path("/x/run-2-b.scr")


class FakeRun:
    """Stands in for a RunReview: two readings, at 10 s and 50 s of 60 s."""

    def __init__(self, path: Path):
        self.folder = path.with_suffix("")
        self.fit_done = 0
        self.readings = [SimpleNamespace(n=n, epoch=0, s1=s1) for n, s1 in ((1, 10), (2, 50))]

    def write_tables(self) -> None:
        pass

    def timeline(self) -> dict:
        return {"t": [0.0, 60.0]}

    def marks(self, _tl) -> list:
        return [{"t": 1.0}]

    def t_of(self, _tl, _epoch, s1) -> float:
        return float(s1)


@pytest.fixture
def panel(monkeypatch) -> ReviewPanel:
    monkeypatch.setattr(review, "load", FakeRun)
    return ReviewPanel()


def fail(monkeypatch, err: Exception) -> None:
    def load(_path):
        raise err
    monkeypatch.setattr(review, "load", load)


def test_nothing_is_open_at_first(panel):
    assert isinstance(panel.now, Empty)
    assert (panel.shown, panel.marked, panel.status) == (None, None, "Pick a run to read it.")
    assert panel.pick(1) is None


def test_a_run_opened_is_shown_and_its_fits_are_counted(panel):
    run = asyncio.run(panel.open(ONE))
    assert isinstance(panel.now, Showing) and panel.shown is run
    assert (panel.marked, run.t, run.sel, run.marks) == ("run-1-a.scr", 15.0, None, [{"t": 1.0}])
    assert panel.status == "Laptop fits: 0 of 2 readings"
    run.rv.fit_done = 2
    assert panel.status == "Tables in /x/run-1-a"


def test_a_pick_moves_the_trace_and_the_next_run_starts_without_one(panel):
    asyncio.run(panel.open(ONE))
    assert panel.pick(2).n == 2
    assert (panel.shown.sel.n, panel.shown.t) == (2, 50.0)
    assert panel.pick(9) is None
    assert (panel.shown.sel, panel.shown.t) == (None, 50.0)
    panel.pick(1)
    asyncio.run(panel.open(TWO))
    assert (panel.shown.file, panel.shown.sel, panel.shown.t) == ("run-2-b.scr", None, 15.0)


def test_while_a_run_is_read_the_one_before_stays_and_no_other_opens(panel, monkeypatch):
    first = asyncio.run(panel.open(ONE))
    seen = []

    def load(path):
        seen.append((type(panel.now), panel.shown, panel.marked, panel.status, asyncio.run(panel.open(ONE))))
        return FakeRun(path)
    monkeypatch.setattr(review, "load", load)
    second = asyncio.run(panel.open(TWO))
    assert seen == [(Opening, first, "run-2-b.scr", "Reading run-2-b.scr\u2026", None)]
    assert panel.shown is second


def test_a_run_that_cannot_be_read_leaves_the_one_before(panel, monkeypatch):
    first = asyncio.run(panel.open(ONE))
    fail(monkeypatch, OSError("gone"))
    assert asyncio.run(panel.open(TWO)) is None
    assert isinstance(panel.now, Failed)
    assert (panel.shown, panel.marked, panel.status) == (first, "run-1-a.scr", "Could not read run-2-b.scr: gone")
    monkeypatch.setattr(review, "load", FakeRun)
    asyncio.run(panel.open(TWO))
    assert (panel.marked, panel.status) == ("run-2-b.scr", "Laptop fits: 0 of 2 readings")


def test_an_error_in_the_code_does_not_block_the_next_run(panel, monkeypatch):
    """It is raised for the log, and the panel is back where it was."""
    fail(monkeypatch, KeyError("bug"))
    with pytest.raises(KeyError):
        asyncio.run(panel.open(ONE))
    assert isinstance(panel.now, Empty)
    monkeypatch.setattr(review, "load", FakeRun)
    assert asyncio.run(panel.open(ONE)) is panel.shown
