"""Tests of docs/tools/check_versions.py (rules in docs/design-process/versions.md)."""

from __future__ import annotations

import subprocess
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import check_versions as cv  # noqa: E402


def write(repo: Path, rel: str, text: str) -> None:
    p = repo / rel
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_text(text, encoding="utf-8")


def git(repo: Path, *args: str) -> None:
    subprocess.run(["git", *args], cwd=repo, check=True, capture_output=True)


@pytest.fixture
def repo(tmp_path: Path) -> Path:
    git(tmp_path, "init", "-q", "-b", "main")
    git(tmp_path, "config", "user.email", "t@example.com")
    git(tmp_path, "config", "user.name", "t")
    write(tmp_path, "docs/design/rig-v2/dial-holder/brief.md",
          "# Brief\n\nRig v2 · Status: Draft\n\nBody.\n")
    write(tmp_path, "cad/README.md", "# cad\n")
    write(tmp_path, "docs/breadboard-wiring.md",
          "# Breadboard\n\nCircuit v2 · Status: Draft\n\nBody.\n")
    git(tmp_path, "add", "-A")
    git(tmp_path, "commit", "-q", "-m", "base")
    return tmp_path


def test_good_tree_passes(repo: Path) -> None:
    assert cv.check_tree(repo) == []


def test_approved_status_passes(repo: Path) -> None:
    write(repo, "docs/design/rig-v2/rig/brief.md",
          "# Rig\nRig v2 · Status: Approved by Stuart 12 Dec 2026\n")
    assert cv.check_tree(repo) == []


def test_missing_status_line_fails(repo: Path) -> None:
    write(repo, "docs/design/rig-v2/rig/brief.md", "# Rig\n\nNo status here.\n")
    assert any("no status line" in p for p in cv.check_tree(repo))


def test_status_below_first_five_lines_fails(repo: Path) -> None:
    write(repo, "docs/design/rig-v2/rig/brief.md",
          "# Rig\n\n\n\n\n\nRig v2 · Status: Draft\n")
    assert any("no status line" in p for p in cv.check_tree(repo))


def test_wrong_version_in_status_fails(repo: Path) -> None:
    write(repo, "docs/design/rig-v2/rig/brief.md", "# Rig\nRig v3 · Status: Draft\n")
    assert any("says rig v3" in p for p in cv.check_tree(repo))


def test_replaced_file_left_in_live_folder_fails(repo: Path) -> None:
    write(repo, "docs/design/rig-v2/rig/brief.md",
          "# Rig\nRig v2 · Status: Replaced by rig v3\n")
    assert any("still in the current" in p for p in cv.check_tree(repo))


def test_two_live_versions_fail(repo: Path) -> None:
    write(repo, "docs/design/rig-v3/rig/brief.md", "# Rig\nRig v3 · Status: Draft\n")
    assert any("more than one rig version" in p for p in cv.check_tree(repo))


def test_two_cad_versions_fail(repo: Path) -> None:
    write(repo, "cad/rig-v2/dial-holder/a.txt", "x")
    write(repo, "cad/rig-v3/dial-holder/a.txt", "x")
    assert any(p.startswith("cad/ holds more") for p in cv.check_tree(repo))


def test_stray_folder_in_docs_design_fails(repo: Path) -> None:
    write(repo, "docs/design/dial-holder/brief.md", "# Brief\n")
    assert any("only rig-vN folders" in p for p in cv.check_tree(repo))


def test_archive_needs_replaced_status(repo: Path) -> None:
    write(repo, "docs/archive/design/rig-v1/rig/brief.md",
          "# Old\nRig v1 · Status: Draft\n")
    assert any("archived file needs" in p for p in cv.check_tree(repo))


def test_archive_replaced_by_earlier_version_fails(repo: Path) -> None:
    write(repo, "docs/archive/design/rig-v2/rig/brief.md",
          "# Old\nRig v2 · Status: Replaced by rig v1\n")
    assert any("not later than" in p for p in cv.check_tree(repo))


def test_moving_old_version_to_archive_passes(repo: Path) -> None:
    write(repo, "docs/design/rig-v2/dial-holder/brief.md",
          "# Brief\n\nRig v2 · Status: Replaced by rig v3\n\nBody.\n")
    git(repo, "commit", "-q", "-am", "mark replaced")
    git(repo, "checkout", "-q", "-b", "next")
    (repo / "docs/archive/design").mkdir(parents=True)
    git(repo, "mv", "docs/design/rig-v2", "docs/archive/design/rig-v2")
    write(repo, "docs/design/rig-v3/dial-holder/brief.md",
          "# Brief\nRig v3 · Status: Draft\n")
    git(repo, "add", "-A")
    git(repo, "commit", "-q", "-m", "start v3")
    assert cv.check_tree(repo) == []
    assert cv.check_changes(repo, "main") == []


def test_editing_archive_fails(repo: Path) -> None:
    write(repo, "docs/archive/design/rig-v1/rig/brief.md",
          "# Old\nRig v1 · Status: Replaced by rig v2\n")
    git(repo, "add", "-A")
    git(repo, "commit", "-q", "-m", "archive")
    git(repo, "checkout", "-q", "-b", "edit")
    write(repo, "docs/archive/design/rig-v1/rig/brief.md",
          "# Old\nRig v1 · Status: Replaced by rig v2\n\nNew text.\n")
    git(repo, "commit", "-q", "-am", "edit archive")
    assert any("never edit it" in p for p in cv.check_changes(repo, "main"))


def test_adding_new_file_to_archive_fails(repo: Path) -> None:
    git(repo, "checkout", "-q", "-b", "add")
    write(repo, "docs/archive/design/rig-v1/rig/new.md",
          "# New\nRig v1 · Status: Replaced by rig v2\n")
    git(repo, "add", "-A")
    git(repo, "commit", "-q", "-m", "add to archive")
    assert any("never edit it" in p for p in cv.check_changes(repo, "main"))


def test_moving_into_wrong_archive_folder_fails(repo: Path) -> None:
    git(repo, "checkout", "-q", "-b", "wrong")
    (repo / "docs/archive/design/rig-v9").mkdir(parents=True)
    git(repo, "mv", "docs/design/rig-v2/dial-holder",
        "docs/archive/design/rig-v9/dial-holder")
    git(repo, "commit", "-q", "-m", "wrong move")
    assert any("it must come from" in p for p in cv.check_changes(repo, "main"))


def test_changes_outside_archive_are_ignored(repo: Path) -> None:
    git(repo, "checkout", "-q", "-b", "other")
    write(repo, "docs/design/rig-v2/dial-holder/brief.md",
          "# Brief\n\nRig v2 · Status: Draft\n\nMore body.\n")
    git(repo, "commit", "-q", "-am", "edit live")
    assert cv.check_changes(repo, "main") == []


def test_main_exit_codes(repo: Path) -> None:
    assert cv.main(["--repo", str(repo)]) == 0
    write(repo, "docs/design/rig-v2/rig/brief.md", "# Rig\n")
    assert cv.main(["--repo", str(repo)]) == 1


# ---- Circuit versions (versions.md, "Circuit versions")


def test_circuit_doc_without_status_line_fails(repo: Path) -> None:
    write(repo, "docs/breadboard-wiring.md", "# Breadboard\n\nBody.\n")
    assert any("no circuit status line" in p for p in cv.check_tree(repo))


def test_circuit_doc_with_rig_status_line_fails(repo: Path) -> None:
    write(repo, "docs/breadboard-wiring.md", "# Breadboard\nRig v2 · Status: Draft\n")
    assert any("no circuit status line" in p for p in cv.check_tree(repo))


def test_circuit_doc_approved_passes(repo: Path) -> None:
    write(repo, "docs/breadboard-wiring.md",
          "# Breadboard\nCircuit v2 · Status: Approved by Stuart 1 Jan 2027\n")
    assert cv.check_tree(repo) == []


def test_circuit_doc_naming_other_version_fails(repo: Path) -> None:
    write(repo, "docs/breadboard-wiring.md", "# Breadboard\nCircuit v3 · Status: Draft\n")
    assert any("says circuit v3" in p for p in cv.check_tree(repo))


def test_replaced_circuit_doc_left_live_fails(repo: Path) -> None:
    write(repo, "docs/breadboard-wiring.md",
          "# Breadboard\nCircuit v2 · Status: Replaced by circuit v3\n")
    assert any("still a current circuit document" in p for p in cv.check_tree(repo))


def test_missing_circuit_doc_fails(repo: Path) -> None:
    (repo / "docs/breadboard-wiring.md").unlink()
    assert any("listed in CIRCUIT_DOCS but missing" in p for p in cv.check_tree(repo))


def test_circuit_archive_needs_replaced_status(repo: Path) -> None:
    write(repo, "docs/archive/circuit-v2/breadboard-wiring.md",
          "# Old\nCircuit v2 · Status: Draft\n")
    assert any("archived circuit file needs" in p for p in cv.check_tree(repo))


def test_circuit_archive_replaced_by_earlier_version_fails(repo: Path) -> None:
    write(repo, "docs/archive/circuit-v2/breadboard-wiring.md",
          "# Old\nCircuit v2 · Status: Replaced by circuit v1\n")
    assert any("not later than circuit v2" in p for p in cv.check_tree(repo))


def test_starting_circuit_v3_passes(repo: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    body = "".join(f"Wire {i} goes from one row to another.\n" for i in range(40))
    write(repo, "docs/breadboard-wiring.md",
          "# Breadboard\n\nCircuit v2 · Status: Draft\n\n" + body)
    write(repo, "docs/breadboard/layout.svg", "<svg/>")
    git(repo, "add", "-A")
    git(repo, "commit", "-q", "-m", "drawing")
    git(repo, "checkout", "-q", "-b", "v3")
    # One pull request marks the old version replaced and moves it.
    write(repo, "docs/breadboard-wiring.md",
          "# Breadboard\n\nCircuit v2 · Status: Replaced by circuit v3\n\n" + body)
    (repo / "docs/archive/circuit-v2").mkdir(parents=True)
    git(repo, "mv", "docs/breadboard-wiring.md",
        "docs/archive/circuit-v2/breadboard-wiring.md")
    git(repo, "mv", "docs/breadboard", "docs/archive/circuit-v2/breadboard")
    write(repo, "docs/circuit-v3.md", "# Circuit\nCircuit v3 · Status: Draft\n")
    git(repo, "add", "-A")
    git(repo, "commit", "-q", "-m", "start circuit v3")
    monkeypatch.setattr(cv, "CURRENT_CIRCUIT", 3)
    monkeypatch.setattr(cv, "CIRCUIT_DOCS", ("docs/circuit-v3.md",))
    assert cv.check_tree(repo) == []
    assert cv.check_changes(repo, "main") == []


def test_editing_circuit_archive_fails(repo: Path) -> None:
    write(repo, "docs/archive/circuit-v1/notes.md",
          "# Old\nCircuit v1 · Status: Replaced by circuit v2\n")
    git(repo, "add", "-A")
    git(repo, "commit", "-q", "-m", "archive")
    git(repo, "checkout", "-q", "-b", "edit")
    write(repo, "docs/archive/circuit-v1/notes.md",
          "# Old\nCircuit v1 · Status: Replaced by circuit v2\n\nNew text.\n")
    git(repo, "commit", "-q", "-am", "edit archive")
    assert any("never edit it" in p for p in cv.check_changes(repo, "main"))


def test_adding_new_file_to_circuit_archive_fails(repo: Path) -> None:
    git(repo, "checkout", "-q", "-b", "add")
    write(repo, "docs/archive/circuit-v1/new.md",
          "# New\nCircuit v1 · Status: Replaced by circuit v2\n")
    git(repo, "add", "-A")
    git(repo, "commit", "-q", "-m", "add to archive")
    assert any("never edit it" in p for p in cv.check_changes(repo, "main"))


def test_editing_live_circuit_doc_is_ignored_by_change_check(repo: Path) -> None:
    git(repo, "checkout", "-q", "-b", "tweak")
    write(repo, "docs/breadboard-wiring.md",
          "# Breadboard\n\nCircuit v2 · Status: Draft\n\nAdded a capacitor.\n")
    git(repo, "commit", "-q", "-am", "tweak")
    assert cv.check_tree(repo) == []
    assert cv.check_changes(repo, "main") == []
