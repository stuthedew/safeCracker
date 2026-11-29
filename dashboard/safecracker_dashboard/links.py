"""Links to the robot: TCP (Wi-Fi or the simulator) and USB serial.

Every link gives whole lines (bytes, newline removed) and takes encoded
lines. A link that closes returns None from readline(). The robot's USB port
also carries Improv Wi-Fi packets between the lines (firmware/README.md,
"Links and Wi-Fi"); a link puts those in its `improv` queue, never among the
lines, so they reach neither wire.jsonl nor the console.
"""
from __future__ import annotations

import asyncio
import atexit
import contextlib
import os
import socket
import subprocess
import threading
from collections import deque
from pathlib import Path

PORT = 50505  # firmware/README.md, "Links and Wi-Fi"
HOST = "safecracker.local"
IMPROV = b"IMPROV"  # the start of every Improv packet (https://www.improv-wifi.com/serial/)
MAX_LINE = 1 << 20  # longer than any line the robot sends; the old StreamReader limit
NANO_ESP32 = (0x2341, 0x0070)  # USB ids, as firmware/tools/update_robot.py has them (boards.txt, nano_nora)


class Framer:
    """Cuts what a link receives into JSON lines and Improv packets.

    A packet starts only at the start of a line, and its binary bytes may
    hold a newline, so a packet is cut by its length byte: "IMPROV", version,
    type, length, data, checksum, newline, as firmware/tools/wifi_setup.py
    reads it. feed() returns lines as bytes (newline and carriage return
    removed, empty lines left out) and packets as (type, data), in the order
    they arrived. A packet whose checksum fails is dropped and counted.
    """

    def __init__(self) -> None:
        self._buf = b""
        self.bad = 0

    def feed(self, data: bytes) -> list[bytes | tuple[int, bytes]]:
        buf = self._buf + data if self._buf else data
        out: list[bytes | tuple[int, bytes]] = []
        i, n = 0, len(buf)
        while i < n:
            if buf.startswith(IMPROV[:n - i], i):
                if n - i < 9:
                    break  # the rest of the header has not arrived
                end = i + 9 + buf[i + 8]
                if n < end + 2:
                    break
                if sum(buf[i:end]) & 0xFF == buf[end]:
                    out.append((buf[i + 7], bytes(buf[i + 9:end])))
                else:
                    self.bad += 1
                i = end + 2
                continue
            j = buf.find(b"\n", i)
            if j < 0:
                break
            line = buf[i:j].rstrip(b"\r")
            if line:
                out.append(line)
            i = j + 1
        self._buf = buf[i:]
        if len(self._buf) > MAX_LINE:  # no newline in a megabyte: not a line
            self._buf = b""
            self.bad += 1
        return out


class Link:
    name = "link"
    # Simulated seconds per real second. The simulator's --speed runs the
    # robot's clock faster, so its 0.5 s heartbeat timeout is shorter.
    time_scale = 1
    # The robot answers Improv on its USB port, and the simulator's TCP port
    # stands for that port. The robot's own TCP port does not: Improv bytes
    # sent there would cross the network for nothing.
    improv_here = False

    def __init__(self) -> None:
        self.improv: asyncio.Queue[tuple[int, bytes]] = asyncio.Queue()

    async def open(self) -> None:
        raise NotImplementedError

    async def readline(self) -> bytes | None:
        raise NotImplementedError

    async def write(self, data: bytes) -> None:
        raise NotImplementedError

    async def close(self) -> None:
        raise NotImplementedError

    async def shutdown(self) -> None:
        """The dashboard is closing: end anything the link started."""


class TcpLink(Link):
    """The robot over Wi-Fi, or the simulator, on TCP port 50505."""

    def __init__(self, host: str = HOST, port: int = PORT, connect_timeout: float = 5.0):
        super().__init__()
        self.host, self.port, self.connect_timeout = host, port, connect_timeout
        self.name = f"tcp://{host}:{port}"
        self._r: asyncio.StreamReader | None = None
        self._w: asyncio.StreamWriter | None = None
        self._framer = Framer()
        self._lines: deque[bytes] = deque()

    async def open(self) -> None:
        self._r, self._w = await asyncio.wait_for(
            asyncio.open_connection(self.host, self.port, limit=1 << 20), self.connect_timeout)
        sock = self._w.get_extra_info("socket")
        if sock is not None:  # small lines, sent at once (Nagle off)
            sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)

    async def readline(self) -> bytes | None:
        assert self._r is not None
        while not self._lines:
            try:
                data = await self._r.read(1 << 16)
            except (ConnectionError, OSError):
                return None
            if not data:
                return None
            for item in self._framer.feed(data):
                if isinstance(item, bytes):
                    self._lines.append(item)
                else:
                    self.improv.put_nowait(item)
        return self._lines.popleft()

    async def write(self, data: bytes) -> None:
        assert self._w is not None
        self._w.write(data)
        await self._w.drain()

    async def close(self) -> None:
        if self._w is not None:
            self._w.close()
            with contextlib.suppress(Exception):
                await self._w.wait_closed()
            self._w = None


class SerialLink(Link):
    """The robot on USB: the Nano ESP32's native USB serial port.

    DTR is set and RTS cleared at open: the Arduino core's USB CDC writes only
    while DTR is set, and 1200 baud would start the board's bootloader, so the
    port is never opened at 1200 (dashboard design, "Link").
    """

    BAUD = 115200
    improv_here = True

    def __init__(self, port: str):
        super().__init__()
        self.port = port
        self.name = f"serial:{port}"
        self._ser = None
        self._queue: asyncio.Queue[bytes | None] = asyncio.Queue()
        self._thread: threading.Thread | None = None
        self._stop = threading.Event()
        self._lock = asyncio.Lock()

    async def open(self) -> None:
        import serial  # pyserial

        ser = serial.serial_for_url(self.port, baudrate=self.BAUD, timeout=0.05, do_not_open=True)
        ser.dtr = True
        ser.rts = False
        await asyncio.to_thread(ser.open)
        self._ser = ser
        loop = asyncio.get_running_loop()
        self._thread = threading.Thread(target=self._reader, args=(loop,), daemon=True)
        self._thread.start()

    def _reader(self, loop: asyncio.AbstractEventLoop) -> None:
        framer = Framer()
        try:
            while not self._stop.is_set():
                data = self._ser.read(4096)
                if not data:
                    continue
                for item in framer.feed(data):
                    q = self._queue if isinstance(item, bytes) else self.improv
                    loop.call_soon_threadsafe(q.put_nowait, item)
        except Exception:  # the port went away: the link is closed
            pass
        loop.call_soon_threadsafe(self._queue.put_nowait, None)

    async def readline(self) -> bytes | None:
        return await self._queue.get()

    async def write(self, data: bytes) -> None:
        async with self._lock:
            await asyncio.to_thread(self._ser.write, data)

    async def close(self) -> None:
        self._stop.set()
        if self._ser is not None:
            with contextlib.suppress(Exception):
                await asyncio.to_thread(self._ser.close)
            self._ser = None


def free_port() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def find_simulator() -> Path | None:
    """The simulator built by firmware/tools/check.sh, if there is one."""
    env = os.environ.get("SAFECRACKER_SIMULATOR")
    if env:
        return Path(env)
    here = Path(__file__).resolve()
    for parent in here.parents:
        p = parent / "firmware" / "host" / "build" / "safecracker_simulator"
        if p.exists():
            return p
    return None


_SIM_PROCS: set[subprocess.Popen] = set()


@atexit.register
def _kill_simulators() -> None:
    """A simulator outlives a dashboard or test that ends without closing its
    link (a crash, a failed assert); end any left at exit."""
    for proc in list(_SIM_PROCS):
        proc.kill()


class Simulator:
    """One firmware simulator process, kept running across links.

    A `restart` command, or a dropped link, closes the TCP connection but not
    the program: the simulator restarts its firmware inside it and keeps the
    settings, the dial position and the Stop button (firmware/README.md,
    `restart`). The next link connects to the same process. `args` are the
    simulator's own options, for example ["--wheel-pack"].
    """

    def __init__(self, path: Path | str | None = None, speed: int = 1, args: list[str] | None = None):
        sim = Path(path) if path else find_simulator()
        if sim is None or not Path(sim).exists():
            raise FileNotFoundError(
                "No simulator: build it with firmware/tools/check.sh, or name it with --sim PATH")
        self.path, self.speed, self.args = Path(sim), speed, list(args or [])
        self.port = free_port()
        self.name = f"simulator (speed {speed}{', ' + ' '.join(self.args) if self.args else ''})"
        self._proc: subprocess.Popen | None = None

    def ensure_running(self) -> subprocess.Popen:
        if self._proc is None or self._proc.poll() is not None:
            cmd = [str(self.path), "--port", str(self.port), "--preset", "--speed", str(self.speed), *self.args]
            self._proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            _SIM_PROCS.add(self._proc)
        return self._proc

    async def stop(self) -> None:
        if self._proc is not None:
            self._proc.kill()
            await asyncio.to_thread(self._proc.wait)
            _SIM_PROCS.discard(self._proc)
            self._proc = None


class SimLink(TcpLink):
    """A TCP link to a Simulator, starting it first if it is not running.
    The simulator's TCP port stands for the robot's USB port, so it answers
    Improv too (firmware/README.md, "Simulator")."""

    improv_here = True

    def __init__(self, sim: Simulator):
        super().__init__("127.0.0.1", sim.port)
        self.sim = sim
        self.time_scale = sim.speed
        self.name = sim.name

    async def open(self) -> None:
        proc = self.sim.ensure_running()
        deadline = asyncio.get_running_loop().time() + 5
        while True:
            try:
                await super().open()
                return
            except OSError:
                if proc.poll() is not None or asyncio.get_running_loop().time() > deadline:
                    raise
                await asyncio.sleep(0.05)

    async def shutdown(self) -> None:
        await self.sim.stop()


class WifiTarget:
    """Makes the TCP link to the robot over Wi-Fi. A robot found by its
    .local name is followed when it reports another host name in its `wifi`
    event (a rename over USB, or an mDNS conflict such as safecracker-2), so
    the next connection uses the new name; an address typed as a number is
    kept (firmware/README.md, "Links and Wi-Fi")."""

    def __init__(self, host: str = HOST, port: int = PORT):
        self.host, self.port = host, port

    def __call__(self) -> TcpLink:
        return TcpLink(self.host, self.port)

    def follow(self, host_name: str) -> None:
        if self.host.endswith(".local") and host_name:
            self.host = f"{host_name}.local"


def serial_ports() -> list[tuple[str, str]]:
    """USB serial ports as (device, description); a Nano ESP32 first."""
    try:
        from serial.tools import list_ports
    except ImportError:
        return []
    found = list_ports.comports()
    nano = {p.device for p in found if (p.vid, p.pid) == NANO_ESP32}
    ports = [(p.device, ("Arduino Nano ESP32" if p.device in nano else p.description or p.device))
             for p in found]
    return sorted(ports, key=lambda p: (p[0] not in nano, p[0]))


def nano_ports() -> list[str]:
    """The serial ports of the Nano ESP32s on USB."""
    return [dev for dev, desc in serial_ports() if desc == "Arduino Nano ESP32"]
