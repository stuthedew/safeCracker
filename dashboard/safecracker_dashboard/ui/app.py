"""The dashboard's screens (NiceGUI + Siemens iX).

One Dashboard object per browser tab; all tabs share one Session. A timer
redraws every 100 ms (debug view doc: NN/g's 0.1 s limit, ECharts' own
throttle), and only the view on screen.
"""
from __future__ import annotations

import asyncio
import contextlib
import html
import ipaddress
import time
from datetime import datetime

from nicegui import app, ui

from .. import firmware_text, improv, protocol, review, tmc2209
from ..copies import HOLD_RETRY_S, CopyError
from ..links import SimLink
from ..robot import RESTART_WAIT_S, Reading
from ..session import Session
from . import charts, ix

# The Manual cycles and the event that carries each one's result.
CYCLE_EVENT = {"try": "trial", "position": "position", "wheel_count": "wheel_count"}
MAX_WHEELS = 4  # the firmware's kMaxWheels

VIEWS = [("run", "Run"), ("manual", "Manual"), ("readings", "Readings"), ("runs", "Runs"),
         ("settings", "Settings"), ("console", "Console")]

# Run settings with words and units (firmware/README.md, the dialing settings
# and speeds tables). scale: robot units per shown unit.
RUN_SETTINGS = [
    ("grad", "Dial graduations", "", 1),
    ("wheels", "Wheel count of the lock", "", 1),
    ("count_wheels", "Go on with the measured wheel count (1 yes, 0 no)", "", 1),
    ("open_up", "Opening turn (0 toward lower numbers, 1 toward higher)", "", 1),
    ("cr_mid_mnum", "Contact region, middle", "number", 1000),
    ("cr_span_mnum", "Contact region, span", "numbers", 1000),
    ("n_read", "Readings per contact point", "", 1),
    ("rd_stop_unm", "Reading stop rise", "mN·m", 1000),
    ("rd_bo_mdeg", "Free-running line (0: every reading from the middle)", "°", 1000),
    ("rd_bo_lo_mdeg", "Free-running line, short", "°", 1000),
    ("rd_bo_hi_mdeg", "Free-running line, long", "°", 1000),
    ("rd_bo_cycle", "Take short, set, long in turn by position (1 yes, 0 no)", "", 1),
    ("rd_defer", "Put off a position whose readings keep failing; read it again at the end (1 yes, 0 no)", "", 1),
    ("rd_confirm_mdeg", "Confirmation travel past the stop rise (0: none)", "°", 1000),
    ("rd_line_max", "Line check: largest RMS from the rising line, in tare noise (0: off)", "", 1000),
    ("rd_slope_lo", "Slope check: lowest rising slope over the side's earlier one", "", 1000),
    ("rd_slope_hi", "Slope check: highest rising slope over the side's earlier one (0: off)", "", 1000),
    ("rd_slope_min", "Slope check, first reading of a side: lowest rising slope", "µN·m/°", 1),
    ("rd_slope_max", "Slope check, first reading of a side: highest rising slope", "µN·m/°", 1),
    ("feed_mnps", "Measurement feed rate", "numbers/s", 1000),
    ("rapid_mrps", "Rapid speed (not set: Max)", "rev/s", 1000),
    ("accel_mrps2", "Acceleration (not set: ¼-turn rule)", "rev/s²", 1000),
    ("count_rise_unm", "Wheel count: smallest rise that counts", "mN·m", 1000),
    ("fin_margin_mnum", "Final turn: watch margin", "numbers", 1000),
    ("fin_past_mnum", "Final turn: watched past the region", "numbers", 1000),
    ("fin_mnps", "Final turn: watch speed", "numbers/s", 1000),
    ("fin_stop_unm", "Final turn: stop rise", "mN·m", 1000),
    ("open_stop_mnum", "Opening stop position", "number", 1000),
]
RUN_INFO = {k: (label, unit, scale) for k, label, unit, scale in RUN_SETTINGS}

# Names are the standard terms where one exists: "Following error window" is CiA 402
# object 6065h, "the maximum allowed following error ... symmetrically to the demand
# position" (Nanotec, https://en.nanotec.com/products/manual/c5-usb-en/object_dictionary%2Fod_motion_0x6065.html);
# the window at rest and at maximum speed are LinuxCNC's MIN_FERROR and FERROR
# (https://linuxcnc.org/docs/html/config/ini-config.html); run and hold
# current are the driver's run and hold current (Trinamic AN001, 2.4; design doc).
# Robot settings with words and units, for the Settings screen (firmware/README.md,
# "Settings"; firmware settings.h). A person reads the plain name and a value in a
# normal unit; the firmware key stays in its own column for looking it up. Nielsen
# Norman Group, heuristic 2: "Use words, phrases, and concepts familiar to the
# user, rather than internal jargon"
# (https://www.nngroup.com/articles/ten-usability-heuristics/).
ROBOT_SETTINGS = [
    ("lc_cnt_per_mnm", "Load cell calibration factor", "counts per mN·m", 1),
    ("lc_ref_tare", "Load cell zero reading at calibration (reference tare)", "counts", 1),
    ("lc_tare_tol", "Load cell zero: largest drift from the reference allowed at Start", "mN·m", 1000),
    ("lc_noise_lim", "Load cell noise: largest allowed at Start", "mN·m", 1000),
    ("lc_latency_us", "Load cell delay, for pairing its samples with the dial angle", "ms", 1000),
    ("enc_latency_us", "Angle sensor delay, for pairing load cell samples with the dial angle", "ms", 1000),
    ("enc_filter", "Angle sensor filter (AS5600 CONF bits 12 to 8; −1: the chip's own)", "", 1),
    ("angle_src", "Dial angle source (0 angle sensor, 1 motor step count; used after a restart)", "", 1),
    ("rev_play_mdeg", "Windup and play taken up after a reversal (step-count angle only)", "°", 1000),
    ("step_sign", "Angle sensor direction for a forward motor step (+1 or −1)", "", 1),
    ("dial_sign", "Angle sensor direction for rising dial numbers (+1 or −1)", "", 1),
    ("run_cur_ma", "Motor run current", "A", 1000),
    ("hold_cur_ma", "Motor hold current", "A", 1000),
    ("chopper", "Motor driver mode (0 StealthChop, 1 SpreadCycle)", "", 1),
    ("sc_toff", "SpreadCycle off time, TOFF (−1: the chip's own)", "", 1),
    ("sc_tbl", "SpreadCycle blank time, TBL (−1: the chip's own)", "", 1),
    ("sc_hstrt", "SpreadCycle hysteresis start, HSTRT (−1: the chip's own)", "", 1),
    ("sc_hend", "SpreadCycle hysteresis end, HEND (−1: the chip's own)", "", 1),
    ("torque_lim_unm", "Torque limit: the motor stops above this dial torque", "mN·m", 1000),
    ("ferr_lim_mdeg", "Following error window at maximum speed (every speed when the window at rest is not set)", "°", 1000),
    ("ferr_min_mdeg", "Following error window at rest", "°", 1000),
    ("max_speed_mrps", "Maximum dial speed", "rev/s", 1000),
    ("max_accel_mrps2", "Maximum acceleration", "rev/s²", 1000),
    ("motor_kv_pm", "Motor model: usable share of the supply (not set: 0.737)", "", 1000),
    ("lc_bad_max", "Load cell: bad samples in a row that make a fault", "samples", 1),
    ("lc_age_ms", "Load cell: fault when its newest sample is older than", "ms", 1),
    ("enc_age_ms", "Angle sensor: fault when its newest reading is older than", "ms", 1),
    ("move_margin_ms", "Move timeout: time allowed past a move's expected end", "ms", 1),
    ("resume_tol_mdeg", "Resume: largest dial movement allowed while stopped", "°", 1000),
    ("run_store", "Store every run on the robot (1 yes, 0 no)", "", 1),
    ("auto_resume", "Resume by itself after a power cut (1 yes, 0 no)", "", 1),
]
SETTING_INFO = {**RUN_INFO, **{k: (label, unit, scale) for k, label, unit, scale in ROBOT_SETTINGS}}
LAYER_WORDS = {"robot": "Robot", "run": "Run"}

ANGLE_SOURCES = {"0": "Angle sensor (AS5600)", "1": "Motor step count: stall detection off"}
ANGLE_NAMES = {0: "the angle sensor (AS5600)", 1: "the motor step count, with stall detection off"}
LABEL_WORDS = {"real": "Real contact", "false": "False contact", "unclear": "Unclear"}
NO_TYPING = ["input", "select", "textarea"]  # keys typed in a field are not shortcuts
# Wi-Fi settings and the host name are saved to the robot's flash, which it
# allows only while its motor driver is disabled (firmware design, "Wi-Fi
# settings while the motor driver is enabled"): Ready, Stopped, Finished and
# Fault, as for Format run storage.
WIFI_STATES = ("Idle", "Stopped", "Aborted", "Complete")
WIFI_WHEN = "Wi-Fi and host name changes are available when the robot is Ready, Stopped, Finished or in Fault."
USB_LOOK_S = 2.0  # how often the Settings view looks for the robot on USB
ADDRESS_WAIT_S = 5.0  # after a join, how long the dialog waits for the robot's `wifi` event


def loopback(ip: str) -> bool:
    try:
        return ipaddress.ip_address(ip).is_loopback
    except ValueError:
        return False


def dbm(rssi: int) -> str:
    return f"{rssi} dBm".replace("-", "\u2212")  # a minus sign, as the mock-up writes it


def fmt(v, digits: int = 3) -> str:
    if v is None:
        return "–"
    if isinstance(v, float):
        return f"{v:.{digits}f}"
    return str(v)


def shown_value(key: str, v) -> str:
    if v is None:
        return "not set"
    label, unit, scale = SETTING_INFO.get(key, ("", "", 1))
    val = v / scale if scale != 1 else v
    val = f"{val:g}" if isinstance(val, float) else str(val)
    if unit == "°":  # no space before the degree sign (NIST SP 811, 7.2)
        return f"{val}°"
    return f"{val} {unit}".strip()


class Dashboard:
    def __init__(self, session: Session, dark: bool, local: bool = True):
        self.s = session
        # A browser on this computer. The page is plain HTTP, so a browser on
        # another device (--bind) would send the Wi-Fi password across the
        # network unencrypted (CWE-319: "Before transmitting, encrypt the
        # data"); Wi-Fi setup is offered only here.
        self.local = local
        self.r = session.robot
        self.clear_sent_t = float("inf")  # when this page last sent Clear
        self.theme = ix.THEMES["classic-dark" if dark else "classic-light"]
        self.view = "run"
        self.selected: Reading | None = None
        self.shown: Reading | None = None  # the reading in the plot
        self.frozen = False
        self.stop_pressed = 0.0
        self.console_seen = 0
        self.show_all_lines = False
        self.sig: dict[str, object] = {}
        self.edit_key: str | None = None
        self.reg_lines: list[str] = []
        # Runs: a run the robot stored, read back from its copy (review.py).
        self.rv: review.RunReview | None = None
        self.rv_file: str | None = None  # the file of rv, the run the panels show
        self.rv_busy: str | None = None  # the file being read, while it is read
        self.rv_error: str | None = None
        self.rv_sel: Reading | None = None
        self.rv_tl: dict | None = None
        self.rv_marks: list[dict] = []
        self.rv_t = 0.0  # middle of the 30 s shown under the overview
        self._build()
        ui.timer(0.1, self.tick)
        ui.keyboard(self.key, ignore=NO_TYPING)

    # ------------------------------------------------------------ layout

    def chart(self, height: str):
        return ui.echart({"series": []}, theme=self.theme).style(f"height:{height}; width:100%")

    def _build(self) -> None:
        with ui.element("div").classes("sc-head"):
            ui.label("safeCracker").classes("sc-brand")
            self.sim_tag = ui.label("Simulated robot").classes("sc-tag")
            self.stall_tag = ui.label("Stall detection off").classes("sc-tag").tooltip(
                "The dial angle comes from the motor step count, so a stall or a slipping gripper raises "
                "no fault and the dial numbers are wrong until Set zero. The torque limit and the motion "
                "time limit still act.")
            with ui.element("div").classes("sc-state"):
                self.state_name = ui.label("Connecting…").classes("sc-state-name")
                self.state_sub = ui.label("").classes("sc-sub")
            self.link_text = ui.label("").classes("sc-sub").style("max-width: 340px")
            ui.element("div").classes("sc-grow")
            with ui.element("div").classes("sc-btns"):
                self.mode_sel = ix.Select("Mode", {"production": "Auto", "manual": "Manual"}, "production",
                                          on_change=self.set_mode, width="120px")
                self.b_start = ix.Button("Start", self.start, "primary", "play")
                self.b_pause = ix.Button("Pause", lambda: self.packml("hold"), "secondary", "pause")
                self.b_resume = ix.Button("Resume", self.resume, "secondary", "play")
                self.b_reset = ix.Button("Reset", self.reset, "secondary", "refresh")
                self.b_clear = ix.Button("Clear fault", lambda: self.packml("clear"), "secondary", "clear")
                self.b_stop = ix.Button("Stop", self.stop, "danger-primary", "stop")
        with ui.element("div").classes("sc-nav"):
            self.tabs = {}
            for key, name in VIEWS:
                self.tabs[key] = ui.label(name).classes("sc-tab").on("click", lambda k=key: self.show(k))
        self.banner = ui.element("div").classes("sc-banner")
        # The copy before Start, once it lasts a second: iX linear,
        # determinate progress indicator with a label naming the process and
        # helper text with the amount (ix.siemens.io, progress indicator;
        # dashboard design, "Copy before Start").
        with ui.element("div").classes("sc-banner") as self.copy_panel:
            with ui.element("div").classes("sc-panel"):
                self.copy_bar = ui.element("ix-progress-indicator").props(
                    "type=linear size=md min=0 max=100 value=0").style("width: 100%")
        self.copy_panel.set_visibility(False)
        self._end_run_dialog()
        self.views = {}
        with ui.element("div").classes("sc-body"):
            self.views["run"] = self._run_view()
            self.views["manual"] = self._manual_view()
            self.views["readings"] = self._readings_view()
            self.views["runs"] = self._runs_view()
            self.views["settings"] = self._settings_view()
            self.views["console"] = self._console_view()
        self.show("run")

    def show(self, key: str) -> None:
        self.view = key
        for k, el in self.views.items():
            el.classes(remove="sc-hidden") if k == key else el.classes(add="sc-hidden")
        for k, tab in self.tabs.items():
            tab.classes(add="on") if k == key else tab.classes(remove="on")
        self.sig.clear()  # redraw what the new view shows

    # ------------------------------------------------------------ run view

    def _run_view(self):
        with ui.element("div").classes("sc-grid2") as root:
            with ui.element("div").style("display:grid; gap:16px; min-width:0"):
                with ui.element("div").classes("sc-panel"):
                    ui.html("<h2>Run</h2>", sanitize=False)
                    self.run_kv = ui.html("", sanitize=False).classes("sc-kv")
                with ui.element("div").classes("sc-panel"):
                    ui.html("<h2>Run settings</h2>", sanitize=False)
                    ui.label("Accepted in Ready. The robot keeps them in memory only: send them again "
                             "after it restarts.").classes("sc-sub")
                    self.run_table = ui.html("", sanitize=False).classes("sc-rows")
                    self.run_table.on("click", self.pick_setting,
                                      js_handler="(e)=>{const r=e.target.closest('tr[data-k]');"
                                                 "if(r) emit(r.dataset.k)}")
                    self._setting_editor("run")
            with ui.element("div").classes("sc-panel"):
                ui.html("<h2>Contact points</h2>", sanitize=False)
                ui.label("Left and right contact points at each position, and the contact region width "
                         "below. Markers: ◆ contact region, ● Mapping, ▲ Narrowing. Lines mark the low point "
                         "and the gate number.").classes("sc-sub")
                self.contact_chart = self.chart("520px")
        return root

    def _setting_editor(self, view: str) -> None:
        with ui.element("div").classes("sc-row"):
            lab = ui.label("Pick a setting in the table.").classes("sc-sub").style("flex: 1 1 100%")
            field = ix.Field("New value", "", "160px", on_enter=lambda: self.set_setting())
            ix.Button("Set", lambda: self.set_setting(), "primary")
            ix.Button("Unset", lambda: self.unset_setting(), "secondary")
        self.editors = getattr(self, "editors", {})
        self.editors[view] = (lab, field)

    def friendly(self, view: str) -> bool:
        return self.edit_key in SETTING_INFO

    def editor_text(self, view: str) -> str:
        k = self.edit_key
        if not k:
            return "Pick a setting in the table."
        entry = self.r.settings.get(k, {})
        if self.friendly(view):
            name, unit, _ = SETTING_INFO[k]
            unit = "degrees" if unit == "°" else unit
            return f"{name} ({k}): now {shown_value(k, entry.get('v'))}." + (f" New value in {unit}." if unit else "")
        v = entry.get("v")
        return (f"{k}, {entry.get('layer', '?')} setting: now {'not set' if v is None else v} "
                f"{entry.get('u', '')}. Whole numbers in that unit.")

    def pick_setting(self, e) -> None:
        self.edit_key = e.args
        entry = self.r.settings.get(self.edit_key, {})
        v = entry.get("v")
        for view, (lab, field) in self.editors.items():
            lab.set_text(self.editor_text(view))
            if self.friendly(view) and v is not None:
                scale = SETTING_INFO[self.edit_key][2]
                field.set(f"{v / scale:g}" if scale != 1 else v)
            else:
                field.set("" if v is None else v)
        self.sig.pop("settings", None)
        self.sig.pop("run_table", None)

    async def set_setting(self) -> None:
        k = self.edit_key
        if not k:
            ui.notify("Pick a setting in the table first.")
            return
        view = self.view if self.view in self.editors else "settings"
        x = self.editors[view][1].number()
        if x is None:
            ui.notify("Type a number.", type="warning")
            return
        scale = SETTING_INFO[k][2] if self.friendly(view) else 1
        await self.command("set", k=k, v=round(x * scale), what=f"Set {k}")

    async def unset_setting(self) -> None:
        if self.edit_key:
            await self.command("unset", k=self.edit_key, what=f"Unset {self.edit_key}")

    def settings_table(self, keys: list[str], layer: bool) -> str:
        """Plain name, value in a normal unit and the firmware key. A key the
        dashboard has no words for shows as the robot reports it."""
        head = ("<tr><th>Setting</th><th>Value</th>" + ("<th>Kind</th>" if layer else "")
                + "<th>Key</th></tr>")
        rows = []
        for k in keys:
            e = self.r.settings.get(k)
            if e is None:
                continue
            on = " on" if k == self.edit_key else ""
            if k in SETTING_INFO:
                name, value = SETTING_INFO[k][0], shown_value(k, e.get("v"))
            else:
                v = e.get("v")
                name, value = k, ("not set" if v is None else f"{v} {e.get('u', '')}".strip())
            kind = (f"<td>{html.escape(LAYER_WORDS.get(e.get('layer'), str(e.get('layer', ''))))}</td>"
                    if layer else "")
            rows.append(f'<tr class="sc-pick{on}" data-k="{k}"><td>{html.escape(name)}</td>'
                        f"<td>{html.escape(value)}</td>{kind}<td>{k}</td></tr>")
        return f'<table class="sc-table">{head}{"".join(rows)}</table>'

    # ------------------------------------------------------------ manual view

    def _manual_view(self):
        with ui.element("div").classes("sc-grid2") as root:
            with ui.element("div").style("display:grid; gap:16px; min-width:0"):
                with ui.element("div").classes("sc-panel"):
                    ui.html("<h2>Dial</h2>", sanitize=False)
                    self.readout = ui.label("–").classes("sc-readout")
                    self.readout_sub = ui.html("", sanitize=False).classes("sc-kv")
                    self.manual_hint = ui.label("").classes("sc-sub")
                    self.manual_b = ix.Button("Start Manual mode", self.enter_manual, "primary")
                with ui.element("div").classes("sc-panel"):
                    ui.html("<h2>Dial position</h2>", sanitize=False)
                    ui.label("Type the number the dial shows at the opening index.").classes("sc-sub")
                    with ui.element("div").classes("sc-row"):
                        self.dial_n = ix.Field("Number shown", "0", "140px", on_enter=lambda: self.set_dial())
                        ix.Button("Set dial position", lambda: self.set_dial(), "primary")
                        ix.Button("Set zero", lambda: self.set_dial(0.0), "secondary")
                with ui.element("div").classes("sc-panel"):
                    ui.html("<h2>Jog</h2>", sanitize=False)
                    ui.label("Hold a button to turn; let go to stop. If the link drops while you hold it, "
                             "the robot stops the jog within 0.5 s.").classes("sc-sub")
                    with ui.element("div").classes("sc-row"):
                        self.jog_speed = ix.Field("Speed (numbers/s)", "1", "150px")
                        for direction, text, icon in ((-1, "Lower numbers", "chevron-left"),
                                                      (1, "Higher numbers", "chevron-right")):
                            b = ix.Button(text, None, "secondary", icon)
                            b.el.on("pointerdown", lambda d=direction: self.jog(d))
                            for ev in ("pointerup", "pointerleave", "pointercancel", "blur"):
                                b.el.on(ev, self.jog_stop)
                with ui.element("div").classes("sc-panel"):
                    ui.html("<h2>Go to number</h2>", sanitize=False)
                    with ui.element("div").classes("sc-row"):
                        self.goto_n = ix.Field("Number", "", "110px", on_enter=lambda: self.goto())
                        self.goto_dir = ix.Select("Direction", {"0": "Shorter way", "1": "Toward higher numbers",
                                                                "-1": "Toward lower numbers"}, "0", width="210px")
                        self.goto_turns = ix.Field("Extra turns", "0", "100px")
                        ix.Button("Go", lambda: self.goto(), "primary")
                with ui.element("div").classes("sc-panel"):
                    ui.html("<h2>One reading</h2>", sanitize=False)
                    ui.label("Turns toward the number at the measurement feed rate until the load rises by the "
                             "stop rise, then fits the contact point.").classes("sc-sub")
                    with ui.element("div").classes("sc-row"):
                        self.read_n = ix.Field("Toward number", "", "130px")
                        self.read_dir = ix.Select("Direction", {"1": "Toward higher numbers",
                                                                "-1": "Toward lower numbers"}, "1", width="210px")
                        self.read_stop = ix.Field("Stop rise (mN·m)", "", "140px",
                                                  placeholder="setting")
                        ix.Button("Read", lambda: self.read(), "primary")
                    self.read_result = ui.label("").classes("sc-sub")
                self._cycle_panels()
            with ui.element("div").classes("sc-panel"):
                ui.html("<h2>Live trace</h2>", sanitize=False)
                self.trace_m = self.chart("560px")
        return root

    # Manual cycles: one step of the procedure on its own, with the moves a
    # run makes for it (firmware/README.md, `try`, `position`, `wheel_count`;
    # docs/firmware-architecture.md, "Manual cycles"). The words are the lock
    # trade's: trial combination, hard stop, contact points, wheel count
    # (Blaze 2004; Sparrows manual; S&G guide).

    # Box names in the trade's words. A trial combination is numbers in dialing order:
    # "three-number locks", "the last number" (Blaze 2004, p. 6). A position parks
    # wheels: "park the known wheel at its low point", "wheel two parked at 25"
    # (Blaze 2004, p. 29).
    ORDINALS = ["First", "Second", "Third", "Fourth"]

    def _wheel_fields(self, key: str) -> list:
        fields = []
        with ui.element("div").classes("sc-row"):
            for k in range(1, MAX_WHEELS + 1):
                label = f"{self.ORDINALS[k - 1]} number" if key == "try" else f"Park wheel {k} at"
                fields.append(ix.Field(label, "", "120px"))
        self.wheel_fields[key] = fields
        return fields

    def _cycle_panels(self) -> None:
        self.wheel_fields: dict[str, list] = {}
        self.cycle_buttons: list = []
        with ui.element("div").classes("sc-panel"):
            ui.html("<h2>Trial combination</h2>", sanitize=False)
            ui.label("Dials the combination in the lock's dialing sequence, then turns slowly in the opening "
                     "direction. The dial stops at the hard stop if the bolt retracts.").classes("sc-sub")
            self._wheel_fields("try")
            with ui.element("div").classes("sc-row"):
                self.cycle_buttons.append(ix.Button("Try combination", lambda: self.run_cycle("try"), "primary"))
            self.cycle_result = {"try": ui.label("").classes("sc-sub")}
        with ui.element("div").classes("sc-panel"):
            ui.html("<h2>Contact points</h2>", sanitize=False)
            ui.label("Parks the wheels on these numbers, turns into the contact region and reads the left and "
                     "right contact points, as a Mapping position does. The lock has one pair of contact points. "
                     "The numbers the wheels are parked at set how far the fence drops, which moves them "
                     "(Blaze 2004, p. 24). An empty box takes wheel 1's number.").classes("sc-sub")
            self._wheel_fields("position")
            with ui.element("div").classes("sc-row"):
                self.cycle_buttons.append(ix.Button("Read contact points", lambda: self.run_cycle("position"),
                                                    "primary"))
            self.cycle_result["position"] = ui.label("").classes("sc-sub")
        with ui.element("div").classes("sc-panel"):
            ui.html("<h2>Wheel count</h2>", sanitize=False)
            ui.label("Parks every wheel, then turns six turns the other way and counts the rises in running "
                     "torque, one for each wheel picked up (Sargent & Greenleaf's wheel count).").classes("sc-sub")
            with ui.element("div").classes("sc-row"):
                self.cycle_buttons.append(ix.Button("Count wheels", lambda: self.run_cycle("wheel_count"),
                                                    "primary"))
            self.cycle_result["wheel_count"] = ui.label("").classes("sc-sub")

    def _wheel_numbers(self, key: str) -> list[float] | None:
        wheels = int(self.r.setting("wheels") or 3)
        nums = [f.number() for f in self.wheel_fields[key][:wheels]]
        if key == "position" and nums[0] is not None:
            nums = [nums[0] if n is None else n for n in nums]
        if any(n is None for n in nums):
            ui.notify(f"Type a number for each of the {wheels} wheels.", type="warning")
            return None
        return nums

    async def run_cycle(self, op: str) -> None:
        numbers = None if op == "wheel_count" else self._wheel_numbers(op)
        if op != "wheel_count" and numbers is None:
            return
        try:
            ack = await self.r.run_cycle(op, numbers)
        except (asyncio.TimeoutError, ConnectionError) as e:
            self.cycle_result[op].set_text(f"No answer from the robot ({e.__class__.__name__}).")
            return
        if not ack.get("ok"):
            self.cycle_result[op].set_text(f"Refused: {protocol.why_text(ack.get('why'))}.")

    def cycle_text(self, op: str) -> str:
        """The newest outcome of a Manual cycle of `op`, in words."""
        r = self.r
        if r.cycle and r.cycle["op"] == op:
            return "Running. Stop or Esc stops it."
        end = next((m for m in reversed(r.cycle_results) if m.get("code") == "cycle" and m.get("op") == op), None)
        if end is None:
            return ""
        i = r.cycle_results.index(end)
        result = next((m for m in reversed(r.cycle_results[:i])
                       if m.get("code") != "cycle" and m.get("code") == CYCLE_EVENT[op]), None)
        if end.get("end") != "complete" or result is None:
            return protocol.CYCLE_END_TEXT.get(end.get("end"), end.get("end"))
        n = "-".join(f"{x:g}" for x in result.get("n") or [])
        if op == "try":
            if result.get("opened"):
                return f"{n}: opened. Hard stop at {fmt(result.get('stop'), 2)}; the dial stays there."
            peak = result.get("peak_unm")
            rise = f" Highest rise {peak / 1000:.1f} mN·m above the turn's baseline." if peak is not None else ""
            return f"{n}: not opened, no hard stop.{rise}"
        if op == "position":
            left, right = result.get("left"), result.get("right")
            return (f"Wheels on {n}: left contact point {fmt(left, 3)}, right {fmt(right, 3)}, width "
                    f"{fmt(right - left, 3)}. The readings are under Readings.")
        meas = result.get("meas")
        counted = (f"{meas} wheels" if meas is not None
                   else f"No clear count; the lock profile says {result.get('n')} wheels")
        torque = ", ".join(f"{u / 1000:.0f}" for u in result.get("unm") or [])
        picks = ", ".join(f"{p:g}" for p in result.get("pick") or [] if p is not None)
        return (f"{counted}. Wheels parked at {result.get('at', 0):g}; mean torque of each turn {torque} mN·m"
                + (f"; picked up at {picks}." if picks else "."))

    async def enter_manual(self) -> None:
        """Manual mode in one action: Stop, the mode change, Reset and Start,
        which the firmware design leaves to the dashboard ("Unit modes": "the
        dashboard sends Stop, the mode change, Reset and Start before the
        first jog by itself")."""
        r = self.r
        if r.state not in ("Idle", "Stopped", "Complete"):
            ui.notify("Manual mode starts from Ready, Stopped or Complete. Press Stop first.", type="warning")
            return
        steps = []
        if r.state != "Stopped":
            steps.append(("stop", {}, lambda: r.state == "Stopped", "Stop"))
        if r.mode != "Manual":
            steps.append(("mode", {"mode": "manual"}, lambda: r.mode == "Manual", "Manual mode"))
        steps.append(("reset", {}, lambda: r.state == "Idle", "Reset"))
        for op, args, cond, what in steps:
            ack = await self.command(op, what=what, **args)
            if not (ack and ack.get("ok")) or not await self._wait(cond, 15, what):
                return
        await r.wait_background()  # run values a restart lost go back first
        ack = await self.command("start", what="Start", time=protocol.host_time())
        if ack and ack.get("ok"):
            await self._wait(lambda: r.state == "Execute", 15, "Start")

    # ------------------------------------------------------------ readings view

    def _readings_view(self):
        with ui.element("div").style("display:grid; gap:16px") as root:
            with ui.element("div").classes("sc-grid2"):
                with ui.element("div").classes("sc-panel"):
                    ui.html("<h2>Readings</h2>", sanitize=False)
                    with ui.element("div").classes("sc-row"):
                        self.filter = ix.Select("Show", {"all": "All", "rejected": "Rejected by the robot",
                                                         "unlabelled": "Not labelled"}, "all",
                                                on_change=lambda _v: self.sig.pop("rlist", None), width="200px")
                    self.rlist = ui.html("", sanitize=False).classes("sc-rows")
                    self.rlist.on("click", self.pick_reading,
                                  js_handler="(e)=>{const r=e.target.closest('tr[data-n]');"
                                             "if(r) emit(Number(r.dataset.n))}")
                with ui.element("div").classes("sc-panel"):
                    with ui.element("div").classes("sc-row").style("justify-content: space-between"):
                        ui.html("<h2>Reading plot</h2>", sanitize=False)
                        self.freeze_b = ix.Button("Freeze", self.toggle_freeze, "secondary", "pause")
                    self.frozen_note = ui.label("Frozen: the screen is not updating. The robot carries on."
                                                ).classes("sc-sub sc-hidden")
                    self.reading_title = ui.label("").classes("sc-sub")
                    self.reading_chart = self.chart("420px")
                    self.fit_facts = ui.html("", sanitize=False)
                    with ui.element("div").classes("sc-row"):
                        for key, n in (("real", 1), ("false", 2), ("unclear", 3)):
                            ix.Button(f"{LABEL_WORDS[key]} ({n})", lambda k=key: self.label(k), "secondary")
                        self.note = ix.Field("Note", "", "220px", on_enter=lambda: self.label(None))
                        ix.Button("Save note", lambda: self.label(None), "secondary")
            with ui.element("div").classes("sc-panel"):
                ui.html("<h2>Live trace</h2>", sanitize=False)
                self.trace_r = self.chart("360px")
        return root

    def pick_reading(self, e) -> None:
        n = int(e.args)
        self.selected = next((x for x in self.r.readings if x.n == n), None)
        if self.selected:
            self.note.set(self.selected.note)
        self.sig.pop("rlist", None)
        self.sig.pop("rplot", None)

    def label(self, key: str | None) -> None:
        r = self.selected or self.shown
        if r is None:
            ui.notify("Pick a reading first.")
            return
        self.s.label(r, key if key else r.label, self.note.value)
        ui.notify(f"Reading {r.n}: {LABEL_WORDS.get(r.label, 'no label')}"
                  + (", note saved" if self.note.value else ""))
        self.sig.pop("rlist", None)

    def toggle_freeze(self) -> None:
        self.frozen = not self.frozen
        self.freeze_b.text("Unfreeze" if self.frozen else "Freeze")
        self.frozen_note.classes(remove="sc-hidden") if self.frozen else self.frozen_note.classes(add="sc-hidden")

    def fit_table(self, sel: Reading | None, robot=None) -> str:
        """The robot's fit details and its two false-contact checks, each
        with the limit it was held to (firmware/README.md, `fit` event)."""
        d = (sel.detail if sel else None) or {}
        if "trig" not in d:
            return ""
        r = robot or self.r
        per = r.setting("lc_cnt_per_mnm")
        rows = []
        if "x" in d:
            unm = (lambda c: f" ({c / per * 1000:.0f} µN·m)") if per else (lambda c: "")
            slope = (lambda c: f"{c / per * 1000:.0f} µN·m/°") if per else (lambda c: f"{c} counts/°")
            rows.append(("Robot's fit", f"{d['nf']} samples free-running, {d['nr']} rising; "
                                        f"RMS from the two lines {d['rs']} counts{unm(d['rs'])}"))
            rows.append(("Slopes", f"free-running {slope(d['mf'])}, rising {slope(d['mr'])}"))
        if "lc" in d:
            lim = r.setting("rd_line_max")
            verdict = ("check off" if not lim else
                       "within the limit" if d["lc"] <= lim / 1000 else "over the limit")
            rows.append(("Line check", f"{d['lc']:.3f} times the tare noise ({d['nz']} counts); "
                                       f"limit {fmt(lim / 1000 if lim else None)}: {verdict}"))
        if "sc" in d:
            lo, hi = r.setting("rd_slope_lo"), r.setting("rd_slope_hi")
            verdict = ("check off" if not hi else
                       "inside the range" if lo / 1000 <= d["sc"] <= hi / 1000 else "outside the range")
            rows.append(("Slope check", f"{d['sc']:.3f} of this side's earlier slope; range "
                                        f"{fmt(lo / 1000 if lo else None)} to {fmt(hi / 1000 if hi else None)}: "
                                        f"{verdict}"))
        elif "x" in d:
            lo, hi = r.setting("rd_slope_min"), r.setting("rd_slope_max")
            if lo is None or hi is None or not per:
                rows.append(("Slope check", "none: no earlier slope on this side, and the first-reading "
                                            "range (rd_slope_min, rd_slope_max) is not set"))
            else:
                v = d["mr"] / per * 1000
                rows.append(("Slope check", f"first reading of this side: rising slope {v:.0f} µN·m/°; range "
                                            f"{lo} to {hi}: {'inside' if lo <= v <= hi else 'outside'} the range"))
        if "x" not in d:
            rows.append(("Robot's fit", "rejected: no contact point, so no lines"))
        return ('<table class="sc-table">' + "".join(
            f"<tr><td>{html.escape(k)}</td><td>{html.escape(v)}</td></tr>" for k, v in rows) + "</table>")

    def readings_table(self, robot=None, selected: Reading | None = None, f: str | None = None) -> str:
        robot = robot or self.r
        selected = selected if robot is not self.r else self.selected
        f = f or self.filter.value
        rows = []
        for r in reversed(robot.readings):
            if f == "rejected" and r.robot_fit == "ok":
                continue
            if f == "unlabelled" and r.label:
                continue
            lap = r.laptop or {}
            diff = (abs(lap["cp"] - r.robot_cp) if lap.get("cp") is not None and r.robot_cp is not None
                    else None)
            where = (f"{charts.PHASE_NAMES.get(r.phase, r.phase)} {fmt(r.pos, 2)}" if r.phase is not None
                     else ("Manual" if r.source == "manual" else "…"))
            on = " on" if selected is r else ""
            rows.append(
                f'<tr class="sc-pick{on}" data-n="{r.n}"><td>{r.n}</td><td>{html.escape(where)}</td>'
                f"<td>{(r.side or '') + (' (locating)' if r.loc else '')}</td><td>{r.robot_fit or ''}</td>"
                f"<td>{fmt(r.robot_cp)}</td>"
                f"<td>{fmt(lap.get('cp')) if lap else '…'}</td><td>{fmt(diff)}</td>"
                f"<td>{LABEL_WORDS.get(r.label, '')}</td></tr>")
        return ('<table class="sc-table"><tr><th>#</th><th>Where</th><th>Side</th><th>Robot fit</th>'
                "<th>Robot</th><th>Laptop</th><th>Difference</th><th>Label</th></tr>"
                + "".join(rows) + "</table>")

    # ------------------------------------------------------------ runs view

    def _runs_view(self):
        """Runs the robot stored, read back from their copies on the laptop:
        the contact graph, the readings and the whole run, drawn as the live
        screens draw them (debug view design, "Replaying stored runs";
        mock-up v45, Replay from Runs)."""
        with ui.element("div").style("display:grid; gap:16px") as root:
            with ui.element("div").classes("sc-grid2"):
                with ui.element("div").classes("sc-panel"):
                    ui.html("<h2>Runs copied from the robot</h2>", sanitize=False)
                    self.runs_where = ui.label("").classes("sc-sub")
                    self.runs_list = ui.html("", sanitize=False).classes("sc-rows")
                    self.runs_list.on("click", self.open_run,
                                      js_handler="(e)=>{const r=e.target.closest('tr[data-f]');"
                                                 "if(r) emit(r.dataset.f)}")
                with ui.element("div").classes("sc-panel"):
                    self.rv_head = ui.html("<h2>Stored run</h2>", sanitize=False)
                    self.rv_status = ui.label("Pick a run to read it.").classes("sc-sub")
                    self.rv_kv = ui.html("", sanitize=False).classes("sc-kv")
            with ui.element("div").classes("sc-panel") as self.rv_contact_panel:
                ui.html("<h2>Contact points</h2>", sanitize=False)
                ui.label("Left and right contact points at each position, and the contact region width "
                         "below, one graph for each Mapping. Markers: ◆ contact region, ● Mapping, ▲ Narrowing. "
                         "Lines mark the low point and the gate number.").classes("sc-sub")
                self.rv_contacts = ui.element("div").style("display:grid; gap:8px")
                self.rv_contact_charts: list = []
            with ui.element("div").classes("sc-grid2") as self.rv_read_panel:
                with ui.element("div").classes("sc-panel"):
                    ui.html("<h2>Readings</h2>", sanitize=False)
                    with ui.element("div").classes("sc-row"):
                        self.rv_filter = ix.Select("Show", {"all": "All", "rejected": "Rejected by the robot",
                                                            "unlabelled": "Not labelled"}, "all",
                                                   on_change=lambda _v: self.sig.pop("rv_list", None), width="200px")
                    self.rv_list = ui.html("", sanitize=False).classes("sc-rows")
                    self.rv_list.on("click", self.rv_pick,
                                    js_handler="(e)=>{const r=e.target.closest('tr[data-n]');"
                                               "if(r) emit(Number(r.dataset.n))}")
                with ui.element("div").classes("sc-panel"):
                    ui.html("<h2>Reading plot</h2>", sanitize=False)
                    self.rv_title = ui.label("").classes("sc-sub")
                    self.rv_chart = self.chart("420px")
                    self.rv_fit = ui.html("", sanitize=False)
                    with ui.element("div").classes("sc-row"):
                        for key, n in (("real", 1), ("false", 2), ("unclear", 3)):
                            ix.Button(f"{LABEL_WORDS[key]} ({n})", lambda k=key: self.rv_label(k), "secondary")
                        self.rv_note = ix.Field("Note", "", "220px", on_enter=lambda: self.rv_label(None))
                        ix.Button("Save note", lambda: self.rv_label(None), "secondary")
            with ui.element("div").classes("sc-panel") as self.rv_whole_panel:
                ui.html("<h2>Whole run</h2>", sanitize=False)
                ui.label("Every sample of the run, thinned to keep its shape. Dotted: the fault window, samples "
                         "the robot keeps only for the 60 s before a fault or a restart. ⊗ a reading the robot "
                         "rejected. Click the plot to show those 30 s below, with every sample.").classes("sc-sub")
                self.rv_overview = ui.echart({"series": []}, on_point_click=self.rv_seek,
                                             theme=self.theme).style("height:320px; width:100%")
                self.rv_trace = self.chart("320px")
        for el in (self.rv_contact_panel, self.rv_read_panel, self.rv_whole_panel):
            el.classes(add="sc-hidden")
        return root

    def _copies_folder(self):
        return self.r.copies.folder

    def _rv_marked(self) -> str | None:
        """The run list's marked row: the file being read while it is read,
        else the file of the run the panels show. A file that could not be
        read is not marked, because the panels still show the run before it."""
        return self.rv_busy or self.rv_file

    def runs_table(self) -> str:
        rows = []
        for c in review.copies(self._copies_folder()):
            on = " on" if c["file"] == self._rv_marked() else ""
            when = c["copied"] or "–"
            with contextlib.suppress(TypeError, ValueError):
                when = datetime.fromisoformat(c["copied"]).astimezone().strftime("%d %b %H:%M")
            state = ("damaged" if c["bad_at"] is not None else "read" if c["decoded"] else "")
            rows.append(f'<tr class="sc-pick{on}" data-f="{html.escape(c["file"])}"><td>{c["run"]}</td>'
                        f"<td>{html.escape(when)}</td><td>{c['bytes'] / 1000:,.0f} kB</td>"
                        f"<td>{state}</td></tr>")
        if not rows:
            return ('<div class="sc-sub">No copies yet. The dashboard copies each run the robot stored before '
                    "the next Start.</div>")
        return ('<table class="sc-table"><tr><th>Run</th><th>Copied</th><th>Size</th><th></th></tr>'
                + "".join(rows) + "</table>")

    async def open_run(self, e) -> None:
        name = str(e.args)
        folder = self._copies_folder()
        if folder is None or self.rv_busy or "/" in name or "\\" in name:
            return
        self.rv_busy, self.rv_error = name, None
        self.sig.pop("runs_list", None)
        try:
            rv = await asyncio.to_thread(review.load, folder / name)
            await asyncio.to_thread(rv.write_tables)
            tl = await asyncio.to_thread(rv.timeline)
        except (OSError, ValueError) as err:
            self.rv_busy, self.rv_error = None, f"Could not read {name}: {err}"
            return
        self.rv, self.rv_file, self.rv_tl, self.rv_sel = rv, name, tl, None
        self.rv_marks = rv.marks(tl)
        self.rv_t = min(review.TRACE_HALF_S, float(tl["t"][-1])) if len(tl["t"]) else 0.0
        self.rv_busy = None
        for el in (self.rv_contact_panel, self.rv_read_panel, self.rv_whole_panel):
            el.classes(remove="sc-hidden")
        for k in ("rv_contact", "rv_list", "rv_plot", "rv_over", "rv_trace", "rv_kv"):
            self.sig.pop(k, None)
        await rv.fit_all()
        await asyncio.to_thread(rv.write_tables)  # readings.csv with the laptop's fits

    def rv_pick(self, e) -> None:
        if self.rv is None:
            return
        n = int(e.args)
        self.rv_sel = next((x for x in self.rv.readings if x.n == n), None)
        if self.rv_sel is not None:
            self.rv_note.set(self.rv_sel.note)
            t = self.rv.t_of(self.rv_tl, self.rv_sel.epoch, self.rv_sel.s1)
            if t is not None:
                self.rv_t = t
        for k in ("rv_list", "rv_plot"):
            self.sig.pop(k, None)

    def rv_seek(self, e) -> None:
        v = e.value if isinstance(e.value, list) else e.data
        if isinstance(v, dict):
            v = v.get("value")
        if isinstance(v, list) and v and isinstance(v[0], (int, float)):
            self.rv_t = float(v[0])
            if isinstance(e.data, dict) and "reading" in e.data and self.rv:
                self.rv_sel = next((x for x in self.rv.readings if x.n == e.data["reading"]), self.rv_sel)
                self.sig.pop("rv_list", None)

    def rv_label(self, key: str | None) -> None:
        r = self.rv_sel
        if self.rv is None or r is None:
            ui.notify("Pick a reading first.")
            return
        self.rv.label(r, key if key else r.label, self.rv_note.value)
        ui.notify(f"Reading {r.n}: {LABEL_WORDS.get(r.label, 'no label')}. Saved to labels.csv in "
                  f"{self.rv.folder.name if self.rv.folder else 'the run folder'}")
        self.sig.pop("rv_list", None)

    def _runs_tick(self) -> None:
        folder = self._copies_folder()
        listing = tuple((c["file"], c["decoded"]) for c in review.copies(folder))
        if self.changed("runs_list", (listing, self._rv_marked())):
            self.runs_list.set_content(self.runs_table())
            self.runs_where.set_text(f"Copies in {folder}" if folder else "No run folder")
        rv = self.rv
        status = (f"Reading {self.rv_busy}…" if self.rv_busy else self.rv_error or
                  ("Pick a run to read it." if rv is None else
                   f"Laptop fits: {rv.fit_done} of {len(rv.readings)} readings" if rv.fit_done < len(rv.readings)
                   else f"Tables in {rv.folder}"))
        if self.changed("rv_status", status):
            self.rv_status.set_text(status)
        if rv is None or self.rv_busy:
            return
        if self.changed("rv_kv", self.rv_file):
            self.rv_head.set_content(f"<h2>Run {html.escape(str(rv.rf.run_id))}</h2>")
            self.rv_kv.set_content("".join(f"<div>{html.escape(a)}</div><div>{html.escape(b)}</div>"
                                           for a, b in rv.facts()))
        if self.changed("rv_contact", (self.rv_file, len(rv.positions))):
            rounds = rv.rounds() or [None]
            self.rv_contacts.clear()
            self.rv_contact_charts = []
            with self.rv_contacts:
                if not rv.positions:
                    ui.label("No position was read in this run.").classes("sc-sub")
                    rounds = []
                for i, rnd in enumerate(rounds):
                    if rnd is not None and len(rounds) > 1:
                        gate = f", gate {rnd['gate']}" if rnd["gate"] is not None else ", no gate found"
                        ui.label(f"Mapping {i + 1} of {len(rounds)}{gate}").classes("sc-sub")
                    chart = self.chart("440px")
                    rv.show_round(rnd)
                    self.set_chart(chart, charts.contact_options(rv, self.theme["color"]))
                    self.rv_contact_charts.append(chart)
            rv.show_round(None)
        sig = (self.rv_file, rv.fit_done, tuple(x.label for x in rv.readings), self.rv_sel and self.rv_sel.n,
               self.rv_filter.value)
        if self.changed("rv_list", sig):
            self.rv_list.set_content(self.readings_table(rv, self.rv_sel, self.rv_filter.value))
        sel = self.rv_sel
        if self.changed("rv_plot", (self.rv_file, sel.n if sel else None, bool(sel and sel.laptop))):
            if sel:
                where = (f"{charts.PHASE_NAMES.get(sel.phase, '')} position {fmt(sel.pos, 2)}, "
                         if sel.phase is not None else "")
                fit = protocol.FIT_TEXT.get(sel.robot_fit, sel.robot_fit)
                self.rv_title.set_text(
                    f"Reading {sel.n}: {where}{sel.side or sel.source} side{' (locating)' if sel.loc else ''}, "
                    f"robot: {fit}, robot {fmt(sel.robot_cp)}, laptop {fmt((sel.laptop or {}).get('cp'))}")
            else:
                self.rv_title.set_text("Pick a reading in the list, or a ⊗ on the whole run.")
            self.rv_fit.set_content(self.fit_table(sel, rv))
            self.set_chart(self.rv_chart, charts.reading_options(rv, sel))
        tl = self.rv_tl
        end = float(tl["t"][-1]) if len(tl["t"]) else 0.0
        t0 = max(0.0, min(self.rv_t - review.TRACE_HALF_S, end - 2 * review.TRACE_HALF_S))
        t1 = min(end, t0 + 2 * review.TRACE_HALF_S)
        if self.changed("rv_over", (self.rv_file, round(t0, 1))):
            self.set_chart(self.rv_overview, charts.overview_options(rv, tl, self.rv_marks, (t0, t1)))
        if self.changed("rv_trace", (self.rv_file, round(t0, 1))):
            self.set_chart(self.rv_trace, charts.window_trace_options(tl, self.rv_marks, t0, t1))

    # ------------------------------------------------------------ settings view

    def _settings_view(self):
        with ui.element("div").classes("sc-grid2") as root:
            with ui.element("div").classes("sc-panel"):
                ui.html("<h2>Robot settings</h2>", sanitize=False)
                ui.label("Every setting the robot reports, by name and in normal units. Key is its name in "
                         "the firmware manual. Robot settings are accepted in Ready and in Fault; run "
                         "settings in Ready.").classes("sc-sub")
                with ui.element("div").classes("sc-row"):
                    ix.Button("Ask for every setting", lambda: self.command("settings", what="Settings"),
                              "secondary", "refresh")
                self.set_table = ui.html("", sanitize=False).classes("sc-rows").style("max-height: 520px")
                self.set_table.on("click", self.pick_setting,
                                  js_handler="(e)=>{const r=e.target.closest('tr[data-k]');"
                                             "if(r) emit(r.dataset.k)}")
                self._setting_editor("settings")
            with ui.element("div").style("display:grid; gap:16px; align-content:start"):
                self._firmware_panel()
                self._health_panel()
                self._wifi_panel()
                with ui.element("div").classes("sc-panel"):
                    ui.html("<h2>Dial angle source</h2>", sanitize=False)
                    self.angle_now = ui.label("").classes("sc-sub")
                    with ui.element("div").classes("sc-row"):
                        self.angle_pick = ix.Select("Source", ANGLE_SOURCES, "0", width="300px")
                        self.angle_b = ix.Button("Use it and restart the robot", self.use_angle_source,
                                                 "secondary", "refresh")
                    ui.label("The robot reads this only when it starts, so it restarts to apply it. Accepted "
                             "in Ready and in Fault.").classes("sc-sub")
                self._storage_panel()
                self._registers_panel()
        return root

    # ------------------------------------------------------------ firmware version

    # The robot names its firmware by commit (`hello` `fw`); the release comes
    # from this computer's copy of the repository (firmware/README.md,
    # "Firmware version"). Bambu Studio's device panel lists "Version:" with a
    # note in brackets (UpgradePanel.cpp), so the panel shows one Version row.
    def _firmware_panel(self) -> None:
        with ui.element("div").classes("sc-panel"):
            ui.html("<h2>Firmware</h2>", sanitize=False)
            ui.label("The commit the robot's firmware was built from, and in brackets the bench-tested release "
                     "it follows, from this computer's copy of the repository.").classes("sc-sub")
            with ui.element("div").classes("sc-kv"):
                ui.label("Version")
                self.fw_now = ui.label("")

    def _firmware_tick(self) -> None:
        r = self.r
        hello = r.hello if r.connected else None
        key = (None, None) if hello is None else (hello.get("fw"), r.fw_release)
        if not self.changed("firmware", key):
            return
        self.fw_now.set_text("Not known: the dashboard is not connected to the robot" if hello is None
                             else firmware_text(*key))

    # ------------------------------------------------------------ health record

    # The robot's newest `health` record as rows of figures, as Mainsail lists
    # a controller's load and awake time on its Machine page
    # (SystemPanelMcu.vue) and ESPHome's debug component reports free heap and
    # loop time (esphome.io/components/debug). A row turns amber where data
    # were lost or a core was busy more than 80% of the time, red above 95%
    # (protocol.health_rows).
    def _health_panel(self) -> None:
        with ui.element("div").classes("sc-panel"):
            ui.html("<h2>Robot health</h2>", sanitize=False)
            ui.label("How the robot itself ran, from its newest health record. It sends one at the end of each "
                     "position, at least once a minute while it works, and when it stops.").classes("sc-sub")
            self.health_kv = ui.html("", sanitize=False).classes("sc-kv")

    def _health_tick(self) -> None:
        r = self.r
        h = r.health
        key = (None if h is None else h.get("host_t"), r.ring_slots)
        if not self.changed("health", key):
            return
        rows = protocol.health_rows(h, r.health_totals, r.ring_slots)
        if not rows:
            self.health_kv.set_content("<div>Record</div><div>None yet since the dashboard started</div>")
            return
        cls = {"warning": ' class="sc-warn"', "alarm": ' class="sc-alarm"'}
        self.health_kv.set_content("".join(
            f"<div>{html.escape(k)}</div><div{cls.get(level, '')}>{html.escape(v)}</div>" for k, v, level in rows))

    # ------------------------------------------------------------ Wi-Fi over USB

    # Settings > Wi-Fi and host name, and its two dialogs: mock-up v28 (Wi-Fi,
    # flow and words from the Improv serial SDK 3.0.1 dialog and ESP Web Tools
    # 10.5.2) and v43 (host name). The robot takes both over USB only
    # (improv.py). The robot does not report the name of its network, so the
    # panel shows what its `wifi` event gives: online or not, address, host name.
    def _wifi_panel(self) -> None:
        self.wf_busy = False
        self.wf_nets: list[improv.Network] = []
        self.wf_sel = "__other"
        self.wf_typed = ""  # a network name typed under Join other…, kept across redraws
        self.wf_err = ""
        self.wf_pass: ix.Field | None = None
        self.wf_ssid: ix.Field | None = None
        self.hn_asked: str | None = None  # a name this tab set, until the robot reports a name
        self.wf_joined = ""  # the network of the last join from this tab, for the done screen
        self.wf_host = ""
        with ui.element("div").classes("sc-panel"):
            ui.html("<h2>Wi-Fi and host name</h2>", sanitize=False)
            ui.label("The robot takes its Wi-Fi network and host name over its USB cable only.").classes("sc-sub")
            with ui.element("div").classes("sc-kv"):
                ui.label("Wi-Fi")
                self.wf_now = ui.label("")
                ui.label("Address")
                self.wf_addr = ui.label("")
                ui.label("USB")
                self.wf_usb = ui.label("")
            with ui.element("div").classes("sc-row"):
                self.wifi_b = ix.Button("Connect to Wi-Fi", self.open_wifi, "secondary")
                self.host_b = ix.Button("Change host name", self.open_host, "secondary")
            self.wf_note = ui.label("").classes("sc-sub")
        with ui.dialog().props("persistent") as self.wf_dialog, ui.card().classes("sc-panel") \
                .style("width: min(520px, 92vw)"):
            ui.html("<h2>Configure Wi-Fi</h2>", sanitize=False)
            self.wf_body = ui.element("div").style("display:grid; gap:12px; width:100%")
            self.wf_foot = ui.element("div").classes("sc-row").style("justify-content:flex-end; width:100%")
        with ui.dialog().props("persistent") as self.hn_dialog, ui.card().classes("sc-panel") \
                .style("width: min(480px, 92vw)"):
            ui.html("<h2>Change host name</h2>", sanitize=False)
            self.hn_in = ix.Field("Host name", "", width="100%", max_length=improv.HOST_MAX,
                                  helper="Letters, digits and hyphens. No hyphen at the start or end.",
                                  on_change=self._hn_typed, on_enter=self.save_host)
            self.hn_addr = ui.label("").classes("sc-sub")
            self.hn_warn = ui.label("").classes("sc-err").props("role=alert")
            with ui.element("div").classes("sc-row").style("justify-content: flex-end; width: 100%"):
                ix.Button("Cancel", self.hn_dialog.close, "secondary")
                self.hn_save_b = ix.Button("Save", self.save_host, "primary")

    def _wifi_moving(self) -> bool:
        r = self.r
        return r.connected and r.state not in WIFI_STATES

    def _host_name(self) -> str:
        return (self.r.wifi or {}).get("host", "") if self.r.connected else ""

    def _wifi_tick(self) -> None:
        r, ws = self.r, self.r.wifi_setup
        if self.local and not ws.looking and time.monotonic() - ws.looked_t > USB_LOOK_S:
            ws.looking = True  # before the task runs, so the next tick does not start another
            self._look_task = asyncio.get_running_loop().create_task(ws.look())
        w = r.wifi if r.connected else None
        moving = self._wifi_moving()
        key = (r.connected, r.state, None if w is None else tuple(sorted(w.items())), ws.on_link(),
               ws.usb_port, moving)
        if self.hn_asked and w and w.get("host") and w["host"] != self.hn_asked:
            if w["host"].startswith(self.hn_asked + "-"):  # mDNS conflict (RFC 6762, section 9)
                ui.notify(f"Another device on the network already uses {self.hn_asked}.local. The robot took "
                          f"the name {w['host']} and saved it.", type="warning", timeout=0, close_button=True)
            self.hn_asked = None
        if moving and not self.wf_busy:
            self.wf_dialog.close()  # Stop stays reachable: the page under a dialog is inert (mock-up v28)
            self.hn_dialog.close()
        if not self.changed("wifi", key):
            return
        if w is None:
            self.wf_now.set_text("Not known: the dashboard is not connected to the robot" if not r.connected
                                 else "Not reported")
            self.wf_addr.set_text("")
        else:
            self.wf_now.set_text(f"Online, {w.get('ip', '')}" if w.get("online") else "Not online")
            port = f", port {w['port']}" if w.get("port") else ""
            self.wf_addr.set_text(f"{w.get('host', '')}.local{port}" if w.get("host") else "")
        if ws.on_link():
            self.wf_usb.set_text("The simulator's port stands for it" if isinstance(r.link, SimLink)
                                 else "This dashboard's link")
        elif ws.usb_port:
            self.wf_usb.set_text(f"Plugged in ({ws.usb_port})")
        else:
            self.wf_usb.set_text("Not plugged in" if self.local else "Not checked from this device")
        self.wifi_b.text("Change Wi-Fi" if w and w.get("online") else "Connect to Wi-Fi")
        self.wifi_b.enable(self.local and not moving)
        self.host_b.enable(self.local and not moving and ws.reachable())
        if not self.local:
            note = ("Open the dashboard on the computer it runs on to change Wi-Fi or the host name: from this "
                    "device the Wi-Fi password would cross the network unencrypted.")
        elif moving:
            note = WIFI_WHEN
        elif not ws.reachable():
            note = "Plug in the USB cable to change the host name. The robot takes a new name over USB only."
        else:
            note = ""
        self.wf_note.set_text(note)

    def _wf_show(self, state: str, detail: str = "") -> None:
        """One state of the Configure Wi-Fi dialog (mock-up v28, wfShow)."""
        self.wf_body.clear()
        self.wf_foot.clear()
        self.wf_pass = self.wf_ssid = None
        close = ("Close", self.wf_dialog.close, "secondary")
        buttons = [close]
        with self.wf_body:
            if state in ("scan", "busy"):
                with ui.element("div").classes("sc-center"):
                    ui.element("ix-spinner").props("size=large")
                    ui.label("Scanning for networks" if state == "scan" else "Trying to connect")
                buttons = []
            elif state == "nousb":
                ui.label("No USB connection. Connect the robot to this computer with a USB cable, then try "
                         "again.").classes("sc-center")
            elif state == "driver":
                ui.label("Wi-Fi can't be configured while the motor driver is on. Stop the robot, then try "
                         "again.").classes("sc-center")
            elif state == "noanswer":
                ui.label("The robot did not answer over USB. Check the cable, then try again.").classes("sc-center")
                buttons = [close, ("Try again", self.open_wifi, "secondary")]
            elif state == "done":
                with ui.element("div").classes("sc-center"):
                    ui.label("Robot connected to the network").style("font-weight:600")
                with ui.element("div").classes("sc-kv"):
                    for k, v in (("Network", self.wf_joined), ("Address", detail or "Not reported yet"),
                                 ("Host name", f"{self.wf_host}.local" if self.wf_host else "")):
                        ui.label(k)
                        ui.label(v)
                buttons = [close, ("Change Wi-Fi", self.open_wifi, "secondary")]
            else:  # form
                ui.label("Connect the robot to the network to start using it.")
                if self.wf_err:
                    ui.label(self.wf_err).classes("sc-err").props("role=alert")
                options = {str(i): f"{n.name}   {dbm(n.rssi)}, {'secured' if n.secured else 'open'}"
                           for i, n in enumerate(self.wf_nets)}
                options["__other"] = "Join other\u2026"
                ix.Select("Network", options, self.wf_sel, on_change=self._wf_pick, width="100%")
                other = self.wf_sel == "__other"
                net = None if other else self.wf_nets[int(self.wf_sel)]
                if other:
                    self.wf_ssid = ix.Field("Network Name", self.wf_typed, width="100%",
                                            on_change=self._wf_typed)
                if other or net.secured:
                    self.wf_pass = ix.Field("Password", "", width="100%", password=True, on_enter=self.wf_connect)
                buttons = [close, ("Connect", self.wf_connect, "primary")]
        with self.wf_foot:
            for text, fn, variant in buttons:
                ix.Button(text, fn, variant)

    def _wf_pick(self, value) -> None:
        self.wf_sel = str(value)
        self.wf_err = ""
        self._wf_show("form")

    def _wf_typed(self, value: str) -> None:
        self.wf_typed = value

    async def open_wifi(self) -> None:
        """Configure Wi-Fi: the robot's state, then a scan, then the form."""
        if self.wf_busy:
            return
        self.wf_err = ""
        self.wf_dialog.open()
        self._wf_show("scan")
        self.wf_busy = True
        try:
            async with self.r.wifi_setup.channel() as imp:
                if imp is None:
                    self._wf_show("nousb")
                    return
                try:
                    if await imp.state() == improv.STATE_STOPPED:
                        self._wf_show("driver")
                        return
                    self.wf_nets = await imp.scan()
                except improv.ImprovError:
                    self._wf_show("noanswer")
                    return
        finally:
            self.wf_busy = False
        self.r._note("wifi_setup", step="scan", networks=len(self.wf_nets))
        self.wf_sel = "0" if self.wf_nets else "__other"
        self._wf_show("form")

    async def wf_connect(self) -> None:
        """Connect: one Improv join packet, then the result. The password
        lives in this call and that packet only (improv.py)."""
        if self.wf_busy:
            return
        other = self.wf_sel == "__other"
        ssid = self.wf_typed.strip() if other else self.wf_nets[int(self.wf_sel)].name
        password = self.wf_pass.value if self.wf_pass else ""
        problem = improv.join_problem(ssid, password)
        if problem:
            self.wf_err = problem
            self._wf_show("form")
            return
        self._wf_show("busy")  # the form and its password field go
        self.wf_busy = True
        before = self.r.wifi
        result, address = "", ""
        try:
            async with self.r.wifi_setup.channel() as imp:
                if imp is None:
                    result = "nousb"
                else:
                    try:
                        await imp.join(ssid, password)
                        result = "joined"
                    except improv.ImprovError as e:
                        result = {None: "noanswer", improv.ERROR_UNABLE_TO_CONNECT: "unable"}.get(e.code, "unsaved")
                        if result == "unable" and await self._driver_on(imp):
                            result = "driver"
                    password = ""
                    if result == "joined":
                        try:
                            self.wf_host = await imp.hostname()
                        except improv.ImprovError:
                            self.wf_host = self._host_name()
        finally:
            password = ""
            self.wf_busy = False
        self.r._note("wifi_setup", step="join", result=result)
        if result == "joined":
            self.wf_joined = ssid
            # The robot reports its address in a `wifi` event on the link in
            # command (firmware design, "The robot's address, told to the host").
            deadline = time.monotonic() + ADDRESS_WAIT_S
            while time.monotonic() < deadline and not (self.r.wifi is not before and (self.r.wifi or {}).get("online")):
                await asyncio.sleep(0.1)
            w = self.r.wifi
            if w is not before and w and w.get("online"):
                address = w.get("ip", "")
            self._wf_show("done", address)
        elif result in ("unable", "unsaved"):
            self.wf_err = ("Unable to connect" if result == "unable" else
                           "The robot joined the network but could not save the settings. " + WIFI_WHEN)
            self._wf_show("form")
        else:
            self._wf_show(result)

    async def _driver_on(self, imp: improv.Improv) -> bool:
        """The robot answers "unable to connect" also while its motor driver
        is enabled (improv_serial.cpp, startJoin)."""
        try:
            return await imp.state() == improv.STATE_STOPPED
        except improv.ImprovError:
            return False

    def _hn_typed(self, value: str) -> None:
        self.hn_warn.set_text("")
        v = value.strip()
        if improv.host_name_problem(v) or v == self._host_name():
            self.hn_addr.set_text("")
            return
        follows = str(getattr(self.r.make_link, "host", "")).endswith(".local")
        self.hn_addr.set_text(f"The robot's address becomes {v}.local."
                              + (" The dashboard finds it under the new name by itself." if follows else ""))

    async def open_host(self) -> None:
        name = self._host_name()
        if not name:
            async with self.r.wifi_setup.channel() as imp:
                if imp is not None:
                    with contextlib.suppress(improv.ImprovError):
                        name = await imp.hostname()
        self.hn_in.set(name)
        self.hn_warn.set_text("")
        self.hn_addr.set_text("")
        self.hn_dialog.open()

    async def save_host(self) -> None:
        v = self.hn_in.value.strip()
        problem = improv.host_name_problem(v)
        if problem:
            self.hn_warn.set_text(problem)
            return
        if v == self._host_name():
            self.hn_dialog.close()
            return
        self.hn_save_b.enable(False)
        try:
            async with self.r.wifi_setup.channel() as imp:
                if imp is None:
                    self.hn_warn.set_text("Plug in the USB cable: the robot takes a new name over USB only.")
                    return
                try:
                    got = await imp.hostname(v)
                except improv.ImprovError as e:
                    self.hn_warn.set_text({
                        None: "The robot did not answer over USB. Check the cable, then try again.",
                        improv.ERROR_BAD_HOSTNAME: "The robot refused this host name.",
                    }.get(e.code, "The host name can be changed when the robot is Ready, Stopped, Finished or "
                                  "in Fault."))
                    return
        finally:
            self.hn_save_b.enable(True)
        self.r._note("wifi_setup", step="host_name", host=got)
        self.hn_asked = got
        self.hn_dialog.close()
        ui.notify(f"Host name changed to {got}. Address: {got}.local", type="positive")

    def _storage_panel(self) -> None:
        with ui.element("div").classes("sc-panel"):
            ui.html("<h2>Run storage on the robot</h2>", sanitize=False)
            self.storage_now = ui.label("").classes("sc-sub")
            with ui.element("div").classes("sc-row"):
                self.format_b = ix.Button("Format run storage", self.ask_format, "secondary", "trashcan")
            ui.label("Accepted in Ready, Stopped, Finished and Fault. The laptop keeps its own record of every "
                     "run in its run folders either way.").classes("sc-sub")
            if self.r.copies.folder is not None:
                ui.label("Before each Start the laptop copies the runs the robot has not marked as copied, into "
                         f"{self.r.copies.folder}. The robot deletes only copied runs, oldest first, when a new "
                         "run needs room.").classes("sc-sub").style("overflow-wrap: anywhere")
        # Confirmation before a step that cannot be undone: Siemens iX message
        # modal ("Use a clear, outcome-oriented title", "Do communicate
        # consequences clearly for destructive actions", "Close on backdrop
        # click: Disable for critical decisions"; button label verb and noun
        # match the heading, "Cancel" to go back); NN/g: no default Yes;
        # Microsoft: "use the term permanently". iX shows destructive actions
        # in its danger (red) variant; this HMI keeps red for faults and the
        # Stop button, so the button is primary.
        with ui.dialog().props("persistent") as self.format_dialog, ui.card().classes("sc-panel") \
                .style("max-width: 520px"):
            ui.html("<h2>Format run storage</h2>", sanitize=False)
            ui.label("This permanently deletes every run stored on the robot and its checkpoint. The runs this "
                     "laptop recorded stay in its run folders.")
            with ui.element("div").classes("sc-row").style("justify-content: flex-end; width: 100%"):
                ix.Button("Cancel", self.format_dialog.close, "tertiary")
                ix.Button("Format run storage", self.format_storage, "primary", "trashcan")

    def ask_format(self) -> None:
        self.format_dialog.open()

    async def format_storage(self) -> None:
        self.format_dialog.close()
        ui.notify("Formatting the robot's run storage.")
        try:
            why = await self.r.format_storage()
        except (asyncio.TimeoutError, ConnectionError) as e:
            ui.notify(f"Format run storage: no answer from the robot ({e.__class__.__name__}).", type="negative")
            return
        if why is None:
            ui.notify("Run storage formatted: runs are stored on the robot again.", type="positive")
        elif why.startswith("fs_"):
            ui.notify(protocol.FS_TEXT.get(why[3:], why), type="negative")
        elif why == "no_answer":
            ui.notify("Format run storage: the robot did not report the result.", type="negative")
        else:
            ui.notify(f"Format run storage refused: {protocol.why_text(why)}.", type="warning")

    def _storage_tick(self) -> None:
        r = self.r
        st = r.storage
        off = r.setting("run_store") == 0
        c = r.copies
        key = (r.connected, r.state, r.storage_n, bool(st), off, r.run_in_progress, r.run_in_progress_id,
               c.listed_t, len(c.copied))
        if not self.changed("storage", key):
            return
        if not st:
            self.storage_now.set_text("The robot has not reported its run storage." if r.connected
                                      else "Not connected.")
        else:
            ck = protocol.CK_TEXT.get(st.get("ck"), str(st.get("ck")))
            if st.get("ck") == "valid":
                ck = ck.format(run=st.get("run"), ended=", which ended" if st.get("ended") else
                               ", which had not ended")
            fs = protocol.FS_TEXT.get(st.get("fs_state"), "")
            if off and st.get("fs"):
                fs = "Runs are not stored on the robot: the robot setting run_store is 0."
            # The storage line is the robot's state at its start (firmware/README.md);
            # what changed since comes from the run_file, save and run_resume events.
            now = ""
            if r.run_in_progress:
                now = f" Run {r.run_in_progress_id} is in progress now."
            elif r.run_in_progress is False:
                now = " No run is in progress now."
            if c.listed_t is not None:
                n, k = len(c.runs), sum(1 for v in c.runs.values() if v.get("copied"))
                free = f"; {c.free / 1e6:.1f} MB free" if c.free is not None else ""
                now += (f" At {datetime.fromtimestamp(c.listed_t).strftime('%H:%M')} it held {n} "
                        f"run{'' if n == 1 else 's'}, {k} copied to the laptop{free}.")
            self.storage_now.set_text(f"{fs} When it started, it held {ck}.{now}".strip() if st.get("fs") else fs)
        # Where `runs` is accepted: the driver is disabled (firmware/README.md).
        self.format_b.enable(r.connected and bool(st) and r.state in ("Idle", "Stopped", "Aborted", "Complete"))

    def _registers_panel(self) -> None:
        with ui.element("div").classes("sc-panel"):
            ui.html("<h2>Motor driver registers</h2>", sanitize=False)
            ui.label("Reads the TMC2209's readable registers one after another and lists the fields that "
                     "are not 0, as Klipper's DUMP_TMC does.").classes("sc-sub")
            with ui.element("div").classes("sc-row"):
                self.reg_b = ix.Button("Read registers", self.read_registers, "secondary", "refresh")
            self.reg_out = ui.label("").classes("sc-mono")

    def _angle_tick(self) -> None:
        r = self.r
        key = (r.connected, r.state, r.angle_from_steps, r.setting("angle_src"), bool(r.hello))
        if not self.changed("angle", key):
            return
        if not r.hello:
            self.angle_now.set_text("Not connected.")
        else:
            now = ANGLE_NAMES[1 if r.angle_from_steps else 0]
            wait = (f" Set to {ANGLE_NAMES.get(r.setting('angle_src'))}, which applies after a restart."
                    if r.restart_pending else "")
            self.angle_now.set_text(f"In use: {now}.{wait}")
            want = r.setting("angle_src")
            self.angle_pick.set(str(want if want is not None else (1 if r.angle_from_steps else 0)))
        # angle_src is a robot setting (Idle or Aborted); restart also takes
        # Stopped, but the set comes first (firmware/README.md).
        self.angle_b.enable(r.connected and r.state in ("Idle", "Aborted"))

    async def use_angle_source(self) -> None:
        """angle_src, then restart: firmware/README.md, "Dial angle from the
        step count". A restart over Wi-Fi may drop the link before its ack
        arrives; the next hello confirms it."""
        r = self.r
        v = int(self.angle_pick.value)
        in_use = 1 if r.angle_from_steps else 0
        if v == in_use and r.setting("angle_src") in (None, v):
            ui.notify("The robot already uses this source.")
            return
        if r.setting("angle_src") != v:
            ack = await self.command("set", what="Dial angle source", k="angle_src", v=v)
            if not ack or not ack.get("ok"):
                return
        if v != in_use:
            await self.restart()

    async def restart(self) -> None:
        ui.notify("Restarting the robot. The dashboard connects again by itself.")
        why = await self.r.restart()
        if why is None:
            ui.notify("The robot restarted and is connected again.", type="positive")
        elif why == "no_hello":
            ui.notify(f"The robot did not connect again within {RESTART_WAIT_S:.0f} s. Check its "
                      "power and its link.", type="negative")
        elif why.startswith("reset_"):
            ui.notify(f"The robot is connected again, but it reports a {why[6:].replace('_', ' ')} reset, not the restart "
                      "it was sent.", type="warning")
        else:
            ui.notify(f"Restart refused: {protocol.why_text(why)}.", type="warning")

    async def read_registers(self) -> None:
        self.reg_b.enable(False)
        lines = []
        try:
            for name, addr in tmc2209.READABLE.items():
                try:
                    ack, _ = await self.r.cmd("driver_reg", reg=addr)
                except (asyncio.TimeoutError, ConnectionError) as e:
                    lines.append(f"{name}: no answer ({e.__class__.__name__})")
                    break
                if not ack.get("ok"):
                    lines.append(f"{name}: refused, {protocol.why_text(ack.get('why'))}")
                    if ack.get("why") in ("bad_command", "no_answer"):
                        break
                    continue
                for _ in range(40):  # the event follows the ack
                    m = self.r.driver_regs.get(addr)
                    if m and m["host_t"] > time.time() - 2:
                        break
                    await asyncio.sleep(0.025)
                m = self.r.driver_regs.get(addr)
                lines.append(tmc2209.pretty(name, m["v"]) if m else f"{name}: no value")
                self.reg_out.set_text("\n".join(lines))
        finally:
            self.reg_out.set_text("\n".join(lines))
            self.reg_b.enable(True)

    # ------------------------------------------------------------ console view

    def _console_view(self):
        with ui.element("div").classes("sc-panel") as root:
            ui.html("<h2>Console</h2>", sanitize=False)
            ui.label("Every line to and from the robot. Type one JSON line and press Enter to send it; a command "
                     "without an id gets one. Samples, pings and pongs are hidden unless shown.").classes("sc-sub")
            ui.label(f"Everything is recorded to {self.s.recorder.folder}").classes("sc-sub")
            with ui.element("div").classes("sc-row"):
                self.show_all = ui.element("ix-checkbox").props('label="Show samples, pings and pongs"')
                self.show_all.on("checked-change", self.toggle_lines, ["detail"])
            self.log = ui.log(max_lines=800).classes("sc-log sc-mono")
            with ui.element("div").classes("sc-row"):
                self.line_in = ix.Field("Line", "", "min(640px, 100%)", on_enter=lambda: self.send_line(),
                                        placeholder='{"t":"cmd","op":"settings"}')
                ix.Button("Send", lambda: self.send_line(), "primary")
        return root

    def toggle_lines(self, e) -> None:
        self.show_all_lines = bool(e.args.get("detail"))
        self.log.clear()
        self.console_seen = max(0, self.s.line_count - 800)

    def _line_shown(self, kind: str) -> bool:
        return self.show_all_lines or kind not in ("d", "ping", "pong")

    async def send_line(self) -> None:
        text = self.line_in.value.strip()
        if not text:
            return
        try:
            await self.r.send_line(text)
        except (ValueError, ConnectionError, protocol.LineTooLong) as e:
            ui.notify(f"Not sent: {e}", type="warning")
            return
        self.line_in.set("")

    # ------------------------------------------------------------ commands

    async def command(self, op: str, what: str | None = None, **args) -> dict | None:
        try:
            ack, _ = await self.r.cmd(op, **args)
        except (asyncio.TimeoutError, ConnectionError) as e:
            ui.notify(f"{what or op}: no answer from the robot ({e.__class__.__name__}).", type="negative")
            return None
        if not ack.get("ok"):
            ui.notify(f"{what or op.capitalize()} refused: {protocol.why_text(ack.get('why'))}.", type="warning")
        return ack

    async def start(self) -> None:
        """Start, after copying every run the robot has not marked as copied
        (Stuart, 28 Nov; dashboard design, "Copy before Start"): the robot
        then deletes only copied runs when the new run needs room, so its
        flash_full refusal can only follow a copy that failed."""
        r = self.r
        if r.copies.busy:
            return
        r.copies.notice = None
        if r.copies.can_copy():
            disk_full = False
            try:
                done = await r.copies.copy_uncopied(skip=r.run_in_progress_id if r.run_in_progress else None)
            except ConnectionError:
                r.copies.notice = ("warning", "Copy stopped: the link to the robot dropped. Start was not sent, and "
                                  "the runs not yet copied stay on the robot. Press Start when the link is back.")
                return
            except CopyError as e:
                done = e.done
                what = f"Run {e.run}" if e.run is not None else "The robot's runs"
                if e.why == "cancelled":
                    r.copies.notice = ("info", f"Start cancelled: Stop pressed. {what} stays on the robot, "
                                      "not yet copied to the laptop.")
                    return
                disk_full = e.why == "disk_full"
                if e.run is not None or e.why not in ("busy",):
                    ui.notify(f"{what} {'was' if e.run is not None else 'were'} not copied to the laptop: "
                              f"{protocol.COPY_WHY_TEXT.get(e.why, e.why)}. "
                              f"{'It stays' if e.run is not None else 'They stay'} on the robot.",
                              type="warning", multi_line=True)
            for rec in done:
                self._notify_copied(rec)
            await self.packml("start")
            if disk_full:
                ui.notify("The laptop disk is full: this run is saved on the robot only until it is copied. Free "
                          "space on the laptop; the next Start copies the runs then.", type="warning", multi_line=True)
            return
        await self.packml("start")

    def _notify_copied(self, rec: dict) -> None:
        size = f"{rec['bytes'] / 1e3:.0f} kB" if rec["bytes"] < 1e6 else f"{rec['bytes'] / 1e6:.1f} MB"
        if rec.get("bad_at") is None:
            ui.notify(f"Copied run {rec['run']} to the laptop ({size}).")
        else:
            ui.notify(f"Copied run {rec['run']} to the laptop ({size}). The copy is exact, but the robot's file "
                      f"holds a damaged part from byte {rec['bad_at']} on.", type="warning", multi_line=True)

    async def packml(self, op: str) -> None:
        args = {}
        if op == "start":
            # Firmware without run storage ignores the field.
            args["time"] = protocol.host_time()
        if op == "clear":
            self.clear_sent_t = time.time()  # for the banner's "did not hold"
        await self.command(op, what={"hold": "Pause", "unhold": "Resume"}.get(op, op.capitalize()), **args)

    async def stop(self) -> None:
        # A second Stop while the robot is stopping disables the driver at
        # once (machine.cpp, Machine::command).
        self.r.jog_release()
        self.r.copies.cancel()  # Stop cancels the Start that waits for the copy
        await self.command("stop", what="Stop")

    async def set_mode(self, mode: str) -> None:
        if self.r.mode and mode == self.r.mode.lower():
            return
        await self.command("mode", mode=mode, what="Mode change")

    async def set_dial(self, n: float | None = None) -> None:
        if n is None:
            n = self.dial_n.number()
        if n is None:
            ui.notify("Type the number the dial shows.", type="warning")
            return
        ack = await self.command("dial", n=n, what="Dial position")
        if ack and ack.get("ok"):
            ui.notify(f"Dial position set: {n:g}.")

    def jog(self, direction: int) -> None:
        nps = self.jog_speed.number() or 1.0
        self.r.jog_press(direction, nps)

    def jog_stop(self) -> None:
        self.r.jog_release()

    async def goto(self) -> None:
        n = self.goto_n.number()
        if n is None:
            ui.notify("Type the number to go to.", type="warning")
            return
        turns = int(self.goto_turns.number() or 0)
        await self.command("goto", to=n, dir=int(self.goto_dir.value), turns=turns, what="Go to")

    async def read(self) -> None:
        n = self.read_n.number()
        if n is None:
            ui.notify("Type the number to read toward.", type="warning")
            return
        stop = self.read_stop.number() or 0
        self.read_result.set_text("Reading…")
        try:
            ack, done = await self.r.cmd("read", wait_done=True, done_timeout=120, to=n,
                                         dir=int(self.read_dir.value), nps=0, stop_mNm=stop)
        except (asyncio.TimeoutError, ConnectionError) as e:
            self.read_result.set_text(f"No answer from the robot ({e.__class__.__name__}).")
            return
        if not ack.get("ok"):
            self.read_result.set_text(f"Refused: {protocol.why_text(ack.get('why'))}.")
            return
        cp = f", contact point {done['cp']:.3f}" if done and done.get("cp") is not None else ""
        self.read_result.set_text(f"Ended: {done.get('why')}, fit {done.get('fit')}{cp}. "
                                  "It is under Readings.")

    # ------------------------------------------------------------ resume and end run
    # Stopped with a run in progress offers Resume and End run (firmware
    # run storage step 3; HMI rules: OPC UA PackML 6.3.6, Rockwell, Klipper;
    # mock-up v43). End run cannot be undone, so it asks first (NN/g), with
    # the mock-up's words: "End the run? It cannot be resumed. Its data is
    # kept." and Keep run.

    def _can_resume_run(self) -> bool:
        r = self.r
        return r.state == "Stopped" and r.mode == "Production" and bool(r.run_in_progress)

    async def resume(self) -> None:
        if self.r.state == "Held":
            await self.unhold()
        elif self._can_resume_run():
            await self._run_resume()

    async def _run_resume(self) -> None:
        try:
            ack, _ = await self.r.cmd("run_resume")
        except (asyncio.TimeoutError, ConnectionError) as e:
            ui.notify(f"Resume: no answer from the robot ({e.__class__.__name__}).", type="negative")
            return
        if not ack.get("ok"):
            self.r.resume_refused(ack.get("why"))  # shown in the bar, with the way on

    async def reset(self) -> None:
        if self._can_resume_run():
            self.end_dialog.open()  # in Production mode reset is End run
        else:
            await self.packml("reset")

    def _end_run_dialog(self) -> None:
        with ui.dialog().props("persistent") as self.end_dialog, ui.card().classes("sc-panel") \
                .style("max-width: 520px"):
            ui.html("<h2>End run</h2>", sanitize=False)
            ui.label("End the run? It cannot be resumed. Its data is kept, on the robot and in this laptop's "
                     "run folder.")
            with ui.element("div").classes("sc-row").style("justify-content: flex-end; width: 100%"):
                ix.Button("Keep run", self.end_dialog.close, "tertiary")
                ix.Button("End run", self.end_run, "primary")

    def ask_end_run(self) -> None:
        self.end_dialog.open()

    async def end_run(self) -> None:
        self.end_dialog.close()
        ack = await self.command("reset", what="End run")
        if ack and ack.get("ok"):
            ui.notify("Run ended. Its data is kept.")

    async def _wait(self, cond, seconds: float, what: str) -> bool:
        deadline = time.monotonic() + seconds
        while not cond():
            if time.monotonic() > deadline or not self.r.connected:
                ui.notify(f"{what}: the robot did not get there in {seconds:g} s.", type="warning")
                return False
            await asyncio.sleep(0.05)
        return True

    async def set_dial_for_resume(self) -> None:
        """dial_moved: the dial position is set in a Manual session, which
        leaves the run in progress (firmware/README.md, "Setting the dial
        position while a run is in progress"): Manual mode, Reset, the lock
        profile if the robot restarted, Start, then the Manual tab."""
        r = self.r
        for op, args, cond, what in (
                ("mode", {"mode": "manual"}, lambda: r.mode == "Manual", "Manual mode"),
                ("reset", {}, lambda: r.state == "Idle", "Reset")):
            ack = await self.command(op, what=what, **args)
            if not (ack and ack.get("ok")) or not await self._wait(cond, 15, what):
                return
        await r.wait_background()  # the run values a restart lost go back first
        ack = await self.command("start", what="Start", time=protocol.host_time())
        if not (ack and ack.get("ok")) or not await self._wait(lambda: r.state == "Execute", 15, "Start"):
            return
        self.show("manual")
        ui.notify("Turn the dial with the jog buttons, then Set zero (or type the number the dial shows). "
                  "Then press Resume the run.")

    async def resume_after_dial(self) -> None:
        r = self.r
        if r.state != "Stopped":
            ack = await self.command("stop", what="Stop")
            if not (ack and ack.get("ok")) or not await self._wait(lambda: r.state == "Stopped", 15, "Stop"):
                return
        ack = await self.command("mode", what="Auto mode", mode="production")
        if not (ack and ack.get("ok")) or not await self._wait(lambda: r.mode == "Production", 15, "Auto mode"):
            return
        self.show("run")
        await self._run_resume()

    async def unhold(self, wheels: int | None = None) -> None:
        args = {"wheels": wheels} if wheels is not None else {}
        await self.command("unhold", what="Resume", **args)

    def key(self, e) -> None:
        if not e.action.keydown or e.action.repeat:
            return
        k = e.key.name if hasattr(e.key, "name") else str(e.key)
        if k == "Escape":
            asyncio.get_running_loop().create_task(self.stop())
        elif self.view == "readings" and k in ("1", "2", "3"):
            self.label({"1": "real", "2": "false", "3": "unclear"}[k])
        elif self.view == "runs" and k in ("1", "2", "3"):
            self.rv_label({"1": "real", "2": "false", "3": "unclear"}[k])

    # ------------------------------------------------------------ redraw

    def changed(self, name: str, value) -> bool:
        if self.sig.get(name) == value:
            return False
        self.sig[name] = value
        return True

    def set_chart(self, chart, options: dict) -> None:
        options["textStyle"] = {"fontFamily": "IBM Plex Sans, system-ui, sans-serif"}
        chart.options.clear()
        chart.options.update(options)
        chart.update()

    def tick(self) -> None:
        self._header()
        self._banner()
        self._copy_tick()
        v = self.view
        if v == "run":
            self._run_tick()
        elif v == "manual":
            self._manual_tick()
        elif v == "readings":
            self._readings_tick()
        elif v == "runs":
            self._runs_tick()
        elif v == "settings":
            if self.changed("settings", (tuple((k, e.get("v")) for k, e in self.r.settings.items()),
                                         self.edit_key)):
                self.set_table.set_content(self.settings_table(list(self.r.settings), layer=True))
                self.editors["settings"][0].set_text(self.editor_text("settings"))
            self._firmware_tick()
            self._health_tick()
            self._wifi_tick()
            self._angle_tick()
            self._storage_tick()
        elif v == "console":
            self._console_tick()

    def _header(self) -> None:
        r = self.r
        st = r.state
        fault_key = ((r.fault or {}).get("fault"), (r.fault or {}).get("bits"), (r.fault or {}).get("why"))
        if self.changed("head", (r.connected, st, r.mode, r.why, fault_key, r.simulated,
                                 r.run_in_progress, r.copies.busy)):
            self.state_name.set_text(r.state_label)
            sub = []
            if r.mode:
                sub.append("Auto" if r.mode == "Production" else r.mode)
            if r.fault:
                n_other = len([c for c in protocol.fault_codes(int(r.fault.get("bits") or 0))
                               if c != r.fault.get("fault")])
                sub.append(protocol.record_title(r.fault)
                           + (f" +{n_other}" if n_other else ""))
            elif st in ("Held", "Holding") and r.why:
                sub.append("paused by you" if r.why == "command" else f"paused by the robot: {r.why}")
            self.state_sub.set_text(", ".join(sub))
            self.sim_tag.set_visibility(r.simulated)
            self.stall_tag.set_visibility(r.stall_check is False)
            ok = r.connected
            self.b_start.enable(ok and st == "Idle" and not r.copies.busy)  # off during the copy before Start
            self.b_pause.enable(ok and st == "Execute" and r.mode == "Production")
            self.b_resume.enable(ok and (st == "Held" or self._can_resume_run()))
            self.b_reset.enable(ok and st in ("Stopped", "Complete"))
            self.b_clear.enable(ok and st == "Aborted")
            self.b_stop.enable(ok)
            self.b_stop.text("Stop now: motor current off" if st == "Stopping" else "Stop")
            self.mode_sel.enable(ok and st == "Stopped")
            if r.mode:
                self.mode_sel.set(r.mode.lower())
        if r.connected:
            lat = f", {r.latency_ms:.0f} ms" if r.latency_ms is not None else ""
            text = f"Connected to {r.link_name}{lat}"
        else:
            last = datetime.fromtimestamp(r.last_rx).strftime("%H:%M:%S") if r.last_rx else "never"
            text = f"Disconnected, last data {last}. Trying again every second."
        if self.changed("link", text):
            self.link_text.set_text(text)

    def _copy_tick(self) -> None:
        r = self.r
        p = r.copies.shown_progress()
        if p is None:
            if self.changed("copy", None):
                self.copy_panel.set_visibility(False)
            return
        n = p["runs"]
        if p.get("purpose") == "run":
            # The copy of the run in progress is behind the robot's last save.
            # It catches up one part at the end of each position, so the bar
            # moves in steps (firmware design, "Consequence of the flash rule
            # for downloads"), and the total grows with each save.
            label = "Copying the run in progress to the laptop at the end of each position"
        else:
            label = (f"Copying {n} run{'' if n == 1 else 's'} to the laptop "
                     + ("before Start" if p.get("purpose") == "start" else "so the robot can make room and carry on"))
        total = max(p["total"], 1)
        pc = min(100, round(100 * p["done"] / total))
        if p["total"] < 1e6:
            helper = f"{p['done'] / 1e3:.0f} of {p['total'] / 1e3:.0f} kB ({pc}%)"
        else:
            helper = f"{p['done'] / 1e6:.1f} of {p['total'] / 1e6:.1f} MB ({pc}%)"
        if self.changed("copy", (label, helper)):
            self.copy_bar._props.update({"label": label, "helper-text": helper, "value": pc})
            self.copy_bar.update()
            self.copy_panel.set_visibility(True)

    def _banner(self) -> None:
        r = self.r
        key = (r.state, r.why, (r.fault or {}).get("fault"), (r.fault or {}).get("bits"),
               (r.fault or {}).get("why"), len(r.low_points),
               bool(r.wheel_count), len(r.trials), len(r.wheel_ids), len(r.deferred), r.restart_pending, r.storage_n,
               r.mode, r.run_in_progress, len(r.resumes), r.copies.notice, str(r.copies.hold), len(r.faults),
               str(r.self_test))
        if not self.changed("banner", key):
            return
        self.banner.clear()
        st = r.state
        with self.banner:
            if r.copies.notice:
                self._bar(r.copies.notice[0], r.copies.notice[1], [])
            if st in protocol.FAULT_STATES and r.fault:
                title, text, details = self._fault_text()
                self._bar("alarm", text, [("Clear fault", lambda: self.packml("clear"))], title=title,
                          details=details)
            elif st in ("Held", "Holding") and r.why and r.why != "command":
                self._hold_bar()
            elif self._can_resume_run():
                last = r.resumes[-1] if r.resumes else None
                if last is not None and not last.get("ok"):
                    why = last.get("why")
                    first = (("Set dial position", self.set_dial_for_resume) if why in protocol.RESUME_NEEDS_DIAL
                             else ("Resume", self.resume))
                    self._bar("warning", f"Resume refused: {protocol.resume_text(why)} ({why})",
                              [first, ("End run…", self.ask_end_run)])
                else:
                    self._bar("info", "Stopped. The motor is off, and the run is in progress on the robot. Resume "
                              "goes on with the first position or trial combination that was not finished, from "
                              "its first move. End run ends it.",
                              [("Resume", self.resume), ("End run…", self.ask_end_run)])
            elif r.mode == "Manual" and r.run_in_progress and st in ("Idle", "Execute", "Stopped"):
                self._bar("info", "A run is in progress on the robot; this Manual session leaves it so. Set the dial "
                          "position on the Manual tab, then resume the run.",
                          [("Resume the run", self.resume_after_dial)])
            elif st == "Complete":
                opened = [t for t in r.trials if t.get("opened")]
                gate = [lp for lp in r.low_points if lp.get("ph") == 5 and lp.get("n") is not None]
                text = ("Run finished: the lock opened on " + "-".join(str(x) for x in opened[-1]["n"])
                        if opened else f"Run finished: gate number {gate[-1]['n']}" if gate
                        else "Run finished.")
                self._bar("info", text + ". Press Reset for another run.", [])
            st = r.storage or {}
            if st and not st.get("fs") and st.get("fs_state") in ("damaged", "failed"):
                self._bar("info", protocol.FS_TEXT[st["fs_state"]] + " The laptop still records every run.",
                          [("Format run storage", self.ask_format)])
            if r.fram_why:
                self._bar("warning", protocol.fram_notice(r.fram_why), [], title="FRAM chip not used")
            if r.restart_pending:
                self._bar("info", f"The robot reads {r.restart_pending} only when it starts, so it goes on with the "
                          "old value until it restarts. Restart is accepted in Ready, Stopped and Fault.",
                          [("Restart now", self.restart)])

    def _hold_bar(self) -> None:
        r = self.r
        why = r.why
        if why == "wheel_count":
            wc = r.wheel_count or {}
            meas, wheels = wc.get("meas"), r.setting("wheels")
            self._bar("warning", f"Paused by the robot: the wheel count measured {meas} wheels and the lock "
                      f"profile says {wheels}. Choose the count the run goes on with.",
                      [(f"Use measured ({meas})", lambda: self.unhold(meas)),
                       (f"Use manual ({wheels})", lambda: self.unhold(wheels))])
        elif why == "no_low_point":
            lp = next((x for x in reversed(r.low_points) if x.get("n") is None), {})
            self._bar("warning", "Paused by the robot: no position stood out in the Mapping: the narrowest "
                      f"contact region is {fmt(lp.get('w'))} numbers wide and the high level is "
                      f"{fmt(lp.get('high'))} numbers. Look at the contact graph and the readings under "
                      "Readings, then repeat the mapping, or press Stop.",
                      [("Repeat mapping", lambda: self.unhold())])
        elif why == "dial_slip":
            # The robot cleared the dial position and refuses Unhold until Set
            # zero, a Manual-mode command (firmware/README.md, `dial_slip`).
            ds = r.dial_slips[-1] if r.dial_slips else {}
            shift = ds.get("shift")
            size = f" by {fmt(abs(shift))} numbers" if shift is not None else ""
            self._bar("warning", f"Paused by the robot: the dial slipped on the dial holder{size}. Both contact "
                      "points moved the same way from where this run first measured them. Press Stop, set the "
                      "dial position on the Manual tab, then resume the run: this phase starts again.",
                      [("Stop", self.stop)])
        elif why == "reading_rejected":
            self._bar("warning", "Paused by the robot: a reading found no contact point, or it was rejected "
                      "four times in a row by the fit or a false-contact check. Look at it under Readings, "
                      "then Resume or Stop.",
                      [("Resume", lambda: self.unhold()), ("Open readings", lambda: self.show("readings"))])
        elif why == "wheel_unclear":
            wi = r.wheel_ids[-1] if r.wheel_ids else {}
            high, low = wi.get("high"), wi.get("low")
            half = (high + low) / 2 if high is not None and low is not None else None
            widths = ", ".join(f"wheel {i + 1} {fmt(w)}" for i, w in enumerate(wi.get("w") or []) if w is not None)
            self._bar("warning", f"Paused by the robot: the wheel tests for gate {wi.get('n')} did not pick out "
                      f"one wheel. A test reads high above {fmt(half)} numbers, halfway between the Mapping's "
                      f"high level {fmt(high)} and the narrowest width {fmt(low)}; the widths were {widths}. "
                      "Dial the tests again, or press Stop.",
                      [("Dial the tests again", lambda: self.unhold())])
        elif why == "flash_full" and r.copies.hold is not None:
            # The laptop copies the runs the robot holds; after a copy is
            # confirmed in Held the robot saves, deleting the copied run, and
            # unholds by itself (firmware/README.md, "Runs stored on the robot").
            h = r.copies.hold
            head = "Paused by the robot: its flash is full, so it could not save the run there. "
            if h["state"] in ("copying", "copied"):
                text = (head + "The laptop is copying the runs the robot holds; once one is copied, the robot "
                        "deletes it, saves and carries on by itself.")
            elif h["state"] == "nothing":
                text = (head + "Every other run on it is copied already, so this run fills the flash alone. Press "
                        "Stop, then End run ends the run and keeps its data.")
            else:
                what = f"copy run {h['run']}" if h.get("run") is not None else "copy the robot's runs"
                text = (head + f"The laptop could not {what}: "
                        f"{protocol.COPY_WHY_TEXT.get(h.get('why'), h.get('why'))}. It tries again every "
                        f"{HOLD_RETRY_S:.0f} s. The laptop still records the run in its run folder.")
            self._bar("warning", text, [("Try the save again", lambda: self.unhold())])
        elif why in ("flash_full", "save_failed"):
            # Unhold tries the save again (firmware/README.md, "Runs stored
            # on the robot"); a format is accepted only once the robot stops.
            self._bar("warning", "Paused by the robot: " + (
                "its flash is full, so it could not save the run there. " if why == "flash_full" else
                "it could not write the run to its flash. ") + "The laptop still records the run in its run "
                "folder. Try the save again, or press Stop" + (
                "; once the robot has stopped, Format run storage, under Settings, makes room."
                if why == "flash_full" else "."),
                [("Try the save again", lambda: self.unhold())])
        else:
            self._bar("warning", f"Paused by the robot: {why}.", [("Resume", lambda: self.unhold())])

    def _fault_text(self) -> tuple[str, str, str]:
        """The fault banner as title, what to do, and details. The banner
        shows the first two; the details wait behind a Details link (NN/g,
        progressive disclosure). One idea per sentence (Google Technical
        Writing One; PlainLanguage.gov)."""
        r = self.r
        code = r.fault.get("fault")
        title, what, todo = protocol.fault_help(r.fault)
        lines = [todo]
        # A fault raised in Clearing is a Clear that did not hold. Each try
        # makes a new record, so the time changes with every press: an alarm
        # system answers a reset of an alarm whose condition is still active
        # with an error, not with silence.
        if r.fault.get("state") == "Clearing" and r.faults and r.faults[-1]["host_t"] >= self.clear_sent_t:
            at = datetime.fromtimestamp(r.faults[-1]["host_t"]).strftime("%H:%M:%S")
            lines.append(f"Clear at {at} failed: the cause is still there.")
        why = r.fault.get("why")
        details = [what, f"Code {code}{f' ({why})' if why else ''}, in state {r.fault.get('state')}."]
        others = [c for c in protocol.fault_codes(int(r.fault.get("bits") or 0)) if c != code]
        if others:
            details.append("Also on record: " + ", ".join(f"{protocol.fault_title(c)} ({c})" for c in others) + ".")
        return title, "\n".join(lines), "\n".join(d for d in details if d)

    def _bar(self, kind: str, text: str, buttons, title: str | None = None, details: str | None = None) -> None:
        color = {"alarm": "var(--theme-color-alarm)", "warning": "var(--theme-color-warning)",
                 "info": "var(--theme-color-info)"}[kind]
        with ui.element("div").classes("sc-panel").style(f"border-left: 4px solid {color}; flex-direction: row;"
                                                          " flex-wrap: wrap; align-items: center"):
            with ui.element("div").style("flex: 1 1 420px"):
                if title:
                    ui.label(title).style("font-weight: 700")
                ui.label(text).style("white-space: pre-line")
                if details:
                    with ui.expansion("Details").props("dense").classes("sc-sub"):
                        ui.label(details).style("white-space: pre-line")
            for text_b, fn in buttons:
                ix.Button(text_b, fn, "primary" if kind != "info" else "secondary")

    def _run_tick(self) -> None:
        r = self.r
        kv = self._run_facts()
        if self.changed("run_kv", kv):
            self.run_kv.set_content("".join(f"<div>{html.escape(a)}</div><div>{html.escape(b)}</div>"
                                            for a, b in kv))
        keys = [k for k in RUN_INFO if k in r.settings]
        if self.changed("run_table", (tuple((k, r.settings[k].get("v")) for k in keys), self.edit_key)):
            self.run_table.set_content(self.settings_table(keys, layer=False))
            self.editors["run"][0].set_text(self.editor_text("run"))
        if self.changed("contact", (len(r.positions), len(r.low_points), r.grad, len(r.resumes))):
            self.set_chart(self.contact_chart, charts.contact_options(r, self.theme["color"]))

    def _run_facts(self) -> tuple:
        r = self.r
        facts = [("State", r.state_label)]
        if r.wheel_count:
            wc = r.wheel_count
            facts.append(("Wheel count", f"{wc.get('n')} (measured {wc.get('meas')})"))
        for ph, name in charts.PHASE_NAMES.items():
            n = sum(1 for p in r.positions if p.get("ph") == ph)
            if n:
                facts.append((name, f"{n} position{'' if n == 1 else 's'} read"))
        for lp in r.low_points:
            what = "Gate number" if lp.get("ph") == 5 else "Low point (Mapping)"
            facts.append((what, "none stood out" if lp.get("n") is None else
                          f"{lp['n']} (narrowest {fmt(lp.get('w'))}, high level {fmt(lp.get('high'))})"))
        for wi in r.wheel_ids:
            facts.append((f"Wheel of gate {wi.get('n')}",
                          f"wheel {wi['wheel']}" if wi.get("wheel") is not None else "unclear"))
        p_from = r.mapping_from[0]
        after = [w for w in r.wheel_ids if w.get("wheel") is not None and w["pos_index"] == p_from]
        if after:
            facts.append(("Contact graph", f"the Mapping after gate {after[-1].get('n')} (wheel {after[-1]['wheel']})"))
        left = r.deferred_now
        if left:
            facts.append(("Deferred positions", ", ".join(
                (f"{charts.PHASE_NAMES.get(e.get('ph'), e.get('ph'))} {fmt(e.get('pos'), 2)}"
                 if e.get("wheel") is None else f"Test of wheel {e['wheel']} at gate {fmt(e.get('pos'), 2)}")
                + f" ({str(e.get('why', '')).replace('_', ' ')})"
                for e in left)))
        for t in r.trials[-3:]:
            facts.append(("Trial " + "-".join(str(x) for x in t.get("n", [])),
                          "opened" + (f", stopped at {t.get('stop')}" if t.get("stop") is not None else "")
                          if t.get("opened") else "did not open"))
        facts.append(("Readings", str(sum(1 for x in r.readings if x.source == "run"))))
        facts.append(("Run folder", str(self.s.recorder.folder)))
        # Every fault record since the dashboard started, newest first: the
        # first-out fault, then the others on record (ISA-18.2 keeps a history
        # of alarms beside the active ones).
        for f in reversed(r.faults[-10:]):
            facts.append((f"Fault {datetime.fromtimestamp(f['host_t']).strftime('%H:%M:%S')}",
                          f"{protocol.fault_summary(f)}, in {f.get('state')}"))
        facts.extend(("Resumed", text) for text in self._resume_facts())
        stored = self._stored_on_robot()
        if stored:
            facts.append(("Stored on the robot", stored))
        if r.noise:
            facts.append(("Load cell noise", f"{r.noise.get('unm')} µN·m (limit {r.noise.get('lim_unm')})"))
        return tuple(facts)

    def _resume_facts(self) -> list[str]:
        """Each resume of this run, for readings that look odd after it
        (Stuart, 29 Nov: does it note that power was cut and restarted?)."""
        r = self.r
        out, since = [], r.run_started or 0
        for e in r.resumes:
            if not e.get("ok"):
                continue
            at = e["host_t"]
            restarts = [x for x in r.restarts if since <= x["host_t"] <= at]
            since = at
            i = e["pos_index"]

            def pos(m: dict) -> str:
                v = m.get("pos")
                return fmt(float(v), 2) if isinstance(v, (int, float)) else fmt(v)
            if i < len(r.positions):
                where = f"before position {pos(r.positions[i])}"
            elif r.positions:
                where = f"after position {pos(r.positions[-1])}"
            else:
                where = "before the first position"
            text = where + ("; after a robot restart (" + ", ".join(str(x.get("reset")) for x in restarts) + ")"
                            if restarts else "")
            if e.get("zero_set"):
                text += "; dial position set again since"
            elif e.get("moved_mdeg") is not None:
                text += f"; the dial stood {e['moved_mdeg'] / 1000:.3f}° from where the last save left it"
            if e.get("gap"):
                text += "; the records after the last save were lost"
            out.append(text)
        return out

    def _stored_on_robot(self) -> str | None:
        """This run's file on the robot, from its `run_file` and `save` events."""
        r = self.r
        rf, last = r.run_file, r.last_save
        if rf is None:
            return "no: the robot setting run_store is 0" if r.setting("run_store") == 0 else None
        if not rf.get("ok"):
            why = rf.get("why")
            return f"no: the run's file could not be made ({protocol.SAVE_WHY_TEXT.get(why, why)})"
        text = f"run {rf.get('run')}"
        deleted = rf.get("deleted") or 0
        if deleted:
            text += f", after deleting {deleted} copied run{'' if deleted == 1 else 's'} to make room"
        saves = f"{r.save_n} save{'' if r.save_n == 1 else 's'}"
        if last is not None and not last.get("ok"):
            why = last.get("why")
            return text + f"; the last save failed ({protocol.SAVE_WHY_TEXT.get(why, why)})"
        if last is not None and last.get("end"):
            copied = (r.copies.runs.get(rf.get("run")) or {}).get("copied")
            return text + f"; file finished after {saves}" + ("; copied to the laptop" if copied else "")
        return text + f"; {saves}" + ("" if r.state in ("Idle", "Stopped", "Aborted", "Complete") else " so far")

    def _manual_tick(self) -> None:
        r = self.r
        if r.samples:
            s = r.samples[-1]
            n = r.number(s[3])
            tq = r.torque_mnm(s[4])
            self.readout.set_text(fmt(n, 2) if n is not None else f"{s[3]:.2f}°")
            sub = (f"<div>Angle{' (step count)' if r.angle_from_steps else ''}</div><div>{s[3]:.3f}°</div><div>Torque</div><div>{fmt(tq, 3)} mN·m</div>"
                   + ("<div>Dial zero</div><div>not known: set the dial position</div>" if n is None else ""))
            if self.changed("readout_sub", sub):
                self.readout_sub.set_content(sub)
        ok = r.state == "Execute" and r.mode == "Manual"
        hint = ("" if ok else "Manual moves need Manual mode and Running. Start Manual mode stops, changes "
                "the mode, resets and starts.")
        if self.changed("hint", hint):
            self.manual_hint.set_text(hint)
        if self.changed("manual_b", (ok, r.state)):
            self.manual_b.el.classes(add="sc-hidden") if ok else self.manual_b.el.classes(remove="sc-hidden")
            self.manual_b.enable(r.state in ("Idle", "Stopped", "Complete"))
        wheels = int(r.setting("wheels") or 3)
        if self.changed("wheel_fields", wheels):
            for fields in self.wheel_fields.values():
                for k, f in enumerate(fields):
                    f.el.classes(remove="sc-hidden") if k < wheels else f.el.classes(add="sc-hidden")
        free = ok and r.cycle is None
        for b in self.cycle_buttons:
            b.enable(free)
        texts = tuple(self.cycle_text(op) for op in CYCLE_EVENT)
        if self.changed("cycle_text", texts):
            for op, text in zip(CYCLE_EVENT, texts):
                self.cycle_result[op].set_text(text)
        if not self.frozen and r.samples and self.changed("trace_m", r.samples[-1][0] // 4):
            self.set_chart(self.trace_m, charts.trace_options(r))

    def _readings_tick(self) -> None:
        r = self.r
        sig = (len(r.readings), sum(1 for x in r.readings if x.laptop), tuple(x.label for x in r.readings[-400:]),
               tuple(x.phase for x in r.readings[-50:]), self.selected.n if self.selected else None,
               self.filter.value)
        if self.changed("rlist", sig):
            self.rlist.set_content(self.readings_table())
        if self.frozen:
            return
        sel = self.selected
        if sel is None and r.readings:
            sel = r.readings[-1]  # follow the newest until one is picked
        self.shown = sel
        key = (sel.n if sel else None, bool(sel and sel.laptop), r.zero_deg)
        if self.changed("rplot", key):
            if sel:
                where = (f"{charts.PHASE_NAMES.get(sel.phase, '')} position {fmt(sel.pos, 2)}, "
                         if sel.phase is not None else "")
                fit = protocol.FIT_TEXT.get(sel.robot_fit, sel.robot_fit)
                self.reading_title.set_text(
                    f"Reading {sel.n}: {where}{sel.side or sel.source} side{' (locating)' if sel.loc else ''}, "
                    f"robot: {fit}, robot {fmt(sel.robot_cp)}, laptop {fmt((sel.laptop or {}).get('cp'))}"
                    + ("" if self.selected else ". Following the newest reading."))
            self.fit_facts.set_content(self.fit_table(sel))
            self.set_chart(self.reading_chart, charts.reading_options(r, sel))
        if r.samples and self.changed("trace_r", r.samples[-1][0] // 4):
            self.set_chart(self.trace_r, charts.trace_options(r))

    def _console_tick(self) -> None:
        lines = self.s.lines
        if not lines or lines[-1][0] < self.console_seen:
            return
        first = lines[0][0]
        start = max(self.console_seen, first)
        for i in range(start - first, len(lines)):
            n, t, d, kind, text = lines[i]
            if self._line_shown(kind):
                arrow = {"rx": "<", "tx": ">", "host": "#"}[d]
                self.log.push(f"{datetime.fromtimestamp(t).strftime('%H:%M:%S.%f')[:-3]} {arrow} {text}")
        self.console_seen = lines[-1][0] + 1


def run(session: Session, host: str, port: int, show: bool) -> None:
    ix.register_static(app)

    @ui.page("/")
    async def index(client) -> None:
        ui.add_head_html(ix.HEAD)
        await client.connected()
        dark = await ui.run_javascript('matchMedia("(prefers-color-scheme: dark)").matches', timeout=5)
        Dashboard(session, bool(dark), local=loopback(client.ip))

    app.on_startup(session.start)
    app.on_shutdown(session.close)
    ui.run(host=host, port=port, reload=False, show=show, title="safeCracker", show_welcome_message=True)
