"""The host protocol: JSON Lines of at most 256 bytes.

The reference is firmware/README.md, "Host protocol", and the JSON Schema in
firmware/protocol/protocol.schema.json. This module only encodes, decodes
and names things; it keeps no state.
"""
from __future__ import annotations

import json
from datetime import datetime

PROTO = 1
MAX_LINE = 256  # bytes, without the newline

# Sample flags (`f` of a `d` line).
F_NOT_FOR_FIT = 1
F_LATE = 2
F_BAD = 4
F_GAP = 8
F_UNPAIRED = 16
# Not stored by the robot: taken in Stopped, Idle, Held, Complete or Aborted
# with the motor still (firmware, Stuart's rule of 29 Nov: "If we are in a hold
# state or whatever and aren't looking at them then we shouldn't" store them).
# The laptop shows these live and leaves them out of the run folder too.
F_NOT_STORED = 32

# PackML state names as the robot sends them, and the words the dashboard
# shows (design document, HMI rules: Hold, Stop and Abort shown as Paused,
# Stopped and Fault; acting states end in an ellipsis).
STATE_LABEL = {
    "Idle": "Ready",
    "Starting": "Starting…",
    "Execute": "Running",
    "Holding": "Pausing…",
    "Held": "Paused",
    "Unholding": "Resuming…",
    "Suspending": "Suspending…",
    "Suspended": "Suspended",
    "Unsuspending": "Resuming…",
    "Completing": "Finishing…",
    "Complete": "Finished",
    "Stopping": "Stopping…",
    "Stopped": "Stopped",
    "Aborting": "Fault",
    "Aborted": "Fault",
    "Clearing": "Clearing…",
    "Resetting": "Self-check…",
}

FAULT_STATES = {"Aborting", "Aborted", "Clearing"}

# Fault codes (faults.cpp) and what each means, from firmware/README.md
# ("Robot to host", fault row) where it says, else from the code's name.
FAULT_TEXT = {
    "none": "Stopped by the dashboard's Abort; no fault was found.",
    "torque_limit": "The load cell torque went over the torque limit.",
    "following_error": "The dial angle fell too far behind the motor steps.",
    "load_cell_data": "The load cell sent bad or late data.",
    "encoder": "The encoder sent bad or late data.",
    "driver": "The motor driver reported a fault.",
    "driver_comm": "The motor driver does not answer over UART while its supply is on.",
    "sample_log": "The sample log could not keep up.",
    "motion_timeout": "A move took longer than its time limit.",
    "stop_button": "Hardware Stop button pressed, or the 12 V supply is off.",
    "reset_reason": "The robot restarted for a reason that needs a check.",
    "self_test": "The self-test failed.",
    "tare": "The load cell tare is too far from its reference.",
    "driver_settings": "The driver refused its settings and wrote none of them. Change the setting, then Clear.",
    "step_generator": "The step pulse generator did not start or refused a move: a firmware error, not wiring.",
    "lc_noise": "The load cell noise is over its limit.",
    "run_store": "The robot could not make the run's file in its flash, so the run did not start; the motor "
                 "driver was not yet enabled. If its flash is full, Format run storage, under Settings, makes room.",
}

# The fault codes in the order of their bits: the fault FAULT_CODES[n] sets
# bit n of a fault record's `bits` (firmware faults.h, enum Fault and
# faultBit(); the schema's evt_fault lists the codes in the same order). The
# record's `fault` is the fault that stopped the robot, the "first out"
# (the lowest bit if several came in one pass, Machine::abortWith); `bits`
# holds every fault raised since the last Clear that succeeded, which may
# include faults from before this stop (Machine: faultBits_).
FAULT_CODES = ("none", "torque_limit", "following_error", "load_cell_data", "encoder", "driver",
               "driver_comm", "sample_log", "motion_timeout", "stop_button", "reset_reason", "self_test",
               "tare", "driver_settings", "step_generator", "lc_noise", "run_store")


def fault_codes(bits: int) -> list[str]:
    """The codes of the faults set in a fault record's `bits`, in bit order."""
    return [code for n, code in enumerate(FAULT_CODES) if bits >> n & 1]


def fault_summary(rec: dict) -> str:
    """The first-out fault, then the others on record: `encoder (also self_test)`."""
    first = rec.get("fault")
    others = [c for c in fault_codes(int(rec.get("bits") or 0)) if c != first]
    return f"{first} (also {', '.join(others)})" if others else str(first)


# Fit results of a reading (`fit` of `done` and of the `reading` event).
# Run storage on the robot (`storage` event, firmware/README.md).
FS_TEXT = {
    "ready": "Runs are stored on the robot.",
    "formatted": "Runs are stored on the robot. Its storage was formatted at this start (as on a new board) "
                 "or by Format run storage.",
    "damaged": "Runs are not stored on the robot: its file system is there but does not mount. The robot "
               "never formats it by itself; Format run storage makes it usable.",
    "failed": "Runs are not stored on the robot: its storage partition is missing or cannot be read, or a "
              "format failed.",
}
CK_TEXT = {
    "valid": "a checkpoint of run {run}{ended}",
    "none": "no checkpoint: no run was saved yet",
    "damaged": "the checkpoint is damaged",
    "other_version": "the checkpoint was written by firmware with another checkpoint format",
}
FIT_TEXT = {
    "ok": "fit",
    "no_contact": "no contact: the turn reached its end without the stop rise",
    "too_few_points": "too few samples to fit",
    "no_breakpoint": "no breakpoint found",
    "out_of_range": "breakpoint outside the samples",
    "too_long": "too many samples to fit",
    "line_check": "rejected by the line check",
    "slope_check": "rejected by the slope check",
}

# Refusal reasons of `ack` (firmware/README.md and the schema).
WHY_TEXT = {
    "wrong_state": "not accepted in this state",
    "bad_command": "the robot could not read the command",
    "busy": "a move, a save to the robot's flash or another storage job is under way",
    "no_storage": "the robot's flash file system did not mount, so it stores no runs",
    "flash_full": "the robot's flash has no room for a whole run (2.0 MB); Format run storage, under Settings, "
                  "makes room",
    "save_failed": "the robot could not write its flash",
    "log_unsaved": "the last save of a run to the robot's flash failed and the robot still holds its records; "
                   "the next Start stores them, or Format run storage deletes them",
    # run_resume refusals (firmware/README.md, `run_resume`); RESUME_TEXT words them in full
    "no_checkpoint": "the robot found no checkpoint for a run",
    "checkpoint_damaged": "both copies of the robot's checkpoint failed their check",
    "checkpoint_version": "the checkpoint was saved by another firmware version, which this one does not read",
    "run_ended": "the robot's checkpoint says the run has ended",
    "zero_not_set": "the checkpoint holds no dial position: a firmware error",
    "too_fast": "faster than the maximum dial speed",
    "stop_too_small": "the stop rise is below one load cell count",
    "out_of_range": "value out of range",
    "dial_position_not_set": "set the dial position first",
    "trial_wheels": "a trial combination needs one number for each wheel",
    "trial_out_of_range": "a trial number is not on the dial",
    "trials_full": "the list holds 16 trial combinations",
    "wheels_not_offered": "that wheel count is not one this hold offers",
    "updating": "a firmware update is being written",
    "update_pending": "the new firmware has not confirmed itself yet",
    "restarting": "the robot is restarting",
    "not_readable": "that driver register cannot be read",
    "no_answer": "the motor driver does not answer (12 V off, or the Stop button pressed)",
}

# Why a save, or the making of a run file, failed (`save` and `run_file`).
SAVE_WHY_TEXT = {
    "flash_full": "the robot's flash is full",
    "save_failed": "the robot could not write its flash",
}

# Why a resume was refused (`run_resume` event, `why`): the condition, then
# what to do next (NUREG-0700 via the HMI review; the mock-up's texts, v43).
RESUME_TEXT = {
    "no_checkpoint": "The robot found no checkpoint for this run.",
    "checkpoint_damaged": "Both copies of the robot's checkpoint failed their check.",
    "checkpoint_version": "The checkpoint was saved by another firmware version, and this firmware does not read it.",
    "run_ended": "The robot's checkpoint says this run has ended.",
    "zero_not_set": "The checkpoint holds no dial position. This is a firmware error.",
    "encoder_changed": "The angle sensor reports a different number of counts per turn than when the run started.",
    "dial_moved": "The dial is not where the last save saw it, as after a power cut during a move.",
    "motor_running": "The motor was turning when the robot checked.",
    "run_file_missing": "The run's file is missing from the robot's flash.",
    "run_file_damaged": "The run's file in flash is damaged.",
    "run_file_unreadable": "The run's file in flash cannot be read.",
    "run_file_short": "The run's file in flash holds less than the checkpoint says.",
    "procedure_rejected": "The procedure could not take up its place in the run. This is a firmware error.",
    "settings_invalid": "The run's settings could not be restored: one is unknown to this firmware or out of range, "
                        "as after a firmware update.",
    "no_storage": "The robot's flash file system did not mount.",
}
# Why a copy of a stored run did not finish: the robot's names from `run_read`
# and `run_copied` (firmware/README.md) and the laptop's own (copies.py).
COPY_WHY_TEXT = {
    "not_found": "the robot has no such run any more",
    "run_open": "the run is in progress, so its file is not finished",
    "read_failed": "the robot could not read the run's file",
    "copy_mismatch": "the copy's size or CRC-32 differed from the robot's file twice",
    "wrong_state": "the robot went on, so it stopped sending the file",
    "busy": "the robot was busy with another storage job",
    "no_storage": "the robot's flash file system did not mount",
    "list_failed": "the robot could not read its flash directory",
    "not_listed": "the robot lists its runs only when stopped, and this dashboard has not listed them since it "
                  "started",
    "stopped": "the read was stopped (run_read_stop)",
    "cancelled": "Stop was pressed",
    "disk_full": "the laptop disk is full",
    "disk_error": "the laptop could not write the copy",
    "no_answer": "the robot stopped answering",
    "out_of_order": "a part of the file arrived out of order",
    "bad_line": "a part of the file arrived damaged",
    "short": "the robot sent fewer bytes than its file has",
}
RESUME_RETRY = {"motor_running": "Make sure nothing turns the dial, then press Resume to check again, or end the run."}
# Refusals whose way on is to set the dial position in a Manual session:
# with it set since the start, the resume uses it and skips the dial check.
RESUME_NEEDS_DIAL = {
    "dial_moved": RESUME_TEXT["dial_moved"],
    "not_set:resume_tol_mdeg": "The robot cannot check where the dial stands: the robot setting resume_tol_mdeg is "
                               "not set (its value waits for a bench measurement).",
    "dial_position_not_set": "The dial angle comes from the motor step count, so the dial position must be set again "
                             "after a restart.",
}


def resume_text(why: str | None) -> str:
    """A refused resume in full: the condition and the next step."""
    if why in RESUME_NEEDS_DIAL:
        return RESUME_NEEDS_DIAL[why] + " Set the dial position, then resume, or end the run."
    if why in RESUME_TEXT:
        nxt = RESUME_RETRY.get(why) or ("End the run. The laptop keeps the data it received."
                                        if why.startswith("run_file") else "End the run. Its data is kept.")
        return f"{RESUME_TEXT[why]} {nxt}"
    # the reason of a refused Start, as an `ack` gives it
    return f"The robot did not start the run: {why_text(why)}. Resume tries again; End run ends the run."


def why_text(why: str | None) -> str:
    """Plain words for an `ack` refusal reason."""
    if not why:
        return ""
    for prefix, words in (("not_set:", "not set: "), ("over_limit:", "above its machine limit: "),
                          ("under_limit:", "below its lowest allowed value: "),
                          ("conflict:", "conflicts with ")):
        if why.startswith(prefix):
            return words + why[len(prefix):]
    return WHY_TEXT.get(why, why)


def host_time() -> str:
    """The laptop's clock for `start`: the robot has no clock, so this is the
    only wall-clock time in the run's file (`host_time` in its header). RFC
    3339 date and time with the offset from UTC, 29 characters, inside the
    20 to 35 the robot takes (firmware/README.md, `start`)."""
    return datetime.now().astimezone().isoformat(timespec="milliseconds")


class LineTooLong(ValueError):
    pass


def encode(msg: dict) -> bytes:
    """One message as a line, newline included."""
    line = json.dumps(msg, separators=(",", ":"), ensure_ascii=True)
    if len(line) > MAX_LINE:
        raise LineTooLong(f"{len(line)} bytes: {line[:60]}…")
    return line.encode("ascii") + b"\n"


def decode(line: bytes) -> dict | None:
    """A received line as a message, or None when it is not one JSON object."""
    line = line.strip()
    if not line.startswith(b"{"):
        return None
    try:
        msg = json.loads(line)
    except (ValueError, UnicodeDecodeError):
        return None
    return msg if isinstance(msg, dict) and isinstance(msg.get("t"), str) else None


def kind(msg: dict) -> str:
    """`t`, or `evt:<code>` for events: the name the console filters on."""
    t = msg.get("t", "?")
    return f"evt:{msg.get('code')}" if t == "evt" else t
