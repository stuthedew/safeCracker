#!/usr/bin/env python3
"""Install the claim check into ~/.claude/settings.json for this session.

Stuart's cloud environment runs this file at the start of every thread (its
setup script adds a SessionStart hook that looks for
.claude/hooks/thread_hooks.py). Claude Code reloads settings while running, so
the hooks apply from the thread's first message.

Hooks:
- PostToolUse and PostToolUseFailure: log_tool.py records every tool call and
  its result or error.
- PreToolUse on outgoing messages: an agent hook reads that log and holds a
  message with an unchecked claim (prompt in claim_check.md).
- PreToolUse on decision cards: decision_summary_check.py reads the same log
  and holds a card unless a plain summary was posted immediately above it
  (project rule 9). A crash of that script holds the card too.

Running it again replaces its own hooks and leaves every other hook alone.
"""
import json
import pathlib

HERE = pathlib.Path(__file__).resolve().parent
SETTINGS = pathlib.Path.home() / ".claude" / "settings.json"
MARKER = "safecracker-claim-check"
OUTGOING = r"^mcp__hearthbot__(post_message|request_decision|message_coordinator|message_thread|edit_message)$"
CARD = r"^mcp__hearthbot__request_decision$"


def ours(group):
    return any(MARKER in json.dumps(hook) for hook in group.get("hooks", []))


def main():
    settings = json.loads(SETTINGS.read_text()) if SETTINGS.exists() else {}
    hooks = settings.setdefault("hooks", {})
    prompt = (HERE / "claim_check.md").read_text()
    log = {"matcher": "*", "hooks": [{
        "type": "command", "async": True,
        "command": f"python3 '{HERE / 'log_tool.py'}' # {MARKER}"}]}
    wanted = {
        "PostToolUse": [log],
        "PostToolUseFailure": [log],
        "PreToolUse": [
            {"matcher": OUTGOING, "hooks": [{
                "type": "agent", "timeout": 90, "statusMessage": "Checking claims before sending",
                "prompt": f"<!-- {MARKER} -->\n{prompt}"}]},
            {"matcher": CARD, "hooks": [{
                "type": "command", "timeout": 30, "onFailure": "block",
                "command": f"python3 '{HERE / 'decision_summary_check.py'}' # {MARKER}"}]},
        ],
    }
    for event, groups in wanted.items():
        hooks[event] = [g for g in hooks.get(event, []) if not ours(g)] + groups
    SETTINGS.parent.mkdir(parents=True, exist_ok=True)
    SETTINGS.write_text(json.dumps(settings, indent=2) + "\n")


if __name__ == "__main__":
    main()
