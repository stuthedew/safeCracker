"""The robot core's handling of received lines, without a link."""
from __future__ import annotations

import asyncio

from safecracker_dashboard.robot import Robot

READING = {"t": "evt", "code": "reading", "s": 1488, "s0": 1276, "side": "left", "i": 0, "fit": "ok", "cp": 9.984}
FIT = {"t": "evt", "code": "fit", "s": 1488, "trig": 1476, "base": -216450, "x": 1475.953, "lf": -216497,
       "lr": -216480, "mf": 7, "mr": 9346, "nf": 109, "nr": 82, "rs": 356}
SAMPLE = {"t": "d", "s": 1489, "us": 0, "st": 0, "a": 0.0, "raw": 0, "f": 0}


def test_a_reading_takes_the_fit_event_that_follows_it():
    r, seen = Robot(lambda: None), []
    r.on_reading.append(seen.append)
    r._handle(READING)
    assert seen == []  # held for its fit event
    r._handle(FIT)
    assert len(seen) == 1 and seen[0].detail["trig"] == 1476 and seen[0].s0 == 1276


def test_a_reading_without_a_fit_event_goes_on_at_the_next_line():
    r, seen = Robot(lambda: None), []
    r.on_reading.append(seen.append)
    r._handle({**READING, "fit": "no_contact", "cp": None})
    r._handle(SAMPLE)
    assert len(seen) == 1 and seen[0].detail is None


def test_a_fit_event_for_another_reading_is_not_attached():
    r, seen = Robot(lambda: None), []
    r.on_reading.append(seen.append)
    r._handle(READING)
    r._handle({**FIT, "s": 2000})
    r._handle(SAMPLE)
    assert len(seen) == 1 and seen[0].detail is None


def test_deferred_positions_leave_the_list_when_read_again():
    r = Robot(lambda: None)
    r._handle({"t": "evt", "code": "deferred", "s": 1, "ph": 4, "pos": 17.5, "n": 1, "why": "reading_rejected"})
    r._handle({"t": "evt", "code": "deferred", "s": 2, "ph": 4, "pos": 20.0, "n": 2, "why": "reading_rejected"})
    r._handle({"t": "evt", "code": "redo", "s": 3, "ph": 4, "n": 2})
    r._handle({"t": "evt", "code": "redone", "s": 4, "ph": 4, "pos": 17.5, "ok": True, "n": 1})
    assert [e["pos"] for e in r.deferred_now] == [20.0]
    # redone ok false holds; Unhold reads it again, and its position line clears it
    r._handle({"t": "evt", "code": "redone", "s": 5, "ph": 4, "pos": 20.0, "ok": False, "n": 1})
    assert [e["pos"] for e in r.deferred_now] == [20.0]
    r._handle({"t": "evt", "code": "position", "s": 6, "ph": 4, "pos": 20.0, "n": [0, 0, 0], "left": 5.5,
               "right": 12.5})
    assert r.deferred_now == []



def test_deferred_tests_of_wheel_identification_are_told_apart_by_wheel():
    """Phase 6 (firmware PR #113): every test of a gate has the gate as pos."""
    r = Robot(lambda: None)
    d = {"t": "evt", "code": "deferred", "ph": 6, "pos": 53, "why": "reading_rejected"}
    r._handle({**d, "s": 1, "wheel": 1, "n": 1})
    r._handle({**d, "s": 2, "wheel": 2, "n": 2})
    r._handle({"t": "evt", "code": "redo", "s": 3, "ph": 6, "n": 2})
    # a test's position line names the gate, not the wheel, so it clears nothing
    r._handle({"t": "evt", "code": "position", "s": 4, "ph": 6, "pos": 53, "n": [43, 80, 53], "left": 5.5,
               "right": 12.5})
    r._handle({"t": "evt", "code": "redone", "s": 4, "ph": 6, "pos": 53, "wheel": 1, "ok": True, "n": 1})
    assert [e["wheel"] for e in r.deferred_now] == [2]


def test_wheel_id_starts_a_new_deferred_list():
    """After wheel_unclear and Unhold the tests start again with nothing
    deferred, and no event says so."""
    r = Robot(lambda: None)
    r._handle({"t": "evt", "code": "deferred", "s": 1, "ph": 6, "pos": 53, "wheel": 2, "n": 1,
               "why": "reading_rejected"})
    r._handle({"t": "evt", "code": "wheel_id", "s": 2, "ph": 6, "n": 53, "wheel": None, "w": [], "high": 0,
               "low": 0})
    assert r.deferred_now == []


def test_the_contact_graph_follows_the_wheel_now_searched():
    r = Robot(lambda: None)
    pos = {"t": "evt", "code": "position", "s": 1, "ph": 4, "pos": 0, "n": [0, 0, 0], "left": 5.5, "right": 12.5}
    r._handle(pos)
    r._handle({"t": "evt", "code": "low_point", "s": 2, "ph": 5, "n": 53, "w": 6.2, "high": 7})
    r._handle({"t": "evt", "code": "wheel_id", "s": 3, "ph": 6, "n": 53, "wheel": None, "w": [7, 7, 7],
               "high": 7, "low": 6.2})
    assert r.mapping_from == (0, 0)  # unclear: still the first wheel's Mapping
    r._handle({"t": "evt", "code": "wheel_id", "s": 4, "ph": 6, "n": 53, "wheel": 3, "w": [7, 7, 6.3],
               "high": 7, "low": 6.2})
    assert r.mapping_from == (0, 0)  # no Mapping after it yet: the graph keeps the first
    r._handle({**pos, "s": 5, "n": [0, 0, 53]})
    assert r.mapping_from == (1, 1)  # phase 7 has begun its Mapping


def test_a_restart_is_pending_until_hello_names_the_new_angle_source():
    r = Robot(lambda: None)
    r._handle({"t": "hello", "proto": 1, "ferr_check": True, "sensors": {"angle": {"name": "AS5600"}}})
    r._handle({"t": "set", "k": "angle_src", "v": 1, "u": "", "layer": "robot"})
    r._handle({"t": "evt", "code": "restart_needed", "s": 1, "key": "angle_src"})
    assert r.restart_pending == "angle_src" and r.stall_check is True
    r._handle({"t": "hello", "proto": 1, "ferr_check": False, "sensors": {"angle": {"name": "steps"}}})
    assert r.restart_pending is None and r.stall_check is False and r.angle_from_steps



def test_run_values_lost_in_a_restart_wait_for_idle():
    """A robot that starts in Aborted (no AS5600: self_test) takes run values
    only once it is back in Idle; robot values are not the host's to send."""
    async def main():
        r = Robot(lambda: None)
        r.connected = True
        sent = []

        async def record(values):
            sent.append(dict(values))
        r._send_values = record
        r.settings["grad"] = {"k": "grad", "v": 100, "layer": "run"}
        r.settings["run_cur_ma"] = {"k": "run_cur_ma", "v": 900, "layer": "robot"}
        r._remember("set", "grad", 100)
        r._remember("set", "run_cur_ma", 800)
        assert r.run_values == {"grad": 100}
        r._handle({"t": "hello", "reset": "software"})
        r._handle({"t": "evt", "code": "state", "name": "Aborted", "s": 1})
        r._handle({"t": "set", "k": "grad", "v": None, "u": "graduations", "layer": "run"})
        r._handle(SAMPLE)
        await asyncio.sleep(0)
        assert sent == []  # refused in Aborted, so kept
        r._handle({"t": "evt", "code": "state", "name": "Stopped", "s": 2})
        r._handle({"t": "evt", "code": "state", "name": "Idle", "s": 3})
        await asyncio.sleep(0)
        assert sent == [{"grad": 100}]
        r._handle({"t": "hello", "reset": "software"})  # a reconnect: the values are still there
        r._handle({"t": "set", "k": "grad", "v": 100, "u": "graduations", "layer": "run"})
        r._handle(SAMPLE)
        await asyncio.sleep(0)
        assert sent == [{"grad": 100}]

    asyncio.run(main())


def test_the_newest_storage_line_is_kept():
    r = Robot(lambda: None)
    r._handle({"t": "evt", "code": "storage", "s": 1, "fs": False, "fs_state": "damaged", "ck": "none",
               "ck_other_bad": False})
    assert r.storage["fs_state"] == "damaged" and r.storage_n == 1


def test_the_run_file_and_its_saves_last_until_the_next_start():
    r = Robot(lambda: None)
    state = {"t": "evt", "code": "state", "name": "Starting", "sv": 3, "mode": "Manual", "s": 1}
    r._handle(state)
    r._handle({"t": "evt", "code": "run_file", "s": 2, "ok": True, "run": 13, "deleted": 0, "ms": 41})
    r._handle({"t": "evt", "code": "save", "s": 3, "run": 13, "ok": True, "end": False, "ms": 38})
    r._handle({"t": "evt", "code": "save", "s": 4, "run": 13, "ok": False, "why": "flash_full", "end": False,
               "ms": 12})
    assert r.run_file["run"] == 13 and r.save_n == 2 and r.last_save["why"] == "flash_full"
    r._handle({**state, "name": "Stopped", "sv": 2})
    assert r.run_file["run"] == 13  # kept after the run
    r._handle({**state, "s": 9})
    assert r.run_file is None and r.save_n == 0 and r.last_save is None
