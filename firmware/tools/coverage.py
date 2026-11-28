#!/usr/bin/env python3
"""Line and branch coverage of the device drivers, from gcov.

Reads the coverage data that a run of the unit tests left in a build made
with -DSAFECRACKER_COVERAGE=ON, and prints one line per driver source file
plus a total. It is a report only and always exits 0: Zephyr asks for "100%
test coverage for drivers" (docs/firmware/driver-review.md, part 3), and
the number is there to show which branches no test reaches.

Usage: coverage.py BUILD_DIR
"""
import pathlib
import re
import subprocess
import sys


def main() -> int:
    build = pathlib.Path(sys.argv[1]).resolve()
    devices = (pathlib.Path(__file__).resolve().parent.parent / "libraries"
               / "SafecrackerDevices" / "src" / "safecracker" / "devices")
    objs = sorted(build.glob("CMakeFiles/safecracker_devices.dir/**/*.gcda"))
    if not objs:
        print("no coverage data: run the unit tests in", build)
        return 0
    # -n: print the summary only, write no .gcov files. -b: branches too.
    out = subprocess.run(["gcov", "-n", "-b"] + [str(o) for o in objs],
                         cwd=build, capture_output=True, text=True).stdout
    rows = []
    for block in out.split("File '")[1:]:
        name = block.split("'", 1)[0]
        path = pathlib.Path(name)
        if not path.is_absolute():
            path = (build / path).resolve()
        # The .cpp files only. Inline code in a header is compiled into the
        # test files, which are built without coverage, so a header's
        # figure here would count only part of its use.
        if devices not in path.parents or path.suffix != ".cpp":
            continue
        lines = re.search(r"Lines executed:([\d.]+)% of (\d+)", block)
        taken = re.search(r"Taken at least once:([\d.]+)% of (\d+)", block)
        if lines is None:
            continue
        rows.append((path.name, float(lines[1]), int(lines[2]),
                     float(taken[1]) if taken else 100.0,
                     int(taken[2]) if taken else 0))
    if not rows:
        print("no coverage data for", devices)
        return 0
    line_hit = line_all = br_hit = br_all = 0.0
    for name, lp, ln, bp, bn in sorted(rows):
        print(f"  {name:<20} lines {lp:5.1f}% of {ln:4d}   "
              f"branches {bp:5.1f}% of {bn:4d}")
        line_hit += lp * ln / 100
        line_all += ln
        br_hit += bp * bn / 100
        br_all += bn
    print(f"Device drivers: lines {100 * line_hit / line_all:.1f}% of "
          f"{int(line_all)}, branches {100 * br_hit / max(br_all, 1):.1f}% of "
          f"{int(br_all)} (Zephyr: 100% for drivers)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
