#!/usr/bin/env python3
"""Checks the host protocol against its JSON Schema.

  1. The schema itself is a valid JSON Schema (draft 2020-12).
  2. The schema refuses lines it does not know: an unknown message type, an
     unknown event code and an unknown field each fail, so that whoever adds
     a message to the firmware also adds it to the schema.
  3. Every example in firmware/README.md, "Host protocol", fits the schema:
     host examples against #/$defs/host_to_robot, robot examples against
     #/$defs/robot_to_host. An example that leaves values out ("…") is
     checked for the fields it shows.
  4. Every line in each wire log given with --wire fits the schema. A wire
     log has one line per message: "< " and the line the robot wrote, or
     "> " and the line the host sent. Lines for the simulator alone
     ("t":"sim") are left out, because the robot never sends them.

It prints which messages of the schema the examples and logs exercised.
Design note: docs/firmware/protocol-schema.md.

Usage: schema_test.py [--wire FILE]...   (exit 77: jsonschema not installed)
"""
import argparse
import copy
import json
import pathlib
import re
import sys

try:
    import jsonschema
    from jsonschema import Draft202012Validator
except ImportError:
    print("SKIP: the Python package jsonschema is not installed")
    sys.exit(77)

FIRMWARE = pathlib.Path(__file__).resolve().parents[2]
SCHEMA = FIRMWARE / "protocol" / "protocol.schema.json"
README = FIRMWARE / "README.md"
PLACEHOLDER = "<any value>"
DIRECTIONS = {"<": "robot_to_host", ">": "host_to_robot"}


def validator(schema, direction, partial=False):
    """A validator for one direction of the protocol. `partial` drops every
    rule that needs a field to be present, for examples that leave some
    out."""
    root = copy.deepcopy(schema)
    if partial:
        root = drop_presence_rules(root)
    root["$ref"] = "#/$defs/" + direction
    del root["anyOf"]
    return Draft202012Validator(root, format_checker=Draft202012Validator.FORMAT_CHECKER)


def drop_presence_rules(node):
    if isinstance(node, dict):
        return {k: drop_presence_rules(v) for k, v in node.items()
                if k not in ("required", "dependentRequired", "if", "then", "else")}
    if isinstance(node, list):
        return [drop_presence_rules(v) for v in node]
    return node


def message_name(schema, direction, msg):
    """The $defs name of the message that `msg` is, by the fields that tell
    messages apart (t, code, op, phase), or None."""
    for ref in schema["$defs"][direction]["oneOf"]:
        name = ref["$ref"].rsplit("/", 1)[1]
        props = schema["$defs"][name]["properties"]
        keys = [k for k in ("t", "code", "op", "phase") if k in props]
        if all(msg.get(k) == props[k]["const"] if "const" in props[k]
               else msg.get(k) in props[k]["enum"] for k in keys):
            return name
    return None


def explain(schema, direction, msg, partial=False):
    """Why `msg` does not fit: the errors against the message it names, which
    say more than "not valid under any of the given schemas"."""
    name = message_name(schema, direction, msg)
    if name is None:
        keys = {k: msg[k] for k in ("t", "code", "op", "phase") if k in msg}
        return f"no message {keys} in {direction}"
    v = validator(schema, name, partial)
    err = jsonschema.exceptions.best_match(v.iter_errors(msg))
    if err is None:
        return f"fits {name} but also another message"
    return f"{name}: {err.message} (at {'/'.join(map(str, err.absolute_path)) or 'top'})"


def check_refuses_unknown(schema):
    robot = validator(schema, "robot_to_host")
    host = validator(schema, "host_to_robot")
    good = {"t": "pong", "n": 7}
    assert robot.is_valid(good), explain(schema, "robot_to_host", good)
    for bad in [{"t": "pong", "n": 7, "extra": 1},
                {"t": "no_such_type"},
                {"t": "evt", "code": "no_such_event", "s": 1},
                {"t": "ack", "id": 1, "ok": False},          # a refusal needs why
                {"t": "ack", "id": 1, "ok": False, "why": "no_such_reason"},
                {"t": "set", "k": "no_such_key", "v": 1, "u": "", "layer": "run"}]:
        assert not robot.is_valid(bad), f"schema accepts {bad}"
    for bad in [{"t": "cmd", "id": 1, "op": "no_such_op"},
                {"t": "cmd", "id": 1, "op": "jog", "dir": 2},
                {"t": "ping", "n": 1, "extra": True}]:
        assert not host.is_valid(bad), f"schema accepts {bad}"


def readme_examples():
    """(direction, text) of every example in the README's protocol tables."""
    text = README.read_text(encoding="utf-8")
    section = text.split("\n## Host protocol\n", 1)[1].split("\n## ", 1)[0]
    direction, found = None, []
    for line in section.splitlines():
        if line.startswith("Host to robot:"):
            direction = "host_to_robot"
        elif line.startswith("Robot to host:"):
            direction = "robot_to_host"
        elif line.startswith("| Setting"):
            direction = None  # the speed settings table holds no messages
        m = re.match(r"\| `(\{.*?\})` \|", line)
        if m and direction:
            found.append((direction, m.group(1)))
    assert len(found) >= 20, f"only {len(found)} examples found in {README}"
    return found


def parse_example(text):
    """The example as an object, and whether it leaves values out. A value
    shown as … stands for any value of that field."""
    partial = "…" in text
    text = text.replace("{…}", f'"{PLACEHOLDER}"').replace('"…"', f'"{PLACEHOLDER}"')
    text = re.sub(r":…", f':"{PLACEHOLDER}"', text)
    text = text.replace(",…", "")
    return json.loads(text), partial


def check_readme(schema, seen):
    failures = []
    for direction, text in readme_examples():
        msg, partial = parse_example(text)
        shown = {k: v for k, v in msg.items() if v != PLACEHOLDER}
        v = validator(schema, direction, partial)
        name = message_name(schema, direction, msg)
        if not v.is_valid(shown):
            failures.append(f"README {text}: {explain(schema, direction, shown, partial)}")
            continue
        unknown = [k for k in msg if name is None
                   or k not in schema["$defs"][name]["properties"]]
        if unknown:
            failures.append(f"README {text}: fields not in the schema: {unknown}")
            continue
        seen.add(name)
    return failures


def check_wire(schema, path, seen):
    validators = {d: validator(schema, d) for d in DIRECTIONS.values()}
    failures, count = [], 0
    for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if not line:
            continue
        direction = DIRECTIONS.get(line[:1])
        assert direction and line[1:2] == " ", f"{path}:{number}: no direction mark"
        msg = json.loads(line[2:])
        if msg.get("t") == "sim":
            continue
        count += 1
        v = validators[direction]
        if v.is_valid(msg):
            seen.add(message_name(schema, direction, msg))
        elif len(failures) < 20:
            failures.append(f"{path.name}:{number}: {line[2:]}\n    "
                            f"{explain(schema, direction, msg)}")
        else:
            failures.append(None)
    return failures, count


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    parser.add_argument("--wire", action="append", default=[], type=pathlib.Path,
                        help="wire log to check (see above)")
    args = parser.parse_args()

    schema = json.loads(SCHEMA.read_text(encoding="utf-8"))
    Draft202012Validator.check_schema(schema)
    check_refuses_unknown(schema)

    from_readme, from_wire = set(), set()
    failures = check_readme(schema, from_readme)
    lines = 0
    for path in args.wire:
        assert path.exists(), f"{path} is missing: the test that writes it has not run"
        more, count = check_wire(schema, path, from_wire)
        failures += more
        lines += count
    if failures:
        shown = [f for f in failures if f is not None]
        print("\n".join(shown))
        print(f"FAILED: {len(failures)} examples or lines do not fit {SCHEMA.name}")
        return 1

    messages = {r["$ref"].rsplit("/", 1)[1] for d in DIRECTIONS.values()
                for r in schema["$defs"][d]["oneOf"]}
    print(f"{len(readme_examples())} README examples and {lines} wire lines fit the schema")
    if args.wire:
        print(f"In the README but not in the wire logs: "
              f"{', '.join(sorted(from_readme - from_wire)) or '-'}")
    print(f"In neither: {', '.join(sorted(messages - from_readme - from_wire)) or '-'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
