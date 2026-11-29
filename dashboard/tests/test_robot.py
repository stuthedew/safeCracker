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
