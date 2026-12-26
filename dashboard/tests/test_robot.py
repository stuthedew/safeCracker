"""The robot core's handling of received lines, without a link."""
from __future__ import annotations

import asyncio

from safecracker_dashboard.robot import LinkSession, LinkStep, Robot, RunInProgress, RunResuming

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
    r._handle({"t": "hello", "proto": 2, "ferr_check": True, "sensors": {"angle": {"name": "AS5600"}}})
    r._handle({"t": "set", "k": "angle_src", "v": 1, "u": "", "layer": "robot"})
    r._handle({"t": "evt", "code": "restart_needed", "s": 1, "key": "angle_src"})
    assert r.restart_pending == "angle_src" and r.stall_check is True
    r._handle({"t": "hello", "proto": 2, "ferr_check": False, "sensors": {"angle": {"name": "steps"}}})
    assert r.restart_pending is None and r.stall_check is False and r.angle_from_steps



def test_run_values_lost_in_a_restart_wait_for_idle():
    """A robot that starts in Aborted (no AS5600: self_test) takes run values
    only once it is back in Idle; robot values are not the host's to send."""
    async def main():
        r = Robot(lambda: None)
        r.session = LinkSession(LinkStep.UP)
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


def _d(s, us):
    return {"t": "d", "s": s, "us": us, "st": 0, "a": 0.0, "raw": 0, "f": 0}


def test_samples_numbered_again_after_a_restart_start_a_new_numbering():
    r = Robot(lambda: None)
    for s in range(5000, 5010):
        r._handle(_d(s, s * 12500))
    r._handle({"t": "evt", "code": "reading", "s": 5008, "s0": 5001, "side": "left", "i": 0, "fit": "ok", "cp": 9.9})
    r._handle({"t": "hello", "proto": 2, "reset": "power_on"})
    r._handle(_d(0, 12500))  # no FRAM: the ring starts empty, and so do the numbers
    assert r.sample_epoch == 1 and [x[0] for x in r.samples] == [0]
    assert len(r.restarts) == 1 and r.restarts[0]["renumbered"] is True
    old = r.readings[0]
    assert old.epoch == 0 and r.samples_between(old.s0, old.s1, old.epoch) == []


def test_a_reconnect_without_a_restart_keeps_the_samples():
    r = Robot(lambda: None)
    for s in range(100, 110):
        r._handle(_d(s, s * 12500))
    r._handle({"t": "hello", "proto": 2, "reset": "power_on"})  # the same reset reason as before
    r._handle(_d(110, 110 * 12500))
    assert r.sample_epoch == 0 and r.restarts == [] and len(r.samples) == 11


def test_a_restart_with_fram_keeps_the_numbers_and_is_seen_by_the_time():
    r = Robot(lambda: None)
    for s in range(100, 110):
        r._handle(_d(s, 60_000_000 + s))
    r._handle({"t": "hello", "proto": 2, "reset": "software", "log": "fram"})
    r._handle(_d(110, 2_000_000))  # the ring went on; the robot's clock started again
    assert r.sample_epoch == 0 and len(r.restarts) == 1 and r.restarts[0]["renumbered"] is False


def test_a_restart_without_fram_renumbers_even_when_the_new_count_is_ahead():
    r = Robot(lambda: None)
    for s in range(100, 110):
        r._handle(_d(s, 1_400_000 + s))  # a short session before the restart
    r._handle({"t": "hello", "proto": 2, "reset": "power_on", "log": "ram"})
    r._handle(_d(150, 1_200_000))  # counted again from 0, past the old newest, before the reconnect
    assert r.sample_epoch == 1 and [x[0] for x in r.samples] == [150]
    assert r.restarts[0]["renumbered"] is True


def test_a_resume_goes_on_with_the_run_and_keeps_its_positions():
    r = Robot(lambda: None)
    state = {"t": "evt", "code": "state", "name": "Starting", "sv": 3, "mode": "Production", "s": 1}
    r._handle(state)
    r._handle({"t": "evt", "code": "run_file", "s": 2, "ok": True, "run": 13, "deleted": 0, "ms": 41})
    assert r.run_in_progress is True
    r._handle({"t": "evt", "code": "position", "s": 3, "ph": 4, "pos": 2.5, "n": [2.5, 2.5, 59], "left": 5.5,
               "right": 12.5})
    r._handle({**state, "name": "Stopped", "sv": 2, "s": 4})
    r._handle({"t": "evt", "code": "run_resume", "s": 5, "ok": True, "run": 13, "zero_set": True, "gap": False})
    r._handle({**state, "s": 6})
    assert len(r.positions) == 1 and r.run_file["run"] == 13 and len(r.resumes) == 1
    r._handle({"t": "evt", "code": "save", "s": 7, "run": 14, "ok": True, "end": True, "ms": 30})
    assert r.run_in_progress is True  # another run's file ended, as a Manual session's at its Stop
    r._handle({"t": "evt", "code": "save", "s": 8, "run": 13, "ok": True, "end": True, "ms": 30})  # End run
    assert r.run_in_progress is False


def test_a_resume_that_did_not_start_leaves_the_next_run_a_new_one():
    """The checks passed, then the robot's own Start was refused (firmware
    Machine::resumeService) or a Stop came, and End run ended the run."""
    state = {"t": "evt", "code": "state", "name": "Starting", "sv": 3, "mode": "Production", "s": 1}
    resume = {"t": "evt", "code": "run_resume", "s": 5, "run": 13, "zero_set": True, "gap": False}
    for given_up in ([{**resume, "ok": False, "why": "busy"}], []):
        r = Robot(lambda: None)
        r._handle(state)
        r._handle({"t": "evt", "code": "run_file", "s": 2, "ok": True, "run": 13, "deleted": 0, "ms": 41})
        r._handle({"t": "evt", "code": "position", "s": 3, "ph": 4, "pos": 2.5, "n": [2.5, 2.5, 59], "left": 5.5,
                   "right": 12.5})
        r._handle({**state, "name": "Resetting", "s": 4})
        for m in [{**resume, "ok": True}, *given_up]:
            r._handle(m)
        r._handle({**state, "name": "Stopped", "s": 6})
        assert r.stored_run == RunInProgress(13)  # Resume and End run are offered again
        r._handle({"t": "evt", "code": "save", "s": 7, "run": 13, "ok": True, "end": True, "ms": 30})  # End run
        r._handle({**state, "s": 8})
        assert r.positions == [] and r.run_file is None and r.save_n == 0


def test_a_link_that_comes_back_during_a_resume_keeps_the_run():
    r = Robot(lambda: None)
    state = {"t": "evt", "code": "state", "name": "Resetting", "sv": 15, "mode": "Production", "s": 1}
    r._handle(state)
    r._handle({"t": "evt", "code": "run_file", "s": 2, "ok": True, "run": 13, "deleted": 0, "ms": 41})
    r._handle({"t": "evt", "code": "run_resume", "s": 5, "ok": True, "run": 13, "zero_set": True, "gap": False})
    r._handle({**state, "name": "Idle", "sv": 4, "s": 6})
    r._handle({"t": "hello", "proto": 2})
    r._handle({"t": "evt", "code": "storage", "fs": True, "ck": "valid", "run": 13, "ended": False})
    assert r.stored_run == RunResuming(13)
    r._handle({**state, "name": "Starting", "sv": 3, "s": 7})
    assert r.stored_run == RunInProgress(13) and r.run_file["run"] == 13 and r.run_in_progress_id == 13


def test_run_values_wait_while_a_resume_passes_through_idle():
    r = Robot(lambda: None)
    r.session, r.mode, r.state, r.stored_run = LinkSession(LinkStep.UP), "Production", "Idle", RunInProgress(13)
    r._restore = {"grad": 100}
    r._send_run_values()
    assert r._restore == {"grad": 100}  # kept: the robot restores the run's settings itself
    r._handle({"t": "evt", "code": "run_resume", "s": 5, "ok": True, "run": 13, "zero_set": True, "gap": False})
    assert r._restore == {}


def test_the_storage_line_says_whether_a_run_is_in_progress():
    r = Robot(lambda: None)
    line = {"t": "evt", "code": "storage", "fs": True, "fs_state": "ready", "ck": "valid", "ck_other_bad": False,
            "run": 12, "ended": False}
    r._handle(line)
    assert r.run_in_progress is True
    r._handle({**line, "ended": True})
    assert r.run_in_progress is False
    r._handle({**line, "ck": "none", "run": None, "ended": None})
    assert r.run_in_progress is False


def test_a_manual_session_during_a_run_keeps_the_run_file():
    # firmware/README.md: a Manual Start while a run is in progress makes no file and no save.
    r = Robot(lambda: None)
    state = {"t": "evt", "code": "state", "name": "Starting", "sv": 3, "mode": "Production", "s": 1}
    r._handle(state)
    r._handle({"t": "evt", "code": "run_file", "s": 2, "ok": True, "run": 13, "deleted": 0, "ms": 41})
    r._handle({"t": "evt", "code": "save", "s": 3, "run": 13, "ok": True, "end": False, "ms": 38})
    r._handle({**state, "name": "Stopped", "sv": 2, "s": 4})
    r._handle({**state, "name": "Idle", "sv": 4, "mode": "Manual", "s": 5})
    r._handle({**state, "mode": "Manual", "s": 6})
    assert r.run_file["run"] == 13 and r.save_n == 1 and r.run_in_progress is True


def test_the_boot_count_in_hello_settles_a_restart():
    r = Robot(lambda: None)
    r._handle({"t": "hello", "proto": 2, "reset": "power_on", "log": "ram", "boot_n": 17})
    for s in range(100, 110):
        r._handle(_d(s, 1_400_000 + s))
    r._handle({"t": "hello", "proto": 2, "reset": "power_on", "log": "ram", "boot_n": 17})
    r._handle(_d(110, 1_400_110))
    assert r.restarts == []
    r._restart_sent = True  # a restart the robot did not carry out: the count says so
    r._handle({"t": "hello", "proto": 2, "reset": "power_on", "log": "ram", "boot_n": 17})
    r._handle(_d(111, 1_400_111))
    assert r.restarts == [] and r._restart_sent is False
    r._handle({"t": "hello", "proto": 2, "reset": "power_on", "log": "ram", "boot_n": 18})
    r._handle(_d(150, 1_500_000))  # numbers and time both ahead, yet a new start
    assert len(r.restarts) == 1 and r.restarts[0]["renumbered"] is True and r.sample_epoch == 1


class _Lines:
    """A link that gives the read loop these lines, then ends."""
    time_scale = 1.0

    def __init__(self, lines):
        self.lines = [x.encode() for x in lines]

    async def readline(self):
        return self.lines.pop(0) if self.lines else None


class _Silent(_Lines):
    """A link that gives its lines, then nothing more and never closes: a TCP
    connection over a Wi-Fi link that died."""

    async def readline(self):
        if self.lines:
            return self.lines.pop(0)
        await asyncio.Event().wait()


def test_a_silent_link_counts_as_lost_after_four_missing_answers():
    from safecracker_dashboard import robot
    r, notes = Robot(lambda: None), []
    r.listeners.append(lambda d, m, raw: notes.append(m))
    r.link = _Silent(['{"t":"pong","n":1}'])

    async def main():
        loop = asyncio.get_running_loop()
        t0 = loop.time()
        await asyncio.wait_for(r._read_loop(), 2.0)  # returns, so the link is closed and opened again
        return loop.time() - t0

    took = asyncio.run(main())
    assert robot.SILENCE_S == 0.5 and 0.5 <= took < 1.0
    assert r.last_rx > 0 and notes[-1] == {"note": "link_silent", "s": 0.5}


def test_samples_the_robot_did_not_store_stay_out_of_the_run_folder(tmp_path):
    """Firmware: a sample taken outside the active states carries flag 32 and
    is not stored (Stuart, 29 Nov). The laptop shows it and records it nowhere."""
    from safecracker_dashboard.recorder import Recorder
    rec = Recorder(tmp_path)
    r = Robot(lambda: None, rec)
    r.link = _Lines(['{"t":"d","s":10,"us":0,"st":0,"a":0,"raw":0,"f":0}',
                     '{"t":"d","s":11,"us":12500,"st":0,"a":0,"raw":0,"f":32}',
                     '{"t":"d","s":12,"us":25000,"st":0,"a":0,"raw":0,"f":40}'])
    asyncio.run(r._read_loop())
    rec.close()
    assert [x[0] for x in r.samples] == [10, 11, 12]  # all shown live
    rows = (rec.folder / "samples.csv").read_text().splitlines()
    assert [x.split(",")[0] for x in rows[1:]] == ["10"]
    wire = (rec.folder / "wire.jsonl").read_text()
    assert '"s":10' in wire and '"s":11' not in wire and '"s":12' not in wire


def test_a_fram_restart_repeats_only_numbers_the_robot_did_not_store():
    """A ring in FRAM goes on from its last stored record, so the numbers of
    samples sent but not stored (flag 32) come again after a restart."""
    r = Robot(lambda: None)
    r._handle({"t": "hello", "proto": 2, "reset": "power_on", "log": "fram", "boot_n": 4})
    for s in range(100, 110):
        r._handle({**_d(s, 1_000_000 + s), "f": 0 if s < 105 else 32})  # Execute, then Idle
    r._handle({"t": "hello", "proto": 2, "reset": "software", "log": "fram", "boot_n": 5})
    r._handle(_d(105, 2_000))
    assert len(r.restarts) == 1 and r.restarts[0]["renumbered"] is False and r.sample_epoch == 0
    assert [x[0] for x in r.samples] == [100, 101, 102, 103, 104, 105] and r.samples[-1][5] == 0
    assert r.session.resend_from is None and r.newest_s == 105
    # A stored number that comes again is a new numbering.
    r._handle({"t": "hello", "proto": 2, "reset": "software", "log": "fram", "boot_n": 6})
    r._handle(_d(103, 3_000))
    assert r.restarts[-1]["renumbered"] is True and r.sample_epoch == 1 and [x[0] for x in r.samples] == [103]


def test_each_fault_record_is_kept_once_in_order():
    r = Robot(lambda: None)
    r._handle({"t": "hello", "proto": 2, "boot_n": 6})
    first = {"t": "evt", "code": "fault", "fault": "self_test", "bits": 2048, "state": "Resetting",
             "s": 0, "us": 8528157, "a": 0, "raw": 0}
    second = {**first, "fault": "encoder", "bits": 2064, "state": "Clearing", "us": 11562307}
    r._handle(first)
    r._handle(second)
    r._handle(second)  # sent again after the next hello
    assert [(f["fault"], f["bits"]) for f in r.faults] == [("self_test", 2048), ("encoder", 2064)]
    assert r.fault["fault"] == "encoder"


def test_health_records_keep_the_newest_and_add_up_the_losses():
    r = Robot(lambda: None)
    r._handle({"t": "evt", "code": "ring", "log": "fram", "slots": 5038, "records": 0})
    base = {"t": "evt", "code": "health", "ms": 60000, "gap_us": 12600, "missed": 0, "ring": 10, "bad": 0,
            "lines_ns": 0, "mem": 180000, "load": [10, 20], "tx_drop": 0, "links": 0}
    r._handle({**base, "s": 100, "missed": 2, "links": 1})
    r._handle({**base, "s": 200, "missed": 1})
    assert r.health["s"] == 200 and r.health["host_t"] > 0 and r.ring_slots == 5038
    assert r.health_totals == {"missed": 3, "bad": 0, "lines_ns": 0, "tx_drop": 0, "links": 1}


def test_a_dial_slip_is_kept_for_the_run():
    r = Robot(lambda: None)
    slip = {"t": "evt", "code": "dial_slip", "s": 1, "ph": 4, "pos": 51.0, "at": 44, "shift": 1.0,
            "d": [1.0, 1.0], "ref": [10.0, 20.0], "lim": [0.4, 0.4]}
    r._handle(slip)
    assert r.dial_slips == [slip]


def test_nothing_a_link_brought_outlives_it():
    """The values of the last link stay on the screens until the next link
    opens, which starts without any (robot.LinkSession)."""
    class Link(_Silent):
        name = "test"
        time_scale = 1

        async def open(self):
            pass

        async def write(self, _data):
            pass

        async def close(self):
            pass

    links = [Link(['{"t":"hello","proto":2,"boot_n":4}', '{"t":"evt","code":"dial_zero","s":1,"am":90000}',
                   '{"t":"evt","code":"storage","s":1,"fs":true,"ck":"none"}',
                   '{"t":"evt","code":"fram","s":1,"why":"absent"}']), Link([])]

    async def main():
        r = Robot(lambda: links.pop(0))
        await r._session()  # ends when the link has been silent for SILENCE_S
        first = r.session
        assert first.step is LinkStep.SETTINGS  # no sample came
        await r._close_link()
        assert not r.connected and (r.zero_deg, r.storage["fs"], r.fram_why) == (90.0, True, "absent")
        task = asyncio.create_task(r._session())
        await asyncio.sleep(0.05)
        assert r.connected and r.session is not first and r.session.step is LinkStep.HELLO_SENT
        assert (r.zero_deg, r.storage, r.fram_why) == (None, None, None)
        await task
        await r._close_link()

    asyncio.run(main())
