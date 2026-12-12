#!/usr/bin/env python3
"""PostToolUse and PostToolUseFailure hook: record each tool call and a short
copy of its result or error.

The claim check (claim_check.md) reads this log, because hook input in cloud
threads carries no transcript. A message Claude sends is checked before it
goes; once sent, it is logged as a record of what Claude said or asked (such
as "I asked the project chat to ..."), not as proof of its content. Failures
are kept because an error such as "access denied" is the evidence for a claim like "I can't reach GitHub".
A message's opening words are also kept whole in text_start, because the
decision summary check (decision_summary_check.py) looks for its opening label
and the shortened input can cut it off.
"""
import json
import pathlib
import sys
import time

LOG_DIR = pathlib.Path("/tmp/claimcheck")
SKIP = {"update_progress_checklist", "react", "unreact"}


def short(value, limit):
    text = value if isinstance(value, str) else json.dumps(value, ensure_ascii=False)
    return text if len(text) <= limit else text[:limit] + " …[cut]"


def main():
    hook = json.load(sys.stdin)
    name = hook.get("tool_name", "")
    if name.startswith("mcp__hearthbot__") and name.split("__")[-1] in SKIP:
        return
    record = {
        "time": time.strftime("%H:%M:%S"),
        "agent_id": hook.get("agent_id"),
        "tool": name,
        "input": short(hook.get("tool_input"), 400),
        "result": short(hook["error"] if "error" in hook else hook.get("tool_response"), 1500),
        "failed": "error" in hook,
    }
    tool_input = hook.get("tool_input")
    if name.startswith("mcp__hearthbot__") and isinstance(tool_input, dict) \
            and isinstance(tool_input.get("text"), str):
        record["text_start"] = tool_input["text"][:200]
    LOG_DIR.mkdir(parents=True, exist_ok=True)
    with (LOG_DIR / f"log-{hook.get('session_id', 'unknown')}.jsonl").open("a") as log:
        log.write(json.dumps(record, ensure_ascii=False) + "\n")


if __name__ == "__main__":
    main()
