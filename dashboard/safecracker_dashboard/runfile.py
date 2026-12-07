"""Reads a run file the robot stored, as the laptop copied it.

The layout is docs/firmware/run-storage.md, "The run file", and the file's
own Format chunk. The reference reader is the firmware's
decodeSampleBlock (run_store.cpp) and the test reader in
firmware/host/tests/run_file.h; test_runfile.py checks this module against
both on files the firmware wrote.

A run file is a sequence of chunks, each with a 24-byte header, a payload
and a CRC-32 (zlib.crc32) of everything after its magic:

  1 Format   text: how the file is laid out
  2 Info     text: the run header, key=value lines (firmware, settings, clocks)
  3 Records  ring records stored whole: protocol lines, and samples that
             could not be compressed
  4 Gap      ring records the file lacks, and why
  5 Samples  up to 256 consecutive samples, each field coded as FLAC codes an
             audio channel (RFC 9639): a fixed predictor, warm-up values and
             a Rice-coded residual
  6 Window   the fault window: samples the robot did not store (flag 32) from
             the 60 s before a fault or a restart, coded as Samples with
             first record 0. They may repeat samples the file or the laptop
             already has, so a reader keeps one of each sequence number.

Sequence numbers count within one numbering of the sample ring. A ring that
was formatted (always so for a ring in RAM, at each start) numbers again from
the start under a new ring id, so this reader keeps the samples of each ring
id apart: `numbering` 0, 1, ... in the order the file meets them.

Run as a program it writes the tables of a run file to a folder:
  python -m safecracker_dashboard.runfile robot-runs/run-2-1a2b3c4d.scr OUT_DIR
"""
from __future__ import annotations

import json
import struct
import zlib
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np

MAGIC = b"SCHK"
HEAD = 24  # header bytes
PAYLOAD_MAX = 2048
VERSION = 1
CHUNK_TYPES = {1: "format", 2: "info", 3: "records", 4: "gap", 5: "samples", 6: "window"}
GAP_WHY = {1: "unreadable", 2: "overwritten"}  # GapWhy in run_store.h
LINE_SENT = 0  # a line's source: 0 the robot sent it, else the host link it came on plus 1 (hal.h kLineSent)

# A sample's fields in the order the Samples chunk codes them, with the width
# of a warm-up value and whether it is signed (run_store.cpp kFieldBits,
# kFieldSigned).
FIELDS = ("us", "seq", "st", "a_mdeg", "raw", "f")
FIELD_BITS = (64, 32, 32, 32, 32, 16)
FIELD_SIGNED = (True, False, True, True, True, False)
ANGLE_FIELD = 3
METHOD_RICE5 = 1  # 0b01: "Partitioned Rice code with 5-bit parameters" (RFC 9639, Table 23)
ESCAPE = 31  # 0b11111: residuals stored unencoded (RFC 9639, 9.2.7.1)
MAX_ORDER = 4
PREDICT_LIMIT = 1 << 58  # the encoder predicts only from values inside this (run_store.cpp kPredictLimit)
BLOCK_MAX = 256

# Where a decoded sample came from.
SRC_CODED, SRC_PLAIN, SRC_WINDOW = 0, 1, 2

SAMPLE_DTYPE = np.dtype([("numbering", "i4"), ("record", "u4"), ("seq", "u4"), ("us", "i8"), ("st", "i4"),
                         ("a_mdeg", "i4"), ("raw", "i4"), ("f", "u2"), ("src", "u1")])


class RunFileError(ValueError):
    """The bytes are not a run file this reader knows."""


@dataclass
class Chunk:
    at: int  # byte offset in the file
    type: int
    flags: int
    length: int
    ring_id: int
    last_record: int
    last_seq: int
    version: int


@dataclass
class Line:
    """A protocol line the robot sent (source 0) or received (link + 1)."""
    numbering: int
    record: int
    slots: int
    source: int
    us: int
    text: str
    msg: dict | None  # the line as JSON, None when it does not parse


@dataclass
class Gap:
    numbering: int
    first: int
    last: int
    why: str


@dataclass
class RunFile:
    size: int
    format_text: str = ""
    info: dict[str, str] = field(default_factory=dict)
    chunks: list[Chunk] = field(default_factory=list)
    lines: list[Line] = field(default_factory=list)
    gaps: list[Gap] = field(default_factory=list)
    # Every sample, one per (numbering, seq): ring samples first, then the
    # fault window's samples that the ring did not hold. Sorted by
    # numbering, then seq.
    samples: np.ndarray = field(default_factory=lambda: np.zeros(0, SAMPLE_DTYPE))
    ring_ids: list[int] = field(default_factory=list)  # ring id of each numbering
    window_samples: int = 0  # samples the Window chunks hold, repeats included
    window_kept: int = 0  # of those, the ones no ring sample had
    bad_at: int | None = None  # offset of the first chunk that failed its check; nothing after it is read
    bad_why: str | None = None

    @property
    def run_id(self) -> int | None:
        v = self.info.get("run")
        return int(v) if v and v.lstrip("-").isdigit() else None

    def setting(self, key: str) -> int | None:
        """A setting at Start, from the Info chunk's `set.<key>=` line."""
        v = self.info.get(f"set.{key}")
        return int(v) if v and v.lstrip("-").isdigit() else None

    def numbering_samples(self, numbering: int) -> np.ndarray:
        s = self.samples
        lo, hi = np.searchsorted(s["numbering"], [numbering, numbering + 1])
        return s[lo:hi]


# ---------------------------------------------------------------- samples

class _Bits:
    """Bits of a payload, most significant first (RFC 9639, section 5)."""

    def __init__(self, data: bytes):
        self.s = "".join(f"{b:08b}" for b in data)
        self.pos = 0

    def bits(self, n: int) -> int:
        if n == 0:
            return 0
        end = self.pos + n
        if end > len(self.s):
            raise RunFileError("block ends inside a field")
        v = int(self.s[self.pos:end], 2)
        self.pos = end
        return v

    def unary(self) -> int:
        """Zero bits terminated with a one bit (RFC 9639, section 5)."""
        one = self.s.find("1", self.pos)
        if one < 0:
            raise RunFileError("block ends inside a Rice code")
        q = one - self.pos
        self.pos = one + 1
        return q


def _signed(v: int, bits: int) -> int:
    return v - (1 << bits) if v >> (bits - 1) else v


def _predict(x: list[int], i: int, order: int) -> int:
    """The fixed predictors of RFC 9639, Table 20."""
    if order == 0:
        return 0
    if order == 1:
        return x[i - 1]
    if order == 2:
        return 2 * x[i - 1] - x[i - 2]
    if order == 3:
        return 3 * x[i - 1] - 3 * x[i - 2] + x[i - 3]
    return 4 * x[i - 1] - 6 * x[i - 2] + 4 * x[i - 3] - x[i - 4]


def _field(r: _Bits, f: int, count: int) -> list[int]:
    order = r.bits(3)
    if order > MAX_ORDER or order > count:
        raise RunFileError(f"predictor order {order}")
    width = FIELD_BITS[f]
    x = []
    for _ in range(order):
        v = r.bits(width)
        x.append(_signed(v, width) if FIELD_SIGNED[f] else v)
    if r.bits(2) != METHOD_RICE5 or r.bits(4) != 0:
        raise RunFileError("not a one-partition Rice code with 5-bit parameters")
    param = r.bits(5)
    esc_width = r.bits(5) if param == ESCAPE else 0
    for i in range(order, count):
        if param == ESCAPE:
            res = _signed(r.bits(esc_width), esc_width) if esc_width else 0
        else:
            u = (r.unary() << param) | r.bits(param)
            if u > 0xFFFFFFFF:
                raise RunFileError("residual over 32 bits")
            res = (u >> 1) if not u & 1 else -(u >> 1) - 1  # zigzag (RFC 9639, 9.2.7.2)
        v = _predict(x, i, order) + res
        if order > 0 and not -PREDICT_LIMIT < v < PREDICT_LIMIT:
            raise RunFileError("value out of the encoder's range")
        x.append(v)
    return x


def _mdeg_of_counts(c: int, cpr: int) -> int:
    """trunc(c * 360000 / cpr), as C++ integer division (Sampler::unwrap)."""
    n = c * 360000
    q = abs(n) // cpr
    return q if n >= 0 else -q


def decode_sample_block(payload: bytes) -> tuple[int, list[list[int]]]:
    """A Samples or Window chunk's payload: (first record number, one list per
    field in FIELDS order). The angle comes back in 0.001 degrees."""
    if len(payload) < 8:
        raise RunFileError("block shorter than its head")
    first, count, cpr = struct.unpack_from("<IHH", payload)
    if count == 0 or count > BLOCK_MAX:
        raise RunFileError(f"block of {count} samples")
    r = _Bits(payload[8:])
    cols = []
    for f in range(len(FIELDS)):
        x = _field(r, f, count)
        if f == ANGLE_FIELD and cpr:
            if any(not -PREDICT_LIMIT < v < PREDICT_LIMIT for v in x):
                raise RunFileError("angle count out of range")
            x = [_mdeg_of_counts(v, cpr) for v in x]
        cols.append(x)
    return first, cols


# ---------------------------------------------------------------- the file

def _records(payload: bytes, numbering: int, out: RunFile, rows: list) -> None:
    at = 0
    while at < len(payload):
        tag = payload[at]
        if tag == 1:
            if at + 31 > len(payload):
                raise RunFileError("sample record cut short")
            number, seq, us, st, a, raw, f = struct.unpack_from("<IIqiiiH", payload, at + 1)
            rows.append((numbering, number, seq, us, st, a, raw, f, SRC_PLAIN))
            at += 31
        elif tag == 2:
            if at + 17 > len(payload):
                raise RunFileError("line record cut short")
            number, slots, source, us, n = struct.unpack_from("<IBBqH", payload, at + 1)
            raw = payload[at + 17:at + 17 + n]
            if len(raw) != n:
                raise RunFileError("line record cut short")
            text = raw.decode("utf-8", "replace")
            try:
                msg = json.loads(text)
                msg = msg if isinstance(msg, dict) else None
            except ValueError:
                msg = None
            out.lines.append(Line(numbering, number, slots, source, us, text, msg))
            at += 17 + n
        else:
            raise RunFileError(f"record tag {tag}")


def parse(data: bytes) -> RunFile:
    """Reads every whole chunk. A chunk that fails its check (a copy cut
    short, or damaged bytes) ends the reading: `bad_at` gives where, and
    everything before it is kept."""
    out = RunFile(size=len(data))
    rows: list[tuple] = []
    window: list[tuple] = []
    numbering_of: dict[int, int] = {}
    at = 0
    while at < len(data):
        if len(data) - at < HEAD + 4 or data[at:at + 4] != MAGIC:
            out.bad_at, out.bad_why = at, "no chunk here" if data[at:at + 4] != MAGIC else "cut short"
            break
        ctype, flags, length, ring, last, seq, version, _zero = struct.unpack_from("<BBHIIIHH", data, at + 4)
        end = at + HEAD + length
        if length > PAYLOAD_MAX or end + 4 > len(data):
            out.bad_at, out.bad_why = at, "cut short"
            break
        if struct.unpack_from("<I", data, end)[0] != zlib.crc32(data[at + 4:end]):
            out.bad_at, out.bad_why = at, "CRC-32 differs"
            break
        if version != VERSION:
            out.bad_at, out.bad_why = at, f"run file version {version}"
            break
        payload = data[at + HEAD:end]
        out.chunks.append(Chunk(at, ctype, flags, length, ring, last, seq, version))
        n = None
        if ctype in (3, 4, 5, 6):
            if ring not in numbering_of:
                numbering_of[ring] = len(out.ring_ids)
                out.ring_ids.append(ring)
            n = numbering_of[ring]
        try:
            if ctype == 1:
                out.format_text += payload.decode("utf-8", "replace")
            elif ctype == 2:
                for line in payload.decode("utf-8", "replace").splitlines():
                    k, sep, v = line.partition("=")
                    if sep:
                        out.info[k] = v
            elif ctype == 3:
                _records(payload, n, out, rows)
            elif ctype == 4:
                first, last_n, why = struct.unpack_from("<IIB", payload)
                out.gaps.append(Gap(n, first, last_n, GAP_WHY.get(why, str(why))))
            elif ctype in (5, 6):
                first, cols = decode_sample_block(payload)
                src = SRC_CODED if ctype == 5 else SRC_WINDOW
                count = len(cols[0])
                for i in range(count):
                    row = (n, first + i if ctype == 5 else 0, cols[1][i], cols[0][i], cols[2][i], cols[3][i],
                           cols[4][i], cols[5][i], src)
                    (rows if ctype == 5 else window).append(row)
        except (RunFileError, struct.error) as e:
            out.chunks.pop()
            out.bad_at, out.bad_why = at, f"{CHUNK_TYPES.get(ctype, ctype)} chunk: {e}"
            break
        at = end + 4
    out.window_samples = len(window)
    out.samples = _merge(rows, window)
    out.window_kept = int(np.count_nonzero(out.samples["src"] == SRC_WINDOW))
    return out


def _merge(rows: list[tuple], window: list[tuple]) -> np.ndarray:
    """One sample per (numbering, seq). A ring sample wins over a window one;
    among repeats of the same kind the first one in the file is kept."""
    a = np.array(rows + window, dtype=SAMPLE_DTYPE) if rows or window else np.zeros(0, SAMPLE_DTYPE)
    if not len(a):
        return a
    # Stable sort by (numbering, seq, src): ring sources (0, 1) come before
    # the window (2), and the file's order is kept among equals.
    order = np.lexsort((a["src"] == SRC_WINDOW, a["seq"], a["numbering"]))
    a = a[order]
    keep = np.ones(len(a), bool)
    keep[1:] = (a["numbering"][1:] != a["numbering"][:-1]) | (a["seq"][1:] != a["seq"][:-1])
    return a[keep]


def read(path: Path | str) -> RunFile:
    return parse(Path(path).read_bytes())


# ---------------------------------------------------------------- tables

SAMPLE_COLUMNS = [
    ("s", "integer", "sample number"), ("us", "integer", "robot time, µs"), ("st", "integer", "step count"),
    ("a", "number", "dial angle, degrees"), ("raw", "integer", "load cell counts"),
    ("f", "integer", "flags: 1 not for fit, 2 late, 4 bad, 8 gap, 16 unpaired, 32 not stored (fault window)"),
    ("numbering", "integer", "0, 1, ...: one per ring id in the file; s counts within one numbering"),
    ("record", "integer", "ring record number, 0 for a fault window sample"),
    ("window", "boolean", "from the fault window: a sample taken outside the active states, kept for the 60 s before a "
                          "fault or a restart")]
LINE_COLUMNS = [
    ("numbering", "integer", "numbering of the ring the line was stored in"),
    ("record", "integer", "ring record number"), ("us", "integer", "robot time, µs"),
    ("dir", "string", "robot (sent by the robot) or host (received from the host)"),
    ("link", "integer", "the host link the line came on, empty for a line the robot sent"),
    ("t", "string", "line type"), ("code", "string", "event code"), ("line", "string", "the whole line")]


def sample_rows(rf: RunFile):
    s = rf.samples
    for i in range(len(s)):
        yield (int(s["seq"][i]), int(s["us"][i]), int(s["st"][i]), s["a_mdeg"][i] / 1000, int(s["raw"][i]),
               int(s["f"][i]), int(s["numbering"][i]), int(s["record"][i]), bool(s["src"][i] == SRC_WINDOW))


def line_rows(rf: RunFile):
    for ln in rf.lines:
        m = ln.msg or {}
        yield (ln.numbering, ln.record, ln.us, "robot" if ln.source == LINE_SENT else "host",
               None if ln.source == LINE_SENT else ln.source - 1, m.get("t"), m.get("code"), ln.text)


def write_tables(rf: RunFile, folder: Path) -> None:
    """samples.csv, lines.csv, info.json and datapackage.json in `folder`."""
    import csv
    folder.mkdir(parents=True, exist_ok=True)
    for name, cols, rows in (("samples", SAMPLE_COLUMNS, sample_rows(rf)), ("lines", LINE_COLUMNS, line_rows(rf))):
        with open(folder / f"{name}.csv", "w", newline="", encoding="utf-8") as fh:
            w = csv.writer(fh)
            w.writerow([c[0] for c in cols])
            w.writerows(rows)
    (folder / "info.json").write_text(json.dumps(summary(rf), indent=2) + "\n", encoding="utf-8")
    pkg = {"profile": "tabular-data-package", "name": "safecracker-robot-run",
           "resources": [{"name": n, "path": f"{n}.csv", "profile": "tabular-data-resource",
                          "schema": {"fields": [{"name": c, "type": t, "description": d} for c, t, d in cols]}}
                         for n, cols in (("samples", SAMPLE_COLUMNS), ("lines", LINE_COLUMNS))]}
    (folder / "datapackage.json").write_text(json.dumps(pkg, indent=2) + "\n", encoding="utf-8")


def summary(rf: RunFile) -> dict:
    kinds: dict[str, int] = {}
    for c in rf.chunks:
        k = CHUNK_TYPES.get(c.type, str(c.type))
        kinds[k] = kinds.get(k, 0) + 1
    return {"run": rf.run_id, "bytes": rf.size, "chunks": kinds, "samples": int(len(rf.samples)),
            "window_samples": rf.window_samples, "window_kept": rf.window_kept, "lines": len(rf.lines),
            "ring_ids": rf.ring_ids, "gaps": [g.__dict__ for g in rf.gaps], "bad_at": rf.bad_at,
            "bad_why": rf.bad_why, "info": rf.info}


def main(argv: list[str] | None = None) -> int:
    import argparse
    p = argparse.ArgumentParser(description="Write the tables of a run file the robot stored.")
    p.add_argument("file", type=Path)
    p.add_argument("out", type=Path, help="folder for samples.csv, lines.csv, info.json")
    a = p.parse_args(argv)
    rf = read(a.file)
    write_tables(rf, a.out)
    print(json.dumps({k: v for k, v in summary(rf).items() if k != "info"}))
    return 1 if rf.bad_at is not None else 0


if __name__ == "__main__":
    raise SystemExit(main())
