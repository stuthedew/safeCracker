#!/usr/bin/env python3
"""Check the rig- and circuit-version rules in docs/design-process/versions.md.

Usage, from the repository root:
    python docs/tools/check_versions.py               # tree checks only
    python docs/tools/check_versions.py --base REF    # also check what the
                                                      # branch changed since REF

Exits 0 when every rule holds, 1 with one line per problem otherwise.
Standard library only.
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path

VERSION_DIR = re.compile(r"^rig-v([1-9][0-9]*)$")
STATUS = re.compile(
    r"^Rig v([1-9][0-9]*) · Status: "
    r"(Draft|Approved by Stuart \S.*|Replaced by rig v([1-9][0-9]*))\s*$"
)
CIRCUIT_STATUS = re.compile(
    r"^Circuit v([1-9][0-9]*) · Status: "
    r"(Draft|Approved by Stuart \S.*|Replaced by circuit v([1-9][0-9]*))\s*$"
)
CIRCUIT_ARCHIVE_DIR = re.compile(r"^circuit-v([1-9][0-9]*)$")
HEAD_LINES = 5

# The current circuit and its documents (versions.md, "Circuit versions").
# Change both in the pull request that starts the next circuit version.
CURRENT_CIRCUIT = 2
CIRCUIT_DOCS = ("docs/breadboard-wiring.md",)
CIRCUIT_ARCHIVE = "docs/archive"
CIRCUIT_ARCHIVE_ROOT = "docs/archive/circuit"

LIVE_ROOTS = ("docs/design", "cad")
ARCHIVE_ROOTS = {"docs/archive/design": "docs/design", "cad/archive": "cad"}


def version_dirs(root: Path) -> list[Path]:
    if not root.is_dir():
        return []
    return sorted(p for p in root.iterdir() if p.is_dir() and VERSION_DIR.match(p.name))


def status_of(path: Path, pattern: re.Pattern[str] = STATUS) -> re.Match[str] | None:
    try:
        lines = path.read_text(encoding="utf-8").splitlines()[:HEAD_LINES]
    except UnicodeDecodeError:
        return None
    for line in lines:
        m = pattern.match(line.strip())
        if m:
            return m
    return None


def check_tree(repo: Path) -> list[str]:
    problems: list[str] = []

    for rel in LIVE_ROOTS:
        dirs = version_dirs(repo / rel)
        if len(dirs) > 1:
            names = ", ".join(d.name for d in dirs)
            problems.append(
                f"{rel}/ holds more than one rig version ({names}); "
                "move the old one to the archive (versions.md rule 5)"
            )

    design = repo / "docs/design"
    if design.is_dir():
        for p in sorted(design.iterdir()):
            if not (p.is_dir() and VERSION_DIR.match(p.name)):
                problems.append(
                    f"docs/design/{p.name}: only rig-vN folders belong in docs/design/ "
                    "(versions.md rule 2)"
                )

    for rel in LIVE_ROOTS:
        for vdir in version_dirs(repo / rel):
            n = VERSION_DIR.match(vdir.name).group(1)
            for md in sorted(vdir.rglob("*.md")):
                where = md.relative_to(repo).as_posix()
                m = status_of(md)
                if m is None:
                    problems.append(
                        f"{where}: no status line in the first {HEAD_LINES} lines, "
                        f"such as 'Rig v{n} · Status: Draft' (versions.md rule 3)"
                    )
                elif m.group(1) != n:
                    problems.append(
                        f"{where}: status line says rig v{m.group(1)} "
                        f"but the file is in {vdir.name}/"
                    )
                elif m.group(3):
                    problems.append(
                        f"{where}: says it is replaced but is still in the current "
                        "version's folder; move it to the archive (versions.md rule 5)"
                    )

    for rel in ARCHIVE_ROOTS:
        for vdir in version_dirs(repo / rel):
            n = int(VERSION_DIR.match(vdir.name).group(1))
            for md in sorted(vdir.rglob("*.md")):
                where = md.relative_to(repo).as_posix()
                m = status_of(md)
                if m is None or m.group(1) != str(n) or not m.group(3):
                    problems.append(
                        f"{where}: an archived file needs 'Rig v{n} · Status: "
                        f"Replaced by rig vM' in its first {HEAD_LINES} lines"
                    )
                elif int(m.group(3)) <= n:
                    problems.append(
                        f"{where}: replaced by rig v{m.group(3)}, "
                        f"which is not later than rig v{n}"
                    )
    return problems + check_circuit(repo)


def circuit_archive_dirs(repo: Path) -> list[Path]:
    root = repo / CIRCUIT_ARCHIVE
    if not root.is_dir():
        return []
    return sorted(
        p for p in root.iterdir() if p.is_dir() and CIRCUIT_ARCHIVE_DIR.match(p.name)
    )


def check_circuit(repo: Path) -> list[str]:
    problems: list[str] = []
    for rel in CIRCUIT_DOCS:
        path = repo / rel
        if not path.is_file():
            problems.append(
                f"{rel}: listed in CIRCUIT_DOCS but missing; when a circuit document "
                "moves, update the list (versions.md, circuit rule 6)"
            )
            continue
        m = status_of(path, CIRCUIT_STATUS)
        if m is None:
            problems.append(
                f"{rel}: no circuit status line in the first {HEAD_LINES} lines, "
                f"such as 'Circuit v{CURRENT_CIRCUIT} · Status: Draft' "
                "(versions.md, circuit rule 3)"
            )
        elif int(m.group(1)) != CURRENT_CIRCUIT:
            problems.append(
                f"{rel}: status line says circuit v{m.group(1)} "
                f"but the current circuit is v{CURRENT_CIRCUIT}"
            )
        elif m.group(3):
            problems.append(
                f"{rel}: says it is replaced but is still a current circuit document; "
                "move it to the archive (versions.md, circuit rule 6)"
            )

    for vdir in circuit_archive_dirs(repo):
        n = int(CIRCUIT_ARCHIVE_DIR.match(vdir.name).group(1))
        for md in sorted(vdir.rglob("*.md")):
            where = md.relative_to(repo).as_posix()
            m = status_of(md, CIRCUIT_STATUS)
            if m is None or m.group(1) != str(n) or not m.group(3):
                problems.append(
                    f"{where}: an archived circuit file needs 'Circuit v{n} · Status: "
                    f"Replaced by circuit vM' in its first {HEAD_LINES} lines"
                )
            elif int(m.group(3)) <= n:
                problems.append(
                    f"{where}: replaced by circuit v{m.group(3)}, "
                    f"which is not later than circuit v{n}"
                )
    return problems


def archive_root(path: str) -> str | None:
    for root in ARCHIVE_ROOTS:
        if path == root or path.startswith(root + "/"):
            return root
    parts = path.split("/")
    if (
        len(parts) > 2
        and "/".join(parts[:2]) == CIRCUIT_ARCHIVE
        and CIRCUIT_ARCHIVE_DIR.match(parts[2])
    ):
        return CIRCUIT_ARCHIVE_ROOT
    return None


def check_changes(repo: Path, base: str) -> list[str]:
    out = subprocess.run(
        ["git", "diff", "--name-status", "-M", "-z", f"{base}...HEAD"],
        cwd=repo, check=True, capture_output=True, text=True,
    ).stdout
    fields = out.split("\0")
    problems: list[str] = []
    i = 0
    while i < len(fields) and fields[i]:
        status = fields[i]
        if status[0] in "RC":
            old, new = fields[i + 1], fields[i + 2]
            i += 3
        else:
            old = new = fields[i + 1]
            i += 2
        old_arch, new_arch = archive_root(old), archive_root(new)
        if not old_arch and not new_arch:
            continue
        if status[0] == "R" and not old_arch and new_arch == CIRCUIT_ARCHIVE_ROOT:
            # Circuit files have no single live folder: any move in from
            # outside the archive is allowed (versions.md, circuit rule 6).
            continue
        if status[0] == "R" and not old_arch and new_arch:
            live = ARCHIVE_ROOTS[new_arch]
            expected = live + new[len(new_arch):]
            if old == expected:
                continue
            problems.append(
                f"{new}: moved into the archive from {old}; it must come from {expected}"
            )
            continue
        problems.append(
            f"{new}: the archive may only gain files moved from the matching version "
            f"folder (git status {status}); never edit it (versions.md rule 6)"
        )
    return problems


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--base", help="git ref to compare the branch against")
    ap.add_argument("--repo", default=".", help="repository root (default: .)")
    args = ap.parse_args(argv)
    repo = Path(args.repo).resolve()
    problems = check_tree(repo)
    if args.base:
        problems += check_changes(repo, args.base)
    for p in problems:
        print(p)
    if not problems:
        print("Rig- and circuit-version check passed.")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
