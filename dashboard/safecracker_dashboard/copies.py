"""The laptop's copy of the runs stored on the robot (run storage step 4).

firmware/README.md, "Host protocol": `runs` lists the robot's run files;
`run_read` sends a file's bytes as `run_data` lines (base 64, up to 144
bytes a line) and then a closing `run_read` event; `run_copied` with the
copy's size and CRC-32 lets the robot mark the run as copied. Copied runs are
the only ones the robot deletes when it needs room, oldest first.

The dashboard copies every run the robot has not marked as copied before it
sends Start (Stuart, 28 Nov; dashboard design, "Copy before Start"), and
while the robot holds with `flash_full`, after which the robot saves and
carries on by itself (firmware/README.md, "Runs stored on the robot").

During a run it also keeps its copy of the run in progress up to the robot's
last save: after each `save` event of that run it asks for the bytes from
the end of its part file. The robot reads them from flash at its next stop
for a save, the end of the next position, and sends them during the moves
that follow (firmware design, "Copying during a run as built"). A laptop
that was away catches up one part (64,512 bytes) a position, and the copy
before the next Start then takes only the run's last bytes and its CRC-32.

Files, in <runs folder>/robot-runs/:
  run-<n>.part           a copy in course; the next copy goes on from its end
  run-<n>-<crc32>.scr    a copy the robot confirmed: same size and CRC-32 as
                         its own file. The robot may delete its file after this.
  copies.jsonl           one line per confirmed copy
"""
from __future__ import annotations

import asyncio
import base64
import binascii
import errno
import json
import os
import struct
import time
import zlib
from dataclasses import dataclass
from enum import Enum
from pathlib import Path

from . import protocol

# Run file layout (firmware run_store.cpp, sealAt and validChunk): a chunk is
# a 24-byte header with the payload length at byte 6 (uint16, little-endian),
# the payload, and a CRC-32 of everything after the 4-byte magic.
CHUNK_MAGIC = b"SCHK"
CHUNK_HEADER = 24
CHUNK_PAYLOAD_MAX = 2048

LIST_WAIT_S = 10.0  # `runs` lists at most 128 files; the answer follows at once
READ_IDLE_S = 10.0  # no `run_data` line for this long: the read is given up
COPIED_WAIT_S = 20.0  # the robot reads its whole file for the CRC-32
SHOW_AFTER_S = 1.0  # iX: no progress indicator for operations under one second
HOLD_RETRY_S = 30.0  # in a flash_full hold, a failed copy is tried again this often
HOLD_BUSY_S = 1.0  # in a hold, a copy refused `busy` (a storage job in course) is tried again this soon
HOLD_BUSY_TRIES = 10  # ... this many times in a row, then every HOLD_RETRY_S
SAVE_WAIT_S = 20.0  # in a flash_full hold, the save the robot retries after each `run_copied`
READ_ALL = 0xFFFFFFFF  # `len` for "to the end of the file" (firmware/README.md)
PART_BYTES = 64512  # what the robot reads from flash at once (firmware run_store.h, kRunReadBytes)
# The states in which the robot reads a run's file at once; elsewhere a read
# waits for the next stop for a save, so a quiet link there is no sign of a
# lost read (firmware/README.md, `run_read`).
SERVED_AT_ONCE = ("Idle", "Stopped", "Aborted", "Complete", "Held")


def check_chunks(data: bytes) -> dict:
    """Walks a run file's chunks. `bad_at` is the offset of the first byte
    that does not start a whole, valid chunk, or None when every byte does."""
    at, n = 0, 0
    while at < len(data):
        if data[at:at + 4] != CHUNK_MAGIC or at + CHUNK_HEADER + 4 > len(data):
            return {"chunks": n, "bad_at": at}
        length = struct.unpack_from("<H", data, at + 6)[0]
        end = at + CHUNK_HEADER + length
        if (length > CHUNK_PAYLOAD_MAX or end + 4 > len(data)
                or struct.unpack_from("<I", data, end)[0] != zlib.crc32(data[at + 4:end])):
            return {"chunks": n, "bad_at": at}
        n += 1
        at = end + 4
    return {"chunks": n, "bad_at": None}


class CopyError(Exception):
    """A copy that did not finish. `why` is the robot's name, or one of
    cancelled, disk_full, disk_error, no_answer, out_of_order, short."""

    def __init__(self, why: str | None, run: int | None = None):
        super().__init__(why)
        self.why = why or "refused"
        self.run = run
        self.done: list[dict] = []


class Purpose(Enum):
    START = "start"  # the copy before Start
    HOLD = "hold"  # the copy that lets the robot go on from a flash_full hold


@dataclass(eq=False)
class CopyInCourse:
    """One copy_uncopied(), from its call to its end."""
    purpose: Purpose
    cancelled: bool = False  # Stop was pressed during the copy before Start
    progress: dict | None = None  # for the progress indicator, once the robot has listed its runs


class RunCopies:
    def __init__(self, robot, folder: Path | None):
        self.robot = robot
        self.folder = folder
        self.runs: dict[int, dict] = {}  # the robot's last list: run -> {"bytes", "copied"}
        self.free: int | None = None
        self.more = False
        self.listed_t: float | None = None  # laptop time of the last list
        self.copied: list[dict] = []  # copies confirmed since the dashboard started
        self.copy: CopyInCourse | None = None
        self.notice: tuple[str, str] | None = None  # why the last Start was not sent, until the next
        self.hold: dict | None = None  # the copy for a flash_full hold: {"state", "why"?}
        self.hold_saved: bool | None = None  # in a hold: whether the robot's last save went through
        self._listing: list[dict] | None = None
        self._list_f: asyncio.Future | None = None
        self._read: dict | None = None
        self._copied_f: tuple[int, asyncio.Future] | None = None
        self._save_f: asyncio.Future | None = None  # in a hold: the save that follows a `run_copied`
        self._hold_task: asyncio.Task | None = None
        self._follow_task: asyncio.Task | None = None
        # The copy of the run in progress: {"run", "t0", "at0", "done", "bytes", "progress"}.
        self.following: dict | None = None
        self._follow_off = False  # the robot refused a read during a run (firmware before 7 Dec)

    # ------------------------------------------------------------ lines in

    def on_event(self, m: dict) -> None:
        code = m.get("code")
        if code == "run":
            if self._listing is not None:
                self._listing.append(m)
        elif code == "runs":
            if self._list_f is not None and not self._list_f.done():
                self._list_f.set_result(m)
        elif code == "run_read":
            rd = self._read
            if rd is not None and m.get("run") == rd["run"] and not rd["fut"].done():
                rd["fut"].set_result(m)
        elif code == "run_copied":
            if self._copied_f is not None and m.get("run") == self._copied_f[0] and not self._copied_f[1].done():
                self._copied_f[1].set_result(m)
        elif code == "save":
            if self._save_f is not None and not self._save_f.done():
                self._save_f.set_result(m)
            self._follow(m)

    def on_data(self, m: dict) -> None:
        """One `run_data` line. Runs in the link's read loop, so it never raises."""
        rd = self._read
        if rd is None or m.get("run") != rd["run"] or rd["fut"].done():
            return
        if m.get("at") != rd["at"]:
            rd["fut"].set_exception(CopyError("out_of_order", rd["run"]))
            return
        try:
            data = base64.b64decode(m.get("b64", ""), validate=True)
            rd["file"].write(data)
        except (binascii.Error, ValueError):
            rd["fut"].set_exception(CopyError("bad_line", rd["run"]))
            return
        except OSError as e:
            rd["fut"].set_exception(CopyError("disk_full" if e.errno == errno.ENOSPC else "disk_error", rd["run"]))
            return
        rd["at"] += len(data)
        rd["last"] = time.monotonic()
        if self.copy is not None and self.copy.progress is not None:
            self.copy.progress["done"] = self.copy.progress["before"] + rd["at"]
        f = self.following
        if f is not None and f["run"] == rd["run"]:
            f["done"] = rd["at"] - f["at0"]
            self._follow_progress()

    def link_closed(self) -> None:
        self._follow_off = False  # the next connection may be to other firmware
        for fut in (self._list_f, self._read and self._read["fut"], self._copied_f and self._copied_f[1],
                    self._save_f):
            if fut is not None and not fut.done():
                fut.set_exception(ConnectionError("link closed"))

    def on_state(self) -> None:
        """A state change: a flash_full hold starts the copy that lets the
        robot save and carry on (firmware/README.md: after a `run_copied` in
        Held the robot tries the save again and issues Unhold itself)."""
        r = self.robot
        if self._held() and self.can_copy():
            if self._hold_task is None or self._hold_task.done():
                self._hold_task = asyncio.get_running_loop().create_task(self._copy_for_hold())
        elif r.state not in ("Held", "Holding"):
            self.hold = None

    # ------------------------------------------------------------ status

    def _held(self) -> bool:
        r = self.robot
        return r.state == "Held" and r.why == "flash_full" and r.connected

    def can_copy(self) -> bool:
        r = self.robot
        st = r.storage or {}
        return (self.folder is not None and r.connected and bool(st.get("fs"))
                and r.setting("run_store") != 0)

    @property
    def progress(self) -> dict | None:
        """How far the copy in course is, for the progress indicator."""
        if self.copy is not None and self.copy.progress is not None:
            return self.copy.progress
        return self.following["progress"] if self.following is not None else None

    def shown_progress(self) -> dict | None:
        """The copy in course, once it has lasted a second."""
        p = self.progress
        if p is None or time.monotonic() - p["t0"] < SHOW_AFTER_S:
            return None
        return p

    def forget(self) -> None:
        """The robot's flash was formatted: its runs are gone."""
        self.runs, self.free, self.more, self.listed_t = {}, None, False, None

    # ------------------------------------------------------------ the run in progress

    def _follow_progress(self) -> None:
        """Shows the copy of the run in progress while it is more than one
        part behind the robot's last save: it then takes more than one
        position to catch up (U10, "downloads the sweeps it missed, with a
        progress bar"). One part behind is the normal state of a copy that
        keeps up, and shows nothing."""
        f = self.following
        if f is None or f.get("bytes") is None:
            return
        total = f["bytes"] - f["at0"]
        p = f["progress"]
        if p is None and total - f["done"] > PART_BYTES:
            f["progress"] = {"t0": f["t0"], "purpose": "run", "runs": 1, "index": 0, "run": f["run"],
                             "before": 0, "done": f["done"], "total": total}
        elif p is not None:
            p.update(done=f["done"], total=max(total, f["done"]))

    def _follow(self, m: dict) -> None:
        """A `save` event: the run in progress has more in its file. Asks for
        it from the end of the part file, unless a read is in course: that
        read goes on at the robot's next stop by itself."""
        r = self.robot
        run = m.get("run")
        if not m.get("ok") or run is None or run != r.run_in_progress_id:
            return
        f = self.following
        if f is not None and f["run"] == run and m.get("bytes") is not None:
            f["bytes"] = m["bytes"]  # the robot's file has grown since the read began
            self._follow_progress()
        if self._follow_off or self.copy is not None or not self.can_copy():
            return
        if self._follow_task is not None and not self._follow_task.done():
            return
        try:
            loop = asyncio.get_running_loop()
        except RuntimeError:
            return  # no event loop: a test that feeds lines by hand
        self._follow_task = loop.create_task(self._follow_run(run))

    async def _follow_run(self, run: int) -> None:
        assert self.folder is not None
        try:
            self.folder.mkdir(parents=True, exist_ok=True)
            part = self.folder / f"run-{run}.part"
            at = part.stat().st_size if part.exists() else 0
            self.following = {"run": run, "t0": time.monotonic(), "at0": at, "done": 0,
                              "bytes": (self.robot.last_save or {}).get("bytes"), "progress": None}
            self._follow_progress()
            # A read of the run in progress ends at the robot's last save. A
            # save that came while it waited for its stop added more, which
            # the next read asks for at once; its stop is the next position's
            # end. The file's size bounds the loop: each pass copies more.
            while True:
                await self._read_into(run, part, at)
                at = part.stat().st_size
                last = self.robot.last_save or {}
                if last.get("run") != run or not last.get("ok") or (last.get("bytes") or 0) <= at:
                    break
        except CopyError as e:
            if e.why == "wrong_state":
                self._follow_off = True  # this firmware reads a run only at rest
            elif e.why not in ("stopped", "cancelled"):
                self.robot._note("run_follow", run=run, why=e.why)
        except (ConnectionError, OSError):
            pass
        finally:
            self.following = None

    async def stop_following(self) -> None:
        """Ends the copy of the run in progress, for a copy that needs the
        robot's single read: the copy before Start, or one in a hold."""
        task = self._follow_task
        if task is None or task.done():
            return
        rd = self._read
        if rd is not None and not rd["fut"].done():
            await self._end_read()
        try:
            await asyncio.wait_for(asyncio.shield(task), LIST_WAIT_S)
        except (asyncio.TimeoutError, Exception):
            task.cancel()

    def cancel(self) -> None:
        """Stop cancels the copy before Start; a copy for a hold goes on, as
        the robot serves it in Stopped too."""
        if self.copy is not None and self.copy.purpose is Purpose.START:
            self.copy.cancelled = True

    # ------------------------------------------------------------ commands

    async def list(self) -> list[dict]:
        if self._list_f is not None:
            raise CopyError("busy")
        self._listing = []
        self._list_f = asyncio.get_running_loop().create_future()
        try:
            ack, _ = await self.robot.cmd("runs")
            if not ack.get("ok"):
                raise CopyError(ack.get("why"))
            m = await asyncio.wait_for(self._list_f, LIST_WAIT_S)
            listing = self._listing
        except asyncio.TimeoutError:
            raise CopyError("no_answer") from None
        finally:
            self._list_f, self._listing = None, None
        if not m.get("ok"):
            raise CopyError("list_failed")
        self.runs = {x["run"]: {"bytes": x.get("bytes", 0), "copied": bool(x.get("copied"))} for x in listing}
        self.free, self.more, self.listed_t = m.get("free"), bool(m.get("more")), time.time()
        return listing

    async def copy_uncopied(self, skip: int | None = None, purpose: Purpose = Purpose.START) -> list[dict]:
        """Copies every run the robot has not marked as copied, oldest first.
        Returns the copies confirmed. A run in progress (`run_open`) or one
        deleted meanwhile (`not_found`) is passed over.

        In a flash_full hold the robot tries its save again after each
        confirmed copy, and unholds by itself when the save goes through
        (firmware machine.cpp, copyDone and saveDone). Its next copy command
        would meet `busy` during that save, so the copy waits for the save's
        answer: saved, it ends; still full, it copies the next run.
        `self.hold_saved` keeps the last answer."""
        if self.copy is not None:
            raise CopyError("busy")
        copy = self.copy = CopyInCourse(purpose)
        self.hold_saved = None
        done: list[dict] = []
        try:
            await self.stop_following()
            try:
                listing = await self.list()
            except CopyError as e:
                # Firmware before PR #129 refuses `runs` in Held, where
                # `run_read` and `run_copied` are served: the last list stands in.
                if e.why != "wrong_state":
                    raise
                if self.listed_t is None:
                    raise CopyError("not_listed") from None
                listing = [{"run": n, **v} for n, v in self.runs.items()]
            todo = sorted((x for x in listing if not x.get("copied") and x["run"] != skip), key=lambda x: x["run"])
            progress = copy.progress = {"t0": time.monotonic(), "purpose": purpose.value, "runs": len(todo),
                                        "index": 0, "run": None, "before": 0, "done": 0,
                                        "total": sum(x.get("bytes", 0) for x in todo)}
            for i, x in enumerate(todo):
                if copy.cancelled:
                    raise CopyError("cancelled", x["run"])
                if purpose is Purpose.HOLD and (self.hold_saved or not self._held()):
                    break  # the robot saved and carries on: the other runs wait for the next Start
                progress.update(index=i, run=x["run"])
                try:
                    done.append(await self.copy_run(x["run"], x.get("bytes", 0)))
                except CopyError as e:
                    if e.why not in ("run_open", "not_found"):
                        e.run = x["run"]
                        raise
                else:
                    if purpose is Purpose.HOLD:
                        self.hold_saved = await self._saved()
                progress["before"] += x.get("bytes", 0)
            return done
        except CopyError as e:
            e.done = done  # the copies confirmed before it
            raise
        finally:
            self.copy = None

    async def copy_run(self, run: int, size: int) -> dict:
        assert self.folder is not None
        self.folder.mkdir(parents=True, exist_ok=True)
        part = self.folder / f"run-{run}.part"
        for attempt in (1, 2):
            at = part.stat().st_size if part.exists() else 0
            if at > size:
                part.unlink()
                at = 0
            if at < size or size == 0:
                await self._read_into(run, part, at)
            data = part.read_bytes()
            crc = zlib.crc32(data)
            final = self.folder / f"run-{run}-{crc:08x}.scr"
            # The copy is on the laptop's disk before the robot may delete its own.
            with open(part, "rb+") as f:
                os.fsync(f.fileno())
            os.replace(part, final)
            m = await self._confirm(run, len(data), crc)
            if m.get("ok"):
                break
            os.replace(final, part)
            if m.get("why") == "copy_mismatch" and attempt == 1:
                part.unlink()
                continue
            raise CopyError(m.get("why"), run)
        rec = {"run": run, "bytes": len(data), "crc32": f"{crc:08x}", "file": final.name,
               "copied": protocol.host_time(), "boot_n": (self.robot.hello or {}).get("boot_n"),
               "fw": (self.robot.hello or {}).get("fw"), **check_chunks(data)}
        try:
            with open(self.folder / "copies.jsonl", "a", encoding="utf-8") as f:
                f.write(json.dumps(rec, separators=(",", ":")) + "\n")
        except OSError:
            pass  # the copy itself is whole; the list is a convenience
        self.runs.setdefault(run, {"bytes": len(data)})["copied"] = True
        self.copied.append(rec)
        self.robot._note("run_copied", run=run, bytes=len(data), file=rec["file"])
        return rec

    async def _read_into(self, run: int, part: Path, at: int) -> None:
        loop = asyncio.get_running_loop()
        try:
            f = open(part, "ab")
        except OSError as e:
            raise CopyError("disk_full" if e.errno == errno.ENOSPC else "disk_error", run) from None
        rd = self._read = {"run": run, "at": at, "file": f, "fut": loop.create_future(), "last": time.monotonic()}
        try:
            ack, _ = await self.robot.cmd("run_read", run=run, at=at, len=READ_ALL)
            if not ack.get("ok"):
                raise CopyError(ack.get("why"), run)
            while True:
                try:
                    m = await asyncio.wait_for(asyncio.shield(rd["fut"]), 0.5)
                    break
                except asyncio.TimeoutError:
                    if self.copy is not None and self.copy.cancelled:
                        raise CopyError("cancelled", run) from None
                    if self.robot.state not in SERVED_AT_ONCE:
                        rd["last"] = time.monotonic()  # the read waits for a stop for a save
                    elif time.monotonic() - rd["last"] > READ_IDLE_S:
                        raise CopyError("no_answer", run) from None
        except CopyError as e:
            if e.why in ("cancelled", "disk_full", "disk_error", "out_of_order", "bad_line", "no_answer"):
                await self._end_read()
            raise
        finally:
            self._read = None
            try:
                f.close()
            except OSError:
                pass
        if not m.get("ok"):
            raise CopyError(m.get("why"), run)  # the bytes before it are good and stay in the part
        if rd["at"] != m.get("bytes"):
            raise CopyError("short", run)

    async def _end_read(self) -> None:
        """Ends the robot's read: until it ends, Start, `runs`, `storage_format`
        and `run_resume` are refused with `busy` (firmware/README.md, `run_read`).
        `run_read_stop` (firmware PR #127) ends it with a closing `run_read`,
        why `stopped`; a robot without it answers `bad_command`, and a `hello`
        ends the read instead."""
        try:
            ack, _ = await self.robot.cmd("run_read_stop")
            if not ack.get("ok"):
                await self.robot.send({"t": "hello", "proto": protocol.PROTO})
        except (ConnectionError, asyncio.TimeoutError):
            pass

    async def _confirm(self, run: int, size: int, crc: int) -> dict:
        loop = asyncio.get_running_loop()
        fut = loop.create_future()
        self._copied_f = (run, fut)
        if self.copy is not None and self.copy.purpose is Purpose.HOLD:
            # The robot's save follows the `run_copied` event at once.
            self._save_f = loop.create_future()
        try:
            ack, _ = await self.robot.cmd("run_copied", run=run, bytes=size, crc=crc)
            if not ack.get("ok"):
                return {"ok": False, "why": ack.get("why")}
            return await asyncio.wait_for(fut, COPIED_WAIT_S)
        except asyncio.TimeoutError:
            return {"ok": False, "why": "no_answer"}
        finally:
            self._copied_f = None

    async def _saved(self) -> bool:
        """The answer to the save the robot tries again after a confirmed copy
        in a flash_full hold: True when it went through. A save that does not
        come counts as not saved, and the copy goes on."""
        fut = self._save_f
        if fut is None:
            return False
        try:
            m = await asyncio.wait_for(fut, SAVE_WAIT_S)
            return bool(m.get("ok"))
        except asyncio.TimeoutError:
            return False
        finally:
            self._save_f = None

    async def _copy_for_hold(self) -> None:
        busy_n = 0
        try:
            while self._held():
                self.hold = {"state": "copying"}
                try:
                    done = await self.copy_uncopied(skip=self.robot.run_in_progress_id, purpose=Purpose.HOLD)
                except CopyError as e:
                    if e.why == "busy" and busy_n < HOLD_BUSY_TRIES:
                        # A storage job in course (firmware runCopyRefusal):
                        # it ends within moments, so the next try comes soon.
                        busy_n += 1
                        wait = HOLD_BUSY_S
                    else:
                        busy_n = 0
                        self.hold = {"state": "failed", "why": e.why, "run": e.run}
                        wait = HOLD_RETRY_S
                except ConnectionError:
                    return
                else:
                    # A save that went through lets the robot unhold by itself.
                    # None copied, or every run copied and the save still
                    # full: this run fills the flash alone (End run is the way out).
                    saved = bool(done) and bool(self.hold_saved)
                    self.hold = {"state": "copied" if saved else "nothing", "n": len(done)}
                    return
                t_end = time.monotonic() + wait
                while self._held() and time.monotonic() < t_end:
                    await asyncio.sleep(min(0.5, wait))
        finally:
            if self.robot.state not in ("Held", "Holding"):
                self.hold = None  # the hold has ended: no bar to show
