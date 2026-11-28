from __future__ import annotations

import pytest

from safecracker_dashboard import protocol, tmc2209


def test_encode_is_one_compact_line():
    assert protocol.encode({"t": "ping", "n": 7}) == b'{"t":"ping","n":7}\n'


def test_a_line_over_256_bytes_is_refused():
    with pytest.raises(protocol.LineTooLong):
        protocol.encode({"t": "cmd", "id": 1, "op": "set", "k": "x" * 300, "v": 1})


@pytest.mark.parametrize("raw", [b"", b"garbage", b"[1,2]", b'{"no_t":1}', b"{bad json", b"IMPROV\x01"])
def test_decode_drops_what_is_not_a_message(raw):
    assert protocol.decode(raw) is None


def test_decode_and_kind():
    m = protocol.decode(b'{"t":"evt","code":"state","name":"Idle","sv":4,"mode":"Production","s":1}\r\n')
    assert m["name"] == "Idle" and protocol.kind(m) == "evt:state"


def test_refusal_words():
    assert protocol.why_text("not_set:feed_mnps") == "not set: feed_mnps"
    assert protocol.why_text("conflict:sc_tbl=0") == "conflicts with sc_tbl=0"
    assert protocol.why_text("wrong_state") == "not accepted in this state"
    assert protocol.why_text("something_new") == "something_new"


@pytest.mark.parametrize("msg", [
    {"t": "hello", "proto": 1},
    {"t": "ping", "n": 3},
    {"t": "resend", "from": 800},
    {"t": "cmd", "id": 1, "op": "stop"},
    {"t": "cmd", "id": 2, "op": "mode", "mode": "manual"},
    {"t": "cmd", "id": 3, "op": "set", "k": "grad", "v": 100},
    {"t": "cmd", "id": 4, "op": "unset", "k": "grad"},
    {"t": "cmd", "id": 5, "op": "settings"},
    {"t": "cmd", "id": 6, "op": "dial", "n": 0.0},
    {"t": "cmd", "id": 7, "op": "jog", "dir": 1, "nps": 1.0},
    {"t": "cmd", "id": 8, "op": "goto", "to": 15.0, "dir": 0, "turns": 0},
    {"t": "cmd", "id": 9, "op": "read", "to": 22.0, "dir": 1, "nps": 0, "stop_mNm": 0},
    {"t": "cmd", "id": 10, "op": "unhold", "wheels": 3},
])
def test_what_the_dashboard_sends_fits_the_schema(schema_check, msg):
    schema_check(msg)


def test_driver_reg_fits_the_schema(schema_check):
    for addr in tmc2209.READABLE.values():
        schema_check({"t": "cmd", "id": 1, "op": "driver_reg", "reg": addr})


def test_tmc2209_fields():
    # The simulator's IOIN: version 0x21 in bits 31 to 24 (firmware PR #93).
    assert dict(tmc2209.fields("IOIN", 0x21000000))["version"] == 0x21
    assert tmc2209.pretty("DRV_STATUS", 1 << 31) == "DRV_STATUS:   80000000 stst=1"
    # MSCURACT cur_a is a 9-bit signed field.
    assert dict(tmc2209.fields("MSCURACT", 0x1FF))["cur_a"] == -1
    assert len(tmc2209.READABLE) == 15
