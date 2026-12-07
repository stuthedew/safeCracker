"""The laptop's reader of the robot's run files (runfile.py).

Three kinds of check:
- hand-made chunks, for each record kind, code and failure;
- a file the firmware writes in its own test (LaptopDecoder in
  firmware/host/tests/laptop_decoder_test.cpp), with a fault window, compared
  sample by sample with the firmware's reader (run_file.h);
- in test_simulator.py, a run the simulator stored, compared with the
  samples it sent live.
"""
from __future__ import annotations

import json
import os
import struct
import subprocess
import zlib
from pathlib import Path

import pytest

from safecracker_dashboard import runfile

ROOT = Path(__file__).resolve().parents[2]
FIRMWARE_TESTS = ROOT / "firmware" / "host" / "build" / "safecracker_tests"


def chunk(kind: int, payload: bytes, ring: int = 7, last: int = 0, seq: int = 0, version: int = 1) -> bytes:
    head = b"SCHK" + struct.pack("<BBHIIIHH", kind, 0, len(payload), ring, last, seq, version, 0)
    body = head + payload
    return body + struct.pack("<I", zlib.crc32(body[4:]))


class BitWriter:
    def __init__(self):
        self.bits = []

    def put(self, v: int, n: int) -> None:
        self.bits += [(v >> (n - 1 - i)) & 1 for i in range(n)]

    def unary(self, q: int) -> None:
        self.bits += [0] * q + [1]

    def data(self) -> bytes:
        b = self.bits + [0] * (-len(self.bits) % 8)
        return bytes(int("".join(map(str, b[i:i + 8])), 2) for i in range(0, len(b), 8))


def fold(r: int) -> int:
    return r << 1 if r >= 0 else ((-(r + 1)) << 1) | 1


def encode_block(first: int, samples: list[tuple], cpr: int = 0, order: int = 1, param: int | str | None = "best"
                 ) -> bytes:
    """samples are (us, seq, st, a_mdeg or angle counts, raw, f). A test
    encoder: one predictor order for every field, and a Rice parameter (the
    cheapest one with "best") or the escape (None), as RFC 9639 codes a
    subframe."""
    w = BitWriter()
    for f in range(6):
        x = [s[f] for s in samples]
        width = runfile.FIELD_BITS[f]
        w.put(order, 3)
        for v in x[:order]:
            w.put(v & ((1 << width) - 1), width)
        w.put(1, 2)
        w.put(0, 4)
        res = [x[i] - runfile._predict(x, i, order) for i in range(order, len(x))]
        k = param
        if k == "best":
            k = min(range(31), key=lambda k: sum((fold(r) >> k) + 1 + k for r in res))
        if k is None:
            bits = max([abs(r).bit_length() + 1 for r in res if r] or [0])
            w.put(31, 5)
            w.put(bits, 5)
            for r in res:
                if bits:
                    w.put(r & ((1 << bits) - 1), bits)
        else:
            w.put(k, 5)
            for r in res:
                u = fold(r)
                w.unary(u >> k)
                w.put(u & ((1 << k) - 1), k)
    return struct.pack("<IHH", first, len(samples), cpr) + w.data()


def line_record(number: int, text: str, source: int = 0, us: int = 5, slots: int = 1) -> bytes:
    raw = text.encode()
    return struct.pack("<BIBBqH", 2, number, slots, source, us, len(raw)) + raw


def sample_record(number: int, seq: int, us: int, st: int, a: int, raw: int, f: int) -> bytes:
    return struct.pack("<BIIqiiiH", 1, number, seq, us, st, a, raw, f)


SAMPLES = [(1000 + 12500 * i, 40 + i, 3 * i, -500 + 88 * i, 123000 + (i * 37) % 11 - 5, 0 if i % 5 else 1)
           for i in range(20)]


def a_file(*extra: bytes) -> bytes:
    return (chunk(1, b"format=safecracker-run\nversion=1\n") +
            chunk(2, b"fw=abc1234\nrun=3\nset.grad=100\nset.dial_sign=\nzero_mdeg=-1234\n") + b"".join(extra))


@pytest.mark.parametrize("order,param", [(0, 30), (1, "best"), (2, "best"), (3, "best"), (4, "best"), (2, None), (0, None)])
def test_every_predictor_order_and_the_escape(order, param):
    first, cols = runfile.decode_sample_block(encode_block(9, SAMPLES, order=order, param=param))
    assert first == 9
    assert list(zip(*cols)) == SAMPLES


def test_negative_values_and_full_width_warm_up():
    samples = [(-5_000_000_000 + i, 0xFFFFFFF0 + i, -2**31 + i, 2**31 - 20 + i, -7, 0xFFFF) for i in range(10)]
    _, cols = runfile.decode_sample_block(encode_block(1, samples, order=2))
    assert list(zip(*cols)) == samples


def test_angle_in_encoder_counts_is_given_in_thousandths_of_a_degree():
    counts = [-3, -1, 0, 1, 4095, 4096, 10000]
    samples = [(i, i, 0, c, 0, 0) for i, c in enumerate(counts)]
    _, cols = runfile.decode_sample_block(encode_block(1, samples, cpr=4096, order=1))
    # trunc(c * 360000 / 4096), C++ division (toward zero)
    assert cols[3] == [-263, -87, 0, 87, 359912, 360000, 878906]


def test_a_whole_file_with_every_chunk_kind():
    block = encode_block(10, SAMPLES[:8])
    records = (line_record(5, '{"t":"evt","code":"state","name":"Execute","s":39}') +
               sample_record(6, 39, 999, 0, -588, 123001, 0) +
               line_record(7, '{"t":"cmd","id":4,"op":"hold"}', source=2, slots=2) +
               line_record(9, "not json"))
    data = a_file(chunk(3, records), chunk(5, block, last=17), chunk(4, struct.pack("<IIB", 18, 30, 2), last=30),
                  chunk(6, encode_block(0, [s[:5] + (32,) for s in SAMPLES[5:15]], order=1)))
    rf = runfile.parse(data)
    assert rf.bad_at is None
    assert rf.run_id == 3 and rf.setting("grad") == 100 and rf.setting("dial_sign") is None
    assert rf.info["zero_mdeg"] == "-1234"
    assert [c.type for c in rf.chunks] == [1, 2, 3, 5, 4, 6]
    assert [(ln.record, ln.source, (ln.msg or {}).get("t")) for ln in rf.lines] == [(5, 0, "evt"), (7, 2, "cmd"),
                                                                                    (9, 0, None)]
    assert [(g.first, g.last, g.why) for g in rf.gaps] == [(18, 30, "overwritten")]
    s = rf.samples
    # Seq 39 (plain record), 40-47 (Samples), then the window's 48-54: its
    # 45-47 repeat ring samples and are left out.
    assert list(s["seq"]) == list(range(39, 55))
    assert rf.window_samples == 10 and rf.window_kept == 7
    ring = s[s["seq"] == 45][0]
    assert ring["src"] == runfile.SRC_CODED and ring["f"] == 1 and ring["record"] == 15  # not 32
    win = s[s["seq"] == 50][0]
    assert win["src"] == runfile.SRC_WINDOW and win["f"] == 32 and win["record"] == 0
    assert s[0]["src"] == runfile.SRC_PLAIN and s[0]["a_mdeg"] == -588


def test_a_new_ring_id_starts_a_new_numbering():
    data = a_file(chunk(5, encode_block(1, SAMPLES[:4]), ring=7),
                  chunk(5, encode_block(1, SAMPLES[:4]), ring=8))
    rf = runfile.parse(data)
    assert rf.ring_ids == [7, 8]
    assert len(rf.samples) == 8
    assert list(rf.numbering_samples(1)["seq"]) == [40, 41, 42, 43]


@pytest.mark.parametrize("damage,why", [
    (lambda d: d[:-3], "cut short"),
    (lambda d: d[:-30] + bytes([d[-30] ^ 1]) + d[-29:], "CRC-32 differs"),
    (lambda d: d + b"\x00" * 40, "no chunk here"),
])
def test_a_damaged_chunk_ends_the_reading_and_keeps_what_came_before(damage, why):
    good = a_file(chunk(5, encode_block(1, SAMPLES[:4])))
    second = chunk(5, encode_block(5, SAMPLES[4:12]))
    rf = runfile.parse(damage(good + second))
    assert rf.bad_why == why
    if why == "no chunk here":  # bytes after the last chunk
        assert rf.bad_at == len(good) + len(second) and len(rf.samples) == 12
    else:
        assert rf.bad_at == len(good) and len(rf.samples) == 4


def test_another_file_version_is_not_read():
    rf = runfile.parse(a_file(chunk(5, encode_block(1, SAMPLES[:4]), version=2)))
    assert rf.bad_why == "run file version 2" and len(rf.samples) == 0


def test_a_block_that_does_not_decode_is_reported():
    rf = runfile.parse(a_file(chunk(5, encode_block(1, SAMPLES[:4])[:-6])))
    assert rf.bad_why.startswith("samples chunk:")


def test_tables(tmp_path):
    rf = runfile.parse(a_file(chunk(3, line_record(3, '{"t":"evt","code":"boot"}')),
                              chunk(5, encode_block(4, SAMPLES[:3]))))
    runfile.write_tables(rf, tmp_path)
    rows = (tmp_path / "samples.csv").read_text().splitlines()
    assert rows[0] == "s,us,st,a,raw,f,numbering,record,window"
    assert rows[1] == "40,1000,0,-0.5,122995,1,0,4,False"
    assert "boot" in (tmp_path / "lines.csv").read_text()
    info = json.loads((tmp_path / "info.json").read_text())
    assert info["samples"] == 3 and info["chunks"] == {"format": 1, "info": 1, "records": 1, "samples": 1}
    assert json.loads((tmp_path / "datapackage.json").read_text())["resources"][0]["path"] == "samples.csv"


@pytest.fixture(scope="module")
def firmware_file(tmp_path_factory):
    """The firmware's own run file with a fault window, and what the
    firmware's reader found in it."""
    if not FIRMWARE_TESTS.exists():
        pytest.skip("no firmware tests: run firmware/tools/check.sh first")
    out = tmp_path_factory.mktemp("fixture")
    env = {**os.environ, "SAFECRACKER_RUN_FIXTURE_DIR": str(out),
           "SAFECRACKER_WIRE_LOG_DIR": str(out)}
    done = subprocess.run([str(FIRMWARE_TESTS), "--gtest_filter=LaptopDecoder.*"], env=env,
                          capture_output=True, text=True, timeout=300)
    assert done.returncode == 0, done.stdout[-2000:]
    if not (out / "fault_window_run.scr").exists():
        pytest.fail("the firmware test did not write its file: is LaptopDecoder in this build?")
    return (out / "fault_window_run.scr").read_bytes(), json.loads((out / "fault_window_run.json").read_text())


def test_the_firmwares_own_file_reads_as_the_firmware_reads_it(firmware_file):
    data, want = firmware_file
    rf = runfile.parse(data)
    assert rf.bad_at is None, rf.bad_why
    assert "6 window" in rf.format_text  # the file names every chunk type it holds
    assert rf.info == dict(ln.partition("=")[::2] for ln in want["info"].splitlines())
    assert sum(c.type == 6 for c in rf.chunks) == want["window_chunks"] > 0
    assert sum(c.type == 5 for c in rf.chunks) == want["sample_chunks"] > 0
    s = rf.samples
    ring = s[s["src"] != runfile.SRC_WINDOW]
    got = {int(r["record"]): [int(r[k]) for k in ("seq", "us", "st", "a_mdeg", "raw", "f")]
           for r in ring if r["src"] == runfile.SRC_CODED}
    assert got == {w[0]: w[1:] for w in want["samples"]}
    # The window: every sample the firmware read, the ones the ring did not
    # hold kept as window samples, and each of them carries flag 32.
    window = {w[0]: w for w in want["window"]}
    assert rf.window_samples == len(window)
    kept = s[s["src"] == runfile.SRC_WINDOW]
    assert len(kept) == rf.window_kept > 0
    for r in kept:
        assert [int(r[k]) for k in ("seq", "us", "st", "a_mdeg", "raw", "f")] == window[int(r["seq"])]
        assert r["f"] & 32
    assert [[ln.record, ln.text] for ln in rf.lines] == want["lines"]
    codes = {(ln.msg or {}).get("code") for ln in rf.lines}
    assert {"state", "fault", "save"} <= codes
