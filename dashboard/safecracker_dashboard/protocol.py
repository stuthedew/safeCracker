"""The host protocol: JSON Lines of at most 256 bytes.

The reference is firmware/README.md, "Host protocol", and the JSON Schema in
firmware/protocol/protocol.schema.json. This module only encodes, decodes
and names things; it keeps no state.
"""
from __future__ import annotations

import json
from datetime import datetime

# 2 since 7 Dec 2026: dial angles as whole 0.001 degrees (am, xm).
PROTO = 2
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
# What each fault means to the person at the robot: a plain title, what
# happened and its likely causes, and one short action. The banner shows the
# title and the action and keeps the rest behind Details: an alarm needs a
# defined operator response (ISA-18.2 rationalization; EEMUA 191), each
# sentence carries one idea (Google Technical Writing One; PlainLanguage.gov),
# and secondary information waits one step away (NN/g, progressive disclosure).
FAULT_HELP = {
    "none": ("Stopped by the dashboard's Abort",
            "No fault was found.",
            "Press Clear fault, then Reset."),
    "torque_limit": ("Dial torque over the limit",
                    "The load cell measured more torque than the torque limit, so the motor stopped.",
                    "Free the dial, then press Clear fault."),
    "following_error": ("Dial fell behind the motor",
                       "The dial lagged the motor's steps by more than the following-error limit.",
                       "Check that the dial turns freely, then press Clear fault."),
    "load_cell_data": ("Load cell readings missing or bad",
                      "The load cell readings failed their checks.",
                      "Check the load cell wires, then press Clear fault."),
    "encoder": ("Angle sensor not reading",
               "The angle sensor's readings failed their checks.",
               "Check its cable and magnet, then press Clear fault."),
    "driver": ("Motor driver reported a fault",
              "The motor driver (TMC2209) reported a fault.",
              "Let it cool and check the motor wires, then press Clear fault."),
    "driver_comm": ("Motor driver not answering",
                   "The motor driver (TMC2209) does not answer on its serial wire while its supply is on.",
                   "Check its serial wire, then press Clear fault."),
    "sample_log": ("Sample memory write failed",
                  "A write to the FRAM sample memory failed its check, so samples may be lost.",
                  "Check the FRAM chip's wires, then press Clear fault."),
    "motion_timeout": ("A move took too long",
                      "A move ran longer than its expected time plus its margin.",
                      "Check that the dial turns freely, then press Clear fault."),
    "stop_button": ("Stop button pressed, or 12 V off",
                   "The motor has no power: the hardware Stop button is pressed, or the 12 V supply is off.",
                   "Release Stop and switch on 12 V, then press Clear fault."),
    "reset_reason": ("Robot restarted unexpectedly",
                    "The robot restarted without being asked to.",
                    "Press Clear fault to go on."),
    "self_test": ("Self-test failed",
                 "At Reset, a part did not pass its check.",
                 "Check the motor driver, angle sensor and load cell, then press Clear fault."),
    "tare": ("Load cell zero out of range",
            "At Start, the load cell's no-load reading was further from its reference than the tare tolerance (lc_tare_tol).",
            "Take any load off the dial, then press Clear fault."),
    "driver_settings": ("Motor driver refused its settings",
                       "Two driver settings conflict, so the driver wrote none of them.",
                       "Change the setting, then press Clear fault."),
    "step_generator": ("Motor step pulses did not start",
                      "The firmware could not start or use the step pulse generator. This is a firmware error, not wiring.",
                      "Restart the robot."),
    "lc_noise": ("Load cell too noisy",
                "At Start, the load cell noise was over its limit (lc_noise_lim).",
                "Keep the rig still, then press Clear fault."),
    "run_store": ("Run file not made",
                 "The robot could not make the run's file in its flash, so the run did not start. The motor driver was not enabled.",
                 "Make room with Format run storage, then press Clear fault."),
}
# The single cause the robot gives in a fault record's `why` (firmware
# README, fault record; schema evt_fault). Each replaces the fault's general
# text, so the banner names the one cause the robot found instead of a list
# of possible ones. stop_button's supply_off is the one cause the robot
# cannot narrow: the button opens the motor supply, so a pressed button and
# a 12 V supply that is off read the same.
FAULT_WHY = {
    # AS5600 angle sensor. STATUS bits MD, ML, MH: AS5600 datasheet p. 20.
    # The bus causes come from the address sent alone after a failure
    # (ESP-IDF i2c_master_probe: NACK or timeout).
    ("encoder", "no_answer"): ("Angle sensor not answering",
                               "No chip answered at the angle sensor's (AS5600) I2C address.",
                               "Check its cable, then press Clear fault."),
    ("encoder", "bus_stuck"): ("Angle sensor wires held low",
                               "The angle sensor's I2C lines (SDA, SCL) did not go high, so no message could start.",
                               "Check its cable for a short to ground, then press Clear fault."),
    ("encoder", "read_failed"): ("Angle sensor read failed",
                                 "The angle sensor answered its address, but a read came back short.",
                                 "Press Clear fault. If it happens again, check its cable."),
    ("encoder", "write_failed"): ("Angle sensor kept its old settings",
                                  "The angle sensor answered but did not take its configuration (CONF register).",
                                  "Restart the robot. If it happens again, report it."),
    ("encoder", "no_magnet"): ("Angle sensor sees no magnet",
                               "The angle sensor answers but detects no magnet.",
                               "Fit the magnet over the chip, then press Clear fault."),
    ("encoder", "magnet_weak"): ("Angle sensor magnet too weak",
                                 "The magnet's field is below the sensor's range: the magnet is too far from the chip.",
                                 "Move the magnet closer to the chip, then press Clear fault."),
    ("encoder", "magnet_strong"): ("Angle sensor magnet too strong",
                                   "The magnet's field is above the sensor's range: the magnet is too close to the chip.",
                                   "Move the magnet further from the chip, then press Clear fault."),
    ("encoder", "stale"): ("Angle readings stopped",
                           "No new angle reading arrived within the age limit (enc_age_ms).",
                           "Restart the robot. If it happens again, keep the run folder and report it."),
    # HX711 load cell amplifier: saturation and DOUT after pulse 25,
    # datasheet p. 4.
    ("load_cell_data", "saturated"): ("Load cell reading off scale",
                                      "The load cell amplifier (HX711) read its full-scale value (7FFFFFh or "
                                      "800000h), sample after sample. A green (A+) or white (A-) load cell wire that is off gives this.",
                                      "Check the load cell's four wires at their connector, then press Clear fault."),
    # The excitation sense on A1 (docs/breadboard-wiring.md, wires 5a, 5b).
    ("load_cell_data", "no_excitation"): ("Load cell has no power",
                                          "No current flows through the load cell: its red (E+) or black (E-) "
                                          "wire is off or broken.",
                                          "Check the load cell's red and black wires and the 22 ohm resistor "
                                          "at E-, then press Clear fault."),
    ("load_cell_data", "dout_low"): ("Load cell amplifier data line stuck low",
                                     "The amplifier's data line (DOUT) stayed low after each read, where the "
                                     "25th clock pulse should pull it high.",
                                     "Check the amplifier's data wire (D6), then press Clear fault."),
    ("load_cell_data", "overrun"): ("Load cell read too late",
                                    "The next load cell sample was ready before the robot finished reading the "
                                    "last one, sample after sample.",
                                    "Restart the robot. If it happens again, keep the run folder and report it."),
    ("load_cell_data", "bad_samples"): ("Load cell readings bad",
                                        "The load cell amplifier (HX711) sent too many bad samples in a row "
                                        "(lc_bad_max).",
                                        "Check the load cell wires, then press Clear fault."),
    ("load_cell_data", "stale"): ("Load cell readings stopped",
                                  "No new load cell sample arrived within the age limit (lc_age_ms).",
                                  "Check the load cell amplifier's wires and power, then press Clear fault."),
    # TMC2209 DRV_STATUS (datasheet p. 34) and GSTAT (p. 21). Coil A is
    # driver outputs OA1 and OA2, coil B OB1 and OB2 (p. 10).
    ("driver", "overtemp"): ("Motor driver too hot",
                             "The motor driver shut down at its overtemperature limit.",
                             "Let it cool, then press Clear fault."),
    ("driver", "short_to_ground_a"): ("Motor coil A shorted to ground",
                                      "The motor driver found a short from a coil A wire to ground and shut down.",
                                      "Check the coil A motor wires, then press Clear fault."),
    ("driver", "short_to_ground_b"): ("Motor coil B shorted to ground",
                                      "The motor driver found a short from a coil B wire to ground and shut down.",
                                      "Check the coil B motor wires, then press Clear fault."),
    ("driver", "low_side_short_a"): ("Motor coil A short at the driver",
                                     "The motor driver found a short across its coil A low-side switch and shut down.",
                                     "Check the coil A motor wires, then press Clear fault."),
    ("driver", "low_side_short_b"): ("Motor coil B short at the driver",
                                     "The motor driver found a short across its coil B low-side switch and shut down.",
                                     "Check the coil B motor wires, then press Clear fault."),
    ("driver", "charge_pump_undervoltage"): ("Motor driver supply too low",
                                             "The motor driver's charge pump voltage fell too low.",
                                             "Check the 12 V supply, then press Clear fault."),
    ("driver", "driver_error"): ("Motor driver shut itself down",
                                 "The motor driver shut down (GSTAT drv_err), and its status no longer names why.",
                                 "Press Clear fault. If it happens again, keep the run folder and report it."),
    ("driver", "driver_reset"): ("Motor driver reset itself",
                                 "The motor driver reset and lost its settings.",
                                 "Check the 12 V supply, then press Clear fault."),
    ("driver_comm", "no_answer"): ("Motor driver not answering",
                                   "The motor driver (TMC2209) did not answer on its serial (UART) wire, with motor "
                                   "power on.",
                                   "Check the driver is seated in its socket, then press Clear fault."),
    ("driver_comm", "no_echo"): ("Motor driver serial line broken",
                                 "The robot's own request did not come back on the driver's one-wire serial line, "
                                 "so the line on the board is open or shorted.",
                                 "Check the serial line from D0 and D1 to the driver, then press Clear fault."),
    ("driver_comm", "bad_reply"): ("Motor driver replies garbled",
                                   "The motor driver replied, but its replies failed their checksum (CRC).",
                                   "Check its serial wire, then press Clear fault."),
    ("driver_comm", "wrong_chip"): ("Wrong motor driver chip",
                                    "The chip in the driver socket reports a version other than the TMC2209's "
                                    "(IOIN VERSION 21h).",
                                    "Fit a TMC2209 driver module, then press Clear fault."),
    ("driver_comm", "write_failed"): ("Motor driver ignored a setting",
                                      "The motor driver answers, but its write counter (IFCNT) did not count a "
                                      "setting written to it.",
                                      "Check its serial wire, then press Clear fault."),
    ("stop_button", "supply_off"): ("No motor power",
                                    "The motor supply behind the Stop button is off. A pressed button and a 12 V "
                                    "supply that is off read the same.",
                                    "Release the Stop button and switch on 12 V, then press Clear fault."),
    ("stop_button", "enable_open"): ("Stop button pressed",
                                     "The Stop button opened the driver's enable line while the motor was on.",
                                     "Release the Stop button, then press Clear fault."),
    ("step_generator", "not_started"): ("Step pulses did not start",
                                        "The firmware could not start the step pulse generator.",
                                        "Restart the robot. If it happens again, report it."),
    ("step_generator", "speed_refused"): ("Step pulses refused a speed",
                                          "The step pulse generator refused a speed the firmware asked for.",
                                          "Restart the robot. If it happens again, report it."),
    ("step_generator", "move_refused"): ("Step pulses refused a move",
                                         "The step pulse generator refused a move the firmware asked for.",
                                         "Restart the robot. If it happens again, report it."),
    # The sample ring (FRAM, or RAM when the FRAM chip failed at start-up).
    ("sample_log", "ring_full"): ("Sample memory full",
                                  "The sample memory held only samples not yet saved to flash, so a new sample had "
                                  "no room.",
                                  "Press Clear fault. If it happens again, keep the run folder and report it."),
    ("sample_log", "ring_closed"): ("Sample memory not open",
                                    "The sample memory did not open when the robot started.",
                                    "Restart the robot. If it happens again, report it."),
    ("sample_log", "write_check"): ("Sample memory write failed",
                                    "A record written to the sample memory read back different.",
                                    "Restart the robot. If it happens again, report it."),
    ("run_store", "flash_full"): ("Robot's flash full",
                                  "The robot's flash had no room for the new run's file. The motor driver was not "
                                  "enabled.",
                                  "Make room with Format run storage, then press Clear fault."),
    ("run_store", "save_failed"): ("Run file not written",
                                   "The robot could not write the new run's file to its flash. The motor driver was "
                                   "not enabled.",
                                   "Restart the robot. If it happens again, report it."),
    ("run_store", "no_storage"): ("Robot's flash not ready",
                                  "The robot's flash file system was not ready for the new run's file.",
                                  "Restart the robot. If it happens again, report it."),
    # The ESP32-S3's own reset reason (esp_reset_reason_t, ESP-IDF v5.5).
    ("reset_reason", "task_watchdog"): ("Robot restarted: a task stalled",
                                        "The task watchdog restarted the robot because a task stopped running.",
                                        "Press Clear fault to go on. If it happens again, keep the run folder and "
                                        "report it."),
    ("reset_reason", "interrupt_watchdog"): ("Robot restarted: interrupts blocked",
                                             "The interrupt watchdog restarted the robot because interrupts were "
                                             "blocked too long.",
                                             "Press Clear fault to go on. If it happens again, keep the run folder "
                                             "and report it."),
    ("reset_reason", "other_watchdog"): ("Robot restarted: chip watchdog",
                                         "A hardware watchdog of the chip restarted the robot.",
                                         "Press Clear fault to go on. If it happens again, keep the run folder and "
                                         "report it."),
    ("reset_reason", "watchdog"): ("Robot restarted: a task stalled",
                                   "A watchdog restarted the robot because a task stopped running.",
                                   "Press Clear fault to go on. If it happens again, keep the run folder and report "
                                   "it."),
    ("reset_reason", "panic"): ("Robot restarted after a crash",
                                "The firmware crashed, and the robot restarted.",
                                "Press Clear fault to go on. If it happens again, keep the run folder and report it."),
    ("reset_reason", "assertion"): ("Robot restarted: firmware check failed",
                                    "A check in the firmware failed, and the robot restarted. Details name its place.",
                                    "Press Clear fault to go on, and report the place."),
    ("reset_reason", "cpu_lockup"): ("Robot restarted after a crash",
                                     "The processor locked up (a double exception), and the robot restarted.",
                                     "Press Clear fault to go on. If it happens again, keep the run folder and "
                                     "report it."),
    ("reset_reason", "brownout"): ("Robot restarted: supply dipped",
                                   "The board's supply fell below its brownout limit.",
                                   "Check the board's USB or 5 V supply, then press Clear fault."),
    ("reset_reason", "power_glitch"): ("Robot restarted: supply glitch",
                                       "The chip detected a glitch on its supply and restarted.",
                                       "Check the board's USB or 5 V supply, then press Clear fault."),
    ("reset_reason", "reset_pin"): ("Robot restarted: reset button",
                                    "The board's reset pin restarted the robot, as its reset button does.",
                                    "Press Clear fault to go on."),
    ("reset_reason", "usb"): ("Robot restarted over USB",
                              "The board's USB connection restarted the robot.",
                              "Press Clear fault to go on."),
    ("reset_reason", "jtag"): ("Robot restarted by a debugger",
                               "A debugger on the board's JTAG port restarted the robot.",
                               "Press Clear fault to go on."),
    ("reset_reason", "efuse_error"): ("Robot restarted: eFuse error",
                                      "The chip restarted because of an error in its eFuse memory.",
                                      "Press Clear fault to go on. If it happens again, report it."),
    ("reset_reason", "deep_sleep"): ("Robot woke from deep sleep",
                                     "The chip restarted on leaving deep sleep, which this firmware never enters.",
                                     "Press Clear fault to go on, and report it."),
    ("reset_reason", "sdio"): ("Robot restarted over SDIO",
                               "The chip's SDIO interface restarted the robot, which this board does not use.",
                               "Press Clear fault to go on, and report it."),
    ("reset_reason", "unknown"): ("Robot restarted, cause unknown",
                                  "The chip restarted and does not say why.",
                                  "Press Clear fault to go on. If it happens again, report it."),
}
# The parts a failed self-test names in `why`, and the fault whose causes
# name each part's cause (after the colon: "encoder:no_magnet").
SELF_TEST_PARTS = {"driver": "motor driver", "encoder": "angle sensor", "load_cell": "load cell"}
SELF_TEST_CAUSES = {"driver": ("stop_button", "driver_comm"), "encoder": ("encoder",),
                    "load_cell": ("load_cell_data",)}
SELF_TEST_NO_SAMPLES = ("Load cell sent no samples",
                        "The load cell amplifier (HX711) sent no sample in the self-test's 250 ms.",
                        "Check the load cell amplifier's wires and power, then press Clear fault.")

# Why the robot keeps its samples in RAM: the FRAM chip failed at start-up
# (`fram` event; firmware safecracker.ino, framProblem). MB85RS2MTA
# datasheet: device ID p. 9, block protect p. 11.
FRAM_TEXT = {
    "no_answer": "the FRAM chip did not answer (its ID read all 00h or FFh)",
    "wrong_chip": "the chip on the FRAM's pins has another ID than a RAMXEED FRAM of 1 to 4 Mbit",
    "write_protected": "the FRAM chip stayed write-protected (block protect bits set)",
    "ring_failed": "the FRAM chip answered, but its sample ring did not open",
}


def fram_notice(why: str) -> str:
    """The one-line notice for a robot that keeps its samples in RAM."""
    cause = FRAM_TEXT.get(why, why)
    return (f"Samples are kept in RAM: {cause}. A power cut loses the samples not yet saved to flash. "
            "Check the FRAM chip, then restart the robot.")


def _lower_first(text: str) -> str:
    """Text with its first letter in lower case, unless it starts an
    abbreviation such as "FRAM"."""
    return text if text[1:2].isupper() else text[:1].lower() + text[1:]


def _part_cause(part: str, cause: str | None) -> tuple[str, str, str] | None:
    """The text of one self-test part's cause, or None."""
    if not cause:
        return None
    if part == "load_cell" and cause == "no_samples":
        return SELF_TEST_NO_SAMPLES
    for code in SELF_TEST_CAUSES.get(part, ()):
        if (code, cause) in FAULT_WHY:
            return FAULT_WHY[(code, cause)]
    return None


def fault_help(rec: dict) -> tuple[str, str, str]:
    """Title, what happened and what to do, for a fault record: the cause in
    `why` when the robot gave one, else the fault's general text."""
    code, why = rec.get("fault"), rec.get("why")
    if (code, why) in FAULT_WHY:
        return FAULT_WHY[(code, why)]
    title, what, todo = FAULT_HELP.get(code, (str(code), "", "Press Clear fault once the cause is gone."))
    if code == "self_test" and why:
        items = [p.partition(":") for p in why.split(",")]
        parts = [(p, c) for p, _, c in items if p in SELF_TEST_PARTS]
        if len(parts) == 1:
            part, cause = parts[0]
            text = _part_cause(part, cause)
            if text:
                title = f"Self-test: {_lower_first(text[0])}"
                what, todo = f"At Reset, {_lower_first(text[1])}", text[2]
            else:
                title = f"Self-test: {SELF_TEST_PARTS[part]} not answering"
                what = f"At Reset, the {SELF_TEST_PARTS[part]} did not pass its check."
                todo = f"Check the {SELF_TEST_PARTS[part]}, then press Clear fault."
        elif parts:
            names = [SELF_TEST_PARTS[p] for p, _ in parts]
            listed = ", ".join(names[:-1]) + " and " + names[-1]
            causes = [_part_cause(p, c) for p, c in parts]
            title = f"Self-test: {len(parts)} parts failed"
            if all(causes):
                what = "At Reset: " + "; ".join(_lower_first(c[0]) for c in causes if c) + "."
            else:
                what = f"At Reset, the {listed} did not pass their checks."
            todo = f"Check the {listed}, then press Clear fault."
        elif any(p == "moved" for p, _, _ in items):
            title = "Dial moved while paused"
            what = "The dial moved further than its tolerance (resume_tol_mdeg) while paused."
            todo = "Press Clear fault, then set the dial position again."
    return title, what, todo


# The one-line text of a fault, for places with room for one sentence.
FAULT_TEXT = {code: f"{title}. {what}" for code, (title, what, _) in FAULT_HELP.items()}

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


def fault_title(code: str | None) -> str:
    """The plain title of a fault code, or the code itself if it is new."""
    return FAULT_HELP.get(code, (str(code),))[0]


def record_title(rec: dict) -> str:
    """The title of a fault record, from its cause when it has one."""
    return fault_help(rec)[0]


def fault_summary(rec: dict) -> str:
    """The first-out fault's title, then the others on record:
    `Angle sensor not reading (also: Self-test failed)`."""
    first = rec.get("fault")
    others = [fault_title(c) for c in fault_codes(int(rec.get("bits") or 0)) if c != first]
    return f"{record_title(rec)} (also: {', '.join(others)})" if others else record_title(rec)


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

# The phase of the `trial` and `position` events of a Manual cycle
# (firmware/README.md, `try` and `position`).
PHASE_MANUAL = 0

# How a Manual cycle ended (`cycle` event, `end`), other than complete: the
# condition, then what to do next (NUREG-0700 via the HMI review).
CYCLE_END_TEXT = {
    "stopped": "Stopped before the end.",
    "heartbeat": "Stopped: the link to the robot went quiet for 0.5 s. Try again when it is back.",
    "fault": "Ended by a fault. Clear the fault, then start Manual mode again.",
    "reading_rejected": "A reading found no contact point, or was rejected four times in a row. Look at it under "
                        "Readings, then try again.",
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
    "trial_wheels": "the numbers need one for each wheel, as the lock profile's wheel count (wheels) says",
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


# Protocol 2's whole 0.001 degrees and the names the dashboard keeps them
# under, in degrees (firmware/README.md, "Host protocol": protocol 1 sent
# degrees, which ArduinoJson rounded above 10,000 degrees).
MDEG_FIELDS = {"am": "a", "xm": "x"}


def in_degrees(msg: dict) -> dict:
    """The message with its angles in degrees, as the dashboard keeps them: a
    new dict when the line has am or xm, the same one otherwise (a
    line of protocol 1, or one with no angle). n / 1000 is the double nearest
    the exact value, as the robot's own n / 1000.0 was."""
    if not any(k in msg for k in MDEG_FIELDS):
        return msg
    out = dict(msg)
    for k, name in MDEG_FIELDS.items():
        if k in out:
            v = out.pop(k)
            out[name] = None if v is None else v / 1000
    return out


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


# ---------------------------------------------------------------- health record

# Counts in a `health` record that mean something was lost in its window
# (firmware/README.md, "The health record"): samples that never reached the
# state machine, damaged lines received, lines the sample ring did not take,
# lines that found the queue to the laptop full, and TCP connections lost.
HEALTH_LOSSES = ("missed", "bad", "lines_ns", "tx_drop", "links")
# Processor load at which Mainsail colours a controller's load bar amber and
# red (MCU_LOAD_WARNING 0.8 and MCU_LOAD_ERROR 0.95, src/store/printer/helpers.ts).
LOAD_WARNING, LOAD_ALARM = 80, 95


def health_rows(h: dict | None, totals: dict[str, int], ring_slots: int | None) -> list[tuple[str, str, str]]:
    """The newest health record as (label, value, level) rows, level being
    "", "warning" or "alarm". A loss count above 0 is a warning: the
    firmware's own check expects 0 (firmware/README.md, on-target check 15).
    Each loss count also gives its total since the dashboard started, as
    Klipper's host adds up its link counters (bytes_invalid, bytes_retransmit)
    over the whole connection and never resets them (klippy/chelper/serialqueue.c)."""
    if h is None:
        return []

    def loss(key: str, label: str) -> tuple[str, str, str]:
        n, total = int(h.get(key) or 0), totals.get(key, 0)
        return label, f"{n:,} ({total:,} since the dashboard started)", "warning" if n > 0 else ""

    rows = []
    ms = h.get("ms")
    when = datetime.fromtimestamp(h["host_t"]).strftime("%H:%M:%S") if h.get("host_t") else ""
    rows.append(("Record", f"{when}, covers {ms / 1000:,.1f} s" if ms is not None else when, ""))
    if h.get("gap_us") is not None:
        # 0 when the record's window held fewer than two samples (machine_health.cpp).
        gap = f"{h['gap_us'] / 1000:,.1f} ms" if h["gap_us"] > 0 else "None: fewer than two samples in the record"
        rows.append(("Longest gap between samples", gap, ""))
    rows.append(loss("missed", "Samples missed"))
    if h.get("ring") is not None:
        of = f" of {ring_slots:,} ({100 * h['ring'] / ring_slots:.0f}%)" if ring_slots else ""
        rows.append(("Sample ring, most unsaved", f"{h['ring']:,} slots{of}", ""))
    rows.append(loss("lines_ns", "Lines not stored"))
    rows.append(loss("bad", "Damaged lines received"))
    if "tx_drop" in h:
        rows.append(loss("tx_drop", "Lines dropped before sending"))
    if "links" in h:
        rows.append(loss("links", "Wi-Fi connections lost"))
    if h.get("mem") is not None:
        rows.append(("Least free memory since start", f"{h['mem'] / 1024:,.0f} kB", ""))
    load = h.get("load")
    if isinstance(load, list) and load:
        known = [x for x in load if x is not None and x >= 0]
        text = ", ".join(f"core {i} {x}%" if x is not None and x >= 0 else f"core {i} not known"
                         for i, x in enumerate(load))
        top = max(known, default=0)
        level = "alarm" if top > LOAD_ALARM else "warning" if top > LOAD_WARNING else ""
        rows.append(("Processor load", text, level))
    return rows
