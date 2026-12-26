"""Wi-Fi setup over USB without a robot: Improv framing, packets, checks, and
which port the dashboard may use."""
from __future__ import annotations

import asyncio
import importlib.util
from pathlib import Path

import pytest

from safecracker_dashboard import improv, links
from safecracker_dashboard.robot import LinkSession, LinkStep, Robot

ROOT = Path(__file__).resolve().parents[2]


def result(command: int, *texts: str) -> bytes:
    """An Improv RPC result packet as the robot sends it (improv_serial.cpp,
    sendResponse): strings, each with its length byte."""
    body = b"".join(bytes([len(t)]) + t.encode() for t in texts)
    data = bytes([command, len(body)]) + body
    head = links.IMPROV + bytes([1, improv.TYPE_RESULT, len(data)]) + data
    return head + bytes([sum(head) & 0xFF, 0x0A])


def test_framer_keeps_packets_out_of_the_lines():
    # A network name whose length byte is 10, the newline byte: a packet is
    # cut by its length, not at a newline.
    pkt = result(improv.CMD_SCAN, "Net\n", "-48", "YES")
    stream = b'{"t":"pong","n":1}\r\n' + pkt + b'{"t":"evt","code":"wifi"}\n\n'
    whole = links.Framer().feed(stream)
    assert whole == [b'{"t":"pong","n":1}', (improv.TYPE_RESULT, pkt[9:-2]), b'{"t":"evt","code":"wifi"}']
    assert improv.strings(whole[1][1]) == ["Net\n", "-48", "YES"]
    # The same bytes one at a time give the same items.
    f, items = links.Framer(), []
    for b in stream:
        items += f.feed(bytes([b]))
    assert items == whole


def test_framer_drops_a_packet_that_fails_its_checksum():
    pkt = bytearray(result(improv.CMD_INFO, "safeCracker"))
    pkt[-2] ^= 0xFF
    f = links.Framer()
    assert f.feed(bytes(pkt) + b'{"t":"pong"}\n') == [b'{"t":"pong"}']
    assert f.bad == 1


def test_a_line_that_starts_like_a_packet_but_is_not_one_stays_a_line():
    assert links.Framer().feed(b"IMPORT\n") == [b"IMPORT"]


def test_a_join_packet_holds_the_name_and_passphrase_as_wifi_setup_py_sends_them():
    async def main():
        sent, q = [], asyncio.Queue()

        async def write(data):
            sent.append(data)
            q.put_nowait((improv.TYPE_STATE, bytes([improv.STATE_JOINING])))
            q.put_nowait((improv.TYPE_RESULT, bytes([improv.CMD_JOIN, 0])))
        await improv.Improv(write, q).join("SimNet", "pass")
        return sent

    (pkt,) = asyncio.run(main())
    spec = importlib.util.spec_from_file_location("wifi_setup", ROOT / "firmware" / "tools" / "wifi_setup.py")
    wifi_setup = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(wifi_setup)
    assert pkt == wifi_setup.packet(wifi_setup.CMD_JOIN, b"\x06SimNet\x04pass")


def test_an_error_answer_raises_and_error_zero_is_passed_over():
    async def main():
        q = asyncio.Queue()

        async def write(_data):
            q.put_nowait((improv.TYPE_ERROR, b"\x00"))
            q.put_nowait((improv.TYPE_ERROR, bytes([improv.ERROR_BAD_HOSTNAME])))
        with pytest.raises(improv.ImprovError) as e:
            await improv.Improv(write, q).hostname("ok-name")
        return e.value

    err = asyncio.run(main())
    assert err.code == improv.ERROR_BAD_HOSTNAME and "bad hostname" in str(err)


def test_host_name_checks_use_the_robots_rules():
    p = improv.host_name_problem
    assert p("safecracker") is None and p("bench-2") is None and p("a" * 32) is None
    assert p("") == "Enter a host name."
    assert p("a" * 33) == "A host name can be at most 32 characters."
    assert p("my robot") == "A host name can hold only letters, digits and hyphens."
    assert p("-robot") == p("robot-") == "A host name can't start or end with a hyphen."


def test_join_checks_use_the_robots_limits():
    p = improv.join_problem
    assert p("SimNet", "") is None and p("n" * 32, "p" * 64) is None
    assert p("", "x") == "Enter the network name."
    assert p("n" * 33, "") and p("SimNet", "p" * 65)


class _Wifi(links.TcpLink):
    """The robot's own TCP port: no Improv there."""


def test_improv_never_goes_over_the_robots_wifi_link():
    """The robot's TCP port has no Improv, and bytes sent there would carry
    the password across the network; with no Nano ESP32 on USB there is no
    channel at all."""
    async def main():
        r = Robot(lambda: None)
        r.wifi_setup._find_ports = list
        r.link, r.session = _Wifi("192.0.2.1"), LinkSession(LinkStep.UP)
        async with r.wifi_setup.channel() as imp:
            return imp

    assert asyncio.run(main()) is None


def test_with_wifi_in_command_the_usb_port_is_opened_for_improv_alone():
    """pyserial's loop:// port stands for the Nano ESP32 on USB."""
    async def main():
        r = Robot(lambda: None)
        r.wifi_setup._find_ports = lambda: ["loop://"]
        r.link, r.session = _Wifi("192.0.2.1"), LinkSession(LinkStep.UP)
        async with r.wifi_setup.channel() as imp:
            assert imp is not None
            await imp._write(improv.packet(improv.CMD_INFO))
            # loop:// sends the packet back: it arrives as a packet, not a line.
            kind, data = await asyncio.wait_for(imp._packets.get(), 2)
        return kind, data, r.wifi_setup.usb_port

    kind, data, port = asyncio.run(main())
    assert (kind, data, port) == (improv.TYPE_RPC, bytes([improv.CMD_INFO, 0]), "loop://")


def test_a_renamed_robot_is_found_under_its_new_name():
    target = links.WifiTarget()
    r = Robot(target)
    r._handle({"t": "evt", "code": "wifi", "s": 1, "online": True, "ip": "192.0.2.7", "host": "safecracker-2",
               "port": 50505})
    assert target().host == "safecracker-2.local"
    typed = links.WifiTarget("192.0.2.7")
    typed.follow("bench")
    assert typed.host == "192.0.2.7"  # an address typed as a number is kept
