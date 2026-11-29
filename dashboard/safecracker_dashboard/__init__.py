"""safeCracker dashboard: the laptop end of the host protocol."""
from __future__ import annotations

import functools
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
