from __future__ import annotations

import json
from pathlib import Path

from safecracker_dashboard.ui import app

SCHEMA = Path(__file__).resolve().parents[2] / "firmware" / "protocol" / "protocol.schema.json"


def test_every_firmware_setting_has_a_plain_name_and_unit():
    keys = json.loads(SCHEMA.read_text())["$defs"]["setting_key"]["enum"]
    missing = [k for k in keys if k not in app.SETTING_INFO]
    assert missing == []


def test_values_show_in_normal_units():
    assert app.shown_value("ferr_lim_mdeg", 8200) == "8.2°"
    assert app.shown_value("ferr_min_mdeg", None) == "not set"
    assert app.shown_value("run_cur_ma", 800) == "0.8 A"
    assert app.shown_value("max_speed_mrps", 4000) == "4 rev/s"
    assert app.shown_value("torque_lim_unm", 60000) == "60 mN·m"
