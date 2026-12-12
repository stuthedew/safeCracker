#!/usr/bin/env python3
"""PreToolUse hook on request_decision: hold a decision card unless a plain
summary sits immediately above it.

Stuart, 12 Dec 2026 03:28Z: "Always give me a best practice technical writing
for humans summary of what I'm deciding immediately above the decision card so
I can understand what I'm deciding. I get lost in all you write". Project rule 9
says what the summary contains. Because he said "always", the check is a
command hook, which Claude Code runs every time, rather than a line Claude may
judge does not apply (https://code.claude.com/docs/en/best-practices,
"Deterministic and non-deterministic instructions").

The check reads the tool log that log_tool.py writes. It passes only when the
last message posted in the thread is a post_message that went through and
opens with "What you're deciding:" or "What you're approving:" (the second
fits a card that approves a document). A card or another post since that summary
means the summary is missing or no longer sits above this card. The log is
written in the background after each call, so a failing check waits up to
2 seconds for a summary sent just before the card to land.

It checks where the summary is, not how well it is written; rule 9 covers that.
Tests: python3 -m pytest -q .claude/hooks
"""
import json
import pathlib
import re
import sys
import time

LOG_DIR = pathlib.Path("/tmp/claimcheck")
LABELS = ("what you're deciding:", "what you're approving:")
# Calls that put something new in the thread, so between a summary and its card.
VISIBLE = {"post_message", "request_decision", "post_widget"}


def opens_with_label(text):
    text = text.replace("’", "'")
    text = re.sub(r"^[\s*_#>]+", "", text)
    return text.lower().startswith(LABELS)


def last_visible(log_path):
    """The newest log record of a call that put something in the thread."""
    if not log_path.exists():
        return None
    for line in reversed(log_path.read_text().splitlines()):
        try:
            record = json.loads(line)
        except ValueError:
            continue
        tool = record.get("tool", "")
        if tool.startswith("mcp__hearthbot__") and tool.split("__")[-1] in VISIBLE:
            return record
    return None


def problem(log_path):
    """None when the summary is in place, otherwise what is wrong."""
    record = last_visible(log_path)
    if record is None:
        return "no message has been posted in this thread yet"
    kind = record["tool"].split("__")[-1]
    if kind != "post_message":
        return "the last thing posted is a card or widget, not a summary"
    if record.get("failed"):
        return "the last summary did not go through"
    if not opens_with_label(record.get("text_start", "")):
        return "the last message posted does not open with \"What you're deciding:\" or \"What you're approving:\""
    return None


def main():
    hook = json.load(sys.stdin)
    log_path = LOG_DIR / f"log-{hook.get('session_id', 'unknown')}.jsonl"
    found = problem(log_path)
    for _ in range(4):
        if found is None:
            break
        time.sleep(0.5)
        found = problem(log_path)
    if found is None:
        return 0
    sys.stderr.write(
        f"Card held by the decision summary check: {found}. Stuart asked for a plain "
        "summary immediately above every decision card (project rule 9). Post it first "
        "with post_message, opening with \"What you're deciding:\" (or \"What you're approving:\" "
        "for a document), then post the card "
        "with nothing in between.\n")
    return 2


if __name__ == "__main__":
    sys.exit(main())
