"""The dashboard's core against the firmware simulator, through the real protocol."""
from __future__ import annotations

import asyncio
import csv
import json
import subprocess
import time
import zlib
from pathlib import Path

from safecracker_dashboard import GIT_DESCRIBE, improv, protocol, review, runfile, stop_rise
from safecracker_dashboard.copies import CopyError
from safecracker_dashboard.links import SimLink, Simulator
from safecracker_dashboard.session import Session

PLAIN = [("grad", 100), ("n_read", 3), ("cr_mid_mnum", 15000), ("cr_span_mnum", 7000), ("rd_stop_unm", 2000),
         ("feed_mnps", 1000)]  # the plain lock of firmware/host/tests/sil_test.py
WHEEL_PACK = [("grad", 100), ("n_read", 1), ("cr_mid_mnum", 9000), ("cr_span_mnum", 6000),
              ("rd_stop_unm", 2000), ("feed_mnps", 1000)]  # mapping_run_test.cpp: contact region 5.5 to 12.5
# The wheel pack's default noise, 0.11 mN·m, equals lc_noise_lim's default, so
# about 1 Start in 66 met the fault lc_noise; at 0.09 it is about 1 in 9
# million (firmware/README.md, `--noise`, firmware PR #123).
WHEEL_PACK_ARGS = ["--wheel-pack", "--noise", "0.09"]


async def until(cond, seconds: float, what: str) -> None:
    deadline = time.monotonic() + seconds
    while not cond():
        assert time.monotonic() < deadline, f"timed out waiting for {what}"
        await asyncio.sleep(0.01)


async def ok(robot, op, **args):
    ack, _ = await robot.cmd(op, **args)
    assert ack["ok"], f"{op} refused: {ack.get('why')}"


async def once_not_busy(ask, seconds=10):
    """The answer (a `why`, or None) once the robot does not refuse `busy`.
    After a stop the laptop reads the run's new bytes, and the robot refuses
    `restart` and `run_resume` during that read (firmware/README.md)."""
    end = asyncio.get_running_loop().time() + seconds
    while (why := await ask()) == "busy" and asyncio.get_running_loop().time() < end:
        await asyncio.sleep(0.02)
    return why


async def to_state(robot, name, seconds=10):
    await until(lambda: robot.state == name, seconds, f"state {name} (now {robot.state})")


async def start_session(sim, tmp_path, speed, args=(), profile=PLAIN):
    simulator = Simulator(sim, speed, list(args))
    s = Session(lambda: SimLink(simulator), tmp_path)
    s.start()
    r = s.robot
    hello = await r.wait_hello()
    assert hello["sim"] is True
    await to_state(r, "Idle")
    for k, v in profile:
        await ok(r, "set", k=k, v=v)
    return s, r


async def manual_execute(r):
    await ok(r, "stop")
    await to_state(r, "Stopped")
    await ok(r, "mode", mode="manual")
    await ok(r, "reset")
    await to_state(r, "Idle")
    await ok(r, "start")
    await to_state(r, "Execute")
    await ok(r, "dial", n=0)
    await until(lambda: r.zero_deg is not None, 2, "the dial_zero event")


def test_manual_session_fit_and_recording(simulator, tmp_path, schema_check):
    async def main():
        s, r = await start_session(simulator, tmp_path, speed=10)
        sent = []
        r.listeners.append(lambda d, m, raw: sent.append(m) if d == "tx" else None)
        await manual_execute(r)
        ack, done = await r.cmd("goto", wait_done=True, done_timeout=10, to=15)
        assert done["why"] == "target"
        ack, done = await r.cmd("read", wait_done=True, done_timeout=10, to=22, dir=1, nps=0, stop_mNm=2.0)
        assert done["why"] == "torque_stop" and done["fit"] == "ok"
        await until(lambda: r.readings and r.readings[-1].laptop, 5, "the laptop fit")
        reading = r.readings[-1]
        assert reading.source == "manual" and reading.s0 == done["s0"]
        assert reading.laptop["status"] == "ok"
        # sil_test.py's limit: the two fits agree well inside the 0.036 number the design allows.
        assert abs(reading.laptop["cp"] - done["cp"]) < 0.02
        await s.close()
        return s, sent, {x[0]: x[5] for x in r.samples}

    s, sent, live = asyncio.run(main())
    for m in sent:
        schema_check(m)
    folder = s.recorder.folder
    for name in ("meta.json", "wire.jsonl", "samples.csv", "events.csv", "readings.csv", "labels.csv",
                 "contacts.csv", "datapackage.json", "requirements.txt"):
        assert (folder / name).exists(), name
    wire = [json.loads(line) for line in (folder / "wire.jsonl").read_text().splitlines()]
    assert {w["dir"] for w in wire} >= {"rx", "tx", "host"}
    samples = list(csv.DictReader((folder / "samples.csv").open()))
    seqs = [int(x["s"]) for x in samples]
    # The run folder leaves out the samples the robot did not store (flag 32,
    # firmware PR #137): every number missing from it is one of those.
    missing = sorted(set(range(seqs[0], seqs[-1] + 1)) - set(seqs))
    assert all(live.get(n, 0) & protocol.F_NOT_STORED for n in missing), "a stored sample is missing"
    assert not any(int(x["f"]) & protocol.F_NOT_STORED for x in samples)
    assert not [w for w in wire if w.get("msg", {}).get("t") == "d" and w["msg"]["f"] & protocol.F_NOT_STORED]
    meta = json.loads((folder / "meta.json").read_text())
    assert meta["hello"]["sim"] is True
    # The laptop's code is named by its commit, as the firmware is
    # (firmware/tools/build.sh). The tests run in a git checkout.
    git = subprocess.run(GIT_DESCRIBE, cwd=Path(__file__).parent, capture_output=True, text=True, check=True)
    assert meta["dashboard_git"] == git.stdout.strip()
    rows = list(csv.DictReader((folder / "readings.csv").open()))
    assert rows and rows[0]["laptop_fit"] == "ok"


def test_jog_repeats_while_held_and_stops_on_release(simulator, tmp_path):
    async def main():
        s, r = await start_session(simulator, tmp_path, speed=10)
        await manual_execute(r)
        before = r.number(r.samples[-1][3])
        r.jog_press(1, 2.0)
        await asyncio.sleep(0.15)  # 1.5 simulated seconds
        released = len(r.samples)
        r.jog_release()
        await until(lambda: any(k == "done" and '"released"' in text for _, _, _, k, text in s.lines), 1,
                    "done why released")
        await asyncio.sleep(0.1)
        moved = r.number(r.samples[-1][3]) - before
        after = r.number(r.samples[-1][3]) - r.number(r.samples[released][3])
        await s.close()
        return moved, after

    moved, after = asyncio.run(main())
    assert 2.0 < moved < 4.5, moved  # about 1.5 s of jog at 2 numbers/s
    assert after < 0.5, after  # jog_stop ends it at once; the 0.5 s timeout would add up to 1 number


def test_stall_detection_is_off_while_the_angle_is_the_step_count(simulator, tmp_path):
    """Firmware PR #102: --angle-src 1 stands for the setting and a restart."""
    async def main():
        s, r = await start_session(simulator, tmp_path, speed=10, args=["--angle-src", "1"])
        assert r.stall_check is False and r.angle_from_steps and r.restart_pending is None
        await manual_execute(r)
        before = r.number(r.samples[-1][3])
        r.jog_press(1, 2.0)
        await asyncio.sleep(0.15)
        r.jog_release()
        await asyncio.sleep(0.1)
        moved = r.number(r.samples[-1][3]) - before
        await s.close()
        return moved

    moved = asyncio.run(main())
    assert 2.0 < moved < 4.5, moved  # the step count turns into dial numbers as the angle sensor does


def test_dial_zero_follows_dial_and_hello(simulator, tmp_path):
    async def main():
        s, r = await start_session(simulator, tmp_path, speed=1)
        assert r.zero_deg is None  # the dial position is not set after a start
        await manual_execute(r)
        assert abs(r.number(r.samples[-1][3])) < 0.05 or r.number(r.samples[-1][3]) > 99.95
        zero = r.zero_deg
        r.session.zero_deg = None
        await r.send({"t": "hello", "proto": 2})  # as a dashboard that connects later
        await until(lambda: r.zero_deg is not None, 2, "dial_zero after hello")
        await s.close()
        return zero, r.zero_deg

    zero, again = asyncio.run(main())
    assert again == zero


def test_a_whole_run_on_the_wheel_pack(simulator, tmp_path):
    """Phases 2 to 8 to Complete (wheel_id_run_test.cpp): the gate of wheel 3
    at 53, then wheel 2's at 80 with wheel 3 parked, then the open lock."""
    async def main():
        s, r = await start_session(simulator, tmp_path, speed=50, args=WHEEL_PACK_ARGS, profile=WHEEL_PACK)
        await manual_execute(r)
        await ok(r, "stop")
        await to_state(r, "Stopped")
        await ok(r, "mode", mode="production")
        await ok(r, "reset")
        await to_state(r, "Idle")
        await ok(r, "start")
        run = r.run_in_progress_id
        # During the run the laptop kept its copy of the run up to the
        # robot's saves (copies.py, `_follow`): at most the last position's
        # bytes are missing from it before the run ends.
        part = tmp_path / "robot-runs" / f"run-{run}.part"
        await until(lambda: len(r.positions) >= 10, 120, "ten positions")
        await until(lambda: part.exists() and part.stat().st_size > 0, 60, "the copy during the run")
        assert r.state == "Execute"
        await to_state(r, "Complete", 240)
        await until(lambda: all(x.laptop for x in r.readings), 10, "the laptop fits")
        await until(lambda: r.last_save and r.last_save.get("end"), 10, "the run file finished")
        # After the last save the copy reads the run's last bytes at once.
        await until(lambda: r.copies.following is None and part.exists()
                    and part.stat().st_size == r.last_save["bytes"], 20, "the copy up to the last save")
        copies = await r.copies.copy_uncopied()
        await s.close()
        return s, r, copies

    s, r, copies = asyncio.run(main())
    _check_the_stored_run(r, tmp_path / "robot-runs" / copies[-1]["file"])
    # Two Mappings: the second with wheel 3 on its gate (phase 7).
    assert [p["ph"] for p in r.positions].count(4) == 80
    first_gate = next(i for i, p in enumerate(r.positions) if p["ph"] == 5)
    assert [p["ph"] for p in r.positions[:first_gate]].count(4) == 40
    gates = [lp["n"] for lp in r.low_points if lp["ph"] == 5]
    assert gates == [53, 80]
    # Wheel identification: 3 test combinations, then 2.
    assert [p["ph"] for p in r.positions].count(6) == 5
    run = [x for x in r.readings if x.source == "run"]
    assert run and all(x.phase in (2, 4, 5, 6) for x in run)
    # Every reading of this run rose by the stop rise, so each has its fit
    # event, with the confirmation travel after the stop-rise sample.
    assert all(x.detail and x.s0 < x.detail["trig"] < x.s1 and "x" in x.detail for x in run)
    # The robot's own contact points: a reading a false-contact check rejected
    # (PR #99) has none, and the robot repeats it.
    # A laptop fit can fail too: in one run of 432 kept readings
    # piecewise-regression gave no_breakpoint once (Mapping 82.5, right side,
    # 146 points). Those are left out of the comparison and counted.
    kept = [x for x in run if x.robot_fit == "ok"]
    both = [x for x in kept if x.laptop.get("cp") is not None]
    assert len(kept) - len(both) <= 2, [x.laptop for x in kept if x not in both]
    kept = both
    diffs = [abs(x.laptop["cp"] - x.robot_cp) for x in kept]
    # The same comparison in degrees, against the robot's contact angle `x`:
    # 0.036° and 0.216° are the 0.01 and 0.06 numbers below at 100 graduations.
    angle = sorted(abs(x.laptop["bp_deg"] - x.detail["x"]) for x in kept)
    assert angle[len(angle) // 2] < 0.036, angle[len(angle) // 2]
    assert angle[-1] < 0.216, angle[-1]
    # Two fitting methods on the same noisy samples: the robot's own and
    # piecewise-regression. Runs of this test gave medians of 0.005 numbers
    # and largest differences of 0.017 to 0.038; the limits are sanity checks.
    diffs.sort()
    assert diffs[len(diffs) // 2] < 0.01, diffs[len(diffs) // 2]
    assert diffs[-1] < 0.06, diffs[-1]
    rows = list(csv.DictReader((s.recorder.folder / "contacts.csv").open()))
    assert len(rows) == len(r.positions)


def test_the_stop_rise_from_logged_final_turns(simulator, tmp_path):
    """The rule of dialing-procedure.md, "How large the rise is: the rule once
    turns are logged", on 22 Final turns that met no stop, in two runs: the
    robot's copies and the dashboard's run folder hold the same turns, and
    each is counted once."""
    combos = [[(10 + 4 * i) % 100, (20 + 7 * i) % 100, (31 + 11 * i) % 100] for i in range(22)]
    assert [35, 80, 53] not in combos

    seen = []

    async def run(r, trials):
        await ok(r, "trials_clear")
        for n in trials:
            await ok(r, "trial", n=n)
        await ok(r, "start", time=protocol.host_time())
        await to_state(r, "Execute")  # a new run clears the trial events the dashboard shows
        await until(lambda: len(r.trials) == len(trials), 240, "the trial events")
        seen.extend(r.trials)
        await ok(r, "stop")  # the list is done: the run would go on with phase 2
        await to_state(r, "Stopped")
        await ok(r, "reset")  # End run
        await to_state(r, "Idle")

    async def main():
        s, r = await start_session(simulator, tmp_path, speed=100, args=WHEEL_PACK_ARGS, profile=WHEEL_PACK)
        await manual_execute(r)
        await ok(r, "stop")
        await to_state(r, "Stopped")
        await ok(r, "mode", mode="production")
        await ok(r, "reset")
        await to_state(r, "Idle")
        await run(r, combos[:16])
        await run(r, combos[16:])
        await r.copies.copy_uncopied()
        await s.close()
        return r

    asyncio.run(main())
    assert len(seen) == 22 and all(not t["opened"] for t in seen)
    turns, problems = stop_rise.collect([tmp_path])
    assert problems == []
    assert len(list((tmp_path / "robot-runs").glob("*.scr"))) >= 2
    assert len(turns) == 22  # each turn once, from the copies and the run folder
    results = stop_rise.analyse(turns)
    assert len(results) == 1
    res = results[0]
    assert res.group.watch_mnps == 1000 and res.group.grad == 100  # fin_mnps not set: the feed rate
    assert res.n == 22 and res.opened == 0
    # Every turn carries its baseline: the drive cam's 30 mN·m on the model.
    assert all(t.base_unm is not None and abs(t.base_unm - 30000) < 2000 for t in turns)
    print(stop_rise.report(results))
    assert res.shapiro_p is not None
    if res.limit_unm is not None:
        # Above every logged rise, and the room below the torque limit is checked.
        assert res.limit_unm > max(res.peaks_unm)
        assert res.ceiling_ok is not None
    else:
        assert "not normal" in res.why_none


def _check_the_stored_run(r, path: Path) -> None:
    """The robot's run file, read back on the laptop (review.py), gives the
    run the dashboard saw live: the same samples, readings, positions and
    low points."""
    t0 = time.monotonic()
    rv = review.load(path)
    took = time.monotonic() - t0
    assert rv.rf.bad_at is None, rv.rf.bad_why
    assert rv.rf.info.get("mode") == "Production" and rv.rf.run_id is not None
    run_live = [x for x in r.readings if x.source == "run"]
    key = lambda x: (x.side, x.s0, x.s1, x.robot_fit, x.robot_cp, x.i, x.phase, x.pos, x.loc)  # noqa: E731
    assert [key(x) for x in rv.readings] == [key(x) for x in run_live]
    assert [x.detail for x in rv.readings] == [x.detail for x in run_live]
    assert rv.positions == r.positions and rv.low_points == r.low_points
    # Every sample the robot sent live and stored (the live view keeps the
    # last 3 minutes) is in the file with the same values, the angle too:
    # protocol 2 sends it in whole 0.001°, as the file keeps it. (Protocol 1's
    # decimal degrees lost up to 0.05° here, on 0.9% of the samples.)
    stored = [x for x in r.samples if not x[5] & protocol.F_NOT_STORED]
    lo, hi = stored[0][0], stored[-1][0]
    filed = rv.samples_between(lo, hi, 0)
    assert filed == stored
    assert max(abs(x[3]) for x in stored) > 100000  # where protocol 1 lost 0.05°
    # The whole-run views draw from it.
    tl = rv.timeline()
    assert tl["torque"] and tl["numbers"] and len(tl["t"]) == len(rv.rf.samples)
    assert len(rv.readings) > 400
    print(f"read {path.stat().st_size} bytes, {len(rv.rf.samples)} samples in {took:.1f} s")
    rv.write_tables()
    rows = list(csv.DictReader((rv.folder / "contacts.csv").open()))
    assert len(rows) == len(r.positions)
    assert len((rv.folder / "samples.csv").read_text().splitlines()) == len(rv.rf.samples) + 1


def test_wheel_count_hold_goes_on_with_the_measured_count(simulator, tmp_path):
    """count_wheels 0 and a profile of 4 wheels: the wheel pack has 3, so the
    run holds with why wheel_count; unhold with wheels = meas goes on (PR #92)."""
    async def main():
        profile = WHEEL_PACK + [("count_wheels", 0), ("wheels", 4)]
        s, r = await start_session(simulator, tmp_path, speed=50, args=WHEEL_PACK_ARGS, profile=profile)
        await manual_execute(r)
        await ok(r, "stop")
        await to_state(r, "Stopped")
        await ok(r, "mode", mode="production")
        await ok(r, "reset")
        await to_state(r, "Idle")
        await ok(r, "start")
        await until(lambda: r.state == "Held", 60, "the wheel count hold")
        assert r.why == "wheel_count" and r.wheel_count["meas"] == 3
        ack, _ = await r.cmd("unhold", wheels=2)
        assert not ack["ok"] and ack["why"] == "wheels_not_offered"
        await ok(r, "unhold", wheels=r.wheel_count["meas"])
        await until(lambda: r.state == "Execute", 5, "Execute")
        assert r.wheel_count["n"] == 3
        await ok(r, "stop")
        await s.close()

    asyncio.run(main())


def test_manual_cycles_try_a_combination_read_contact_points_and_count_wheels(simulator, tmp_path,
                                                                              schema_check):
    """The Manual tab's three cycles on the wheel pack (firmware
    manual_cycle_test.cpp): 35-80-53 opens at the hard stop near 2.1, every
    wheel on 50 reads 5.5 and 12.5, and the count is 3. Their events stay out
    of the run's positions, trials and wheel count."""
    async def main():
        profile = WHEEL_PACK + [("fin_past_mnum", 8000)]
        # Speed 4: the robot stops a cycle after 0.5 simulated seconds with no
        # line, 125 ms of real time here. At speed 10 (50 ms) a busy test
        # machine missed it in 4 of 6 tries. With 8 copies of this test at once
        # on 4 cores, the longest gap between pings was 0.2 to 0.4 s while the
        # first fit imported its package, and 35 to 87 ms once the package was
        # imported with the dashboard (analysis.py).
        s, r = await start_session(simulator, tmp_path, speed=4, args=WHEEL_PACK_ARGS, profile=profile)
        sent = []
        r.listeners.append(lambda d, m, raw: sent.append(m) if d == "tx" else None)
        await manual_execute(r)
        ack = await r.run_cycle("position", [50, 50, 50])
        assert ack["ok"], ack
        assert not (await r.run_cycle("wheel_count"))["ok"]  # busy while one runs
        await until(lambda: r.cycle is None, 60, "the position cycle")
        ack = await r.run_cycle("wheel_count")
        assert ack["ok"], ack
        await until(lambda: r.cycle is None, 60, "the wheel count cycle")
        ack = await r.run_cycle("try", [35, 80, 53])
        assert ack["ok"], ack
        await until(lambda: r.cycle is None, 60, "the trial combination cycle")
        ack = await r.run_cycle("try", [35, 80])
        assert not ack["ok"] and ack["why"] == "trial_wheels"
        await until(lambda: all(x.laptop for x in r.readings), 10, "the laptop fits")
        await s.close()
        return s, r, sent

    s, r, sent = asyncio.run(main())
    for m in sent:
        schema_check(m)
    ends = [m for m in r.cycle_results if m.get("code") == "cycle"]
    assert [(m["op"], m["end"]) for m in ends] == [("position", "complete"), ("wheel_count", "complete"),
                                                  ("try", "complete")]
    pos = next(m for m in r.cycle_results if m.get("code") == "position")
    assert pos["ph"] == protocol.PHASE_MANUAL and pos["n"] == [50, 50, 50]
    assert abs(pos["left"] - 5.5) < 0.125 and abs(pos["right"] - 12.5) < 0.125
    count = next(m for m in r.cycle_results if m.get("code") == "wheel_count")
    assert count["meas"] == 3
    trial = next(m for m in r.cycle_results if m.get("code") == "trial")
    assert trial["opened"] is True and abs(trial["stop"] - 2.1) < 0.5
    assert not r.positions and not r.trials and r.wheel_count is None
    # The position's readings are named as the Manual cycle's and recorded.
    run = [x for x in r.readings if x.source == "run"]
    assert run and all(x.phase == protocol.PHASE_MANUAL and x.pos == 50 for x in run)
    rows = list(csv.DictReader((s.recorder.folder / "readings.csv").open()))
    assert len(rows) == len(r.readings)


def test_reconnects_after_the_link_drops(simulator, tmp_path):
    async def main():
        s, r = await start_session(simulator, tmp_path, speed=1)
        await r.link.close()  # as if the cable were pulled
        await until(lambda: not r.connected, 5, "the drop")
        await until(lambda: r.connected and r.hello is not None and r.state == "Idle", 10, "the reconnect")
        await s.close()
        return s

    s = asyncio.run(main())
    notes = [json.loads(line)["msg"].get("note") for line in (s.recorder.folder / "wire.jsonl").read_text().splitlines()
             if '"host"' in line]
    assert notes.count("connected") >= 2


def test_restart_applies_the_angle_source(simulator, tmp_path):
    """Firmware PR #107: set angle_src, restart, and the next hello names the
    step count with stall detection off, as the Settings view does it."""
    async def main():
        s, r = await start_session(simulator, tmp_path, speed=1)
        assert r.stall_check is True and not r.angle_from_steps
        await ok(r, "set", k="angle_src", v=1)
        await until(lambda: r.restart_pending == "angle_src", 2, "the pending restart")
        first = r.hello_n
        assert await r.restart() is None
        assert r.hello_n == first + 1 and r.hello["reset"] == "software"
        assert r.angle_from_steps and r.stall_check is False
        await ok(r, "settings")
        await until(lambda: r.setting("angle_src") == 1, 2, "angle_src kept over the restart")
        assert r.restart_pending is None
        # Run values live in memory only; the dashboard sends them again.
        await until(lambda: all(r.setting(k) == v for k, v in PLAIN), 5, "the run values sent again")
        assert r.zero_deg is None  # the dial position went with the restart: Set zero again
        await manual_execute(r)
        why = await r.restart()  # refused in Execute: a run is never lost to it
        assert why == "wrong_state" and r.hello_n == first + 1
        await s.close()

    asyncio.run(main())


def test_format_run_storage(simulator, tmp_path):
    """Firmware PR #116: storage after each hello; storage_format deletes the
    stored runs, and a new storage event says when the format has ended."""
    async def main():
        s, r = await start_session(simulator, tmp_path, speed=1)
        await until(lambda: r.storage is not None, 2, "the storage event after hello")
        assert r.storage["fs"] is True and r.storage["fs_state"] == "ready"
        assert await r.format_storage() is None
        assert r.storage["fs_state"] == "formatted"
        await ok(r, "stop")  # the format has ended: commands are taken again
        await to_state(r, "Stopped")
        await s.close()

    asyncio.run(main())


def test_start_carries_the_laptop_time(simulator, tmp_path):
    """Firmware PR #121: Start takes the laptop's clock for the run file's
    header, and the robot makes the file in Starting and saves it in Stopping.
    Firmware without run storage ignores the field."""
    async def main():
        s, r = await start_session(simulator, tmp_path, speed=1)
        await ok(r, "stop")
        await to_state(r, "Stopped")
        await ok(r, "mode", mode="manual")
        await ok(r, "reset")
        await to_state(r, "Idle")
        await ok(r, "start", time=protocol.host_time())
        await to_state(r, "Execute")
        if r.setting("run_store") is not None:  # firmware with run storage step 2
            assert r.run_file is not None and r.run_file["ok"], r.run_file
            await ok(r, "stop")
            await to_state(r, "Stopped")
            await until(lambda: r.last_save is not None, 5, "the save of Stopping")
            assert r.last_save["ok"] and r.last_save["run"] == r.run_file["run"], r.last_save
        await s.close()

    asyncio.run(main())


def test_resume_and_end_run(simulator, tmp_path):
    """Firmware PR #123: Stopped with a run in progress offers Resume
    (`run_resume`), which goes on in the same run, and End run (`reset` in
    Production mode). After a restart the robot stays in Stopped with the run
    in progress, and a resume uses the checkpoint's dial position."""
    async def main():
        s, r = await start_session(simulator, tmp_path, speed=50, args=WHEEL_PACK_ARGS, profile=WHEEL_PACK)
        await manual_execute(r)
        await ok(r, "stop")
        await to_state(r, "Stopped")
        await ok(r, "mode", mode="production")
        await ok(r, "reset")
        await to_state(r, "Idle")
        await ok(r, "set", k="resume_tol_mdeg", v=2000)  # robot setting: the dial check after a restart
        await ok(r, "start", time=protocol.host_time())
        await until(lambda: len(r.positions) >= 2, 60, "two positions")
        await ok(r, "stop")
        await to_state(r, "Stopped")

        async def resume():
            ack, _ = await r.cmd("run_resume")
            return None if ack["ok"] else ack["why"]

        why = await once_not_busy(resume)
        if why == "bad_command":
            await s.close()
            return None  # firmware without run storage step 3
        assert why is None, why
        assert r.run_in_progress is True
        await until(lambda: r.resumes and r.resumes[-1].get("ok") is not None, 10, "the run_resume event")
        first = r.resumes[-1]
        assert first["ok"] and first["zero_set"] is True, first
        kept = len(r.positions)
        await to_state(r, "Execute", 15)
        assert len(r.positions) >= kept >= 2  # the run went on; its positions stayed
        await until(lambda: len(r.positions) > kept, 60, "a position after the resume")
        # A restart with the run in progress: Stopped, not Idle.
        await ok(r, "stop")
        await to_state(r, "Stopped")
        assert await once_not_busy(r.restart) is None
        await until(lambda: r.storage is not None, 5, "the storage event")
        assert r.storage["ended"] is False and r.run_in_progress is True and r.state == "Stopped"
        assert r.restarts, "the restart was not seen"
        n = len(r.resumes)
        assert await once_not_busy(resume) is None
        await until(lambda: len(r.resumes) > n, 10, "the run_resume event")
        second = r.resumes[-1]
        assert second["ok"] and second["zero_set"] is False and second["moved_mdeg"] <= 2000, second
        await to_state(r, "Execute", 15)
        # End run.
        await ok(r, "stop")
        await to_state(r, "Stopped")
        await ok(r, "reset")
        await until(lambda: r.run_in_progress is False, 10, "the save with end true")
        await to_state(r, "Idle")
        assert r.last_save["end"] is True
        assert r.restarts[-1]["renumbered"]  # the simulator keeps no ring, so its numbers start again
        await s.close()
        return r

    asyncio.run(main())


def test_runs_stored_on_the_robot_are_copied_to_the_laptop(simulator, tmp_path):
    """Firmware PR #126: the laptop reads a finished run file (`run_read`),
    confirms its size and CRC-32 (`run_copied`), and the robot lists the run
    as copied. The file's bytes stay out of wire.jsonl."""
    async def main():
        s, r = await start_session(simulator, tmp_path, speed=50, args=WHEEL_PACK_ARGS, profile=WHEEL_PACK)
        await manual_execute(r)  # a Manual session makes a run file too
        await ok(r, "goto", to=40)
        await asyncio.sleep(0.5)
        await ok(r, "stop")
        await to_state(r, "Stopped")
        try:
            done = await r.copies.copy_uncopied()
        except CopyError as e:
            assert e.why == "bad_command", e.why
            await s.close()
            return  # firmware before run storage step 4
        assert r.last_save["end"] is True  # the Stop of a Manual session finishes its file
        assert len(done) == 1, done
        rec = done[0]
        data = (tmp_path / "robot-runs" / rec["file"]).read_bytes()
        assert len(data) == rec["bytes"] and f"{zlib.crc32(data):08x}" == rec["crc32"]
        assert data[:4] == b"SCHK" and rec["bad_at"] is None and rec["chunks"] >= 2
        listing = await r.copies.list()
        assert [x["copied"] for x in listing] == [True]
        assert await r.copies.copy_uncopied() == []
        await s.close()
        wire = (s.recorder.folder / "wire.jsonl").read_text()
        assert '"run_data"' not in wire and '"run_read"' in wire

    asyncio.run(main())


def test_a_full_flash_hold_ends_once_the_laptop_copies_an_older_run(simulator, tmp_path):
    """Firmware PR #131's simulator line `flash_free` with `kb` 0: the next
    save of a run fails and the robot holds with `flash_full`. The dashboard
    copies the older run by itself; the robot's retried save deletes it and
    the robot carries on (firmware/README.md; firmware test
    RunCopy.AFullFlashHoldEndsOnceARunIsCopied)."""
    async def main():
        s, r = await start_session(simulator, tmp_path, speed=20, args=WHEEL_PACK_ARGS, profile=WHEEL_PACK)
        seen = []  # the robot's lines that matter here, in order

        def note(way, msg, line):
            if way == "rx" and msg and (msg.get("t") == "sim" or msg.get("code") in ("state", "save", "run_copied")):
                seen.append(msg)
        r.listeners.append(note)
        await manual_execute(r)  # an older run, not yet copied
        await ok(r, "goto", to=40)
        # Long enough (about 34 kB) that deleting it makes room for the run's
        # next save: a save needs its own size plus a 24 kB margin free
        # (run_store.cpp writeStaged, kFlashMarginBytes), and 21 kB did not.
        await asyncio.sleep(8.0)
        await ok(r, "stop")
        await to_state(r, "Stopped")
        await ok(r, "mode", mode="production")
        await ok(r, "reset")
        await to_state(r, "Idle")
        # Start sent straight, without the copy before Start, so the older run stays uncopied.
        await ok(r, "start", time=protocol.host_time())
        await to_state(r, "Execute")
        mark = len(seen)
        await r.send({"t": "sim", "op": "flash_free", "kb": 0})
        await until(lambda: any(m.get("t") == "sim" for m in seen[mark:]), 2, "the simulator's reply")
        if not next(m for m in seen[mark:] if m.get("t") == "sim").get("ok"):
            await s.close()
            return  # a simulator before firmware PR #131

        def after_hold():
            held = next((i for i, m in enumerate(seen) if i >= mark and m.get("name") == "Held"
                         and m.get("why") == "flash_full"), None)
            return [] if held is None else seen[held + 1:]
        await until(lambda: any(m.get("code") == "save" and m.get("ok") for m in after_hold())
                    and any(m.get("name") == "Execute" for m in after_hold()), 30,
                    "the copy, the save and the robot carrying on")
        # The flash is nearly full still: give it room, or the next save holds again.
        await r.send({"t": "sim", "op": "flash_free", "kb": 9600})
        codes = [m.get("code") if m.get("code") != "state" else m.get("name") for m in after_hold()]
        assert codes[:4] == ["run_copied", "save", "Unholding", "Execute"], codes
        # The copy's record follows its confirmation a few event-loop turns
        # later, and the robot's next lines can come in the same read.
        await until(lambda: r.copies.copied, 2, "the copy's record")
        rec = r.copies.copied[0]
        assert rec["run"] != r.run_in_progress_id and r.copies.hold_saved is True
        assert (tmp_path / "robot-runs" / rec["file"]).stat().st_size == rec["bytes"]
        await ok(r, "stop")
        await to_state(r, "Stopped")
        listing = await r.copies.list()  # the robot deleted the copied run for the save's room
        assert rec["run"] not in [x["run"] for x in listing], listing
        await s.close()

    asyncio.run(main())


# A passphrase that appears nowhere else, so any copy of it is found. The
# simulator's SimNet takes "simulator", which the hello and the link name
# also hold, so the search uses a wrong one: it goes out in the same packet.
NOT_LOGGED = "Xq7-wrong-passphrase-never-logged"


def test_wifi_setup_over_the_simulator_port(simulator, tmp_path):
    """Improv on the simulator's TCP port, which stands for the USB port
    (firmware/README.md, "Simulator"): scan, a refused passphrase, a join,
    the address in the `wifi` event, and a new host name."""
    async def main():
        s, r = await start_session(simulator, tmp_path, speed=10)
        async with r.wifi_setup.channel() as imp:
            assert await imp.state() in (improv.STATE_READY, improv.STATE_JOINED)
            nets = await imp.scan()
            try:
                await imp.join("SimNet", NOT_LOGGED)
                refused = None
            except improv.ImprovError as e:
                refused = e.code
            before = r.wifi
            await imp.join("SimNet", "simulator")
            joined = await imp.state()
            await until(lambda: r.wifi is not before and r.wifi.get("online"), 5, "the wifi event")
            host = await imp.hostname("bench-robot")
        await until(lambda: r.wifi.get("host") == "bench-robot", 5, "the wifi event with the new name")
        await s.close()
        return s, nets, refused, joined, host

    s, nets, refused, joined, host = asyncio.run(main())
    # Each name once, at its strongest (improv_serial.cpp, strongest).
    assert [(n.name, n.rssi, n.secured) for n in nets] == [("SimNet", -52, True), ("OpenNet", -60, False)]
    assert refused == improv.ERROR_UNABLE_TO_CONNECT
    assert joined == improv.STATE_JOINED and host == "bench-robot"
    # The passphrase is in no file the dashboard wrote and not in the console.
    secret = NOT_LOGGED.encode()
    for f in tmp_path.rglob("*"):
        if f.is_file():
            assert secret not in f.read_bytes(), f
    assert not [x for x in s.lines if NOT_LOGGED in x[4]]
    # Improv packets stay out of the recorded lines.
    wire = (s.recorder.folder / "wire.jsonl").read_text()
    assert "IMPROV" not in wire


def test_wifi_setup_is_refused_while_the_motor_driver_is_on(simulator, tmp_path):
    """Improv "Stopped": "Provisioning is unavailable" while the driver is
    enabled, because the settings are saved to flash (firmware design)."""
    async def main():
        s, r = await start_session(simulator, tmp_path, speed=10)
        await manual_execute(r)
        async with r.wifi_setup.channel() as imp:
            state = await imp.state()
            nets = await imp.scan()
            codes = []
            for step in (lambda: imp.join("SimNet", NOT_LOGGED), lambda: imp.hostname("bench-robot")):
                try:
                    await step()
                    codes.append(None)
                except improv.ImprovError as e:
                    codes.append(e.code)
        await s.close()
        return state, nets, codes

    state, nets, codes = asyncio.run(main())
    assert state == improv.STATE_STOPPED and nets == []
    assert codes == [improv.ERROR_UNABLE_TO_CONNECT, improv.ERROR_UNKNOWN]
