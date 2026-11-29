# safeCracker dashboard

The laptop side of the robot: it drives the robot over USB or Wi-Fi, fits every
reading again on the laptop, draws the readings and contact points, and records
every line to a run folder. This is the first slice, built for the minimum
viable trial on the Sparrows vault: contact point detection on a known code.

The design is in the [dashboard architecture doc](https://claude.ai/artifact/VrA8VVpLCVSadChkMRLEP4);
the screens follow the [mock-up](https://claude.ai/artifact/T4ByFU2juiiajeKYGbM3A9)
and the [live sensor debug view](https://claude.ai/artifact/KknPFi7LcyX63qP1B8mnH7).
The messages are the host protocol in [`firmware/README.md`](../firmware/README.md#host-protocol)
and [`firmware/protocol/protocol.schema.json`](../firmware/protocol/protocol.schema.json).

## Set up (once)

From the repository root, with Python 3.11 or newer:

```sh
python3 -m venv .venv
source .venv/bin/activate          # Windows: .venv\Scripts\activate
pip install -r dashboard/requirements.txt
```

The first start downloads the Siemens iX web components (about 8 MB) from the
npm registry, checks them against the sha512 values pinned in
`safecracker_dashboard/vendor.py`, and unpacks them into `dashboard/vendor/`.
After that the dashboard needs no internet. To fetch them ahead of time:
`python -m safecracker_dashboard.vendor` (from `dashboard/`).

## Start it

From `dashboard/`:

| To drive | Command |
|---|---|
| The robot on USB | `python -m safecracker_dashboard --serial PORT` (`--list-ports` lists them; the Nano ESP32 comes first) |
| The robot on Wi-Fi | `python -m safecracker_dashboard` (finds `safecracker.local`, port 50505), or `--host 192.168.1.23` |
| The simulator | `python -m safecracker_dashboard --sim` (after `firmware/tools/check.sh` has built it) |

The page opens at http://127.0.0.1:8080. It listens on this computer only,
because it has no sign-in and anyone who can reach it can drive the robot;
NiceGUI on its own would listen on every network interface
(the `host` parameter of `ui.run` "defaults to `'127.0.0.1'` in native mode, otherwise `'0.0.0.0'`", [nicegui/ui_run.py at v4.1.0](https://github.com/zauberzeug/nicegui/blob/v4.1.0/nicegui/ui_run.py)).
`--bind 0.0.0.0` opens it to the home network and prints a warning.

Simulator options: `--sim-speed 20` runs the simulated clock 20 times faster;
`--sim-args=--wheel-pack` gives the simulated lock a wheel pack with a gate at 53.

Esc sends Stop from any screen except while typing in a field.

**Restart.** A setting the robot reads only when it starts (`angle_src`) shows
a banner with Restart now; Settings, Dial angle source, sets it and restarts in
one action. The robot's links drop with the restart, so the dashboard waits for
the next `hello` with `"reset":"software"` as its proof, as on-target check 8
in `firmware/README.md` does over Wi-Fi. The robot keeps run values in memory
only, "so the host sends them again after the robot restarts"
([`firmware/README.md`](../firmware/README.md)): after each `hello` the
dashboard sends again every run value it set that the robot no longer has,
once the robot is in Ready. The dial position is lost too: Set zero again.

**Run storage on the robot.** Settings shows what the robot's `storage` line
says. Format run storage deletes every run stored on the robot and its
checkpoint, so it asks first, as the Siemens iX
[message modal](https://ix.siemens.io/docs/components/message-modal/guide)
does for destructive actions: a title and a confirm button with the same verb
and noun, the consequence in the text, Cancel, and no closing by a click
beside it. The confirm button is not iX's red danger variant, because this
dashboard keeps red for faults and the Stop button. When the robot reports
`damaged` or `failed`, a bar offers the format.

Start sends the laptop's clock (`time`, RFC 3339 with the offset from UTC),
because the robot has no clock and this is the only wall-clock time in the
run's file on the robot; firmware without run storage ignores it. Run, Stored
on the robot, gives the run's number on the robot and its saves, from the
`run_file` and `save` lines, or says that `run_store` is 0. When a save fails
the robot pauses with `flash_full` or `save_failed`, and the bar's Try the save
again sends `unhold`, which tries the save again (firmware/README.md, "Runs
stored on the robot").

## What a run folder holds

Every start makes a folder under `~/safecracker-runs/` (`--runs` changes it),
named by local date and time. Its `datapackage.json` describes each file
([Frictionless Data Package](https://specs.frictionlessdata.io/data-package/)).

| File | What it holds |
|---|---|
| `wire.jsonl` | Every line in and out, with the laptop's time and direction |
| `meta.json` | The robot's `hello`, the link, the dashboard version |
| `samples.csv` | Every sample: number, robot time, motor steps, angle (degrees), load cell counts, flags |
| `events.csv` | Every event |
| `readings.csv` | Every reading: its first and last sample, the robot's fit, contact point and angle, the sample that reached the stop rise, the line and slope check values, the laptop's fit and contact point |
| `contacts.csv` | Left and right contact points and width at each position of a run |
| `labels.csv` | Labels given on the Readings screen (real contact, false contact, unclear) and notes |

## What this slice has, and what comes later

| In this slice | Later |
|---|---|
| USB, Wi-Fi and simulator links; reconnects by itself; a line every 125 ms | Lock profiles and the full setup flow |
| Header: state, faults, Start, Pause, Resume, Reset, Clear fault, Stop; "Stall detection off" while the dial angle is the motor step count | Trial combination editor |
| Manual mode: dial position and Set zero, hold-to-run jog, Go to, one reading | Runs page, replay and reject-rate drift |
| Automatic run, phases 1 to 8, with its holds (wheel count, no low point, rejected readings, unclear wheel); deferred positions | Result screen |
| Readings: plot of each reading with the robot's two lines and the laptop fit, the stop-rise sample, the confirmation travel and both false-contact checks against their limits; live trace; labels | Wi-Fi setup and firmware update dialogs |
| Contact point graph by position | Resume and copying a run |
| Settings table; dial angle source (angle sensor or motor step count) applied with a restart; run storage on the robot, and Format run storage after a confirmation; TMC2209 registers read as Klipper's [`DUMP_TMC`](https://www.klipper3d.org/G-Codes.html#dump_tmc) lists them | Phone layout |
| Console of every line (pings and samples hidden unless asked) | |

## Tests

```sh
pip install -r dashboard/requirements-test.txt
firmware/tools/check.sh                    # builds the simulator the tests drive
python -m pytest -q dashboard/tests
```

`test_simulator.py` drives the real simulator through the real protocol: a
manual reading, a jog, the dial zero after `hello`, a whole wheel-pack run
(gate 53; the laptop and robot fits agree within 0.06 numbers), the wheel count
hold, a reconnect, a restart that applies the step-count angle and gets
the run values back, a format of the robot's run storage, and a Start with the
laptop's clock that makes a run file and saves it. The tests skip themselves when the simulator is not built;
the GitHub check builds it first and fails on a skip.

The browser test starts the dashboard with the simulator and clicks through
every screen in Chromium, failing on any page error. It needs Node.js and
Playwright:

```sh
node dashboard/tests/e2e_browser.js SHOTS_DIR [dark|light] [device-scale]
```

## Sources

- NiceGUI 4.1.0: https://nicegui.io
- Siemens iX 5.3.0 web components and the classic chart themes of `@siemens/ix-echarts` 4.1.1 (MIT): https://ix.siemens.io
- Laptop fit, two-segment regression with the breakpoint fitted: [piecewise-regression](https://github.com/chasmani/piecewise-regression) (Pilgrim 2021, [JOSS 6(68):3859](https://doi.org/10.21105/joss.03859))
- TMC2209 register fields: Klipper `klippy/extras/tmc2208.py` and `tmc2209.py` (GPLv3), noted in `safecracker_dashboard/tmc2209.py`
