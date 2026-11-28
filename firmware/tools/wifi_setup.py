#!/usr/bin/env python3
"""First-time Wi-Fi setup of the robot over the USB cable.

Speaks Improv Wi-Fi over serial (https://www.improv-wifi.com/serial/), the
protocol the robot's firmware answers on its USB port (firmware/README.md,
"Links and Wi-Fi"). The dashboard does the same job with a screen; this
program is for the on-target checks and for a robot with no dashboard yet.

  wifi_setup.py info            what the robot says it is
  wifi_setup.py state           whether it has Wi-Fi settings
  wifi_setup.py scan            the networks it can see, strongest first
  wifi_setup.py join <name>     give it a network; asks for the passphrase
  wifi_setup.py network         whether it is online
  wifi_setup.py hostname        the robot's name on the network
  wifi_setup.py hostname <name> give it another name: letters, digits and
                                hyphens, at most 32 characters

The passphrase is asked for without showing it (Python's getpass) and is
never a command-line argument, so it stays out of the shell history. When
the input is not a terminal it is read as one line, for scripts and tests.

--port names the serial port. Without it the program looks for a Nano ESP32
on USB the way update_robot.py does. A socket:// address reaches the
simulator, whose TCP port stands for the USB port:
  wifi_setup.py --port socket://127.0.0.1:50505 scan

Exit codes: 0 done; 1 the robot answered with an error or did not answer;
3 no Nano ESP32 on USB, or the pyserial package is missing.
"""

import argparse
import getpass
import importlib.util
import pathlib
import sys
import time

IMPROV = b"IMPROV"
VERSION = 1
TYPE_STATE, TYPE_ERROR, TYPE_RPC, TYPE_RESULT = 0x01, 0x02, 0x03, 0x04
CMD_JOIN, CMD_STATE, CMD_INFO, CMD_SCAN, CMD_NETWORK = 0x01, 0x02, 0x03, 0x04, 0x07
CMD_HOSTNAME = 0x05  # "Get/Set Hostname"
STATES = {0x00: "stopped (the motor driver is enabled)",
          0x01: "awaiting authorization",
          0x02: "ready for Wi-Fi settings",
          0x03: "joining",
          0x04: "has joined its network"}
ERRORS = {0x01: "invalid RPC packet",
          0x02: "unknown RPC command",
          0x03: "unable to connect",
          0x04: "not authorized",
          0x05: "bad hostname",
          0xFF: "unknown error"}
NETWORK_ONLINE = 0x01  # NETWORK_IS_ONLINE in the reply to "get network state"

# How long to wait for an answer. 30 s is the reference client's limit for
# one command and for a scan (improv-wifi/sdk-serial-js:
# DEFAULT_RPC_TIMEOUT and SCAN_TIMEOUT). The robot itself gives up on a
# network after 30 s and then answers "unable to connect", so joining waits
# that long plus the 1 s the reference client allows a device to answer
# (its `initialize`).
RPC_TIMEOUT_S = 30.0
JOIN_TIMEOUT_S = 31.0
BAUD = 115200  # the firmware's Serial.begin(115200)

EXIT_OK, EXIT_FAILED, EXIT_NO_ROBOT = 0, 1, 3


class Failed(Exception):
    """The robot answered with an error, or did not answer in time."""


def packet(command, payload=b""):
    """One Improv RPC command packet: header, version, type, length, data,
    checksum, newline."""
    data = bytes([command, len(payload)]) + payload
    body = IMPROV + bytes([VERSION, TYPE_RPC, len(data)]) + data
    return body + bytes([sum(body) & 0xFF, 0x0A])


def strings(data):
    """The strings of an RPC result: command, total length, then each string
    with its own length byte."""
    out, i = [], 2
    while i < 2 + data[1]:
        out.append(data[i + 1:i + 1 + data[i]].decode("utf-8", "replace"))
        i += 1 + data[i]
    return out


class Robot:
    """The robot's serial port. It carries Improv packets and the JSON lines
    of the host protocol; a packet starts only at the start of a line."""

    def __init__(self, port, clock=time.monotonic):
        self.port = port
        self.clock = clock
        self.buf = b""
        self.lines = []  # the JSON lines that arrived, for the caller to show

    def send(self, command, payload=b""):
        self.port.write(packet(command, payload))

    def _take(self):
        """One (type, data) Improv packet from the buffer, or None. JSON lines
        and anything else are moved to self.lines."""
        while self.buf:
            if self.buf.startswith(IMPROV[:len(self.buf)]):
                if len(self.buf) < 9 or len(self.buf) < 11 + self.buf[8]:
                    return None  # the rest has not arrived yet
                end = 9 + self.buf[8]
                whole, self.buf = self.buf[:end + 2], self.buf[end + 2:]
                if sum(whole[:end]) & 0xFF != whole[end]:
                    raise Failed("a packet from the robot failed its checksum")
                return whole[7], bytes(whole[9:end])
            if b"\n" not in self.buf:
                return None
            line, self.buf = self.buf.split(b"\n", 1)
            if line.strip():
                self.lines.append(line.decode("utf-8", "replace").strip())
        return None

    def receive(self, deadline, what):
        """The next Improv packet. An error packet raises Failed."""
        while True:
            got = self._take()
            if got is not None:
                kind, data = got
                if kind == TYPE_ERROR and data and data[0] != 0:
                    raise Failed("the robot answered: "
                                 + ERRORS.get(data[0], f"error {data[0]:#04x}"))
                if kind != TYPE_ERROR:
                    return kind, data
                continue  # error 0 clears an earlier error
            if self.clock() > deadline:
                raise Failed(f"no answer from the robot ({what})")
            self.buf += self.port.read(256)

    def result(self, command, deadline, what):
        """The strings of the next RPC result for `command`."""
        while True:
            kind, data = self.receive(deadline, what)
            if kind == TYPE_RESULT and data and data[0] == command:
                return strings(data)

    def state(self, deadline, what):
        while True:
            kind, data = self.receive(deadline, what)
            if kind == TYPE_STATE and data:
                return data[0]


def info(robot, out):
    robot.send(CMD_INFO)
    got = robot.result(CMD_INFO, robot.clock() + RPC_TIMEOUT_S, "device information")
    for label, value in zip(("Firmware", "Version", "Board", "Name"), got):
        print(f"{label}: {value}", file=out)


def state(robot, out):
    robot.send(CMD_STATE)
    code = robot.state(robot.clock() + RPC_TIMEOUT_S, "state")
    print("State: " + STATES.get(code, f"{code:#04x}"), file=out)


def scan(robot, out):
    robot.send(CMD_SCAN)
    deadline = robot.clock() + RPC_TIMEOUT_S
    found = []
    while True:
        got = robot.result(CMD_SCAN, deadline, "scan")
        if not got:  # an empty result ends the list
            break
        found.append(got)
    if not found:
        print("The robot found no network.", file=out)
        return
    width = max(len(n[0]) for n in found)
    for name, rssi, secured in found:
        lock = "passphrase" if secured != "NO" else "open"
        print(f"{name:<{width}}  {rssi:>4} dBm  {lock}", file=out)


def join(robot, out, name, passphrase):
    ssid, word = name.encode(), passphrase.encode()
    if not 0 < len(ssid) <= 32 or len(word) > 64:
        # The firmware's limits (hal.h, kSsidMax and kPassphraseMax).
        raise Failed("a network name has 1 to 32 bytes and a passphrase at most 64")
    robot.send(CMD_JOIN, bytes([len(ssid)]) + ssid + bytes([len(word)]) + word)
    deadline = robot.clock() + JOIN_TIMEOUT_S
    print(f"Joining {name} ...", file=out)
    # State "joining", then "has joined" and an RPC result, or an error.
    robot.result(CMD_JOIN, deadline, "joining the network")
    print(f"The robot has joined {name}.", file=out)
    # The firmware reports its address in a `wifi` event on the same port.
    settle = robot.clock() + 2.0
    while robot.clock() < settle and not any('"wifi"' in l for l in robot.lines):
        robot.buf += robot.port.read(256)
        robot._take()  # pylint: disable=protected-access
    for line in robot.lines:
        if '"wifi"' in line:
            print(line, file=out)


def network(robot, out):
    robot.send(CMD_NETWORK)
    got = robot.result(CMD_NETWORK, robot.clock() + RPC_TIMEOUT_S, "network state")
    flags = int(got[0]) if got and got[0].isdigit() else 0
    print("Online." if flags & NETWORK_ONLINE else "Not online.", file=out)


def hostname(robot, out, name):
    """Reads the host name, or sets it when `name` is given. The robot
    answers both with the name it now has."""
    robot.send(CMD_HOSTNAME, (name or "").encode())
    got = robot.result(CMD_HOSTNAME, robot.clock() + RPC_TIMEOUT_S, "host name")
    print(f"Host name: {got[0]} (address {got[0]}.local)", file=out)


def ask_passphrase(stdin=sys.stdin):
    if stdin.isatty():
        return getpass.getpass("Passphrase (empty for an open network): ")
    return stdin.readline().rstrip("\r\n")


def find_port():
    """The serial port of a Nano ESP32 on USB, found as update_robot.py finds
    it, or None."""
    tool = pathlib.Path(__file__).resolve().parent / "update_robot.py"
    spec = importlib.util.spec_from_file_location("update_robot", tool)
    update_robot = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(update_robot)
    return update_robot.usb_port()


def open_port(address):
    import serial  # pylint: disable=import-outside-toplevel
    return serial.serial_for_url(address, baudrate=BAUD, timeout=0.05)


def run(args, out=sys.stdout, err=sys.stderr, opener=open_port, finder=find_port,
        ask=ask_passphrase):
    address = args.port or finder()
    if address is None:
        print("No Arduino Nano ESP32 found on USB. Plug it in, or name the "
              "port with --port.", file=err)
        return EXIT_NO_ROBOT
    try:
        port = opener(address)
    except ImportError:
        print("The pyserial package is missing: "
              "pip install -r firmware/tools/requirements.txt", file=err)
        return EXIT_NO_ROBOT
    except OSError as error:
        print(f"Cannot open {address}: {error}", file=err)
        return EXIT_FAILED
    robot = Robot(port)
    try:
        if args.command == "info":
            info(robot, out)
        elif args.command == "state":
            state(robot, out)
        elif args.command == "scan":
            scan(robot, out)
        elif args.command == "network":
            network(robot, out)
        elif args.command == "hostname":
            hostname(robot, out, args.name)
        else:
            join(robot, out, args.name, ask())
    except Failed as error:
        print(str(error), file=err)
        return EXIT_FAILED
    finally:
        port.close()
    return EXIT_OK


def parse(argv):
    parser = argparse.ArgumentParser(
        description="First-time Wi-Fi setup of the robot over USB (Improv Wi-Fi).")
    parser.add_argument("--port", help="serial port, or socket://host:port "
                        "for the simulator")
    commands = parser.add_subparsers(dest="command", required=True)
    for name in ("info", "state", "scan", "network"):
        commands.add_parser(name)
    commands.add_parser("join").add_argument("name", help="network name (SSID)")
    commands.add_parser("hostname").add_argument(
        "name", nargs="?", help="a new host name; leave out to read it")
    return parser.parse_args(argv)


if __name__ == "__main__":
    sys.exit(run(parse(sys.argv[1:])))
