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
    {"t": "hello", "proto": 2},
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


def test_fault_codes_are_in_the_firmware_bit_order():
    # The bits of a fault record follow enum Fault in faults.h, and the
    # schema's evt_fault lists the codes in the same order.
    import json
    import pathlib
    import re
    firmware = pathlib.Path(__file__).resolve().parents[2] / "firmware"
    schema = json.loads((firmware / "protocol" / "protocol.schema.json").read_text())
    assert tuple(schema["$defs"]["evt_fault"]["properties"]["fault"]["enum"]) == protocol.FAULT_CODES
    header = (firmware / "libraries/SafecrackerCore/src/safecracker/faults.h").read_text()
    body = header[header.index("enum class Fault"):header.index("Count")]
    names = re.findall(r"^\s+([A-Z]\w*)\s*[,=]", body, re.M)
    assert tuple(re.sub(r"(?<!^)([A-Z])", r"_\1", n).lower() for n in names) == protocol.FAULT_CODES
    assert set(protocol.FAULT_HELP) == set(protocol.FAULT_CODES)


def test_fault_bits_name_every_fault_on_record():
    rec = {"t": "evt", "code": "fault", "fault": "encoder", "bits": 2064, "state": "Clearing"}
    assert protocol.fault_codes(2064) == ["encoder", "self_test"]
    assert protocol.fault_summary(rec) == "Angle sensor not reading (also: Self-test failed)"
    assert protocol.fault_summary({**rec, "fault": "self_test", "bits": 2048}) == "Self-test failed"
    assert protocol.fault_summary({**rec, "fault": "none", "bits": 0}) == "Stopped by the dashboard's Abort"
    assert protocol.fault_title("a_new_code") == "a_new_code"


def test_every_fault_says_what_to_do():
    assert set(protocol.FAULT_HELP) == set(protocol.FAULT_CODES)
    for code, (title, what, todo) in protocol.FAULT_HELP.items():
        assert title and what and todo, code
        assert not title.endswith("."), code


def test_each_cause_the_firmware_gives_has_its_own_text():
    # Every (fault, why) pair has a title, a text and an action, and each why
    # word is one the firmware sends (Machine, Sampler and the drivers).
    import pathlib
    firmware = pathlib.Path(__file__).resolve().parents[2] / "firmware"
    sources = "".join(p.read_text() for pattern in ("libraries/**/*.cpp", "libraries/**/*.h", "safecracker/*.h",
                                                    "safecracker/*.ino") for p in firmware.glob(pattern))
    for (code, why), (title, what, todo) in protocol.FAULT_WHY.items():
        assert code in protocol.FAULT_CODES, code
        assert title and what and todo, (code, why)
        assert not title.endswith("."), (code, why)
        assert f'"{why}"' in sources, (code, why)
    for why in protocol.FRAM_TEXT:
        assert f'"{why}"' in sources, why


def test_the_cause_replaces_the_general_text():
    rec = {"fault": "encoder", "bits": 2064, "state": "Clearing", "why": "no_answer"}
    assert protocol.fault_help(rec)[0] == "Angle sensor not answering"
    assert protocol.fault_summary(rec) == "Angle sensor not answering (also: Self-test failed)"
    assert protocol.fault_help({**rec, "why": "a_new_cause"})[0] == "Angle sensor not reading"
    one = protocol.fault_help({"fault": "self_test", "bits": 2048, "why": "encoder"})
    assert one[0] == "Self-test: angle sensor not answering"  # firmware before part causes
    magnet = protocol.fault_help({"fault": "self_test", "bits": 2048, "why": "encoder:no_magnet"})
    assert magnet == ("Self-test: angle sensor sees no magnet",
                      "At Reset, the angle sensor answers but detects no magnet.",
                      "Fit the magnet over the chip, then press Clear fault.")
    power = protocol.fault_help({"fault": "self_test", "bits": 2048, "why": "driver:supply_off"})
    assert power[0] == "Self-test: no motor power"
    lc = protocol.fault_help({"fault": "self_test", "bits": 2048, "why": "load_cell:no_samples"})
    assert lc[0] == "Self-test: load cell sent no samples"
    both = protocol.fault_help({"fault": "self_test", "bits": 2048, "why": "driver:no_echo,load_cell:saturated"})
    assert both[0] == "Self-test: 2 parts failed"
    assert both[1] == "At Reset: motor driver serial line broken; load cell reading off scale."
    three = protocol.fault_help({"fault": "self_test", "bits": 2048, "why": "driver,encoder,load_cell"})
    assert three[2] == "Check the motor driver, angle sensor and load cell, then press Clear fault."


def test_each_driver_short_names_its_coil():
    for flag, coil in (("short_to_ground_a", "A"), ("short_to_ground_b", "B"), ("low_side_short_a", "A"),
                       ("low_side_short_b", "B")):
        title, _, todo = protocol.fault_help({"fault": "driver", "bits": 32, "why": flag})
        assert f"coil {coil}" in title and f"coil {coil}" in todo


def test_the_fram_notice_names_its_cause():
    assert "did not answer" in protocol.fram_notice("no_answer")
    assert protocol.fram_notice("a_new_cause").startswith("Samples are kept in RAM: a_new_cause.")


def test_angles_in_whole_millidegrees_become_degrees():
    # Protocol 2 (7 Dec 2026): 146514.375 degrees as 146514375, which protocol 1's
    # decimal could not carry (ArduinoJson sent 146514.4).
    d = protocol.in_degrees({"t": "d", "s": 1, "us": 0, "st": 0, "am": 146514375, "raw": 0, "f": 0})
    assert d["a"] == 146514.375 and "am" not in d
    assert protocol.in_degrees({"t": "evt", "code": "dial_zero", "s": 1, "am": None})["a"] is None
    assert protocol.in_degrees({"t": "evt", "code": "fit", "s": 1, "xm": -1475953})["x"] == -1475.953
    old = {"t": "d", "s": 1, "us": 0, "st": 0, "a": 12.5, "raw": 0, "f": 0}
    assert protocol.in_degrees(old) is old  # a line of protocol 1 is kept as it is
    line = {"t": "d", "s": 1, "us": 0, "st": 0, "am": 7, "raw": 0, "f": 0}
    protocol.in_degrees(line)
    assert "am" in line  # the received line is not changed


HEALTH = {"t": "evt", "code": "health", "s": 900, "ms": 41250, "gap_us": 12731, "missed": 0, "ring": 3540,
          "bad": 0, "lines_ns": 0, "mem": 181204, "load": [12, 31], "tx_drop": 0, "links": 0}


def test_a_health_record_shows_each_figure_with_its_unit():
    rows = {k: (v, lvl) for k, v, lvl in protocol.health_rows({**HEALTH, "host_t": 0}, {}, 5038)}
    assert rows["Longest gap between samples"] == ("12.7 ms", "")
    assert rows["Sample ring, most unsaved"] == ("3,540 slots of 5,038 (70%)", "")
    assert rows["Least free memory since start"] == ("177 kB", "")
    assert rows["Processor load"] == ("core 0 12%, core 1 31%", "")
    assert rows["Samples missed"] == ("0 (0 since the dashboard started)", "")
    assert all(lvl == "" for _, lvl in rows.values())


def test_a_loss_or_a_busy_core_is_marked():
    h = {**HEALTH, "host_t": 0, "missed": 3, "load": [85, -1]}
    rows = {k: (v, lvl) for k, v, lvl in protocol.health_rows(h, {"missed": 5}, None)}
    assert rows["Samples missed"] == ("3 (5 since the dashboard started)", "warning")
    assert rows["Processor load"] == ("core 0 85%, core 1 not known", "warning")
    assert rows["Sample ring, most unsaved"] == ("3,540 slots", "")  # ring size not reported yet
    assert rows["Longest gap between samples"][0] == "12.7 ms"
    h["gap_us"] = 0
    assert dict((k, v) for k, v, _ in protocol.health_rows(h, {}, None))["Longest gap between samples"] == \
        "None: fewer than two samples in the record"
    h["load"] = [96, 10]
    assert dict((k, lvl) for k, _, lvl in protocol.health_rows(h, {}, None))["Processor load"] == "alarm"


def test_no_record_no_rows():
    assert protocol.health_rows(None, {}, None) == []
