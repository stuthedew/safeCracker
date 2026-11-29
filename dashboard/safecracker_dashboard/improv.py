"""Wi-Fi setup over USB: the robot's network and host name, with Improv Wi-Fi.

The robot answers Improv Wi-Fi over serial (https://www.improv-wifi.com/serial/)
on its USB port, between the JSON lines of the host protocol, and the
simulator's TCP port stands for that port (firmware/README.md, "Links and
Wi-Fi"). This is the dashboard's client: the packets, limits and waits of
firmware/tools/wifi_setup.py, the command-line client.

The passphrase goes from the Wi-Fi dialog into one packet that is written
straight to the USB link. It never passes through Robot.send, so it is not in
wire.jsonl, the console or a note, and the robot never sends it back. The
OWASP Logging Cheat Sheet lists "Authentication passwords" among the data that
"should usually not be recorded directly in the logs"; the firmware keeps it
out of its own logs too (design F19). Nothing here keeps a copy.
"""
from __future__ import annotations

import asyncio
import contextlib
import re
import time
from collections.abc import AsyncIterator, Awaitable, Callable
from dataclasses import dataclass

from . import links

VERSION = 1
TYPE_STATE, TYPE_ERROR, TYPE_RPC, TYPE_RESULT = 0x01, 0x02, 0x03, 0x04
CMD_JOIN, CMD_STATE, CMD_INFO, CMD_SCAN, CMD_HOSTNAME, CMD_NETWORK = 0x01, 0x02, 0x03, 0x04, 0x05, 0x07
# Improv states: Stopped is "Provisioning is unavailable", which the robot
# reports while its motor driver is enabled (firmware design, "Wi-Fi settings
# while the motor driver is enabled").
STATE_STOPPED, STATE_READY, STATE_JOINING, STATE_JOINED = 0x00, 0x02, 0x03, 0x04
ERROR_UNABLE_TO_CONNECT, ERROR_BAD_HOSTNAME, ERROR_UNKNOWN = 0x03, 0x05, 0xFF
ERRORS = {0x01: "invalid RPC packet", 0x02: "unknown RPC command", 0x03: "unable to connect",
          0x04: "not authorized", 0x05: "bad hostname", 0xFF: "unknown error"}
NETWORK_ONLINE = 0x01  # in the reply to "get network state"

# The reference client's waits, as wifi_setup.py has them: 30 s for a command
# and for a scan (improv-wifi/sdk-serial-js, DEFAULT_RPC_TIMEOUT and
# SCAN_TIMEOUT); a join waits for the robot's own 30 s limit plus 1 s.
RPC_TIMEOUT_S = 30.0
JOIN_TIMEOUT_S = 31.0
# The firmware's limits (hal.h, kSsidMax and kPassphraseMax; host_name.h).
SSID_MAX = 32
PASSPHRASE_MAX = 64
HOST_MAX = 32
HOST_RE = re.compile(r"[A-Za-z0-9-]+")


class ImprovError(Exception):
    """The robot answered with an Improv error, or did not answer: code None."""

    def __init__(self, code: int | None, what: str):
        self.code = code
        text = (f"no answer from the robot ({what})" if code is None
                else f"{what}: {ERRORS.get(code, f'error {code:#04x}')}")
        super().__init__(text)


@dataclass
class Network:
    name: str
    rssi: int  # dBm
    secured: bool


def packet(command: int, payload: bytes = b"") -> bytes:
    """One Improv RPC packet: header, version, type, length, data, checksum,
    newline (wifi_setup.py, packet)."""
    data = bytes([command, len(payload)]) + payload
    body = links.IMPROV + bytes([VERSION, TYPE_RPC, len(data)]) + data
    return body + bytes([sum(body) & 0xFF, 0x0A])


def strings(data: bytes) -> list[str]:
    """The strings of an RPC result: command, total length, then each string
    with its own length byte."""
    out, i = [], 2
    while i < 2 + data[1] and i < len(data):
        out.append(data[i + 1:i + 1 + data[i]].decode("utf-8", "replace"))
        i += 1 + data[i]
    return out


def host_name_problem(name: str) -> str | None:
    """Why the robot would refuse this host name, in the words of the
    mock-up's host name dialog (v43), or None: letters, digits and hyphens,
    1 to 32 characters, no hyphen at either end (RFC 1123, RFC 952)."""
    if not name:
        return "Enter a host name."
    if len(name) > HOST_MAX:
        return "A host name can be at most 32 characters."
    if not HOST_RE.fullmatch(name):
        return "A host name can hold only letters, digits and hyphens."
    if name.startswith("-") or name.endswith("-"):
        return "A host name can't start or end with a hyphen."
    return None


def join_problem(ssid: str, passphrase: str) -> str | None:
    """Why the robot would refuse this network name and passphrase, or None."""
    if not ssid:
        return "Enter the network name."
    if len(ssid.encode()) > SSID_MAX:
        return "A network name can be at most 32 bytes long."
    if len(passphrase.encode()) > PASSPHRASE_MAX:
        return "A password can be at most 64 characters long."
    return None


class Improv:
    """Improv commands on one channel: a function that writes bytes, and the
    queue of (type, data) packets that the link reads (links.Framer)."""

    def __init__(self, write: Callable[[bytes], Awaitable[None]], packets: asyncio.Queue,
                 clock: Callable[[], float] = time.monotonic, time_scale: float = 1):
        self._write, self._packets, self._clock = write, packets, clock
        self._scale = time_scale  # the simulator's speed: its waits pass faster

    def _flush(self) -> None:
        """Drops packets left from an earlier command, so that a late answer
        is not taken for the answer to this one."""
        while not self._packets.empty():
            self._packets.get_nowait()

    async def _send(self, command: int, payload: bytes = b"") -> None:
        self._flush()
        await self._write(packet(command, payload))

    def _deadline(self, seconds: float) -> float:
        return self._clock() + seconds / self._scale

    async def _receive(self, deadline: float, what: str) -> tuple[int, bytes]:
        """The next packet. An error raises ImprovError; error 0 clears an
        earlier one ("the device should sent an update to the client to set
        the error state to 0", Improv via Serial) and is passed over."""
        while True:
            left = deadline - self._clock()
            if left <= 0:
                raise ImprovError(None, what)
            try:
                kind, data = await asyncio.wait_for(self._packets.get(), left)
            except asyncio.TimeoutError:
                raise ImprovError(None, what) from None
            if kind == TYPE_ERROR:
                if data and data[0] != 0:
                    raise ImprovError(data[0], what)
                continue
            return kind, data

    async def _result(self, command: int, deadline: float, what: str) -> list[str]:
        while True:
            kind, data = await self._receive(deadline, what)
            if kind == TYPE_RESULT and len(data) >= 2 and data[0] == command:
                return strings(data)

    async def state(self) -> int:
        """STATE_STOPPED while the motor driver is enabled, STATE_READY with
        no Wi-Fi settings, STATE_JOINED with settings stored."""
        await self._send(CMD_STATE)
        deadline = self._deadline(RPC_TIMEOUT_S)
        while True:
            kind, data = await self._receive(deadline, "state")
            if kind == TYPE_STATE and data:
                return data[0]

    async def info(self) -> list[str]:
        """Firmware name, version, board and host name."""
        await self._send(CMD_INFO)
        return await self._result(CMD_INFO, self._deadline(RPC_TIMEOUT_S), "device information")

    async def scan(self) -> list[Network]:
        """The networks the robot sees, strongest first, each name once. A
        robot whose motor driver is enabled answers with an empty list."""
        await self._send(CMD_SCAN)
        deadline = self._deadline(RPC_TIMEOUT_S)
        found = []
        while True:
            got = await self._result(CMD_SCAN, deadline, "scan")
            if not got:  # an empty result ends the list
                return found
            if len(got) >= 3:
                try:
                    rssi = int(got[1])
                except ValueError:
                    rssi = 0
                found.append(Network(got[0], rssi, got[2] != "NO"))

    async def join(self, ssid: str, passphrase: str) -> None:
        """Gives the robot a network. Returns once it has joined and saved
        the settings; raises ImprovError(ERROR_UNABLE_TO_CONNECT) when it
        could not join, and the robot then goes back to its old network."""
        problem = join_problem(ssid, passphrase)
        if problem:
            raise ValueError(problem)
        name, word = ssid.encode(), passphrase.encode()
        await self._send(CMD_JOIN, bytes([len(name)]) + name + bytes([len(word)]) + word)
        await self._result(CMD_JOIN, self._deadline(JOIN_TIMEOUT_S), "joining the network")

    async def hostname(self, name: str | None = None) -> str:
        """The robot's host name; with `name`, sets it first. The robot
        answers with the name it now has."""
        if name is not None:
            problem = host_name_problem(name)
            if problem:
                raise ValueError(problem)
        await self._send(CMD_HOSTNAME, (name or "").encode())
        got = await self._result(CMD_HOSTNAME, self._deadline(RPC_TIMEOUT_S), "host name")
        return got[0] if got else ""

    async def online(self) -> bool:
        await self._send(CMD_NETWORK)
        got = await self._result(CMD_NETWORK, self._deadline(RPC_TIMEOUT_S), "network state")
        return bool(got and got[0].isdigit() and int(got[0]) & NETWORK_ONLINE)


async def _drain(link: links.Link) -> None:
    """Reads and drops the JSON lines on a USB port opened for Improv alone:
    while another link is in command, the robot sends nothing else there."""
    while await link.readline() is not None:
        pass


class WifiSetup:
    """Where the dashboard finds the robot's USB port for Improv.

    - The dashboard's own link, when it is the USB port (or the simulator,
      whose port stands for it) and connected.
    - Otherwise a Nano ESP32 on this computer's USB, opened for the length
      of one dialog step: the dashboard may talk to the robot over Wi-Fi, or
      not at all yet (first set-up). The robot obeys only the link that sent
      the latest `hello`, and Improv sends none, so the Wi-Fi link stays in
      command.
    - Never the robot's own TCP port, which has no Improv.
    """

    def __init__(self, robot, find_ports: Callable[[], list[str]] = links.nano_ports):
        self.robot = robot
        self._find_ports = find_ports
        self._lock = asyncio.Lock()
        self.usb_port: str | None = None  # a Nano ESP32 found on USB at the last look
        self.looking = False
        self.looked_t = float("-inf")  # time.monotonic() of the last look

    def on_link(self) -> bool:
        link = self.robot.link
        return bool(link is not None and link.improv_here and self.robot.connected)

    def own_link_is_usb(self) -> bool:
        """The dashboard's link is the USB port (or the simulator): no other
        port is opened, even while that link is down."""
        link = self.robot.link
        return link is not None and link.improv_here

    def reachable(self) -> bool:
        return self.on_link() or (not self.own_link_is_usb() and self.usb_port is not None)

    async def look(self) -> None:
        """Looks for a Nano ESP32 on USB (listing ports reads the operating
        system's device list, so it runs off the event loop)."""
        self.looking = True
        try:
            if self.own_link_is_usb():
                self.usb_port = None
            else:
                ports = await asyncio.to_thread(self._find_ports)
                self.usb_port = ports[0] if ports else None
        finally:
            self.looking = False
            self.looked_t = time.monotonic()

    @contextlib.asynccontextmanager
    async def channel(self) -> AsyncIterator[Improv | None]:
        """An Improv client for one step, or None when no USB port reaches
        the robot. One step at a time."""
        async with self._lock:
            if self.on_link():
                link = self.robot.link
                yield Improv(link.write, link.improv, time_scale=link.time_scale)
                return
            if self.own_link_is_usb():
                yield None  # its own USB link is down: that port is the robot's
                return
            await self.look()
            if self.usb_port is None:
                yield None
                return
            port = links.SerialLink(self.usb_port)
            try:
                await port.open()
            except Exception as e:  # noqa: BLE001 - the port is busy or went away
                self.robot._note("wifi_setup_usb", error=e.__class__.__name__)
                yield None
                return
            drain = asyncio.create_task(_drain(port))
            try:
                yield Improv(port.write, port.improv)
            finally:
                drain.cancel()
                with contextlib.suppress(asyncio.CancelledError, Exception):
                    await drain
                await port.close()
