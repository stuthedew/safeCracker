"""Starts the dashboard.

    python -m safecracker_dashboard --sim              the firmware simulator
    python -m safecracker_dashboard --serial PORT      the robot on USB
    python -m safecracker_dashboard --host HOST        the robot on Wi-Fi (default safecracker.local)

The page opens at http://127.0.0.1:8080. It listens on this computer only: the
dashboard has no sign-in, so anyone who could reach it could drive the robot.
--bind 0.0.0.0 opens it to the home network, for a phone.
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

from . import links, vendor


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser(prog="python -m safecracker_dashboard",
                                description="safeCracker dashboard")
    src = p.add_mutually_exclusive_group()
    src.add_argument("--sim", nargs="?", const="", metavar="PATH",
                     help="start the firmware simulator (built by firmware/tools/check.sh) and use it")
    src.add_argument("--serial", metavar="PORT", help="the robot on this USB serial port")
    src.add_argument("--host", metavar="HOST", help="the robot on Wi-Fi (default safecracker.local)")
    p.add_argument("--port", type=int, default=links.PORT, help="robot TCP port (default 50505)")
    p.add_argument("--sim-speed", type=int, default=1, help="simulated seconds per real second, 1 to 100")
    p.add_argument("--sim-args", default="", help='simulator options, e.g. "--wheel-pack"')
    p.add_argument("--runs", default="~/safecracker-runs", help="folder for run folders")
    p.add_argument("--bind", default="127.0.0.1", help="address the page listens on (default this computer only)")
    p.add_argument("--ui-port", type=int, default=8080, help="port of the page (default 8080)")
    p.add_argument("--no-browser", action="store_true", help="do not open a browser")
    p.add_argument("--list-ports", action="store_true", help="list USB serial ports and stop")
    a = p.parse_args(argv)

    if a.list_ports:
        for dev, desc in links.serial_ports():
            print(f"{dev}\t{desc}")
        return 0
    if a.sim is not None:
        sim_path = a.sim or None
        sim_args = a.sim_args.split()
        links.SimLink(sim_path, a.sim_speed, sim_args)  # fails here, before the page starts, if missing

        def make_link():
            return links.SimLink(sim_path, a.sim_speed, sim_args)
    elif a.serial:
        def make_link():
            return links.SerialLink(a.serial)
    else:
        host = a.host or links.HOST

        def make_link():
            return links.TcpLink(host, a.port)

    if not vendor.ready():
        vendor.fetch()
    from .session import Session
    from .ui import app

    session = Session(make_link, Path(a.runs))
    print(f"Recording to {session.recorder.folder}")
    if a.bind not in ("127.0.0.1", "localhost", "::1"):
        print(f"The page listens on {a.bind}: anyone on that network can drive the robot (no sign-in).")
    app.run(session, a.bind, a.ui_port, not a.no_browser)
    return 0


if __name__ in ("__main__", "__mp_main__"):
    sys.exit(main())
