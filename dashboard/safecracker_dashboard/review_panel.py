"""What the Runs page's review panel shows: which stored run, if any, and how
the opening of one goes. No NiceGUI here: ui/app.py draws it.

The panel is in one of four situations, each with its own data. While a run
is read, and after one could not be read, the panels go on showing the run
that was there before.
"""
from __future__ import annotations

import asyncio
from dataclasses import dataclass, field
from pathlib import Path

from . import review
from .robot import Reading


@dataclass(eq=False)
class Shown:
    """A run in the panels, and what is picked in it."""
    file: str
    rv: review.RunReview
    timeline: dict
    marks: list[dict] = field(default_factory=list)
    t: float = 0.0  # middle of the 30 s shown under the overview
    sel: Reading | None = None


@dataclass(frozen=True, eq=False)
class Empty:
    """No run has been opened."""


@dataclass(frozen=True, eq=False)
class Opening:
    """A file is being read."""
    file: str
    before: Shown | None


@dataclass(frozen=True, eq=False)
class Showing:
    run: Shown


@dataclass(frozen=True, eq=False)
class Failed:
    """The file picked last could not be read."""
    error: str
    before: Shown | None


class ReviewPanel:
    def __init__(self) -> None:
        self.now: Empty | Opening | Showing | Failed = Empty()

    @property
    def shown(self) -> Shown | None:
        """The run the panels show."""
        match self.now:
            case Empty():
                return None
            case Showing(run):
                return run
            case Opening(before=before) | Failed(before=before):
                return before
            case _:
                raise AssertionError(self.now)

    @property
    def marked(self) -> str | None:
        """The run list's marked row: the file being read while it is read,
        else the file of the run the panels show. A file that could not be
        read is not marked, because the panels still show the run before it."""
        if isinstance(self.now, Opening):
            return self.now.file
        return self.shown.file if self.shown else None

    @property
    def status(self) -> str:
        match self.now:
            case Empty():
                return "Pick a run to read it."
            case Opening(file=file):
                return f"Reading {file}…"
            case Failed(error=error):
                return error
            case Showing(run):
                rv = run.rv
                if rv.fit_done < len(rv.readings):
                    return f"Laptop fits: {rv.fit_done} of {len(rv.readings)} readings"
                return f"Tables in {rv.folder}"
            case _:
                raise AssertionError(self.now)

    async def open(self, path: Path) -> Shown | None:
        """Reads a copy and shows it. None when it could not be read, or while
        another is being read. The laptop's fits are the caller's next step."""
        if isinstance(self.now, Opening):
            return None
        earlier, before = self.now, self.shown
        self.now = Opening(path.name, before)
        try:
            rv = await asyncio.to_thread(review.load, path)
            await asyncio.to_thread(rv.write_tables)
            tl = await asyncio.to_thread(rv.timeline)
            run = Shown(path.name, rv, tl, rv.marks(tl),
                        min(review.TRACE_HALF_S, float(tl["t"][-1])) if len(tl["t"]) else 0.0)
        except (OSError, ValueError) as err:
            self.now = Failed(f"Could not read {path.name}: {err}", before)
            return None
        except BaseException:
            self.now = earlier  # an error in the code, or the page closed: another run can be opened
            raise
        self.now = Showing(run)
        return run

    def pick(self, n: int) -> Reading | None:
        """Selects reading `n` of the run shown and moves the trace to it."""
        run = self.shown
        if run is None:
            return None
        run.sel = next((x for x in run.rv.readings if x.n == n), None)
        if run.sel is not None:
            t = run.rv.t_of(run.timeline, run.sel.epoch, run.sel.s1)
            if t is not None:
                run.t = t
        return run.sel
