"""The run folder: every line to and from the robot, and tables made from them.

One folder for each time the dashboard starts, named by the laptop's local
time. Files (dashboard design, "Run folder"; laptop storage section):

  meta.json        link, the robot's hello, when the folder was made, and
                   the dashboard's version and source commit
  requirements.txt every Python package installed, with its version
                   (package_list), and the Python version
  wire.jsonl       every line in both directions, with the laptop's time;
                   the master copy, from which everything else can be rebuilt.
                   Samples the robot did not store (flag 32) are left out
  samples.csv      every sample (`d` line) the robot stored
  events.csv       every event (`evt` line)
  contacts.csv     contact points by position (`position` events)
  readings.csv     every reading, with the robot's and the laptop's fit
  labels.csv       Stuart's labels of readings; the last row of a reading wins
  datapackage.json the columns of the CSV files (Frictionless Tabular Data Package)
"""
from __future__ import annotations

import csv
import json
import time
from datetime import datetime
from pathlib import Path

from . import __version__, package_list, source_version

FLUSH_S = 1.0  # a crash loses at most this much of the files

TABLES = {
    "samples": [("s", "integer", "sample number"), ("us", "integer", "robot time, µs"),
                ("st", "integer", "step count"), ("a", "number", "dial angle, degrees"),
                ("raw", "integer", "load cell counts"),
                ("f", "integer", "flags: 1 not for fit, 2 late, 4 bad, 8 gap, 16 unpaired (32, not stored, never here)"),
                ("numbering", "integer", "0, 1, ...: the robot's sample numbers started again this many times in this folder, "
                  "as after a restart without FRAM; s and s0/s1 count within one numbering")],
    "events": [("host_t", "number", "laptop time, Unix seconds"), ("s", "integer", "sample number"),
               ("code", "string", "event code"), ("line", "string", "the whole line, JSON")],
    "contacts": [("ph", "integer", "phase: 2 contact region, 4 Mapping, 5 Narrowing, 6 Wheel identification"),
                 ("pos", "number", "number under test"), ("n", "string", "numbers dialed, wheel 1 first"),
                 ("left", "number", "left contact point, dial numbers"),
                 ("right", "number", "right contact point, dial numbers"),
                 ("width", "number", "right minus left, dial numbers"), ("s", "integer", "sample number")],
    "readings": [("n", "integer", "reading number in this folder"), ("source", "string", "manual or run"),
                 ("side", "string", "left or right"), ("i", "integer", "reading at its position"),
                 ("phase", "integer", "phase"), ("pos", "number", "position"),
                 ("s0", "integer", "first sample"), ("s1", "integer", "last sample"),
                 ("robot_fit", "string", "robot's fit result"), ("robot_cp", "number", "robot's contact point"),
                 ("laptop_fit", "string", "laptop's fit result"),
                 ("laptop_cp", "number", "laptop's contact point, dial numbers"),
                 ("laptop_bp_deg", "number", "laptop's breakpoint, degrees"),
                 ("loc", "boolean", "locating reading, left out of the position's median"),
                 ("bo", "number", "free-running line of the position, degrees"),
                 ("trig", "integer", "sample that reached the stop rise (robot's fit event)"),
                 ("robot_x_deg", "number", "robot's contact angle, degrees"),
                 ("robot_rms", "integer", "RMS distance of the samples from the robot's two lines, counts"),
                 ("line_check", "number", "line check value, times the tare noise"),
                 ("slope_check", "number", "slope check value, rising slope over the side's earlier one"),
                 ("numbering", "integer", "0, 1, ...: the robot's sample numbers started again this many times in this folder, "
                  "as after a restart without FRAM; s and s0/s1 count within one numbering")],
    "labels": [("n", "integer", "reading number"), ("s0", "integer", "first sample"),
               ("s1", "integer", "last sample"), ("label", "string", "real, false or unclear"),
               ("note", "string", "note"), ("host_t", "number", "laptop time, Unix seconds")],
}


class Recorder:
    def __init__(self, runs_dir: Path | str):
        self.runs_dir = Path(runs_dir).expanduser()
        stamp = datetime.now().strftime("%Y-%m-%d_%H%M%S")
        folder = self.runs_dir / stamp
        i = 1
        while folder.exists():
            i += 1
            folder = self.runs_dir / f"{stamp}_{i}"
        folder.mkdir(parents=True)
        self.folder = folder
        self._meta = {"created": datetime.now().astimezone().isoformat(timespec="seconds"),
                      "dashboard": __version__, "dashboard_git": source_version()}
        self._wire = open(folder / "wire.jsonl", "w", encoding="utf-8")
        self._files = {}
        self._csv = {}
        for name, cols in TABLES.items():
            f = open(folder / f"{name}.csv", "w", newline="", encoding="utf-8")
            w = csv.writer(f)
            w.writerow([c[0] for c in cols])
            self._files[name], self._csv[name] = f, w
        self._last_flush = time.monotonic()
        self.meta()
        self._datapackage()
        (folder / "requirements.txt").write_text(package_list(), encoding="utf-8")

    def meta(self, **info) -> None:
        self._meta.update(info)
        (self.folder / "meta.json").write_text(json.dumps(self._meta, indent=2) + "\n", encoding="utf-8")

    def _datapackage(self) -> None:
        pkg = {"profile": "tabular-data-package", "name": "safecracker-run",
               "resources": [{"name": n, "path": f"{n}.csv", "profile": "tabular-data-resource",
                              "schema": {"fields": [{"name": c, "type": t, "description": d}
                                                    for c, t, d in cols]}}
                             for n, cols in TABLES.items()]}
        (self.folder / "datapackage.json").write_text(json.dumps(pkg, indent=2) + "\n", encoding="utf-8")

    def wire(self, direction: str, msg: dict | None, raw: bytes) -> None:
        entry = {"ts": round(time.time(), 4), "dir": direction}
        if msg is not None:
            entry["msg"] = msg
        else:
            entry["raw"] = raw.decode("utf-8", "replace")
        self._wire.write(json.dumps(entry, separators=(",", ":")) + "\n")
        self._maybe_flush()

    def sample(self, row: tuple, numbering: int = 0) -> None:
        self._csv["samples"].writerow((*row, numbering))

    def event(self, m: dict) -> None:
        self._csv["events"].writerow([round(time.time(), 4), m.get("s"), m.get("code"),
                                      json.dumps(m, separators=(",", ":"))])

    def position(self, m: dict) -> None:
        left, right = m.get("left"), m.get("right")
        width = None if left is None or right is None else round(right - left, 3)
        self._csv["contacts"].writerow([m.get("ph"), m.get("pos"), " ".join(str(x) for x in m.get("n", [])),
                                        left, right, width, m.get("s")])

    def reading(self, r) -> None:
        lap = r.laptop or {}
        d = r.detail or {}
        self._csv["readings"].writerow([r.n, r.source, r.side, r.i, r.phase, r.pos, r.s0, r.s1, r.robot_fit,
                                        r.robot_cp, lap.get("status"), lap.get("cp"), lap.get("bp_deg"),
                                        r.loc, r.bo, *(d.get(k) for k in ("trig", "x", "rs", "lc", "sc")), r.epoch])
        self._maybe_flush()

    def label(self, r) -> None:
        self._csv["labels"].writerow([r.n, r.s0, r.s1, r.label or "", r.note, round(time.time(), 4)])
        self.flush()

    def _maybe_flush(self) -> None:
        now = time.monotonic()
        if now - self._last_flush >= FLUSH_S:
            self.flush()

    def flush(self) -> None:
        self._wire.flush()
        for f in self._files.values():
            f.flush()
        self._last_flush = time.monotonic()

    def close(self) -> None:
        self.flush()
        self._wire.close()
        for f in self._files.values():
            f.close()
