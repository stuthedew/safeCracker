"""The robot as the dashboard sees it: one link, its state, its samples.

No NiceGUI here: the screens read this object and call its commands. Every
line in either direction goes to the recorder and to the listeners.
"""
from __future__ import annotations

import asyncio
import bisect
import contextlib
import itertools
import time
from collections import deque
from collections.abc import Callable
from dataclasses import dataclass, field
from enum import Enum

from . import firmware_release, protocol
from .copies import RunCopies
from .improv import WifiSetup
from .links import Link

HEARTBEAT_S = 0.125  # a line at least every 125 ms (firmware/README.md, `ping`)
JOG_REPEAT_S = 0.125  # hold-to-run: the robot stops a jog 0.5 s after the last one
ACK_TIMEOUT_S = 2.0
KEEP_SAMPLES = 80 * 180  # 3 minutes at the robot's 80 samples a second
RESEND_KEEP = 800  # samples the robot keeps for `resend` (10 s); a plain reconnect is never further back
RECONNECT_S = 1.0
# The robot answers every `ping` with a `pong`, so a line arrives at least
# every 125 ms while the link works. After 0.5 s without one, four answers in
# a row are missing, and the link counts as lost: it is closed and opened
# again, as when it drops. Four or five missed messages is MAVLink's rule
# ("consider another system to have disconnected if four or five messages are
# not received", https://mavlink.io/en/services/heartbeat.html); Klipper's
# host gives up after five unanswered clock queries (clocksync.py is_active,
# mcu.py check_timeout) and QGroundControl after 3.5 s at one heartbeat a
# second (VehicleLinkManager.h, _heartbeatMaxElpasedMSecs). The robot uses the
# same 0.5 s for the laptop (firmware/README.md, `ping`). The link is opened
# again rather than waited on: a TCP connection over a Wi-Fi link that died
# sends nothing until its retransmission timer runs out, and that timer
# doubles at each try, with any cap at 60 s or more (RFC 6298, 5.5 and 2.5),
# while the robot keeps only 10 s of samples to send again (RESEND_KEEP). Real seconds,
# also with the simulator: at a faster simulated clock more answers are then
# missing before it counts, never fewer.
SILENCE_S = 4 * HEARTBEAT_S
# How long a restart may take before the dashboard says the robot did not
# come back: the chip's start, then Wi-Fi joining again; a USB link is back
# sooner. A wait, not a limit the robot is held to.
RESTART_WAIT_S = 30.0

FORMAT_WAIT_S = 60.0  # a format erases the data partition; a wait, not a limit


@dataclass
class Reading:
    """One reading: a manual `read`, or a reading of a run."""
    n: int  # 1, 2, ... in this dashboard session
    source: str  # "manual" or "run"
    side: str | None  # "left", "right", or None for a manual reading
    s0: int
    s1: int
    robot_fit: str | None = None
    robot_cp: float | None = None
    why: str | None = None  # done.why of a manual reading
    i: int | None = None  # index of the reading at its position
    phase: int | None = None
    pos: float | None = None
    laptop: dict | None = None  # analysis.fit_reading() result
    label: str | None = None
    note: str = ""
    loc: bool = False  # locating reading: left out of the position's median
    bo: float | None = None  # free-running line of the position, degrees
    detail: dict | None = None  # the robot's `fit` event for a reading of a run
    epoch: int = 0  # Robot.sample_epoch when it was made: its s0/s1 count in that numbering
    recorded: bool = False  # written to readings.csv
    t: float = field(default_factory=time.time)


@dataclass(frozen=True)
class RunUnknown:
    """The robot has not said yet whether a run is in progress."""


@dataclass(frozen=True)
class NoRun:
    """No run is in progress in the robot's checkpoint."""


@dataclass(frozen=True)
class RunInProgress:
    """A run in progress in the robot's checkpoint (run storage step 3).
    Stopped then offers Resume (`run_resume`) and End run (`reset` in
    Production mode)."""
    run: int  # its number, as `storage`, `run_file` and `save` give it


@dataclass(frozen=True)
class RunResuming(RunInProgress):
    """A resume of that run was accepted: the Start that follows goes on with
    it, in the same file."""


class LinkStep(Enum):
    """How far the hand-shake on a link has got."""
    CLOSED = "closed"  # no link: before the first one, and after one has ended
    HELLO_SENT = "hello sent"
    SETTINGS = "settings"  # the robot's hello came: its settings follow, up to the first sample
    UP = "up"


@dataclass(eq=False)
class LinkSession:
    """One link, and what the robot said on it. Made new for each link, so
    nothing here outlives a reconnect. After the link has ended it stays, with
    the step CLOSED, until the next one: the screens show its last values."""
    step: LinkStep = LinkStep.CLOSED
    tasks: list[asyncio.Task] = field(default_factory=list)
    pings: dict[int, float] = field(default_factory=dict)  # those without a pong yet: number -> when sent
    latency_ms: float | None = None
    zero_deg: float | None = None  # the robot's `dial_zero` event, which follows a hello
    storage: dict | None = None  # the newest `storage` event: run storage on the robot
    fram_why: str | None = None  # why the robot keeps its samples in RAM (`fram` event)
    resend_from: int | None = None  # the first missing sample of a gap asked for again


class Robot:
    def __init__(self, make_link: Callable[[], Link], recorder=None):
        self.make_link = make_link
        self.link: Link | None = None
        self.recorder = recorder
        self.listeners: list[Callable[[str, dict | None, bytes], None]] = []
        self.session = LinkSession()
        self.link_name = ""
        self.last_rx = 0.0
        self.hello_n = 0  # hellos since the dashboard started, over every link
        # The newest health record (`health` event, with the laptop's time
        # as host_t), and its loss counts added up over every record since
        # the dashboard started: each record counts only its own window
        # (firmware/README.md, "The health record").
        self.health: dict | None = None
        self.health_totals: dict[str, int] = dict.fromkeys(protocol.HEALTH_LOSSES, 0)
        self.ring_slots: int | None = None  # the sample ring's size (`ring` event after `boot`)
        self.storage_n = 0
        # This run's file on the robot (run storage step 2): the `run_file`
        # event of Starting, and the `save` events since. Emptied at Starting.
        self.run_file: dict | None = None
        self.save_n = 0
        self.last_save: dict | None = None
        self.stored_run: RunUnknown | NoRun | RunInProgress = RunUnknown()
        self.resumes: list[dict] = []  # this run's `run_resume` events, with pos_index
        # Robot restarts seen on the link: the robot's time or sample numbers
        # went back at the first sample after a hello, or a `restart` was sent.
        self.restarts: list[dict] = []
        self.sample_epoch = 0  # counts the times the robot's sample numbers started again
        self.last_us: int | None = None
        self._restart_sent = False
        self._boot_n: int | None = None  # hello `boot_n`, the robot's count of its starts
        # Run values the dashboard has set. The robot keeps them in memory
        # only, "so the host sends them again after the robot restarts"
        # (firmware/README.md, Speeds); _restore lists those the robot's
        # settings after a hello show as lost, until the robot is in Idle.
        self.run_values: dict[str, int] = {}
        self._restore: dict[str, int] = {}
        # The laptop's copies of the runs stored on the robot (run storage step 4).
        self.copies = RunCopies(self, recorder.runs_dir / "robot-runs" if recorder else None)
        # The robot's Wi-Fi network and host name, set over USB (improv.py).
        self.wifi_setup = WifiSetup(self)
        self._ping_n = itertools.count(1)
        self._ids = itertools.count(1)
        self._acks: dict[int, asyncio.Future] = {}
        self._dones: dict[int, asyncio.Future] = {}
        self._runner: asyncio.Task | None = None
        self._jog: asyncio.Task | None = None
        self._background: set[asyncio.Task] = set()
        self._pending: Reading | None = None  # a run's reading waiting for its `fit` event
        self._hello = asyncio.Event()  # wakes wait_hello(), which may be called before the link is open
        self.on_reading: list[Callable[[Reading], None]] = []
        self.on_position: list[Callable[[dict, list[Reading]], None]] = []
        self.reset_view()

    def reset_view(self) -> None:
        self.hello: dict | None = None
        # The firmware's release from this computer's copy of the repository
        # (firmware_release), worked out once per hello.
        self.fw_release: str | None = None
        self.state: str | None = None
        self.sv: int | None = None
        self.mode: str | None = None
        self.why: str | None = None
        self.fault: dict | None = None
        # Every fault record since the dashboard started, oldest first, each once
        # (the robot sends its newest record again after each `hello`).
        self.faults: list[dict] = []
        self.settings: dict[str, dict] = {}
        self.samples: list[tuple] = []  # (s, us, st, a, raw, f), sorted by s
        self.newest_s: int | None = None
        self.tare_counts: int | None = None
        self.noise: dict | None = None
        self.self_test: dict | None = None  # the newest `self_test` event
        self.wifi: dict | None = None
        self.events: deque[dict] = deque(maxlen=2000)
        self.readings: list[Reading] = []
        self.positions: list[dict] = []
        self.low_points: list[dict] = []
        self.dial_slips: list[dict] = []  # dial_slip events: the dial moved against the motor
        self.wheel_count: dict | None = None
        self.trials: list[dict] = []
        self.wheel_ids: list[dict] = []  # wheel_id events, with where the positions then stood
        self.deferred: list[dict] = []  # deferred, redo and redone events of this run
        self.driver_regs: dict[int, dict] = {}  # address: newest `driver_reg` event
        self.run_started: float | None = None
        # Manual cycles (firmware/README.md, `try`, `position`, `wheel_count`):
        # the one in course, and the results of those that ended, newest last.
        # Their events stay out of the run's positions, trials and wheel count.
        self.cycle: dict | None = None
        self.cycle_results: list[dict] = []

    # ------------------------------------------------------------ running

    def start(self) -> None:
        """Connects, and reconnects whenever the link drops."""
        if self._runner is None:
            self._runner = asyncio.create_task(self._run())

    async def stop(self) -> None:
        if self._runner:
            self._runner.cancel()
            with contextlib.suppress(asyncio.CancelledError):
                await self._runner
            self._runner = None
        await self._close_link()
        if self.link is not None:
            await self.link.shutdown()

    async def _run(self) -> None:
        while True:
            try:
                await self._session()
            except asyncio.CancelledError:
                raise
            except Exception as e:  # noqa: BLE001 - any link failure: try again
                self._note("link_error", error=str(e))
            await self._close_link()
            await asyncio.sleep(RECONNECT_S)

    async def _session(self) -> None:
        self.link = self.make_link()
        self.link_name = self.link.name
        await self.link.open()
        self.session = LinkSession(LinkStep.HELLO_SENT)
        self._hello.clear()
        self._note("connected", link=self.link_name)
        reader = asyncio.create_task(self._read_loop())
        beat = asyncio.create_task(self._heartbeat())
        self.session.tasks = [reader, beat]
        await self.send({"t": "hello", "proto": protocol.PROTO})
        await reader  # returns when the link closes

    async def _close_link(self) -> None:
        was = self.connected
        self._flush_pending()
        self.session.step = LinkStep.CLOSED
        for t in self.session.tasks:
            t.cancel()
        self.session.tasks = []
        for fut in list(self._acks.values()) + list(self._dones.values()):
            if not fut.done():
                fut.set_exception(ConnectionError("link closed"))
        self._acks.clear()
        self._dones.clear()
        self.copies.link_closed()
        if self.link is not None:
            with contextlib.suppress(Exception):
                await self.link.close()
        if was:
            self._note("disconnected", link=self.link_name)

    async def restart(self, timeout: float = RESTART_WAIT_S) -> str | None:
        """Restarts the robot (`restart`) and waits until it is back. The
        robot restarts 0.1 s after its `ack` and the link drops; over Wi-Fi
        the `ack` may be lost with it, so the proof is the next `hello` with
        `"reset":"software"` (firmware/README.md, `restart`, and on-target
        check 8). Returns None once that `hello` has come, else why not."""
        before = self.hello_n
        self._restart_sent = True
        try:
            ack, _ = await self.cmd("restart")
        except (asyncio.TimeoutError, ConnectionError):
            ack = None  # lost with the link: the hello decides
        if ack is not None and not ack.get("ok"):
            self._restart_sent = False
            return ack.get("why") or "refused"
        deadline = time.monotonic() + timeout
        while self.hello_n == before or self.hello is None:
            if time.monotonic() > deadline:
                return "no_hello"
            await asyncio.sleep(0.05)
        reset = self.hello.get("reset")
        return None if reset == "software" else f"reset_{reset}"

    async def format_storage(self, timeout: float = FORMAT_WAIT_S) -> str | None:
        """Formats the robot's run storage (`storage_format`): every stored
        run and the checkpoint are deleted. The format has ended when the next
        `storage` event comes (firmware/README.md). Returns None when that
        event says runs can be stored, else why not."""
        before = self.storage_n
        ack, _ = await self.cmd("storage_format")
        if not ack.get("ok"):
            return ack.get("why") or "refused"
        deadline = time.monotonic() + timeout
        while self.storage_n == before:
            if time.monotonic() > deadline or not self.connected:
                return "no_answer"
            await asyncio.sleep(0.05)
        st = self.storage or {}
        self.copies.forget()
        return None if st.get("fs") else f"fs_{st.get('fs_state')}"

    async def wait_hello(self, timeout: float = 5.0) -> dict:
        await asyncio.wait_for(self._hello.wait(), timeout)
        assert self.hello is not None
        return self.hello

    async def _heartbeat(self) -> None:
        assert self.link is not None
        while True:
            await asyncio.sleep(HEARTBEAT_S / self.link.time_scale)
            n = next(self._ping_n)
            self.session.pings[n] = time.monotonic()
            if len(self.session.pings) > 64:
                self.session.pings.pop(min(self.session.pings))
            await self.send({"t": "ping", "n": n})

    async def _read_loop(self) -> None:
        assert self.link is not None
        while True:
            try:
                line = await asyncio.wait_for(self.link.readline(), SILENCE_S)
            except asyncio.TimeoutError:
                self._note("link_silent", s=SILENCE_S)
                return
            if line is None:
                return
            self.last_rx = time.time()
            msg = protocol.decode(line)
            if msg is not None and msg["t"] == "run_data":
                # A stored run's bytes: they go to its copy in robot-runs/,
                # not to wire.jsonl or the console (copies.py).
                self.copies.on_data(msg)
                continue
            if self.recorder and not (msg is not None and msg["t"] == "d"
                                      and msg.get("f", 0) & protocol.F_NOT_STORED):
                self.recorder.wire("rx", msg, line)
            if msg is not None:
                self._handle(protocol.in_degrees(msg))
            for fn in list(self.listeners):
                fn("rx", msg, line)

    # ------------------------------------------------------------ sending

    async def send(self, msg: dict) -> None:
        if self.link is None or not self.connected:
            raise ConnectionError("not connected")
        data = protocol.encode(msg)
        await self.link.write(data)
        if self.recorder:
            self.recorder.wire("tx", msg, data.rstrip(b"\n"))
        for fn in list(self.listeners):
            fn("tx", msg, data.rstrip(b"\n"))

    async def send_line(self, text: str) -> None:
        """The console: one line as typed. A cmd without an id gets one."""
        msg = protocol.decode(text.encode())
        if msg is None:
            raise ValueError("not one JSON object with a \"t\" field")
        if msg["t"] == "cmd" and "id" not in msg:
            msg["id"] = next(self._ids)
        if msg["t"] == "cmd" and msg.get("op") in ("set", "unset"):
            # A run value typed here is sent again after a restart too.
            fut = self._acks[msg["id"]] = asyncio.get_running_loop().create_future()
            task = asyncio.create_task(self._remember_typed(msg, fut))
            self._background.add(task)
            task.add_done_callback(self._background.discard)
        await self.send(msg)

    async def _remember_typed(self, msg: dict, fut: asyncio.Future) -> None:
        try:
            ack = await asyncio.wait_for(fut, ACK_TIMEOUT_S)
        except (asyncio.TimeoutError, ConnectionError):
            return
        finally:
            self._acks.pop(msg["id"], None)
        if ack.get("ok"):
            self._remember(msg["op"], msg.get("k"), msg.get("v"))

    async def cmd(self, op: str, wait_done: bool = False, done_timeout: float | None = None,
                  **args) -> tuple[dict, dict | None]:
        """Sends one command and returns (ack, done). `done` is None unless
        wait_done, and also when the command was refused."""
        cid = next(self._ids)
        loop = asyncio.get_running_loop()
        ack_f = self._acks[cid] = loop.create_future()
        done_f = self._dones[cid] = loop.create_future()
        try:
            await self.send({"t": "cmd", "id": cid, "op": op, **args})
            ack = await asyncio.wait_for(ack_f, ACK_TIMEOUT_S)
            if ack.get("ok") and op in ("set", "unset"):
                self._remember(op, args.get("k"), args.get("v"))
            if not ack.get("ok") or not wait_done:
                return ack, None
            return ack, await asyncio.wait_for(done_f, done_timeout)
        finally:
            self._acks.pop(cid, None)
            self._dones.pop(cid, None)

    # Hold-to-run jog: the screen calls jog_press on press and jog_release on
    # release; `jog` repeats every 125 ms in between, and the release sends
    # `jog_stop` (Grbl's Jog Cancel). The robot's 0.5 s timeout still ends a
    # jog if the link goes quiet (firmware/README.md, `jog`, `jog_stop`).
    def jog_press(self, direction: int, nps: float) -> None:
        self._cancel_jog()
        self._jog = asyncio.create_task(self._jog_loop(direction, nps))

    def jog_release(self) -> None:
        if self._cancel_jog() and self.connected:
            task = asyncio.create_task(self.cmd("jog_stop"))
            self._background.add(task)
            task.add_done_callback(self._background.discard)

    def _cancel_jog(self) -> bool:
        if self._jog is None:
            return False
        self._jog.cancel()
        self._jog = None
        return True

    async def _jog_loop(self, direction: int, nps: float) -> None:
        while True:
            ack, _ = await self.cmd("jog", dir=direction, nps=round(nps, 3))
            if not ack.get("ok"):
                self._note("jog_refused", why=ack.get("why"))
                return
            await asyncio.sleep(JOG_REPEAT_S / (self.link.time_scale if self.link else 1))

    # ------------------------------------------------------------ receiving

    def _handle(self, m: dict) -> None:
        t = m["t"]
        if self._pending is not None and not (t == "evt" and m.get("code") == "fit"):
            self._flush_pending()
        if t == "d":
            if self.session.step is LinkStep.SETTINGS:
                self.session.step = LinkStep.UP
                self._check_restart(m)
                self._send_run_values()
            self._sample(m)
        elif t == "pong":
            sent = self.session.pings.pop(m.get("n"), None)
            if sent is not None:
                self.session.latency_ms = (time.monotonic() - sent) * 1000
        elif t == "ack":
            fut = self._acks.get(m.get("id"))
            if fut and not fut.done():
                fut.set_result(m)
        elif t == "done":
            fut = self._dones.get(m.get("id"))
            if fut and not fut.done():
                fut.set_result(m)
            if "fit" in m:
                self._add_reading(Reading(len(self.readings) + 1, "manual", None, m["s0"], m["s1"],
                                          robot_fit=m["fit"], robot_cp=m.get("cp"), why=m["why"],
                                          epoch=self.sample_epoch))
        elif t == "hello":
            self.hello = m
            self.fw_release = firmware_release(m.get("fw"))
            self.hello_n += 1
            self.session.step = LinkStep.SETTINGS
            self.session.fram_why = None  # until the `fram` event that follows a hello
            self.session.resend_from = None
            self._hello.set()
            if self.recorder:
                self.recorder.meta(hello=m, link=self.link_name, fw_release=self.fw_release)
        elif t == "set":
            self.settings[m["k"]] = m
            k = m["k"]
            if self.session.step is LinkStep.SETTINGS and k in self.run_values and m.get("v") != self.run_values[k]:
                self._restore[k] = self.run_values[k]
        elif t == "evt":
            self._event(m)

    def _check_restart(self, m: dict) -> None:
        """The first sample after a hello: did the robot restart? Its time
        counts from its start, and without FRAM its sample ring starts empty,
        so the numbers start again (firmware: SampleLog::nextSeq() is 0 for an
        empty ring). The samples kept here are then of an older numbering.
        With FRAM (hello `log` "fram") the ring is kept and the numbers go on.
        A hello with `boot_n` settles it; without one (older firmware) the
        numbers, the time and the dashboard's own `restart` are the test."""
        back_s = self.newest_s is not None and m["s"] + RESEND_KEEP < self.newest_s
        back_t = self.last_us is not None and m["us"] < self.last_us
        boot, before = (self.hello or {}).get("boot_n"), self._boot_n
        if boot is not None:
            self._boot_n = boot
        if boot is not None and before is not None:
            restarted = boot != before
        else:
            restarted = back_s or back_t or self._restart_sent
        if not restarted:
            self._restart_sent = False
            return
        self._restart_sent = False
        renumbered = self.newest_s is not None and (back_s or (self.hello or {}).get("log") != "fram")
        if not renumbered and self.newest_s is not None and m["s"] <= self.newest_s:
            # A ring kept in FRAM goes on from its last stored record, so the
            # numbers of the samples it did not store (flag 32) come again
            # (firmware, samples not stored outside the active states). Those
            # were never recorded: drop them here. Stored numbers that come
            # again would be a new numbering.
            i = bisect.bisect_left(self.samples, (m["s"],))
            if all(x[5] & protocol.F_NOT_STORED for x in self.samples[i:]):
                del self.samples[i:]
                self.newest_s = self.samples[-1][0] if self.samples else None
                self.session.resend_from = None
            else:
                renumbered = True
        if renumbered:
            self.sample_epoch += 1
            self.samples.clear()
            self.newest_s = None
            self.session.resend_from = None
        self.last_us = None
        self.restarts.append({"reset": (self.hello or {}).get("reset"), "host_t": time.time(), "s": m["s"],
                              "pos_index": len(self.positions), "renumbered": renumbered})
        self._note("robot_restarted", reset=(self.hello or {}).get("reset"), renumbered=renumbered)

    def _sample(self, m: dict) -> None:
        row = (m["s"], m["us"], m["st"], m["a"], m["raw"], m["f"])
        s = row[0]
        if self.recorder and not row[5] & protocol.F_NOT_STORED:
            self.recorder.sample(row, self.sample_epoch)
        if self.newest_s is not None and s > self.newest_s + 1 and self.session.resend_from is None:
            # A gap: ask again from the first missing sample (`resend`).
            self.session.resend_from = self.newest_s + 1
            asyncio.get_running_loop().create_task(self._resend(self.session.resend_from))
        if self.newest_s is None or s > self.newest_s:
            self.newest_s = s
            self.last_us = row[1]
            self.samples.append(row)
        else:  # a resent sample, or a repeat
            i = bisect.bisect_left(self.samples, (s,))
            if i == len(self.samples) or self.samples[i][0] != s:
                self.samples.insert(i, row)
            if self.session.resend_from is not None and s >= self.newest_s - 1:
                self.session.resend_from = None
        if len(self.samples) > KEEP_SAMPLES + 800:
            del self.samples[:800]

    async def _resend(self, start: int) -> None:
        with contextlib.suppress(ConnectionError):
            await self.send({"t": "resend", "from": start})

    def _event(self, m: dict) -> None:
        code = m.get("code")
        if code != "state":
            self.events.append({**m, "host_t": time.time()})
            if self.recorder:
                self.recorder.event(m)
        if code == "state":
            prev = self.state
            self.state, self.sv, self.mode = m["name"], m.get("sv"), m.get("mode")
            self.why = m.get("why")
            if self.state not in protocol.FAULT_STATES:
                self.fault = None
            if isinstance(self.stored_run, RunResuming) and self.state not in ("Resetting", "Idle", "Starting"):
                # The Start did not come: a Stop, a fault or a refusal, and the
                # robot offers Resume and End run again.
                self.stored_run = RunInProgress(self.stored_run.run)
            if self.state == "Starting" and prev != "Starting":
                if isinstance(self.stored_run, RunResuming):
                    # A resume goes on in the same run and the same file
                    # (firmware/README.md, "Runs stored on the robot").
                    self.stored_run = RunInProgress(self.stored_run.run)
                    self._note("run_resumed")
                elif self.mode == "Manual" and self.run_in_progress:
                    # A Manual session while a run is in progress makes no
                    # file and no save: the run's file stays the one shown.
                    pass
                else:
                    # Every other Start makes a run file, in either unit mode.
                    self.run_file, self.save_n, self.last_save = None, 0, None
                    if self.mode == "Production":
                        self._new_run()
            if self.state == "Idle" and prev != "Idle" and self.session.step is not LinkStep.SETTINGS:
                self._send_run_values()
            self.events.append({**m, "host_t": time.time()})
            if self.recorder:
                self.recorder.event(m)
            self.copies.on_state()
        elif code in ("run", "runs", "run_read", "run_copied"):
            self.copies.on_event(m)
        elif code == "fault":
            self.fault = m
            boot = (self.hello or {}).get("boot_n")
            key = (boot, m.get("us"), m.get("fault"), m.get("bits"))
            if all(f["key"] != key for f in self.faults):
                self.faults.append({**m, "key": key, "host_t": time.time()})
                del self.faults[:-50]
        elif code == "tare":
            self.tare_counts = m.get("counts")
        elif code == "self_test":
            self.self_test = m
        elif code == "lc_noise":
            self.noise = m
        elif code == "wifi":
            self.wifi = m
            follow = getattr(self.make_link, "follow", None)
            if follow is not None:  # a robot renamed over USB is found under its new name
                follow(m.get("host", ""))
        elif code == "reading":
            # Held back until its `fit` event, which comes next when the load
            # rose; any other line hands it on without one (_handle).
            self._pending = Reading(len(self.readings) + 1, "run", m["side"], m["s0"], m["s"],
                                    robot_fit=m["fit"], robot_cp=m.get("cp"), i=m.get("i"),
                                    loc=bool(m.get("loc")), bo=m.get("bo"), epoch=self.sample_epoch)
        elif code == "fit":
            if self._pending is not None and self._pending.s1 == m["s"]:
                self._pending.detail = m
                self._flush_pending()
        elif code == "position":
            if m.get("ph") == protocol.PHASE_MANUAL:
                self._cycle_result(m)
            else:
                self.positions.append(m)
            if self.recorder:
                self.recorder.position(m)
            self._place_readings(m, m["ph"], m["pos"])
        elif code == "low_point":
            self.low_points.append(m)
        elif code == "dial_slip":
            self.dial_slips.append(m)
        elif code == "wheel_count":
            if self.mode == "Manual":  # no run goes on with a Manual count
                self._cycle_result(m)
            else:
                self.wheel_count = m
        elif code == "trial":
            if m.get("ph") == protocol.PHASE_MANUAL:
                self._cycle_result(m)
            else:
                self.trials.append(m)
        elif code == "cycle":
            # A cycle that ended before its position: its readings are still
            # the Manual cycle's (rejected, or stopped part way).
            self._place_readings(m, protocol.PHASE_MANUAL, (self.cycle or {}).get("pos"))
            self.cycle_results.append({**m, "host_t": time.time()})
            del self.cycle_results[:-50]
            self.cycle = None
        elif code == "wheel_id":
            self.wheel_ids.append({**m, "pos_index": len(self.positions), "lp_index": len(self.low_points),
                                   "def_index": len(self.deferred)})
        elif code in ("deferred", "redo", "redone"):
            self.deferred.append(m)
        elif code == "driver_reg":
            self.driver_regs[m["reg"]] = {**m, "host_t": time.time()}
        elif code == "storage":
            self.session.storage = m
            self.storage_n += 1
            if m.get("ck") != "valid" or m.get("ended") is not False:
                self.stored_run = NoRun()
            elif self.stored_run != RunResuming(m["run"]):  # a link that came back during a resume
                self.stored_run = RunInProgress(m["run"])
        elif code == "run_file":
            self.run_file = m
            if m.get("ok") and self.mode == "Production":
                self.stored_run = RunInProgress(m["run"])
        elif code == "save":
            self.save_n += 1
            self.last_save = m
            self.copies.on_event(m)  # in a flash_full hold, the save after a copy (copies.py)
            # `end` true: that run's file is finished. A Manual session's own
            # file ends at its Stop; the run in progress ends only with its
            # own number (End run, or the run completed).
            if m.get("ok") and m.get("end") and m.get("run") == self.run_in_progress_id:
                self.stored_run = NoRun()
        elif code == "run_resume":
            self.resumes.append({**m, "pos_index": len(self.positions), "host_t": time.time()})
            if m.get("ok"):
                self.stored_run = RunResuming(m["run"])
                self._restore.clear()  # the robot put the run's own settings back
            elif m.get("why") in ("run_ended", "no_checkpoint"):
                self.stored_run = NoRun()
        elif code == "dial_zero":
            self.session.zero_deg = m.get("a")
        elif code == "health":
            self.health = {**m, "host_t": time.time()}
            for k in protocol.HEALTH_LOSSES:
                self.health_totals[k] += max(0, int(m.get(k) or 0))
        if code == "ring" and m.get("slots"):
            self.ring_slots = m["slots"]
        if code == "fram" or (code == "ring" and m.get("fram")):
            self.session.fram_why = m.get("why") or m.get("fram")

    def _place_readings(self, m: dict, ph: int, pos) -> None:
        """Names the phase of the run's readings that wait for it, newest
        first back to the last one that has one."""
        placed = []
        for r in reversed(self.readings):
            if r.source != "run" or r.phase is not None:
                break
            r.phase, r.pos = ph, pos
            placed.append(r)
        for fn in list(self.on_position):
            fn(m, placed)

    def _cycle_result(self, m: dict) -> None:
        self.cycle_results.append({**m, "host_t": time.time()})
        del self.cycle_results[:-50]

    async def run_cycle(self, op: str, numbers: list[float] | None = None) -> dict:
        """Starts a Manual cycle and returns its `ack`. Its result and the
        `cycle` event that ends it come later (firmware/README.md)."""
        args = {"n": numbers} if numbers is not None else {}
        ack, _ = await self.cmd(op, **args)
        if ack.get("ok"):
            self.cycle = {"op": op, "n": numbers, "pos": numbers[0] if numbers else None,
                          "from": len(self.cycle_results), "host_t": time.time()}
        return ack

    def _new_run(self) -> None:
        self.run_started = time.time()
        self.positions.clear()
        self.low_points.clear()
        self.dial_slips.clear()
        self.wheel_count = None
        self.trials.clear()
        self.wheel_ids.clear()
        self.deferred.clear()
        self.resumes.clear()
        self._note("run_start")

    def _flush_pending(self) -> None:
        r, self._pending = self._pending, None
        if r is not None:
            self._add_reading(r)

    def _add_reading(self, r: Reading) -> None:
        self.readings.append(r)
        for fn in list(self.on_reading):
            fn(r)

    def _remember(self, op: str, k: str | None, v) -> None:
        if k is None or (self.settings.get(k) or {}).get("layer") != "run":
            return
        if op == "set":
            self.run_values[k] = v
        else:
            self.run_values.pop(k, None)
        self._restore.pop(k, None)

    def _send_run_values(self) -> None:
        """Sends again the run values a restart lost; run values are accepted
        in Idle only, so a robot that starts in Aborted gets them once it is
        back in Idle."""
        if not self._restore or self.state != "Idle" or not self.connected:
            return
        if self.mode == "Production" and self.run_in_progress:
            # Idle on the way through a resume: the robot puts the run's own
            # settings back itself (firmware/README.md, `run_resume`).
            return
        values, self._restore = self._restore, {}
        self._note("run_values_sent_again", keys=sorted(values))
        task = asyncio.create_task(self._send_values(values))
        self._background.add(task)
        task.add_done_callback(self._background.discard)

    def resume_refused(self, why: str | None) -> None:
        """An `ack` that refused `run_resume`, kept with the run's resume
        events so the screen shows the newest outcome."""
        self.resumes.append({"ok": False, "why": why, "ack": True, "pos_index": len(self.positions),
                             "host_t": time.time()})

    async def wait_background(self) -> None:
        """Waits for the commands sent in the background (the run values)."""
        if self._background:
            await asyncio.gather(*list(self._background), return_exceptions=True)

    async def _send_values(self, values: dict[str, int]) -> None:
        for k, v in values.items():
            try:
                ack, _ = await self.cmd("set", k=k, v=v)
            except (asyncio.TimeoutError, ConnectionError):
                self._restore.setdefault(k, v)  # the next hello compares again
                continue
            if not ack.get("ok"):
                self._note("run_value_refused", key=k, why=ack.get("why"))

    def _note(self, what: str, **info) -> None:
        msg = {"note": what, **info}
        if self.recorder:
            self.recorder.wire("host", msg, b"")
        for fn in list(self.listeners):
            fn("host", msg, b"")

    # ------------------------------------------------------------ values

    def setting(self, key: str):
        s = self.settings.get(key)
        return None if s is None else s.get("v")

    def samples_between(self, s0: int, s1: int, epoch: int | None = None) -> list[tuple]:
        if epoch is not None and epoch != self.sample_epoch:
            return []  # numbered before the robot's sample numbers started again
        lo = bisect.bisect_left(self.samples, (s0,))
        hi = bisect.bisect_right(self.samples, (s1, float("inf")))
        return self.samples[lo:hi]

    @property
    def connected(self) -> bool:
        return self.session.step is not LinkStep.CLOSED

    @property
    def run_in_progress(self) -> bool | None:
        """None until the robot has said."""
        match self.stored_run:
            case RunUnknown():
                return None
            case NoRun():
                return False
            case RunInProgress():
                return True
            case _:
                raise AssertionError(self.stored_run)

    @property
    def run_in_progress_id(self) -> int | None:
        return self.stored_run.run if isinstance(self.stored_run, RunInProgress) else None

    @property
    def latency_ms(self) -> float | None:
        return self.session.latency_ms

    @property
    def zero_deg(self) -> float | None:
        return self.session.zero_deg

    @property
    def storage(self) -> dict | None:
        return self.session.storage

    @property
    def fram_why(self) -> str | None:
        return self.session.fram_why

    @property
    def grad(self) -> int | None:
        return self.setting("grad")

    def number(self, a_deg: float) -> float | None:
        """Dial number at an angle in degrees (`a` of a sample): (a − the
        dial_zero event's a) × dial_sign × grad ÷ 360, wrapped to 0 up to
        grad (firmware/README.md, `dial_zero`)."""
        grad, sign = self.grad, self.setting("dial_sign") or 1
        if self.zero_deg is None or not grad:
            return None
        return (((a_deg - self.zero_deg) * sign) % 360) * grad / 360

    def torque_mnm(self, raw: float) -> float | None:
        """Load cell torque in mN·m from the run tare (or the reference tare)."""
        per = self.setting("lc_cnt_per_mnm")
        base = self.tare_counts if self.tare_counts is not None else self.setting("lc_ref_tare")
        if not per or base is None:
            return None
        return (raw - base) / per

    @property
    def state_label(self) -> str:
        if not self.connected:
            return "Disconnected"
        if self.state is None:
            return "Connecting…"
        return protocol.STATE_LABEL.get(self.state, self.state)

    @property
    def simulated(self) -> bool:
        return bool(self.hello and self.hello.get("sim"))

    @property
    def stall_check(self) -> bool | None:
        """Whether the following error check (stall detection) runs: False
        while the dial angle is the step count (`hello` `ferr_check`)."""
        return self.hello.get("ferr_check") if self.hello else None

    @property
    def angle_from_steps(self) -> bool:
        return bool(self.hello and (self.hello.get("sensors") or {}).get("angle", {}).get("name") == "steps")

    @property
    def restart_pending(self) -> str | None:
        """The setting that waits for a restart: angle_src, read only when the
        robot starts, set to a source other than the one `hello` names. Worked
        out from the state rather than from the `restart_needed` event, so it
        holds across a reconnect and clears once the robot has restarted."""
        src = self.setting("angle_src")
        if src is not None and self.hello and (src == 1) != self.angle_from_steps:
            return "angle_src"
        return None

    @property
    def deferred_now(self) -> list[dict]:
        """Positions and test combinations put off and not yet read again
        (the dialing procedure's Defer), keyed by phase, position and, in
        phase 6, the wheel under test, since every test of a gate has the gate
        as its position. An item leaves the list with its `redone` ok true, or
        with a later `position` line for it outside phase 6: after `redone` ok
        false the robot holds, and Unhold takes the reading again. Each
        `wheel_id` starts a new list: the tests dialed again after
        `wheel_unclear` start with nothing deferred, and no event says so
        (firmware/README.md, `deferred`, `redone`; dialing thread, 29 Nov)."""
        start = self.wheel_ids[-1]["def_index"] if self.wheel_ids else 0
        left: dict[tuple, dict] = {}
        for e in self.deferred[start:]:
            key = (e.get("ph"), e.get("pos"), e.get("wheel"))
            if e.get("code") == "deferred":
                left[key] = e
            elif e.get("code") == "redone" and e.get("ok"):
                left.pop(key, None)
        for p in self.positions:
            key = (p.get("ph"), p.get("pos"), None)
            e = left.get(key)
            if e is not None and p.get("s", -1) > e.get("s", -1):
                del left[key]
        return list(left.values())

    @property
    def mapping_from(self) -> tuple[int, int]:
        """Where the positions and low points of the newest Mapping start: the
        run's start, or the newest wheel_id that found its wheel and has a
        Mapping after it (phase 7 maps again; phase 8 does not)."""
        starts = [(0, 0)] + [(w["pos_index"], w["lp_index"]) for w in self.wheel_ids if w.get("wheel") is not None]
        for p_from, lp_from in reversed(starts):
            if any(p.get("ph") == 4 for p in self.positions[p_from:]):
                return p_from, lp_from
        return 0, 0
