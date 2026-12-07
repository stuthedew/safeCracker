#!/usr/bin/env python3
"""Software-in-the-loop test: the simulator through the real protocol.

Starts the simulator, connects over TCP like the dashboard, and checks:
  1. every line the firmware writes is one JSON object of at most 256 bytes,
  2. a Manual-mode session (jog set-up, go to number, one reading),
  3. the robot's contact point fit against the host's fit of the same samples
     (piecewise-regression, the package the dashboard uses), and
  4. a Production run to Complete,
  5. the hardware Stop button, pressed with the simulator's own line, and
  6. a restart on the host's command, which applies the setting angle_src.

Usage: sil_test.py <path to safecracker_simulator>
"""
import json
import os
import socket
import subprocess
import sys
import time

SPEED = 10  # simulated seconds per real second
MAX_LINE = 256
IMPROV = b"IMPROV"
# Wire log for the protocol schema test (host/tests/schema_test.py): "< " and
# each line the robot wrote, "> " and each line the host sent.
WIRE_LOG = os.environ.get("SAFECRACKER_WIRE_LOG")


def strings(data):
    """The strings of an Improv RPC result: command, length, then the list."""
    out, i = [], 2
    while i < 2 + data[1]:
        out.append(data[i + 1:i + 1 + data[i]].decode())
        i += 1 + data[i]
    return out


def wifi_setup(r, port):
    """Improv Wi-Fi on the same stream as the JSON lines."""
    wifi = [m for m in r.msgs if m["t"] == "evt" and m.get("code") == "wifi"][-1]
    assert wifi["online"] is False and wifi["port"] == port, wifi  # sent after hello
    r.rpc(0x02)  # current state
    assert r.wait_improv(1, 2, "state") == [(0x01, b"\x02")]  # ready for credentials
    r.rpc(0x03)  # device information
    (kind, data), = r.wait_improv(1, 2, "device information")
    assert kind == 0x04 and strings(data)[0] == "safeCracker", data
    r.rpc(0x04)  # scan
    found = r.wait_improv(3, 3, "scan")
    assert [strings(d) for _, d in found] == [
        ["SimNet", "-52", "YES"], ["OpenNet", "-60", "NO"], []], found
    mark = len(r.msgs)
    r.rpc(0x01, bytes([6]) + b"SimNet" + bytes([9]) + b"simulator")
    assert r.wait_improv(1, 2, "provisioning") == [(0x01, b"\x03")]
    done = r.wait_improv(2, 3, "provisioned")
    assert done[0] == (0x01, b"\x04") and done[1][0] == 0x04, done
    wifi = r.wait(lambda m: m["t"] == "evt" and m.get("code") == "wifi"
                  and m["online"], 2, "wifi online", start=mark)
    assert wifi["ip"] == "127.0.0.1" and wifi["host"] == "localhost", wifi


class Robot:
    def __init__(self, port):
        self.wire = open(WIRE_LOG, "w", encoding="utf-8") if WIRE_LOG else None
        self.next_id = 0
        self.connect(port)

    def connect(self, port):
        deadline = time.time() + 5
        while True:
            try:
                self.sock = socket.create_connection(("127.0.0.1", port), timeout=1)
                break
            except OSError:
                if time.time() > deadline:
                    raise
                time.sleep(0.05)
        self.sock.settimeout(0.01)
        self.buf = b""
        self.msgs = []
        self.improv = []  # (packet type, data) of each Improv packet received
        self.last_ping = 0.0
        self.state = None

    def send(self, obj):
        line = json.dumps(obj)
        if self.wire:
            self.wire.write("> " + line + "\n")
        self.sock.sendall((line + "\n").encode())

    def pump(self):
        """Reads what has arrived and keeps the host heartbeat going."""
        now = time.time()
        if now - self.last_ping > 0.25 / SPEED / 2:
            self.send({"t": "ping", "n": 1})
            self.last_ping = now
        try:
            data = self.sock.recv(65536)
        except socket.timeout:
            return
        if not data:
            raise RuntimeError("simulator closed the connection")
        self.buf += data
        while self.buf:
            if self.buf.startswith(IMPROV[:len(self.buf)]):
                # An Improv packet: header, version, type, length, data,
                # checksum, newline. It may hold newline bytes of its own.
                if len(self.buf) < 9 or len(self.buf) < 11 + self.buf[8]:
                    break
                end = 9 + self.buf[8]
                assert self.buf[6] == 1, self.buf
                assert sum(self.buf[:end]) & 0xFF == self.buf[end], self.buf
                assert self.buf[end + 1] == 10, self.buf
                self.improv.append((self.buf[7], bytes(self.buf[9:end])))
                self.buf = self.buf[end + 2:]
                continue
            if b"\n" not in self.buf:
                break
            line, self.buf = self.buf.split(b"\n", 1)
            assert len(line) <= MAX_LINE, f"line of {len(line)} bytes: {line!r}"
            assert line.startswith(b'{"t":"'), line
            msg = json.loads(line)  # raises if the line is not valid JSON
            if self.wire:
                self.wire.write("< " + line.decode() + "\n")
            self.msgs.append(msg)
            if msg["t"] == "evt" and msg.get("code") == "state":
                self.state = msg["name"]

    def rpc(self, command, payload=b""):
        """Sends one Improv RPC command packet, as the reference client does."""
        data = bytes([command, len(payload)]) + payload
        packet = IMPROV + bytes([1, 0x03, len(data)]) + data
        self.sock.sendall(packet + bytes([sum(packet) & 0xFF, 10]))

    def wait_improv(self, count, seconds, what):
        """Waits until `count` Improv packets have arrived and returns them."""
        deadline = time.time() + seconds
        while len(self.improv) < count:
            assert time.time() < deadline, f"timed out waiting for {what}: {self.improv}"
            self.pump()
        got, self.improv = self.improv[:count], self.improv[count:]
        return got

    def wait(self, pred, seconds, what, start=None):
        """Waits for the first message from index `start` (default: the first
        new one) that satisfies pred."""
        if start is None:
            start = len(self.msgs)
        deadline = time.time() + seconds
        seen = start
        while time.time() < deadline:
            self.pump()
            for m in self.msgs[seen:]:
                if pred(m):
                    return m
            seen = len(self.msgs)
        raise AssertionError(f"timed out waiting for {what}; state {self.state}")

    def cmd(self, op, **args):
        self.next_id += 1
        cid = self.next_id
        self.send({"t": "cmd", "id": cid, "op": op, **args})
        ack = self.wait(lambda m: m["t"] == "ack" and m["id"] == cid, 2, f"ack of {op}")
        assert ack["ok"], f"{op} refused: {ack.get('why')}"
        return cid

    def wait_state(self, name, seconds):
        if self.state == name:
            return
        self.wait(lambda m: m["t"] == "evt" and m.get("code") == "state"
                  and m["name"] == name, seconds, f"state {name}")


def host_fit(samples):
    """Breakpoint of the same samples with piecewise-regression, or None."""
    try:
        import numpy as np
        import piecewise_regression
    except ImportError:
        return None
    x = np.array([s["am"] / 1000 for s in samples])
    y = np.array([s["raw"] for s in samples], dtype=float)
    np.random.seed(1)
    fit = piecewise_regression.Fit(x, y, n_breakpoints=1)
    est = fit.get_results()["estimates"]
    return None if est is None else est["breakpoint1"]["estimate"]


def stop_button(r):
    """Pressed during a run: a latched fault that Clear ends only after the
    release."""
    def press(pressed):
        r.send({"t": "sim", "op": "stop_button", "pressed": pressed})
        reply = r.wait(lambda m: m["t"] == "sim", 2, "the simulator's reply")
        assert reply["ok"] and reply["pressed"] is pressed, reply

    def fault():
        return lambda m: m["t"] == "evt" and m.get("code") == "fault"

    r.cmd("reset"); r.wait_state("Idle", 3)
    r.cmd("start"); r.wait_state("Execute", 3)
    mark = len(r.msgs)
    press(True)
    assert r.wait(fault(), 2, "fault", start=mark)["fault"] == "stop_button"
    r.wait_state("Aborted", 2)
    mark = len(r.msgs)
    r.cmd("clear")  # still pressed: the fault stays
    assert r.wait(fault(), 2, "fault", start=mark)["fault"] == "stop_button"
    r.wait_state("Aborted", 2)
    press(False)
    r.cmd("clear"); r.wait_state("Stopped", 2)
    r.send({"t": "sim", "op": "no_such_thing"})
    assert r.wait(lambda m: m["t"] == "sim", 2, "reply")["ok"] is False


def flash_room(r):
    """The simulator's own line for the room left in flash: the list of
    runs reports the figure it set."""
    def free_after(kb):
        r.send({"t": "sim", "op": "flash_free", "kb": kb})
        reply = r.wait(lambda m: m["t"] == "sim", 2, "the simulator's reply")
        assert reply["ok"] and reply["kb"] == kb, reply
        mark = len(r.msgs)
        r.cmd("runs")
        done = r.wait(lambda m: m["t"] == "evt" and m.get("code") == "runs",
                      2, "runs", start=mark)
        assert done["ok"], done
        return done["free"]

    assert free_after(0) == 0
    # A record saved between the two lines would take a little of the room.
    assert 0 <= 4000 * 1024 - free_after(4000) < 100000
    r.send({"t": "sim", "op": "flash_free", "kb": 9601})
    assert r.wait(lambda m: m["t"] == "sim", 2, "reply")["ok"] is False
    assert 0 <= 9600 * 1024 - free_after(9600) < 100000


def run_list(r):
    """Run storage at start-up: the file system is there, no checkpoint is
    stored yet, and the list of runs is empty."""
    found = r.wait(lambda m: m["t"] == "evt" and m.get("code") == "storage",
                   2, "storage", start=0)
    assert found["fs"] is True and found["ck"] == "none", found
    assert found["fs_state"] == "ready", found
    assert "run" not in found and found["ck_other_bad"] is False, found
    mark = len(r.msgs)
    r.cmd("runs")
    end = r.wait(lambda m: m["t"] == "evt" and m.get("code") == "runs",
                 2, "runs", start=mark)
    assert end["ok"] and end["n"] == 0 and not end["more"], end
    assert end["free"] > 0, end
    assert not [m for m in r.msgs[mark:]
                if m["t"] == "evt" and m.get("code") == "run"]
    mark = len(r.msgs)
    r.cmd("storage_format")
    found = r.wait(lambda m: m["t"] == "evt" and m.get("code") == "storage",
                   2, "storage after the format", start=mark)
    assert found["fs"] is True and found["fs_state"] == "formatted", found


def restart(r, port):
    """The setting angle_src is read when the robot starts: set it, restart
    on the host's command, and the robot comes back with the step count as
    its dial angle. The simulator keeps its settings over the restart, as
    the robot's flash does."""
    r.cmd("reset"); r.wait_state("Idle", 3)
    mark = len(r.msgs)
    r.cmd("set", k="angle_src", v=1)
    needed = r.wait(lambda m: m["t"] == "evt" and m.get("code") == "restart_needed",
                    2, "restart_needed", start=mark)
    assert needed["key"] == "angle_src", needed
    r.cmd("restart")  # acknowledged, then the link drops
    deadline = time.time() + 3
    while True:
        try:
            r.pump()
        except (RuntimeError, OSError):
            break
        assert time.time() < deadline, "the link stayed open after restart"
    r.sock.close()
    r.connect(port)
    r.send({"t": "hello", "proto": 2})
    hello = r.wait(lambda m: m["t"] == "hello", 2, "hello after the restart")
    assert hello["reset"] == "software", hello
    assert hello["sensors"]["angle"]["name"] == "steps", hello
    assert hello["ferr_check"] is False, hello
    r.wait_state("Idle", 3)
    kept = {m["k"]: m["v"] for m in r.msgs if m["t"] == "set"}
    assert kept["angle_src"] == 1 and kept["lc_cnt_per_mnm"] == 17000, kept


def speed_limits(r):
    """In Idle: a profile speed above a machine limit refuses Start."""
    limits = {m["k"]: m["v"] for m in r.msgs
              if m["t"] == "set" and m["k"].startswith("max_")}
    assert limits == {"max_speed_mrps": 4000, "max_accel_mrps2": 32000}, limits
    for key, value in [("rapid_mrps", 4001), ("accel_mrps2", 32001)]:
        r.cmd("set", k=key, v=value)
        r.send({"t": "cmd", "id": 9000, "op": "start"})
        ack = r.wait(lambda m: m["t"] == "ack" and m["id"] == 9000, 2, "ack")
        assert not ack["ok"] and ack["why"] == "over_limit:" + key, ack
        r.msgs.remove(ack)
        r.cmd("unset", k=key)


def main():
    sim = sys.argv[1]
    with socket.socket() as s:  # a free port
        s.bind(("127.0.0.1", 0))
        port = s.getsockname()[1]
    proc = subprocess.Popen([sim, "--port", str(port), "--preset", "--speed", str(SPEED)],
                            stdout=subprocess.DEVNULL)
    try:
        r = Robot(port)
        r.send({"t": "hello", "proto": 2})
        hello = r.wait(lambda m: m["t"] == "hello", 2, "hello")
        assert hello["proto"] == 2 and hello["sim"] is True, hello
        assert {"angle", "load"} <= set(hello["sensors"]), hello
        r.wait_state("Idle", 3)
        run_list(r)
        wifi_setup(r, port)
        # The lock profile. Rapid speed and acceleration stay at "Max".
        for key, value in [("grad", 100), ("n_read", 3), ("cr_mid_mnum", 15000),
                           ("cr_span_mnum", 7000), ("rd_stop_unm", 2000),
                           ("feed_mnps", 1000)]:
            r.cmd("set", k=key, v=value)

        # Manual mode: Stop, mode change, Reset, Start, then the dial position.
        r.cmd("stop"); r.wait_state("Stopped", 2)
        r.cmd("mode", mode="manual")
        r.cmd("reset"); r.wait_state("Idle", 3)
        speed_limits(r)
        r.cmd("start"); r.wait_state("Execute", 3)
        # With the driver enabled, Wi-Fi setup is unavailable (state 0).
        r.rpc(0x02)
        assert r.wait_improv(1, 2, "state while enabled") == [(0x01, b"\x00")]
        r.cmd("dial", n=0)
        cid = r.cmd("goto", to=15)
        r.wait(lambda m: m["t"] == "done" and m["id"] == cid, 5, "goto done")
        # Rapid speed at "Max": the move logged the lock's running torque, and
        # this light lock then allows the maximum dial speed.
        limit = [m for m in r.msgs
                 if m["t"] == "evt" and m.get("code") == "rapid_limit"][-1]
        assert limit["mrps"] == 4000, limit
        cid = r.cmd("read", to=22, dir=1, stop_mNm=2.0)
        done = r.wait(lambda m: m["t"] == "done" and m["id"] == cid, 5, "read done")
        assert done["why"] == "torque_stop" and done["fit"] == "ok", done
        assert abs(done["cp"] - 20.0) < 0.125, done

        samples = [m for m in r.msgs if m["t"] == "d"
                   and done["s0"] <= m["s"] <= done["s1"] and m["f"] == 0]
        seqs = [m["s"] for m in r.msgs if m["t"] == "d"]
        assert seqs == list(range(seqs[0], seqs[-1] + 1)), "a sample is missing"
        bp_deg = host_fit(samples)
        if bp_deg is None:
            print("NOTE: piecewise-regression not installed; fit comparison skipped")
        else:
            host_cp = bp_deg / 3.6  # dial numbers: 100 graduations, dial at 0 = 0 deg
            print(f"contact point: robot {done['cp']:.3f}, host {host_cp:.3f}")
            # The two fits must agree well inside the 0.13 degree (0.036 number)
            # the design allows the fit.
            assert abs(host_cp - done["cp"]) < 0.02, (host_cp, done["cp"])

        # Production run.
        r.cmd("stop"); r.wait_state("Stopped", 2)
        r.cmd("mode", mode="production")
        r.cmd("reset"); r.wait_state("Idle", 3)
        r.cmd("start")
        pos = r.wait(lambda m: m["t"] == "evt" and m.get("code") == "position", 15, "position")
        assert abs(pos["left"] - 10.0) < 0.125 and abs(pos["right"] - 20.0) < 0.125, pos
        # The run goes on to the wheel count and the Mapping: End run.
        r.cmd("stop"); r.wait_state("Stopped", 2)
        stop_button(r)
        flash_room(r)
        restart(r, port)
        print(f"position: left {pos['left']}, right {pos['right']}; "
              f"{len(r.msgs)} lines checked")
    finally:
        proc.kill()
        proc.wait()


if __name__ == "__main__":
    main()
