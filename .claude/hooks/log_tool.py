#!/usr/bin/env python3
"""PostToolUse and PostToolUseFailure hook: record each tool call and a short
copy of its result or error.

The claim check (claim_check.md) reads this log, because hook input in cloud
threads carries no transcript. Messages Claude sends are left out: they are
what the check reviews, not evidence. Failures are kept because an error such as
"access denied" is the evidence for a claim like "I can't reach GitHub".
"""
import json
import pathlib
import sys
import time

LOG_DIR = pathlib.Path("/tmp/claimcheck")
OUTGOING = {"post_message", "request_decision", "message_coordinator", "message_thread",
            "edit_message", "update_progress_checklist", "react", "unreact"}


def short(value, limit):
    text = value if isinstance(value, str) else json.dumps(value, ensure_ascii=False)
    return text if len(text) <= limit else text[:limit] + " …[cut]"


def main():
    hook = json.load(sys.stdin)
    name = hook.get("tool_name", "")
    if name.startswith("mcp__hearthbot__") and name.split("__")[-1] in OUTGOING:
        return
    record = {
        "time": time.strftime("%H:%M:%S"),
        "agent_id": hook.get("agent_id"),
        "tool": name,
        "input": short(hook.get("tool_input"), 400),
        "result": short(hook["error"] if "error" in hook else hook.get("tool_response"), 1500),
        "failed": "error" in hook,
    }
    LOG_DIR.mkdir(parents=True, exist_ok=True)
    with (LOG_DIR / f"log-{hook.get('session_id', 'unknown')}.jsonl").open("a") as log:
        log.write(json.dumps(record, ensure_ascii=False) + "\n")


if __name__ == "__main__":
    main()
