#!/usr/bin/env python3
"""Software-in-the-loop test: the simulator through the real protocol.

Starts the simulator, connects over TCP like the dashboard, and checks:
  1. every line the firmware writes is one JSON object of at most 256 bytes,
  2. a Manual-mode session (jog set-up, go to number, one reading),
  3. the robot's contact point fit against the host's fit of the same samples
     (piecewise-regression, the package the dashboard uses), and
  4. a Production run to Complete.

Usage: sil_test.py <path to sc_simulator>
"""
import json
import socket
import subprocess
import sys
import time

SPEED = 10  # simulated seconds per real second
MAX_LINE = 256


class Robot:
    def __init__(self, port):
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
        self.next_id = 0
        self.last_ping = 0.0
        self.state = None

    def send(self, obj):
        self.sock.sendall((json.dumps(obj) + "\n").encode())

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
        while b"\n" in self.buf:
            line, self.buf = self.buf.split(b"\n", 1)
            assert len(line) <= MAX_LINE, f"line of {len(line)} bytes: {line!r}"
            assert line.startswith(b'{"t":"'), line
            msg = json.loads(line)  # raises if the line is not valid JSON
            self.msgs.append(msg)
            if msg["t"] == "evt" and msg.get("code") == "state":
                self.state = msg["name"]

    def wait(self, pred, seconds, what):
        """Waits for the first new message that satisfies pred."""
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
    x = np.array([s["a"] for s in samples])
    y = np.array([s["raw"] for s in samples], dtype=float)
    np.random.seed(1)
    fit = piecewise_regression.Fit(x, y, n_breakpoints=1)
    est = fit.get_results()["estimates"]
    return None if est is None else est["breakpoint1"]["estimate"]


def main():
    sim = sys.argv[1]
    with socket.socket() as s:  # a free port
        s.bind(("127.0.0.1", 0))
        port = s.getsockname()[1]
    proc = subprocess.Popen([sim, "--port", str(port), "--preset", "--speed", str(SPEED)],
                            stdout=subprocess.DEVNULL)
    try:
        r = Robot(port)
        r.send({"t": "hello", "proto": 1})
        hello = r.wait(lambda m: m["t"] == "hello", 2, "hello")
        assert hello["proto"] == 1 and hello["sim"] is True, hello
        assert {"angle", "load"} <= set(hello["sensors"]), hello
        r.wait_state("Idle", 3)
        for key, value in [("grad", 100), ("n_read", 3), ("cr_mid_mnum", 15000),
                           ("cr_span_mnum", 6000), ("rd_stop_unm", 22500)]:
            r.cmd("set", k=key, v=value)

        # Manual mode: Stop, mode change, Reset, Start, then the dial position.
        r.cmd("stop"); r.wait_state("Stopped", 2)
        r.cmd("mode", mode="manual")
        r.cmd("reset"); r.wait_state("Idle", 3)
        r.cmd("start"); r.wait_state("Execute", 3)
        r.cmd("dial", n=0)
        cid = r.cmd("goto", to=15)
        r.wait(lambda m: m["t"] == "done" and m["id"] == cid, 5, "goto done")
        cid = r.cmd("read", to=22, dir=1, stop_mNm=21.5)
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
            # The two fits must agree well inside the 0.15 degree (0.042 number)
            # the design allows the fit.
            assert abs(host_cp - done["cp"]) < 0.02, (host_cp, done["cp"])

        # Production run.
        r.cmd("stop"); r.wait_state("Stopped", 2)
        r.cmd("mode", mode="production")
        r.cmd("reset"); r.wait_state("Idle", 3)
        r.cmd("start")
        pos = r.wait(lambda m: m["t"] == "evt" and m.get("code") == "position", 15, "position")
        assert abs(pos["left"] - 10.0) < 0.125 and abs(pos["right"] - 20.0) < 0.125, pos
        r.wait_state("Complete", 2)
        print(f"position: left {pos['left']}, right {pos['right']}; "
              f"{len(r.msgs)} lines checked")
    finally:
        proc.kill()
        proc.wait()


if __name__ == "__main__":
    main()
