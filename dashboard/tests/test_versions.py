"""The firmware's release, read from a copy of the repository (firmware_release)."""
from __future__ import annotations

import subprocess
from pathlib import Path

import pytest

from safecracker_dashboard import firmware_release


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
