"""One dashboard session: the robot, its run folder and the laptop fit."""
from __future__ import annotations

import asyncio
import json
import time
from collections import deque
from collections.abc import Callable
from pathlib import Path

from . import analysis, protocol
from .links import Link
from .recorder import Recorder
from .robot import Reading, Robot

LABELS = ("real", "false", "unclear")  # debug view: Real contact / False contact / Unclear


class Session:
    def __init__(self, make_link: Callable[[], Link], runs_dir: Path | str):
        self.recorder = Recorder(runs_dir)
        self.robot = Robot(make_link, self.recorder)
        self.robot.on_reading.append(self._on_reading)
        self.robot.on_position.append(self._on_position)
        self._fits: set[asyncio.Task] = set()
        self.on_fit: list[Callable[[Reading], None]] = []
        # The console's history: (number, laptop time, direction, kind, text).
        self.lines: deque[tuple[int, float, str, str, str]] = deque(maxlen=5000)
        self.line_count = 0
        self.robot.listeners.append(self._line)

    def _line(self, direction: str, msg: dict | None, raw: bytes) -> None:
        if direction == "host":
            kind, text = "host", json.dumps(msg, separators=(",", ":"))
        else:
            kind = protocol.kind(msg) if msg else "raw"
            text = raw.decode("utf-8", "replace")
        self.lines.append((self.line_count, time.time(), direction, kind, text))
        self.line_count += 1

    def start(self) -> None:
        self.robot.start()

    async def close(self) -> None:
        await self.robot.stop()
        for t in list(self._fits):
            await asyncio.gather(t, return_exceptions=True)
        for r in self.robot.readings:
            if not r.recorded:
                self.recorder.reading(r)
                r.recorded = True
        self.recorder.close()

    def _on_reading(self, r: Reading) -> None:
        task = asyncio.get_running_loop().create_task(self._fit(r))
        self._fits.add(task)
        task.add_done_callback(self._fits.discard)

    async def _fit(self, r: Reading) -> None:
        # The robot fits up to the sample that reached the stop rise; the
        # confirmation travel after it is held against the rising line, not
        # fitted (firmware/README.md, `fit` event, rd_confirm_mdeg).
        end = (r.detail or {}).get("trig", r.s1)
        rows = self.robot.samples_between(r.s0, end, r.epoch)
        r.laptop = await asyncio.to_thread(analysis.fit_reading, rows, self.robot.number)
        self._maybe_record(r)
        for fn in list(self.on_fit):
            fn(r)

    def _on_position(self, _m: dict, placed: list[Reading]) -> None:
        for r in placed:
            self._maybe_record(r)

    def _maybe_record(self, r: Reading) -> None:
        if r.recorded or r.laptop is None:
            return
        if r.source == "run" and r.phase is None:
            return  # waits for its position event, which names the phase
        self.recorder.reading(r)
        r.recorded = True

    def label(self, r: Reading, label: str | None, note: str | None = None) -> None:
        if label is not None and label not in LABELS:
            raise ValueError(label)
        r.label = label
        if note is not None:
            r.note = note
        self.recorder.label(r)
