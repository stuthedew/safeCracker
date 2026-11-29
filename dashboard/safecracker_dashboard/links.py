"""Links to the robot: TCP (Wi-Fi or the simulator) and USB serial.

Every link gives whole lines (bytes, newline removed) and takes encoded
lines. A link that closes returns None from readline().
"""
from __future__ import annotations

import asyncio
import atexit
import contextlib
import os
import socket
import subprocess
import threading
from pathlib import Path

PORT = 50505  # firmware/README.md, "Links and Wi-Fi"
HOST = "safecracker.local"


class Link:
    name = "link"
    # Simulated seconds per real second. The simulator's --speed runs the
    # robot's clock faster, so its 0.5 s heartbeat timeout is shorter.
    time_scale = 1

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
        self.host, self.port, self.connect_timeout = host, port, connect_timeout
        self.name = f"tcp://{host}:{port}"
        self._r: asyncio.StreamReader | None = None
        self._w: asyncio.StreamWriter | None = None

    async def open(self) -> None:
        self._r, self._w = await asyncio.wait_for(
            asyncio.open_connection(self.host, self.port, limit=1 << 20), self.connect_timeout)
        sock = self._w.get_extra_info("socket")
        if sock is not None:  # small lines, sent at once (Nagle off)
            sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)

    async def readline(self) -> bytes | None:
        assert self._r is not None
        try:
            line = await self._r.readline()
        except (ConnectionError, asyncio.IncompleteReadError, ValueError):
            return None
        if not line:
            return None
        return line.rstrip(b"\r\n")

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

    def __init__(self, port: str):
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
        buf = b""
        try:
            while not self._stop.is_set():
                data = self._ser.read(4096)
                if not data:
                    continue
                buf += data
                while b"\n" in buf:
                    line, buf = buf.split(b"\n", 1)
                    loop.call_soon_threadsafe(self._queue.put_nowait, line.rstrip(b"\r"))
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
    """A TCP link to a Simulator, starting it first if it is not running."""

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


def serial_ports() -> list[tuple[str, str]]:
    """USB serial ports as (device, description); a Nano ESP32 first."""
    try:
        from serial.tools import list_ports
    except ImportError:
        return []
    found = list_ports.comports()
    # The Nano ESP32's USB ids, as firmware/tools/update_robot.py has them
    # (boards.txt, nano_nora): it sorts first.
    nano = {p.device for p in found if (p.vid, p.pid) == (0x2341, 0x0070)}
    ports = [(p.device, ("Arduino Nano ESP32" if p.device in nano else p.description or p.device))
             for p in found]
    return sorted(ports, key=lambda p: (p[0] not in nano, p[0]))
