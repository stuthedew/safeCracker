#!/usr/bin/env python3
"""Tests of tools/wifi_setup.py against the simulator.

The simulator's TCP port stands for the robot's USB port and answers Improv
Wi-Fi, so the program runs here as it runs on the cable. The simulated
station knows "SimNet" with the passphrase "simulator" and the open network
"OpenNet". The serial port itself is on the list of on-target checks in
firmware/README.md.

Usage: wifi_setup_test.py <path to safecracker_simulator>
Exit code 77: the pyserial package is not installed here.
"""

import importlib.util
import io
import pathlib
import socket
import subprocess
import sys
import time

try:
    import serial  # noqa: F401  pylint: disable=unused-import
except ImportError:
    sys.exit(77)

TOOL = pathlib.Path(__file__).resolve().parents[2] / "tools" / "wifi_setup.py"
spec = importlib.util.spec_from_file_location("wifi_setup", TOOL)
wifi_setup = importlib.util.module_from_spec(spec)
spec.loader.exec_module(wifi_setup)

SPEED = 10  # simulated seconds per real second


def run(port, *argv, passphrase=""):
    out, err = io.StringIO(), io.StringIO()
    code = wifi_setup.run(wifi_setup.parse(["--port", port, *argv]), out=out,
                          err=err, ask=lambda: passphrase)
    return code, out.getvalue(), err.getvalue()


def packets():
    """The packet builder and the reader, without a robot."""
    assert wifi_setup.packet(0x03) == b"IMPROV\x01\x03\x02\x03\x00\xe6\n"

    class Port:
        def __init__(self, data):
            self.data = data

        def read(self, _count):
            data, self.data = self.data, b""
            return data

    body = b"IMPROV\x01\x04\x05\x04\x03\x02ab"
    good = body + bytes([sum(body) & 0xFF]) + b"\n"
    robot = wifi_setup.Robot(Port(b'{"t":"evt"}\n' + good))
    assert robot.result(0x04, time.monotonic() + 1, "test") == ["ab"]
    assert robot.lines == ['{"t":"evt"}']
    bad = wifi_setup.Robot(Port(body + b"\x00\n"))
    try:
        bad.result(0x04, time.monotonic() + 1, "test")
        raise AssertionError("a bad checksum was accepted")
    except wifi_setup.Failed:
        pass


def main():
    packets()
    sim = sys.argv[1]
    with socket.socket() as s:  # a free port
        s.bind(("127.0.0.1", 0))
        number = s.getsockname()[1]
    proc = subprocess.Popen([sim, "--port", str(number), "--speed", str(SPEED)],
                            stdout=subprocess.DEVNULL)
    port = f"socket://127.0.0.1:{number}"
    try:
        deadline = time.time() + 5
        while True:  # until the simulator listens
            try:
                socket.create_connection(("127.0.0.1", number), timeout=1).close()
                break
            except OSError:
                assert time.time() < deadline, "the simulator did not start"
                time.sleep(0.05)

        code, out, err = run(port, "info")
        assert code == 0 and out.startswith("Firmware: safeCracker\n"), (out, err)
        assert "Board: " in out and "Name: localhost" in out, out

        code, out, err = run(port, "state")
        assert code == 0 and out == "State: ready for Wi-Fi settings\n", (out, err)

        code, out, err = run(port, "network")
        assert code == 0 and out == "Not online.\n", (out, err)

        code, out, err = run(port, "scan")
        assert code == 0, err
        assert out.splitlines() == ["SimNet    -52 dBm  passphrase",
                                    "OpenNet   -60 dBm  open"], out

        # A wrong passphrase: the robot gives up after 30 simulated seconds.
        code, out, err = run(port, "join", "SimNet", passphrase="wrong")
        assert code == 1 and "unable to connect" in err, (code, out, err)

        code, out, err = run(port, "join", "SimNet", passphrase="simulator")
        assert code == 0 and "The robot has joined SimNet." in out, (out, err)

        code, out, err = run(port, "state")
        assert code == 0 and out == "State: has joined its network\n", (out, err)
        code, out, err = run(port, "network")
        assert code == 0 and out == "Online.\n", (out, err)

        # The host name: read, set, and a name that is not a host name.
        code, out, err = run(port, "hostname")
        assert code == 0 and out == "Host name: localhost (address localhost.local)\n", (out, err)
        code, out, err = run(port, "hostname", "vault-2")
        assert code == 0 and out.startswith("Host name: vault-2 "), (out, err)
        code, out, err = run(port, "info")
        assert code == 0 and "Name: vault-2" in out, (out, err)
        code, out, err = run(port, "hostname", "my vault")
        assert code == 1 and "bad hostname" in err, (code, out, err)
        code, out, err = run(port, "hostname")
        assert code == 0 and out.startswith("Host name: vault-2 "), (out, err)

        code, out, err = run(port, "join", "x" * 33)
        assert code == 1 and "1 to 32 bytes" in err, (code, err)

        # No board and no --port.
        out, err = io.StringIO(), io.StringIO()
        code = wifi_setup.run(wifi_setup.parse(["scan"]), out=out, err=err,
                              finder=lambda: None)
        assert code == 3 and "No Arduino Nano ESP32" in err.getvalue(), err.getvalue()
    finally:
        proc.terminate()
        proc.wait(timeout=5)
    print("wifi_setup: all checks passed")


if __name__ == "__main__":
    main()
