"""The firmware's release, read from a copy of the repository (firmware_release), how
Settings shows it (firmware_text), and the laptop's package list (package_list)."""
from __future__ import annotations

import importlib.metadata
import platform
import subprocess
from pathlib import Path

import pytest

import safecracker_dashboard
from safecracker_dashboard import firmware_release, firmware_text, package_list
from safecracker_dashboard.recorder import Recorder
from safecracker_dashboard.robot import Robot


def git(repo: Path, *args: str) -> str:
    return subprocess.run(("git", "-c", "user.name=t", "-c", "user.email=t@example.com", *args), cwd=repo,
                          capture_output=True, text=True, check=True).stdout.strip()


@pytest.fixture()
def repo(tmp_path: Path) -> Path:
    git(tmp_path, "init", "-q")
    for n in range(4):
        (tmp_path / "f").write_text(str(n))
        git(tmp_path, "add", "f")
        git(tmp_path, "commit", "-q", "-m", f"c{n}")
    return tmp_path


def commit(repo: Path, back: int) -> str:
    return git(repo, "rev-parse", "--short=7", f"HEAD~{back}")


def test_before_the_first_release_there_is_none(repo: Path) -> None:
    assert firmware_release(commit(repo, 0), repo) is None


def test_releases_and_commits_after_them(repo: Path) -> None:
    git(repo, "tag", "-a", "v0.1.0", "-m", "passed bench test", "HEAD~2")
    assert firmware_release(commit(repo, 2), repo) == "v0.1.0"
    assert firmware_release(commit(repo, 1), repo) == "v0.1.0 + 1 commit"
    assert firmware_release(commit(repo, 0) + "-dirty", repo) == "v0.1.0 + 2 commits, uncommitted changes"
    assert firmware_release(commit(repo, 3), repo) is None  # older than the first release


def test_lightweight_and_other_tags_are_not_releases(repo: Path) -> None:
    git(repo, "tag", "try-this", "HEAD~1")
    git(repo, "tag", "-a", "notes", "-m", "not a release", "HEAD~1")
    assert firmware_release(commit(repo, 0), repo) is None


@pytest.mark.parametrize("fw", [None, "", "unversioned", "--all", "zzzzzzz", "abc"])
def test_text_that_is_not_a_commit_name(repo: Path, fw: str | None) -> None:
    assert firmware_release(fw, repo) is None


def test_a_commit_this_copy_does_not_have(repo: Path) -> None:
    assert firmware_release("0123456789abcdef", repo) is None


def test_settings_shows_the_commit_and_the_release_in_brackets() -> None:
    assert firmware_text("62ab299", "v0.1.0 + 4 commits") == "62ab299 (v0.1.0 + 4 commits)"
    assert firmware_text("62ab299-dirty", "v0.1.0, uncommitted changes") == \
        "62ab299-dirty (v0.1.0, uncommitted changes)"
    assert firmware_text("62ab299", None) == "62ab299"  # before the first release
    assert firmware_text("unversioned", None) == "unversioned"
    assert firmware_text(None, None) == "Not reported"


def test_the_robot_keeps_the_release_of_each_hello(repo: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    git(repo, "tag", "-a", "v0.1.0", "-m", "passed bench test", "HEAD~1")
    monkeypatch.setattr("safecracker_dashboard.robot.firmware_release", lambda fw: firmware_release(fw, repo))
    r = Robot(lambda: None)
    r._handle({"t": "hello", "proto": 1, "fw": commit(repo, 0)})
    assert r.fw_release == "v0.1.0 + 1 commit"
    r._handle({"t": "hello", "proto": 1, "fw": "unversioned"})
    assert r.fw_release is None


def freeze_lines(text: str) -> dict[str, str]:
    return {k.lower(): v for k, v in (line.split("==", 1) for line in text.splitlines()
                                      if "==" in line and not line.startswith("#"))}


def test_the_package_list_names_each_package_and_python(tmp_path: Path) -> None:
    rec = Recorder(tmp_path)
    rec.close()
    text = (rec.folder / "requirements.txt").read_text()
    assert text.startswith("# python -m pip freeze --all\n")
    assert f"# Python {platform.python_version()}, " in text
    pkgs = freeze_lines(text)
    for name in ("pytest", "numpy", "pip"):  # --all keeps pip itself
        assert pkgs[name] == importlib.metadata.version(name), name


def test_without_pip_the_list_comes_from_importlib_metadata(monkeypatch: pytest.MonkeyPatch) -> None:
    package_list.cache_clear()
    monkeypatch.setattr(safecracker_dashboard, "PIP_FREEZE", ("no-such-program-here",))
    try:
        text = package_list()
    finally:
        package_list.cache_clear()
    assert text.startswith("# pip did not run; listed from importlib.metadata\n")
    assert freeze_lines(text)["pytest"] == importlib.metadata.version("pytest")
