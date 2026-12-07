"""safeCracker dashboard: the laptop end of the host protocol."""
from __future__ import annotations

import functools
import importlib.metadata
import platform
import re
import subprocess
import sys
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


def firmware_text(fw: str | None, release: str | None) -> str:
    """The firmware version as Settings shows it: the commit name, then its
    release in brackets when there is one, such as "62ab299 (v0.1.0 + 4
    commits)". Bambu Studio's device panel shows a module's version the same
    way, "Version:" then the number with a note in brackets such as "(Latest
    version)" (BambuStudio src/slic3r/GUI/UpgradePanel.cpp)."""
    if not fw:
        return "Not reported"
    return f"{fw} ({release})" if release else fw


# pip's own command, run as a separate program: pip's internal API "must not"
# be used from another program (pip user guide, "Using pip from your
# program"). --all keeps pip, setuptools and wheel, which plain `pip freeze`
# leaves out; the pip freeze page names --all for "a complete environment
# snapshot" (https://pip.pypa.io/en/stable/cli/pip_freeze/).
PIP_FREEZE = (sys.executable, "-m", "pip", "freeze", "--all")


@functools.cache
def package_list() -> str:
    """Every Python package installed where the dashboard runs, with its exact
    version, in requirements-file form: `pip install -r` on this text rebuilds
    the same set ("Archive the exact versions of all external programs used",
    Sandve et al. 2013, rule 3, https://doi.org/10.1371/journal.pcbi.1003285).

    Lines starting with # name the Python version and the platform, which pip
    freeze leaves out; pip ignores them ("A line that begins with # is treated
    as a comment", pip's requirements file format). Where pip is missing, as
    in an environment made with `python -m venv --without-pip`, the list
    comes from importlib.metadata instead, and the first line says so.

    Read once: the code that is running was imported when the dashboard
    started."""
    head = [f"# Python {platform.python_version()}, {platform.platform()}"]
    try:
        out = subprocess.run(PIP_FREEZE, capture_output=True, text=True, timeout=60, check=True).stdout
        head.insert(0, "# python -m pip freeze --all")
    except (OSError, subprocess.SubprocessError):
        found = {}
        for d in importlib.metadata.distributions():
            name = d.metadata["Name"]
            if name and name.lower() not in found:  # the first on sys.path is the one imported
                found[name.lower()] = f"{name}=={d.version}"
        out = "".join(line + "\n" for _, line in sorted(found.items()))
        head.insert(0, "# pip did not run; listed from importlib.metadata")
    return "\n".join(head) + "\n" + out
