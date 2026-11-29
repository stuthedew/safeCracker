"""The robot core's handling of received lines, without a link."""
from __future__ import annotations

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
