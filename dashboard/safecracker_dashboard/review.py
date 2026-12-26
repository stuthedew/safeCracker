"""A run the robot stored, read back on the laptop for review.

The robot's run file holds every sample it stored, every line it sent and
received, and the fault window (runfile.py). RunReview rebuilds from it what
the live screens show: the readings with the robot's fits, the positions and
their contact points, the low points, faults, restarts and resumes. It is a
Robot that is fed the stored lines instead of a link, so the contact graph
and the reading plot draw a stored run with the same code as a live one
(debug view design, "Replaying stored runs": "Replay uses the same three
views on a stored run, from Runs").

The run file is the better source after a trial: it has the samples a
dropped link lost on the laptop, and the fault window, which the laptop
never records. The tables go to a folder beside the copy,
robot-runs/run-<n>-<crc32>/, as a run folder has them (samples.csv,
lines.csv, readings.csv, contacts.csv, labels.csv, info.json,
datapackage.json).
"""
from __future__ import annotations

import asyncio
import csv
import json
import time
from datetime import datetime
from pathlib import Path

import numpy as np

from . import analysis, protocol, runfile
from .recorder import TABLES
from .robot import Reading, Robot

OVERVIEW_POINTS = 2000  # points a series of the whole-run overview keeps (lttb)
TRACE_HALF_S = 15.0  # half the 30 s shown under the overview, as the live trace shows 30 s


class _NoCopies:
    """A stored run copies nothing: the Robot's copy hooks do nothing."""

    def on_event(self, _m: dict) -> None:
        pass

    def on_state(self) -> None:
        pass


class RunReview(Robot):
    def __init__(self, rf: runfile.RunFile, source: Path | None = None):
        super().__init__(lambda: None, None)
        self.copies = _NoCopies()
        self.rf = rf
        self.source = source
        self.folder = source.with_suffix("") if source else None
        self.boots: list[dict] = []  # `boot` events: each start of the robot the file saw
        self.fit_done = 0
        for k, v in rf.info.items():
            if k.startswith("set."):
                self.settings[k[4:]] = {"t": "set", "k": k[4:], "v": int(v) if v.lstrip("-").isdigit() else None}
        z = rf.info.get("zero_mdeg")
        self.session.zero_deg = int(z) / 1000 if z and z.lstrip("-").isdigit() else None
        # The samples, a numbering at a time, as columns.
        self._seq = {}
        self._rows = {}
        for n in range(len(rf.ring_ids) or 1):
            part = rf.numbering_samples(n)
            self._seq[n] = part["seq"].astype(np.int64)
            self._rows[n] = part
        self._replay()

    def _replay(self) -> None:
        for ln in self.rf.lines:
            m = ln.msg
            if ln.source != runfile.LINE_SENT or not m or m.get("t") not in ("evt", "done"):
                continue
            self.sample_epoch = ln.numbering
            if m.get("code") == "boot":
                self.boots.append({**m, "numbering": ln.numbering, "pos_index": len(self.positions)})
            self._handle(protocol.in_degrees(m))  # a reading waits for its `fit` line, as live
        self._flush_pending()

    # ------------------------------------------------------------ samples

    def samples_between(self, s0: int, s1: int, epoch: int | None = None) -> list[tuple]:
        n = self.sample_epoch if epoch is None else epoch
        seq = self._seq.get(n)
        if seq is None:
            return []
        lo, hi = np.searchsorted(seq, [s0, s1 + 1])
        p = self._rows[n][lo:hi]
        return [(int(r["seq"]), int(r["us"]), int(r["st"]), int(r["a_mdeg"]) / 1000, int(r["raw"]), int(r["f"]))
                for r in p]

    @property
    def connected(self) -> bool:  # never: nothing is sent to a stored run
        return False

    @connected.setter
    def connected(self, _v) -> None:
        pass

    # ------------------------------------------------------------ rounds

    def rounds(self) -> list[dict]:
        """Each Mapping of the run with its positions and low points: the
        run maps once for the first wheel and again for each wheel after
        Wheel identification (phase 7), and the live contact graph shows only
        the newest. Each: p_from, p_to, lp_from, lp_to, gate."""
        starts = sorted({(0, 0)} | {(w["pos_index"], w["lp_index"]) for w in self.wheel_ids
                                    if w.get("wheel") is not None})
        starts.append((len(self.positions), len(self.low_points)))
        out = []
        for (p0, lp0), (p1, lp1) in zip(starts, starts[1:]):
            if not any(p.get("ph") == 4 for p in self.positions[p0:p1]):
                if out:  # positions after the round (wheel identification) stay with it
                    out[-1]["p_to"], out[-1]["lp_to"] = p1, lp1
                continue
            gate = next((lp.get("n") for lp in self.low_points[lp0:lp1] if lp.get("ph") == 5), None)
            out.append({"p_from": p0, "p_to": p1, "lp_from": lp0, "lp_to": lp1, "gate": gate})
        return out

    def show_round(self, rnd: dict | None) -> None:
        """The round the contact graph draws (charts.contact_options)."""
        self._round = rnd

    @property
    def mapping_from(self) -> tuple[int, int]:
        rnd = getattr(self, "_round", None)
        return (rnd["p_from"], rnd["lp_from"]) if rnd else super().mapping_from

    @property
    def mapping_to(self) -> tuple[int | None, int | None]:
        rnd = getattr(self, "_round", None)
        return (rnd["p_to"], rnd["lp_to"]) if rnd else (None, None)

    # ------------------------------------------------------------ the laptop fit

    async def fit_all(self) -> None:
        """The laptop's fit of every reading, one after another."""
        for r in self.readings:
            if r.laptop is None:
                end = (r.detail or {}).get("trig", r.s1)
                rows = self.samples_between(r.s0, end, r.epoch)
                r.laptop = await asyncio.to_thread(analysis.fit_reading, rows, self.number)
            self.fit_done += 1

    # ------------------------------------------------------------ time line

    def timeline(self) -> dict:
        """Every sample on one time axis: seconds of robot time from the
        file's first sample, in sample order. The robot's clock starts again
        at each restart, so the time does not move across one (`restarts`
        gives where). Returns numpy columns t, torque or counts, dial, window."""
        s = self.rf.samples
        if not len(s):
            return {"t": np.zeros(0), "load": np.zeros(0), "dial": np.zeros(0), "window": np.zeros(0, bool),
                    "restarts": [], "numbering": np.zeros(0, int), "seq": np.zeros(0, int)}
        us = s["us"].astype(np.int64)
        dt = np.diff(us, prepend=us[0])
        same = np.ones(len(s), bool)
        same[1:] = s["numbering"][1:] == s["numbering"][:-1]
        back = (dt < 0) | ~same
        dt[back] = 0
        t = np.cumsum(dt) / 1e6
        per = self.setting("lc_cnt_per_mnm")
        base = self.tare_counts if self.tare_counts is not None else self.setting("lc_ref_tare")
        raw = s["raw"].astype(float)
        load = (raw - base) / per if per and base is not None else raw
        a = s["a_mdeg"] / 1000
        grad, sign = self.grad, self.setting("dial_sign") or 1
        dial = (((a - self.zero_deg) * sign) % 360) * grad / 360 if self.zero_deg is not None and grad else a
        restarts = [float(t[i]) for i in np.flatnonzero(back[1:]) + 1]
        return {"t": t, "load": load, "dial": dial, "window": s["src"] == runfile.SRC_WINDOW, "restarts": restarts,
                "numbering": s["numbering"], "seq": s["seq"].astype(np.int64),
                "torque": bool(per and base is not None), "numbers": bool(self.zero_deg is not None and grad)}

    def t_of(self, tl: dict, numbering: int, seq: int) -> float | None:
        """The timeline's time of a sample number, or of the next sample in
        its numbering. The samples are sorted by numbering, then number."""
        lo, hi = np.searchsorted(tl["numbering"], [numbering, numbering + 1])
        if lo == hi:
            return None
        i = lo + int(np.searchsorted(tl["seq"][lo:hi], seq))
        return float(tl["t"][min(i, hi - 1)])

    def marks(self, tl: dict) -> list[dict]:
        """Where the run's events sit on the timeline: each state change,
        reading, position, fault, resume and robot start, with its time."""
        out = []
        for ln in self.rf.lines:
            m = ln.msg or {}
            code = m.get("code")
            if ln.source != runfile.LINE_SENT or m.get("t") != "evt" or m.get("s") is None:
                continue
            if code not in ("state", "reading", "position", "fault", "run_resume", "boot", "low_point"):
                continue
            t = self.t_of(tl, ln.numbering, m["s"])
            if t is not None:
                out.append({"t": t, "code": code, "numbering": ln.numbering, "msg": m})
        return out

    # ------------------------------------------------------------ tables

    def write_tables(self) -> None:
        """The decoded tables beside the copy. labels.csv is kept: it holds
        the labels given on this run."""
        if self.folder is None:
            return
        runfile.write_tables(self.rf, self.folder)
        with open(self.folder / "readings.csv", "w", newline="", encoding="utf-8") as fh:
            w = csv.writer(fh)
            w.writerow([c[0] for c in TABLES["readings"]])
            for r in self.readings:
                lap, d = r.laptop or {}, r.detail or {}
                w.writerow([r.n, r.source, r.side, r.i, r.phase, r.pos, r.s0, r.s1, r.robot_fit, r.robot_cp,
                            lap.get("status"), lap.get("cp"), lap.get("bp_deg"), r.loc, r.bo,
                            *(d.get(k) for k in ("trig", "x", "rs", "lc", "sc")), r.epoch])
        with open(self.folder / "contacts.csv", "w", newline="", encoding="utf-8") as fh:
            w = csv.writer(fh)
            w.writerow([c[0] for c in TABLES["contacts"]])
            for m in self.positions:
                left, right = m.get("left"), m.get("right")
                width = None if left is None or right is None else round(right - left, 3)
                w.writerow([m.get("ph"), m.get("pos"), " ".join(str(x) for x in m.get("n", [])), left, right, width,
                            m.get("s")])
        labels = self.folder / "labels.csv"
        if not labels.exists():
            with open(labels, "w", newline="", encoding="utf-8") as fh:
                csv.writer(fh).writerow([c[0] for c in TABLES["labels"]])
        else:
            self._read_labels(labels)
        pkg_path = self.folder / "datapackage.json"
        pkg = json.loads(pkg_path.read_text(encoding="utf-8"))
        pkg["resources"] += [{"name": n, "path": f"{n}.csv", "profile": "tabular-data-resource",
                              "schema": {"fields": [{"name": c, "type": t, "description": d}
                                                    for c, t, d in TABLES[n]]}}
                             for n in ("readings", "contacts", "labels")]
        pkg_path.write_text(json.dumps(pkg, indent=2) + "\n", encoding="utf-8")

    def _read_labels(self, path: Path) -> None:
        by = {(r.s0, r.s1): r for r in self.readings}
        with open(path, newline="", encoding="utf-8") as fh:
            for row in csv.DictReader(fh):
                r = by.get((int(row["s0"]), int(row["s1"])))
                if r is not None:  # the last row of a reading wins
                    r.label = row["label"] or None
                    r.note = row["note"]

    def label(self, r: Reading, label: str | None, note: str | None = None) -> None:
        r.label = label
        if note is not None:
            r.note = note
        if self.folder is None:
            return
        with open(self.folder / "labels.csv", "a", newline="", encoding="utf-8") as fh:
            csv.writer(fh).writerow([r.n, r.s0, r.s1, r.label or "", r.note, round(time.time(), 4)])

    # ------------------------------------------------------------ facts

    def facts(self) -> list[tuple[str, str]]:
        rf, info = self.rf, self.rf.info
        out = [("Run on the robot", str(rf.run_id) if rf.run_id is not None else "–"),
               ("Started", info.get("host_time") or "no laptop clock was sent at Start"),
               ("Mode", "Auto" if info.get("mode") == "Production" else info.get("mode") or "–"),
               ("Firmware", info.get("fw") or "–")]
        if info.get("sim") == "1":
            out.append(("Robot", "Simulated robot"))
        tl_s = len(rf.samples)
        out.append(("Samples", f"{tl_s:,}" + (f", of which {rf.window_kept:,} from the fault window"
                                               if rf.window_kept else "")))
        out.append(("Readings", f"{len(self.readings)} ({sum(r.robot_fit != 'ok' for r in self.readings)} rejected), "
                                f"{len(self.positions)} positions"))
        if len(self.boots) > 1 or len(rf.ring_ids) > 1:
            out.append(("Robot restarts", str(max(len(self.boots) - 1, len(rf.ring_ids) - 1))))
        if self.faults:
            out.append(("Faults", ", ".join(protocol.fault_title(f.get("fault")) for f in self.faults)))
        if rf.gaps:
            out.append(("Missing records", "; ".join(f"{g.first} to {g.last} ({g.why})" for g in rf.gaps)))
        if rf.bad_at is not None:
            out.append(("Damaged", f"the file is read up to byte {rf.bad_at:,} of {rf.size:,}: {rf.bad_why}"))
        return out


def load(path: Path | str) -> RunReview:
    """Reads a copy and builds its review. Slow for a whole run (seconds):
    call it from a thread."""
    path = Path(path)
    return RunReview(runfile.read(path), path)


def copies(folder: Path | None) -> list[dict]:
    """The copies in robot-runs/, newest run first: run, file, bytes, when
    copied, from copies.jsonl where it has the file, else from the name."""
    if folder is None or not folder.is_dir():
        return []
    logged: dict[str, dict] = {}
    log = folder / "copies.jsonl"
    if log.exists():
        for line in log.read_text(encoding="utf-8").splitlines():
            try:
                rec = json.loads(line)
            except ValueError:
                continue
            logged[rec.get("file", "")] = rec
    out = []
    for p in folder.glob("run-*.scr"):
        rec = logged.get(p.name) or {}
        try:
            run = int(p.name.split("-")[1])
        except (IndexError, ValueError):
            continue
        st = p.stat()
        copied = rec.get("copied") or datetime.fromtimestamp(st.st_mtime).astimezone().isoformat(timespec="seconds")
        out.append({"run": run, "file": p.name, "path": p, "bytes": st.st_size, "copied": copied, "bad_at": rec.get("bad_at"),
                    "decoded": p.with_suffix("").is_dir()})
    return sorted(out, key=lambda r: (-r["run"], r["file"]))


def lttb(x: np.ndarray, y: np.ndarray, n: int = OVERVIEW_POINTS) -> tuple[np.ndarray, np.ndarray]:
    """Largest-Triangle-Three-Buckets: n points that keep the shape of the
    line (Steinarsson 2013, "Downsampling Time Series for Visual
    Representation", University of Iceland, chapter 4), the method ECharts'
    line series names for `sampling: 'lttb'`."""
    size = len(x)
    if size <= n or n < 3:
        return x, y
    edges = np.linspace(1, size - 1, n - 1).astype(int)
    keep = [0]
    a = 0
    for i in range(n - 2):
        lo, hi = edges[i], edges[i + 1]
        nlo, nhi = edges[i + 1], edges[i + 2] if i + 2 < len(edges) else size
        avg_x, avg_y = x[nlo:nhi].mean(), y[nlo:nhi].mean()
        bx, by = x[lo:hi], y[lo:hi]
        area = np.abs((x[a] - avg_x) * (by - y[a]) - (x[a] - bx) * (avg_y - y[a]))
        a = lo + int(np.argmax(area))
        keep.append(a)
    keep.append(size - 1)
    idx = np.array(keep)
    return x[idx], y[idx]
