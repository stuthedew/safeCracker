#!/usr/bin/env python3
"""Reports assertions per function in the firmware (Power of Ten, rule 5).

"The assertion density of the code should average to a minimum of two
assertions per function" (Holzmann, The Power of Ten, rule 5,
https://spinroot.com/gerard/pdf/P10.pdf).

JPL's own coding standard restates the rule without the average: "All
functions of more than 10 lines should have at least one assertion" (JPL
Institutional Coding Standard for the C Programming Language, D-60411,
rule 16). The functions that miss that are the working measure here.

Both numbers are sanity checks, so this tool reports them and never fails the
build. A threshold would reward assertions that check nothing, and the rule
forbids those: "Any assertion for which a static checking tool can prove
that it can never fail or never hold violates this rule." Read the list
(--list) and ask of each function what it assumes
(docs/firmware-architecture.md, "Assertions").

A function is every function, method, constructor or destructor with a body
in libraries/SafecrackerCore/src (the Core) or libraries/SafecrackerDevices/src
(the device drivers), in a .cpp or a .h file. A lambda belongs to
the function around it. An assertion is one SAFECRACKER_ASSERT. A
static_assert does not count: the rule is about checks at run time.

The functions come from clang's syntax tree, so the count does not depend on
how the code is formatted. The compiler flags come from the host build's
compile_commands.json.

Usage: assert_density.py <host build dir> [--list]
"""

import argparse
import json
import pathlib
import re
import shlex
import subprocess
import sys

FIRMWARE = pathlib.Path(__file__).resolve().parent.parent
LIBRARIES = FIRMWARE / "libraries"
ROOTS = [LIBRARIES / "SafecrackerCore" / "src",
         LIBRARIES / "SafecrackerDevices" / "src"]
MACRO = "SAFECRACKER_ASSERT("
LONG_FUNCTION = 10  # lines; JPL rule 16
FUNCTION_KINDS = {
    "FunctionDecl",
    "CXXMethodDecl",
    "CXXConstructorDecl",
    "CXXDestructorDecl",
    "CXXConversionDecl",
}


class Locations:
    """Rebuilds the file and line that clang leaves out when unchanged."""

    def __init__(self):
        self.file = ""
        self.line = 0

    def read(self, loc):
        """Returns (file, line) of a location and keeps the running state."""
        if not isinstance(loc, dict):
            return self.file, self.line
        if "spellingLoc" in loc or "expansionLoc" in loc:
            self.read(loc.get("spellingLoc"))
            return self.read(loc.get("expansionLoc"))
        if "file" in loc:
            self.file = loc["file"]
        if "line" in loc:
            self.line = loc["line"]
        return self.file, self.line


def walk(node, locations, in_lambda, found):
    """Collects (file, first line, last line, name) of each function body."""
    locations.read(node.get("loc"))
    span = node.get("range", {})
    begin = locations.read(span.get("begin"))
    end = locations.read(span.get("end"))
    kind = node.get("kind")
    inner = node.get("inner", [])
    has_body = any(child.get("kind") == "CompoundStmt" for child in inner)
    if (kind in FUNCTION_KINDS and has_body and not in_lambda
            and not node.get("isImplicit")):
        found.add((begin[0], begin[1], end[1], node.get("name", "?")))
    in_lambda = in_lambda or kind == "LambdaExpr"
    for child in inner:
        walk(child, locations, in_lambda, found)


def flags_for(build_dir, root):
    """The compiler flags of the first source under `root` in the host build.

    None when the build compiles no source there (a library of headers only).
    """
    with open(build_dir / "compile_commands.json", encoding="utf-8") as f:
        commands = json.load(f)
    for entry in commands:
        if str(root) in str(pathlib.Path(entry["file"]).resolve()):
            words = shlex.split(entry["command"])[1:]
            flags = []
            skip = False
            for word in words:
                if skip:
                    skip = False
                elif word in ("-o", "-c"):
                    skip = True
                elif word != entry["file"]:
                    flags.append(word)
            return flags, entry["directory"]
    return None


def functions_in(source, flags, directory):
    """Every function body clang finds while parsing one file."""
    command = ["clang++", "-x", "c++", "-fsyntax-only", "-w", "-Xclang",
               "-ast-dump=json", *flags, str(source)]
    result = subprocess.run(command, cwd=directory, capture_output=True,
                            text=True, check=False)
    if result.returncode != 0:
        sys.exit(f"assert_density: clang failed on {source}\n{result.stderr}")
    found = set()
    walk(json.loads(result.stdout), Locations(), False, found)
    return found


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("build_dir", type=pathlib.Path)
    parser.add_argument("--list", action="store_true",
                        help="print each function of more than 10 lines "
                        "that has no assertion")
    args = parser.parse_args()

    sources = []
    functions = set()
    for root in ROOTS:
        found = flags_for(args.build_dir.resolve(), root)
        if found is None:
            if root == ROOTS[0]:
                sys.exit("assert_density: no Core source in "
                         "compile_commands.json")
            continue
        flags, directory = found
        in_root = sorted(p for p in root.rglob("*")
                         if p.suffix in (".cpp", ".h"))
        sources += in_root
        for source in in_root:
            for file, first, last, name in functions_in(source, flags,
                                                        directory):
                path = pathlib.Path(directory, file).resolve()
                if any(r in path.parents for r in ROOTS):
                    functions.add((path, first, last, name))

    per_file = {}
    in_functions = 0
    long_total = 0
    long_without = []
    for path, first, last, name in sorted(functions):
        lines = path.read_text(encoding="utf-8").splitlines()[first - 1:last]
        count = sum(line.count(MACRO) for line in lines)
        in_functions += count
        totals = per_file.setdefault(path, [0, 0])
        totals[0] += 1
        totals[1] += count
        if last - first + 1 > LONG_FUNCTION:
            long_total += 1
            if count == 0:
                long_without.append(
                    f"{path.relative_to(LIBRARIES)}:{first} {name}")

    assertions = 0
    for source in sources:
        text = source.read_text(encoding="utf-8")
        assertions += len(re.findall(re.escape(MACRO), text))
        assertions -= len(re.findall(r"#define\s+" + re.escape(MACRO), text))
    if assertions != in_functions:
        sys.exit(f"assert_density: {assertions} assertions in the files but "
                 f"{in_functions} inside counted functions")

    print(f"{'file':64s} functions assertions")
    for path, (count, asserts) in sorted(per_file.items()):
        print(f"{str(path.relative_to(LIBRARIES)):64s} {count:9d} "
              f"{asserts:10d}")
    total = len(functions)
    density = assertions / total if total else 0.0
    if args.list:
        for place in long_without:
            print(f"no assertion: {place}")
    print(f"{assertions} assertions in {total} functions: "
          f"{density:.2f} per function (Power of Ten rule 5: an average of 2)")
    print(f"{len(long_without)} of {long_total} functions of more than "
          f"{LONG_FUNCTION} lines have no assertion (JPL rule 16: none)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
