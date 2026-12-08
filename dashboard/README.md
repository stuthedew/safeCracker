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

**A link that falls silent.** The robot answers every `ping`, so a line comes
at least every 125 ms. After 0.5 s with no line (four answers missing, the
same rule the robot applies to the laptop) the dashboard counts the link as
lost: the header reads "Disconnected, last data" with the time of the last
line, and the link is closed and opened again every second until the robot
answers. A Wi-Fi link that dies without closing would otherwise read
Connected for as long as TCP keeps retrying. `robot.py`, `SILENCE_S`, gives
the sources (MAVLink heartbeat, Klipper, QGroundControl, RFC 6298).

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

**Resume and End run.** Stopped in Auto mode with a run in progress on the
robot (after Stop, a cleared fault or a restart) shows a bar with Resume
(`run_resume`) and End run…, as the HMI rules and the mock-up have it (OPC UA
PackML 6.3.6, Rockwell, Klipper). End run is `reset` in Production mode and
cannot be undone, so it asks first ("End the run? It cannot be resumed. Its
data is kept.", Keep run), and so does the header's Reset in that state. A
refused resume says why and what to do next (NUREG-0700, the mock-up's
texts). When the dial position must be set again (`dial_moved`, or
`resume_tol_mdeg` not set), Set dial position starts a Manual session, which
leaves the run in progress; Resume the run then stops it, goes back to Auto
and resumes. A resume goes on in the same run: its positions stay on the
contact graph, a dotted line marks the first position read after it, and the
run facts give a Resumed line with where, a robot restart before it, whether
the dial position was set again or how far the dial stood from the last save,
and whether records were lost (Stuart's question of 29 Nov: is a power cut and
restart in a run noted, for readings that look odd afterwards?).

**Restarts.** The robot's time counts from its start, and without FRAM its
sample numbers start again too (`hello` `log` is then `ram`). At the first
sample after a `hello` the dashboard compares both with the last ones it had.
When either went back, or the dashboard sent `restart`, it counts a restart;
when the numbers went back past a sample the robot stored, or the robot has no
FRAM, it keeps the older samples apart (`numbering` in `samples.csv` and `readings.csv`), so a reading's samples
are never mixed with later ones. A restart after a session shorter than the
time to reconnect shows neither change and is missed, unless `hello` carries
`boot_n`, the robot's count of its starts (firmware PR #126): when two
`hello` lines both carry it, a change of count is the test. A ring in FRAM
goes on from its last stored record, so the numbers of samples it sent but did
not store come again after a restart; the dashboard drops those from its live
view.

**Samples not stored.** The robot stores samples only while it works the lock:
in Clearing, Resetting, Starting, Execute, Holding, Unholding, Stopping,
Completing and Aborting, or while the motor turns. Those taken in Stopped,
Idle, Held, Complete or Aborted with the motor still carry flag 32
(Stuart, 29 Nov: "If we are in a hold state or whatever and aren't looking at
them then we shouldn't" store them). The dashboard shows them live and leaves
them out of the run folder, `wire.jsonl` included.

**Copies of the robot's runs.** Start first copies every run the robot has not
marked as copied (Stuart, 28 Nov; design, "Copy before Start"), so the robot,
which deletes only copied runs when a new run needs room, refuses Start with
`flash_full` only after a copy failed. The copy is `runs`, then `run_read` for
each uncopied run, then `run_copied` with the copy's size and CRC-32; the robot
marks the run only when both match its file (firmware/README.md). The laptop
writes the copy to disk and syncs it before it confirms. A copy that lasts a
second or more shows an iX linear progress bar ("Copying 1 run to the laptop
before Start", "31 of 143 kB (21%)"), and Start is off meanwhile. Stop or Esc
cancels the copy and the Start; a dropped link stops both; the part copied so
far is kept, and the next copy goes on from its end. A copy that fails for
another reason, a full laptop disk among them, is reported and Start is still
sent: the robot decides. In a `flash_full` hold the dashboard copies the
uncopied runs by itself, one at a time: after each confirmed copy the robot
tries its save again, and the dashboard waits for that save's answer. Saved,
the robot carries on by itself; still full, the next run is copied. `runs` is
served in Held since firmware PR #129; with older firmware the list from
before Start stands in. A hold whose saves fail waits as long as it takes:
the robot stores no samples in Held (Stuart, 29 Nov). The run fact "Stored on the robot" adds "copied to the
laptop", and Settings shows the robot's last list and free room. How fast a
copy is over USB and Wi-Fi is not measured yet (firmware on-target check 14);
the simulator sends a file at once. The copy checks each chunk's CRC-32
(`copies.jsonl`, `bad_at`); the Runs page decodes the file.

**The run in progress.** During a run the laptop keeps its copy of the run's
file up to the robot's last save (firmware of 7 Dec; firmware design,
"Copying during a run as built"). After each `save` event of the run it sends
`run_read` from the end of `run-<n>.part`. The robot reads that part from
flash at its next stop for a save, the end of the next position, and sends it
during the moves that follow; a save that came while the read waited is asked
for at once after it. A laptop that was away, or that connects during a run,
catches up one part (64,512 bytes) a position. While the copy is more than one
part behind, the progress bar shows "Copying the run in progress to the laptop
at the end of each position", against the size the last `save` event gave
(`bytes`). After the run's last save the copy reads the last bytes at once, so
the copy before the next Start only confirms it. While the robot waits for a
stop, a quiet link does not count against the read's 10 s answer time. With
firmware from before 7 Dec, which refuses `run_read` in Execute, the laptop
stops asking until the next connection.

**Runs page.** Runs lists the copies in `robot-runs/` (newest first) and opens
one for review after a trial, with no robot needed. The page follows the
debug view document's "Replaying stored runs" and mock-up v45: the stored run's
facts, one contact point graph for each mapping round (mock-up v39), the
Readings table and plot with the same labels as the live Readings screen
(keys 1 to 3), and a whole-run overview of the load cell and dial angle with a
crossed circle at each rejected reading and a mark at each fault and restart.
Clicking the overview, a mark or a reading shows every sample of the 30 s
around it below. The overview is thinned to 2,000 points per line with
Largest-Triangle-Three-Buckets ([Steinarsson 2013](https://hdl.handle.net/1946/15343)),
and the line breaks where samples were not stored (holds, flag 32). Samples
from a Fault window chunk (the 60 s before a fault or restart that the robot
did not store live) are drawn dotted in grey; where they overlap stored
samples, one sample per sequence number is kept. The laptop's own fits are
run on every reading, as on the live screen.

Opening a run writes its tables to `robot-runs/run-<n>-<crc32>/`, with a
`datapackage.json`: `samples.csv` (every sample, `window` 1 for a Fault window
sample), `lines.csv` (every stored event and command), `info.json` (the run's
facts, settings, gaps and any damaged chunk), `readings.csv`, `contacts.csv`
and `labels.csv`. Labels given on the Runs page go to that `labels.csv` and
are read back the next time the run is opened. Without the dashboard:

```sh
cd dashboard && python -m safecracker_dashboard.runfile ROBOT_RUN.scr OUT_DIR
```

The decoder (`runfile.py`) follows `docs/firmware/run-storage.md`: it stops at
the first damaged chunk and says where and why. Live and stored angles are
the same to 0.001°: protocol 2 sends them as whole 0.001° (`am`,
`xm`; firmware/README.md, "Host protocol"), and the dashboard turns them
into degrees as each line arrives (`protocol.in_degrees`). Lines of protocol 1,
in older run files too, carry degrees and are read as they are.

**Final-turn stop rise from the logged turns.** Every Final turn that meets
no stop reports `peak_unm`, its highest rise above its own baseline. Once 20
or more are logged on one lock, `fin_stop_unm` is their one-sided upper
tolerance limit (`docs/firmware/dialing-procedure.md`, "How large the rise
is: the rule once turns are logged"). Give the command the runs of that lock:

```sh
cd dashboard && python -m safecracker_dashboard.stop_rise ~/safecracker-runs --out OUT_DIR
```

It reads the run folders (`wire.jsonl`) and the robot's copies (`.scr`) at
any depth, counts a turn seen in both once, and works out one limit for each
watch speed, graduations and run current. It prints the limit and the value
to set, or why there is none: fewer than 20 turns, or rises that are not
normal (Shapiro-Wilk at 0.05) even after a Box-Cox transformation. It checks
that the baseline, the limit and the stop's overshoot stay below the torque
limit, from `base_unm` of the `trial` events, and names the watch speed that
fits when they do not. `--out` writes `turns.csv` and the normal probability
plot of each group, to look at before setting the value. `stop_rise.py` gives
the sources; `test_stop_rise.py` checks the factor k1 against NIST's
examples and its coverage by simulation.

**Wi-Fi setup over USB.** Settings, Wi-Fi and host name, gives the robot
its network and its host name with Improv Wi-Fi over serial
([Improv via Serial](https://www.improv-wifi.com/serial/)), the protocol the
robot answers on its USB port between the JSON lines (firmware/README.md,
"Links and Wi-Fi"). The dialogs follow the mock-up (v28 Wi-Fi, v43 host name),
whose flow and words come from the Improv serial SDK's dialog and ESP Web
Tools: Configure Wi-Fi scans, lists each network with its signal and whether
it needs a password, takes a password, and shows "Robot connected to the
network" with the address from the robot's `wifi` event. A wrong password
gives "Unable to connect", and the robot goes back to the network it had. The
robot reports Improv's Stopped state while its motor driver is on, and then
the dialog says to stop the robot; the buttons are off while it can move.
The USB port used is the dashboard's own link when that is USB (or the
simulator, whose port stands for it); when the dashboard drives the robot over
Wi-Fi, or cannot reach it yet, it opens the Nano ESP32 on this computer's USB
for the length of one step and sends no `hello`, so the Wi-Fi link stays in
command. A robot found as `name.local` is followed to a new host name.

The password is handled as the OWASP
[Logging Cheat Sheet](https://cheatsheetseries.owasp.org/cheatsheets/Logging_Cheat_Sheet.html)
asks for "Authentication passwords" ("should usually not be recorded directly
in the logs"): it goes from the field into one Improv packet written straight
to the USB port, never through the code that writes `wire.jsonl`, the console
or a note, and the dashboard keeps no copy. The robot never sends it back.
Improv packets from the robot are kept out of the lines too. Wi-Fi setup is
offered only in a browser on the computer the dashboard runs on: the page is
plain HTTP, and from a phone (`--bind`) the password would cross the network
unencrypted ([CWE-319](https://cwe.mitre.org/data/definitions/319): "Before
transmitting, encrypt the data"). The robot's own TCP port has no Improv, so
nothing is sent there. Improv over serial itself is not encrypted; reading
the password on the cable takes the cable. The robot does not report the
name of its network, so Settings shows online or not, the address and the
host name. A test searches every file the dashboard wrote for the password
it sent, and `.gitignore` keeps run folders made inside the repository out of
git.

## What a run folder holds

Every start makes a folder under `~/safecracker-runs/` (`--runs` changes it),
named by local date and time. Its `datapackage.json` describes each file
([Frictionless Data Package](https://specs.frictionlessdata.io/data-package/)).

| File | What it holds |
|---|---|
| `wire.jsonl` | Every line in and out, with the laptop's time and direction, except `run_data` (a stored run's bytes, which go to `robot-runs/`) and samples with flag 32 |
| `meta.json` | The robot's `hello` (its `fw` names the firmware's commit), the link, the dashboard version, and `dashboard_git`: the commit of the dashboard's own code, with `-dirty` for uncommitted changes, as `firmware/tools/build.sh` names the firmware (`null` outside a git checkout), and `fw_release`: the firmware's release from this copy's tags, such as `v0.1.0 + 4 commits` (`null` before the first release; firmware README, "Firmware version") |
| `requirements.txt` | Every Python package installed where the dashboard ran, with its exact version, from `python -m pip freeze --all` (`--all` keeps pip itself; [pip freeze](https://pip.pypa.io/en/stable/cli/pip_freeze/)), under two `#` lines naming the command, the Python version and the platform. `python -m pip install -r requirements.txt` in a new virtual environment with the same Python version and platform rebuilds the same set. Where pip is missing, the list comes from `importlib.metadata` and the first line says so |
| `samples.csv` | Every sample the robot stored (no flag 32): number, robot time, motor steps, angle (degrees), load cell counts, flags, numbering |
| `events.csv` | Every event, with its angles in degrees (`a`, `x`) as the dashboard keeps them |
| `readings.csv` | Every reading: its first and last sample, the robot's fit, contact point and angle, the sample that reached the stop rise, the line and slope check values, the laptop's fit and contact point, numbering |
| `contacts.csv` | Left and right contact points and width at each position of a run |
| `labels.csv` | Labels given on the Readings screen (real contact, false contact, unclear) and notes |

Copies of the runs stored on the robot go to `robot-runs/` beside the run
folders: `run-<n>-<crc32>.scr` for each copy the robot confirmed (the robot's
own file, byte for byte), `run-<n>.part` for a copy not finished yet, and
`copies.jsonl` with one line per confirmed copy (run, size, CRC-32, laptop
time, `boot_n`, firmware version, chunk count and the offset of a damaged
chunk, if any).

## What this slice has, and what comes later

| In this slice | Later |
|---|---|
| USB, Wi-Fi and simulator links; reconnects by itself, also after 0.5 s with no line from the robot; a line every 125 ms | Lock profiles and the full setup flow |
| Header: state, faults, Start, Pause, Resume, Reset, Clear fault, Stop; "Stall detection off" while the dial angle is the motor step count | Trial combination editor |
| Manual mode: Start Manual mode in one action (Stop, the mode change, Reset, Start); dial position and Set zero, hold-to-run jog, Go to, one reading; the Manual cycles Try combination, Read contact points and Count wheels (firmware `try`, `position`, `wheel_count`), each the run's own step run once, with its result under the button. Their readings show under Readings with phase Manual and stay off the run's contact graph | Playback of a stored run, re-running the checks with other limits ("what if"), and reject-rate drift |
| Automatic run, phases 1 to 8, with its holds (wheel count, no low point, rejected readings, unclear wheel); deferred positions | Result screen |
| Readings: plot of each reading with the robot's two lines and the laptop fit, the stop-rise sample, the confirmation travel and both false-contact checks against their limits; live trace, in load cell counts until `lc_cnt_per_mnm` and a tare are set, with the sample rate and bad samples of the last 10 s; labels | Firmware update dialog |
| Contact point graph by position; Resume and End run; copies of the robot's runs before Start; Runs page that decodes them | |
| Settings table; the firmware's version (its commit, then its release in brackets, such as `62ab299 (v0.1.0 + 4 commits)`); the robot's newest health record (gap between samples, samples missed, ring fill, lines lost, free memory, processor load; amber where data were lost or a core is above 80%, red above 95%, as Mainsail colours load); Wi-Fi network and host name over USB; dial angle source (angle sensor or motor step count) applied with a restart; run storage on the robot, and Format run storage after a confirmation; TMC2209 registers read as Klipper's [`DUMP_TMC`](https://www.klipper3d.org/G-Codes.html#dump_tmc) lists them | Phone layout |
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
laptop's clock that makes a run file and saves it, a resume, a restart with
the run in progress and End run, a copy of a stored run that the robot
confirms, and a `flash_full` hold that ends once the dashboard has copied an
older run (the simulator's `flash_free` line, firmware PR #131), and Wi-Fi
setup over the simulator's port (a scan, a refused password, a join, a new
host name, the refusal while the motor driver is on, and no copy of the
password in any file). `test_improv.py` checks the Improv framing and packets
against `firmware/tools/wifi_setup.py`, and that Improv never goes over the
robot's Wi-Fi link. `test_copies.py` checks the copy against a stand-in robot: every
uncopied run, a copy that goes on from where it stopped, a mismatch, a run in
progress, Stop, and a `flash_full` hold, where the stand-in saves after each
copy and refuses commands `busy` meanwhile, as the firmware does.
A simulator test logs 22 Final turns that meet no stop, in two runs, and
works out the stop rise from the run folder and the robot's copies.
`test_runfile.py` checks the decoder against chunks it builds itself (every
predictor order, the escape code, angles in counts, every chunk type, damaged
chunks) and against the firmware's own reader: it runs the firmware test
`LaptopDecoder.*`, which writes a run ended by a fault after a hold (with
Fault window chunks) and that reader's result, and compares every sample and
line. The whole-run test in `test_simulator.py` also copies the run, decodes
it, and checks that the Runs page finds the same readings, details, contact
points and samples as the live screen. The tests skip themselves when the
simulator or the firmware tests are not built; the GitHub check builds both
first and fails on a skip.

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
