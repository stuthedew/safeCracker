"""Shared test set-up: the firmware simulator and the protocol schema."""
from __future__ import annotations

import json
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "dashboard"))

from safecracker_dashboard.links import find_simulator  # noqa: E402

SCHEMA = ROOT / "firmware" / "protocol" / "protocol.schema.json"


@pytest.fixture(scope="session")
def simulator() -> Path:
    sim = find_simulator()
    if sim is None or not sim.exists():
        pytest.skip("no simulator: run firmware/tools/check.sh first")
    return sim


@pytest.fixture(scope="session")
def schema_check():
    """A function that raises if a message does not fit the protocol schema."""
    jsonschema = pytest.importorskip("jsonschema")
    schema = json.loads(SCHEMA.read_text())
    validator = jsonschema.Draft202012Validator(schema)

    def check(msg: dict) -> None:
        errors = list(validator.iter_errors(msg))
        assert not errors, f"{msg}: {errors[0].message}"
    check.schema_text = SCHEMA.read_text()
    return check
