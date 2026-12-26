"""The Runs page's review panel (ui/app.py, Dashboard.open_run): the run list
marks the run the panels show, or the run being read while it is read."""
from __future__ import annotations

import asyncio
import re
from pathlib import Path
from types import SimpleNamespace

import pytest

from safecracker_dashboard import review
from safecracker_dashboard.review_panel import Failed, ReviewPanel, Showing
from safecracker_dashboard.ui import app


class FakeRun:
    """Stands in for a RunReview: open_run only needs these."""

    def __init__(self, path: Path):
        self.path = path
        self.readings: list = []

    def write_tables(self) -> None:
        pass

    def timeline(self) -> dict:
        return {"t": []}

    def marks(self, _tl) -> list:
        return []

    async def fit_all(self) -> None:
        pass


class Panel:
    def classes(self, **_kw) -> None:
        pass


def a_page(folder: Path) -> app.Dashboard:
    """The review panel's fields of a Dashboard, without building the page:
    open_run and runs_table read only these."""
    d = app.Dashboard.__new__(app.Dashboard)
    d.r = SimpleNamespace(copies=SimpleNamespace(folder=folder))
    d.sig = {}
    d.rv = ReviewPanel()
    d.rv_contact_panel = d.rv_read_panel = d.rv_whole_panel = Panel()
    return d


def marked(d: app.Dashboard) -> list[str]:
    return re.findall(r'<tr class="sc-pick on" data-f="([^"]+)"', d.runs_table())


@pytest.fixture
def folder(tmp_path: Path) -> Path:
    for name in ("run-1-a.scr", "run-2-b.scr"):
        (tmp_path / name).write_bytes(b"")
    return tmp_path


def opened(d: app.Dashboard, name: str) -> None:
    asyncio.run(d.open_run(SimpleNamespace(args=name)))


def test_the_run_opened_is_marked(folder, monkeypatch):
    monkeypatch.setattr(review, "load", FakeRun)
    d = a_page(folder)
    opened(d, "run-1-a.scr")
    assert isinstance(d.rv.now, Showing)
    assert d.rv.shown.rv.path == folder / "run-1-a.scr"
    assert marked(d) == ["run-1-a.scr"]


def test_while_a_run_is_read_its_row_is_marked(folder, monkeypatch):
    d = a_page(folder)
    seen: list[list[str]] = []

    def load(path):
        seen.append(marked(d))
        return FakeRun(path)
    monkeypatch.setattr(review, "load", load)
    opened(d, "run-2-b.scr")
    assert seen == [["run-2-b.scr"]]


def test_a_run_that_cannot_be_read_leaves_the_run_shown_marked(folder, monkeypatch):
    """The panels go on showing the earlier run, so the list marks it, not
    the file that failed; the status line names the failed file."""
    monkeypatch.setattr(review, "load", FakeRun)
    d = a_page(folder)
    opened(d, "run-1-a.scr")
    shown = d.rv.shown

    def fails(path):
        raise OSError(f"cannot read {Path(path).name}")
    monkeypatch.setattr(review, "load", fails)
    opened(d, "run-2-b.scr")
    assert isinstance(d.rv.now, Failed)
    assert d.rv.shown is shown
    assert shown.file == "run-1-a.scr"
    assert marked(d) == ["run-1-a.scr"]
    assert d.rv.status.startswith("Could not read run-2-b.scr")


def test_a_first_run_that_cannot_be_read_marks_nothing(folder, monkeypatch):
    def fails(path):
        raise ValueError("not a run file")
    monkeypatch.setattr(review, "load", fails)
    d = a_page(folder)
    opened(d, "run-2-b.scr")
    assert d.rv.shown is None
    assert marked(d) == []
    assert d.rv.status.startswith("Could not read run-2-b.scr")
