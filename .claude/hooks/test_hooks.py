"""Tests of the thread hooks. Run: python3 -m pytest -q .claude/hooks"""
import json
import os
import pathlib
import subprocess
import sys
import uuid

import pytest

HERE = pathlib.Path(__file__).resolve().parent
LOG_DIR = pathlib.Path("/tmp/claimcheck")
SUMMARY = ("**What you're deciding:** whether the corrected dial holder requirements "
           "become the baseline.\n- Approve: step 3 starts.\n- Send back: I fix what you name.")


def run(script, hook, home=None):
    env = dict(os.environ, HOME=str(home)) if home else None
    return subprocess.run([sys.executable, str(HERE / script)], input=json.dumps(hook),
                          capture_output=True, text=True, env=env, timeout=30)


@pytest.fixture
def session():
    sid = f"test-{uuid.uuid4()}"
    yield sid
    (LOG_DIR / f"log-{sid}.jsonl").unlink(missing_ok=True)


def log(session, tool, tool_input, failed=False):
    """Log one call the way Claude Code does: through log_tool.py."""
    hook = {"session_id": session, "tool_name": tool, "tool_input": tool_input}
    if failed:
        hook["error"] = "failed"
    else:
        hook["tool_response"] = "ok"
    assert run("log_tool.py", hook).returncode == 0


def post(session, text, failed=False):
    log(session, "mcp__hearthbot__post_message", {"text": text}, failed)


def card(session):
    """Ask the check about a card; on a pass, log the card as posted."""
    tool = "mcp__hearthbot__request_decision"
    tool_input = {"question": "Approve the corrected requirements?", "options": []}
    result = run("decision_summary_check.py",
                 {"session_id": session, "tool_name": tool, "tool_input": tool_input})
    if result.returncode == 0:
        log(session, tool, tool_input)
    return result


def test_summary_right_above_card_passes(session):
    post(session, SUMMARY)
    assert card(session).returncode == 0


def test_label_with_curly_apostrophe_and_long_attachments_passes(session):
    log(session, "mcp__hearthbot__post_message",
        {"attached_outputs": [{"kind": "file", "ref": "/mnt/project-files/x" * 60}],
         "text": "What you’re deciding: whether to print the dial holder."})
    assert card(session).returncode == 0


def test_lookup_between_summary_and_retried_card_passes(session):
    # The claim check held the first try of the card; Claude looked something up.
    post(session, SUMMARY)
    log(session, "Bash", {"command": "cat docs/design/rig-v2/dial-holder/requirements.md"})
    assert card(session).returncode == 0


def test_card_with_no_message_is_held(session):
    result = card(session)
    assert result.returncode == 2
    assert "no message has been posted" in result.stderr


def test_approving_label_for_a_document_passes(session):
    post(session, "**What you're approving:** the gripper's 14 requirements. Check that the "
                  "ones from your words say what you meant.")
    assert card(session).returncode == 0


def test_card_after_a_report_without_the_label_is_held(session):
    post(session, "Requirements are corrected. Three numbers changed after the recheck.")
    result = card(session)
    assert result.returncode == 2
    assert "does not open with" in result.stderr


def test_label_buried_inside_a_message_is_held(session):
    post(session, "Here is the update. What you're deciding: the requirements.")
    assert card(session).returncode == 2


def test_second_card_under_one_summary_is_held(session):
    post(session, SUMMARY)
    assert card(session).returncode == 0
    result = card(session)
    assert result.returncode == 2
    assert "card or widget" in result.stderr


def test_widget_between_summary_and_card_is_held(session):
    post(session, SUMMARY)
    log(session, "mcp__hearthbot__post_widget", {"widget": "message_compose_v1"})
    assert card(session).returncode == 2


def test_failed_summary_is_held(session):
    post(session, SUMMARY, failed=True)
    result = card(session)
    assert result.returncode == 2
    assert "did not go through" in result.stderr


def test_messages_to_other_claudes_do_not_count_as_posts(session):
    post(session, SUMMARY)
    log(session, "mcp__hearthbot__message_coordinator", {"text": "Card coming in my thread."})
    assert card(session).returncode == 0


def test_installer_adds_both_checks_once_and_keeps_other_hooks(tmp_path):
    settings = tmp_path / ".claude" / "settings.json"
    settings.parent.mkdir()
    other = {"matcher": "Bash", "hooks": [{"type": "command", "command": "echo other"}]}
    settings.write_text(json.dumps({"hooks": {"PreToolUse": [other]}}))
    for _ in range(2):
        assert run("thread_hooks.py", {}, home=tmp_path).returncode == 0
    pre = json.loads(settings.read_text())["hooks"]["PreToolUse"]
    assert pre[0] == other
    assert [g["matcher"] for g in pre[1:]] == [
        r"^mcp__hearthbot__(post_message|request_decision|message_coordinator|message_thread|edit_message)$",
        r"^mcp__hearthbot__request_decision$"]
    check = pre[2]["hooks"][0]
    assert check["onFailure"] == "block"
    assert "decision_summary_check.py" in check["command"]
