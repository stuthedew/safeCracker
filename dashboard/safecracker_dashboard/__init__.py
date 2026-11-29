"""safeCracker dashboard: the laptop end of the host protocol."""
from __future__ import annotations

import functools
import re
import subprocess
from pathlib import Path

__version__ = "0.1.0"

# The same command firmware/tools/build.sh uses for the firmware version, so
# a run folder names the laptop's code the way `hello` names the robot's.
GIT_DESCRIBE = ("git", "describe", "--always", "--dirty", "--exclude=*")


@functools.cache
def source_version() -> str | None:
    """The commit this dashboard's code comes from, with `-dirty` when the
    checkout has uncommitted changes, or None outside a git checkout.

    "Only that exact state of the script may be able to produce that exact
    output" (Sandve et al. 2013, rule 4,
    https://doi.org/10.1371/journal.pcbi.1003285): the laptop's own fit in
    readings.csv comes from this code."""
    try:
        out = subprocess.run(GIT_DESCRIBE, cwd=Path(__file__).parent, capture_output=True,
                             text=True, timeout=10, check=True)
    except (OSError, subprocess.SubprocessError):
        return None
    return out.stdout.strip() or None


@functools.cache
def firmware_release(fw: str | None, repo: Path = Path(__file__).parent) -> str | None:
    """Where the robot's firmware stands among the tested releases, read from
    this computer's copy of the repository: "v0.1.0" for a tagged build,
    "v0.1.0 + 4 commits" for a later one, and ", uncommitted changes" added
    for a `-dirty` build. None before the first release tag, or when the
    commit is not in this copy.

    The robot sends only its commit name (`hello` `fw`, firmware/tools/build.sh).
    Releases are annotated tags `v0.y.z` on versions that passed a bench test
    (firmware/README.md, "Firmware version"); only annotated tags are read,
    because "annotated tags are meant for release while lightweight tags are
    meant for private or temporary object labels" (git-tag(1))."""
    dirty = bool(fw) and fw.endswith("-dirty")
    commit = (fw or "").removesuffix("-dirty")
    if not re.fullmatch(r"[0-9a-f]{4,40}", commit):
        return None  # not a commit name (a build outside git says "unversioned")
    try:
        out = subprocess.run(("git", "describe", "--long", "--match=v[0-9]*", commit), cwd=repo,
                             capture_output=True, text=True, timeout=5, check=True)
    except (OSError, subprocess.SubprocessError):
        return None
    # --long always gives <tag>-<commits since the tag>-g<commit name>.
    tag, since, _ = out.stdout.strip().rsplit("-", 2)
    text = tag if since == "0" else f"{tag} + {since} commit{'' if since == '1' else 's'}"
    return text + (", uncommitted changes" if dirty else "")
