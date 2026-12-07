"""The laptop's copy of the runs stored on the robot, against a robot stand-in
that answers `runs`, `run_read` and `run_copied` as firmware/README.md says."""
from __future__ import annotations

import asyncio
import base64
import json
import struct
import zlib

from safecracker_dashboard import copies
from safecracker_dashboard.copies import CopyError, RunCopies, check_chunks


def chunk(kind: int, payload: bytes) -> bytes:
    """A run file chunk as the firmware's sealAt writes it (run_store.cpp)."""
    head = b"SCHK" + struct.pack("<BBHIIIHH", kind, 0, len(payload), 7, 0, 0, 1, 0)
    body = head + payload
    return body + struct.pack("<I", zlib.crc32(body[4:]))


class Robot:
    """Answers the copy commands from `files`, a run number -> bytes map.

    In a flash_full hold it saves after each confirmed copy, as the firmware
    does (machine.cpp, copyDone): `save_ok` gives each save's result, and a
    save that goes through unholds. While it saves, the copy commands are
    refused `busy` (machine.cpp, runCopyRefusal)."""

    def __init__(self, files: dict[int, bytes], folder):
        self.files = files
        self.marked: set[int] = set()
        self.open: set[int] = set()
        self.mismatch_once: set[int] = set()
        self.stall_after: int | None = None  # stop sending a file after this many bytes
        self.save_ok: list[bool] = []  # in a hold, the result of each save after a copy (default: saved)
        self.saving = False
        self.refused: list[str] = []  # commands refused busy
        self.runs_busy = 0  # refuse this many `runs` busy, as during a storage job
        self.sent: list[dict] = []
        self.hello = {"boot_n": 3, "fw": "test"}
        self.connected, self.storage = True, {"fs": True}
        self.state, self.why, self.run_in_progress_id = "Idle", None, None
        self.last_save: dict | None = None
        self.copies = RunCopies(self, folder)

    def setting(self, key):
        return None

    def _note(self, what, **info):
        pass

    async def send(self, msg):
        self.sent.append(msg)

    def _save_after_copy(self):
        ok = self.save_ok.pop(0) if self.save_ok else True
        self.saving = False
        self.copies.on_event({"code": "save", "run": self.run_in_progress_id, "ok": ok, "end": False, "ms": 38,
                              **({} if ok else {"why": "flash_full"})})
        if ok:
            self.state, self.why = "Execute", None  # Unhold by itself
            self.copies.on_state()

    async def cmd(self, op, **a):
        self.sent.append({"op": op, **a})
        c, loop = self.copies, asyncio.get_running_loop()
        if op in ("runs", "run_read", "run_copied") and (self.saving or (op == "runs" and self.runs_busy)):
            self.runs_busy -= op == "runs" and not self.saving
            self.refused.append(op)
            return {"ok": False, "why": "busy"}, None
        if op == "runs":
            def answer():
                for n, data in sorted(self.files.items()):
                    c.on_event({"code": "run", "run": n, "bytes": len(data), "copied": n in self.marked})
                c.on_event({"code": "runs", "ok": True, "n": len(self.files), "more": False, "free": 9_000_000})
            loop.call_soon(answer)
        elif op == "run_read":
            n, at = a["run"], a["at"]
            data = self.files[n]

            def answer():
                if n in self.open:
                    c.on_event({"code": "run_read", "run": n, "ok": False, "why": "run_open", "at": at, "n": 0,
                                "bytes": len(data)})
                    return
                pos = at
                end = len(data) if self.stall_after is None else min(len(data), self.stall_after)
                while pos < end:
                    part = data[pos:min(pos + 144, end)]
                    c.on_data({"t": "run_data", "run": n, "at": pos, "b64": base64.b64encode(part).decode()})
                    pos += len(part)
                if self.stall_after is None:
                    c.on_event({"code": "run_read", "run": n, "ok": True, "at": at, "n": pos - at, "bytes": len(data)})
            loop.call_soon(answer)
        elif op == "run_copied":
            n = a["run"]

            def answer():
                if n in self.mismatch_once:
                    self.mismatch_once.discard(n)
                    c.on_event({"code": "run_copied", "run": n, "ok": False, "why": "copy_mismatch"})
                    return
                good = a["bytes"] == len(self.files[n]) and a["crc"] == zlib.crc32(self.files[n])
                if good:
                    self.marked.add(n)
                c.on_event({"code": "run_copied", "run": n, "ok": good, **({} if good else {"why": "copy_mismatch"})})
                if good and self.state == "Held" and self.why == "flash_full":
                    self.saving = True
                    loop.call_later(0.05, self._save_after_copy)
            loop.call_soon(answer)
        elif op == "run_read_stop":
            return {"ok": False, "why": "bad_command"}, None
        return {"ok": True}, None


def run_file(n_chunks: int, seed: int) -> bytes:
    return b"".join(chunk(5, bytes((seed + i + j) % 256 for j in range(300))) for i in range(n_chunks))


def test_chunks_are_checked_as_the_firmware_writes_them():
    data = chunk(1, b"format=safecracker-run\n") + chunk(5, b"\x01" * 2048)
    assert check_chunks(data) == {"chunks": 2, "bad_at": None}
    torn = data[:-3]  # a power cut in the middle of the last chunk
    assert check_chunks(torn) == {"chunks": 1, "bad_at": len(chunk(1, b"format=safecracker-run\n"))}
    flipped = bytearray(data)
    flipped[30] ^= 1
    assert check_chunks(bytes(flipped))["bad_at"] == 0


def test_every_uncopied_run_is_copied_and_confirmed(tmp_path):
    files = {3: run_file(4, 1), 4: run_file(9, 2), 5: run_file(2, 3)}

    async def main():
        r = Robot(files, tmp_path / "robot-runs")
        r.marked.add(3)
        done = await r.copies.copy_uncopied()
        assert [x["run"] for x in done] == [4, 5] and r.marked == {3, 4, 5}
        for rec in done:
            path = tmp_path / "robot-runs" / rec["file"]
            assert path.read_bytes() == files[rec["run"]]
            assert rec["file"] == f"run-{rec['run']}-{zlib.crc32(files[rec['run']]):08x}.scr"
            assert rec["bad_at"] is None and rec["boot_n"] == 3
        lines = (tmp_path / "robot-runs" / "copies.jsonl").read_text().splitlines()
        assert [json.loads(x)["run"] for x in lines] == [4, 5]
        assert not list((tmp_path / "robot-runs").glob("*.part"))
        assert await r.copies.copy_uncopied() == []  # nothing left to copy
        assert r.copies.free == 9_000_000 and all(v["copied"] for v in r.copies.runs.values())

    asyncio.run(main())


def test_a_copy_goes_on_from_where_it_stopped(tmp_path, monkeypatch):
    monkeypatch.setattr(copies, "READ_IDLE_S", 0.3)
    files = {7: run_file(30, 5)}

    async def main():
        r = Robot(files, tmp_path / "robot-runs")
        r.stall_after = 4000  # the robot stops sending, as when the link stalls
        try:
            await r.copies.copy_uncopied()
            raise AssertionError("the stalled copy did not fail")
        except CopyError as e:
            assert e.why == "no_answer" and e.run == 7
        part = tmp_path / "robot-runs" / "run-7.part"
        assert part.stat().st_size == 4000
        assert {"t": "hello", "proto": 2} in r.sent  # ends the robot's read while run_read_stop is unknown
        r.stall_after = None
        done = await r.copies.copy_uncopied()
        assert done[0]["bytes"] == len(files[7])
        reads = [m for m in r.sent if m.get("op") == "run_read"]
        assert reads[-1]["at"] == 4000

    asyncio.run(main())


def test_a_mismatch_copies_the_run_again_and_a_run_in_progress_is_passed_over(tmp_path):
    files = {1: run_file(3, 9), 2: run_file(3, 10)}

    async def main():
        r = Robot(files, tmp_path / "robot-runs")
        r.mismatch_once.add(1)
        r.open.add(2)
        done = await r.copies.copy_uncopied()
        assert [x["run"] for x in done] == [1] and r.marked == {1}
        assert len([m for m in r.sent if m.get("op") == "run_read" and m["run"] == 1]) == 2

    asyncio.run(main())


def test_stop_cancels_the_copy_and_keeps_its_part(tmp_path):
    files = {1: run_file(3, 1), 2: run_file(3, 2)}

    async def main():
        r = Robot(files, tmp_path / "robot-runs")
        task = asyncio.create_task(r.copies.copy_uncopied())
        await asyncio.sleep(0)
        r.copies.cancel()
        try:
            await task
            raise AssertionError("not cancelled")
        except CopyError as e:
            assert e.why == "cancelled"
        assert r.copies.busy is False and r.copies.progress is None

    asyncio.run(main())


def test_a_flash_full_hold_starts_the_copy(tmp_path):
    files = {1: run_file(3, 1), 2: run_file(3, 2), 3: run_file(3, 3)}

    async def main():
        r = Robot(files, tmp_path / "robot-runs")
        r.state, r.why, r.run_in_progress_id = "Held", "flash_full", 3
        r.copies.on_state()
        await asyncio.wait_for(r.copies._hold_task, 5)
        # Run 1 made room: the robot saved and carried on, so run 2 waits for the next Start.
        assert r.marked == {1} and r.state == "Execute" and r.refused == []
        assert not [m for m in r.sent if m.get("op") == "run_read" and m["run"] == 2]
        assert r.copies.hold is None

    asyncio.run(main())


def test_in_a_hold_the_copy_waits_for_each_save(tmp_path):
    # machine.cpp copyDone: the save is tried again after each copy, and the
    # next copy command would meet `busy` while it runs.
    files = {1: run_file(3, 1), 2: run_file(3, 2), 3: run_file(3, 3), 4: run_file(3, 4)}

    async def main():
        r = Robot(files, tmp_path / "robot-runs")
        r.state, r.why, r.run_in_progress_id = "Held", "flash_full", 4
        r.save_ok = [False, True]  # run 1 freed too little; run 2 was enough
        r.copies.on_state()
        await asyncio.wait_for(r.copies._hold_task, 5)
        assert r.marked == {1, 2} and r.state == "Execute" and r.refused == []

    asyncio.run(main())


def test_in_a_hold_with_every_run_copied_and_still_full_this_run_fills_the_flash(tmp_path):
    files = {1: run_file(3, 1), 2: run_file(3, 2), 3: run_file(3, 3)}

    async def main():
        r = Robot(files, tmp_path / "robot-runs")
        r.state, r.why, r.run_in_progress_id = "Held", "flash_full", 3
        r.save_ok = [False, False]
        r.copies.on_state()
        await asyncio.wait_for(r.copies._hold_task, 5)
        assert r.marked == {1, 2} and r.state == "Held"
        assert r.copies.hold == {"state": "nothing", "n": 2}

    asyncio.run(main())


def test_in_a_hold_a_busy_robot_is_asked_again_soon(tmp_path, monkeypatch):
    monkeypatch.setattr(copies, "HOLD_BUSY_S", 0.05)
    files = {1: run_file(3, 1), 2: run_file(3, 2)}

    async def main():
        r = Robot(files, tmp_path / "robot-runs")
        r.state, r.why, r.run_in_progress_id = "Held", "flash_full", 2
        r.runs_busy = 2  # a storage job in course when the hold began
        r.copies.on_state()
        await asyncio.wait_for(r.copies._hold_task, 5)
        assert r.refused == ["runs", "runs"] and r.marked == {1} and r.copies.hold is None

    asyncio.run(main())


def test_in_a_hold_the_last_list_stands_in_for_runs(tmp_path):
    # Firmware before PR #129 refuses `runs` in Held; `run_read` and `run_copied` are served there.
    files = {1: run_file(3, 1), 2: run_file(3, 2), 3: run_file(3, 3)}

    async def main():
        r = Robot(files, tmp_path / "robot-runs")
        await r.copies.list()  # before Start
        held = Robot.cmd

        async def cmd(self, op, **a):
            if op == "runs":
                return {"ok": False, "why": "wrong_state"}, None
            return await held(self, op, **a)
        r.cmd = cmd.__get__(r)
        r.state, r.why, r.run_in_progress_id = "Held", "flash_full", 3
        r.save_ok = [False, True]
        r.copies.on_state()
        await asyncio.wait_for(r.copies._hold_task, 5)
        assert r.marked == {1, 2} and r.state == "Execute"
        r2 = Robot(files, tmp_path / "other")
        r2.cmd = cmd.__get__(r2)
        r2.state, r2.why = "Held", "flash_full"
        try:
            await r2.copies.copy_uncopied()
            raise AssertionError("copied without a list")
        except CopyError as e:
            assert e.why == "not_listed"

    asyncio.run(main())


def test_each_save_of_the_run_in_progress_brings_the_copy_up_to_it(tmp_path):
    """Firmware of 7 Dec: the robot reads the run in progress at each stop
    for a save. After each `save` event of that run the laptop asks for the
    bytes past its part file's end; a save of another run asks for nothing.
    A copy more than one part (64,512 bytes) behind shows its progress."""
    data = run_file(700, 7)  # about 228 kB: more than three parts

    async def main():
        r = Robot({7: data}, tmp_path / "robot-runs")
        r.state, r.run_in_progress_id = "Execute", 7
        folder = tmp_path / "robot-runs"
        folder.mkdir(parents=True)
        (folder / "run-7.part").write_bytes(data[:10_000])
        seen = []
        on_data = r.copies.on_data

        def watch(m):
            on_data(m)
            p = r.copies.progress
            seen.append(None if p is None else (p["purpose"], p["done"], p["total"]))
        r.copies.on_data = watch

        def save(run, size):
            r.last_save = {"code": "save", "run": run, "ok": True, "end": False, "ms": 1, "bytes": size}
            r.copies.on_event(r.last_save)

        save(3, 5_000)  # a Manual session's file: not the run in progress
        await asyncio.sleep(0.05)
        assert not [x for x in r.sent if x.get("op") == "run_read"]
        save(7, len(data))
        await until_true(lambda: r.copies.following is None and (folder / "run-7.part").stat().st_size == len(data))
        reads = [x for x in r.sent if x.get("op") == "run_read"]
        assert reads == [{"op": "run_read", "run": 7, "at": 10_000, "len": 0xFFFFFFFF}]
        assert (folder / "run-7.part").read_bytes() == data
        # Shown while more than one part was left, with the robot's size as the total.
        shown = [x for x in seen if x is not None]
        assert shown and shown[0][0] == "run" and shown[0][2] == len(data) - 10_000
        assert r.copies.progress is None  # and gone once the copy is up to the save

    asyncio.run(main())


async def until_true(cond, seconds: float = 5.0) -> None:
    deadline = asyncio.get_running_loop().time() + seconds
    while not cond():
        assert asyncio.get_running_loop().time() < deadline
        await asyncio.sleep(0.01)
