# Robot firmware

Firmware for the safe-manipulation robot's controller, an Arduino Nano ESP32. The design is in [docs/firmware-architecture.md](../docs/firmware-architecture.md). This code implements it and adds no design of its own.

## Status

Done (steps 1 and 2 of the design's "Next steps"):

- The Core: PackML state machine with Production and Manual modes, the host protocol, settings, sample pairing, the protection checks, and the contact-point fit.
- The Simulation layer and a simulator the dashboard can connect to.
- Host tests of the Core, and a test that drives the simulator over TCP.
- A sketch that builds for the Nano ESP32, starts with the motor driver disabled, reports its version, and answers the protocol on the USB serial port. With the 12 V supply off, or with no driver module, it reports `stop_button` and stays in Aborted, because a motor supply that is off reads as a pressed Stop button; it takes robot settings and firmware updates there. Four FreeRTOS tasks run it: the Encoder task reads the AS5600 every 1 ms, the Load cell task reads each HX711 sample, the Procedure task owns the state machine, and the Communication task serves USB and Wi-Fi, so the state machine never waits for a host (`safecracker/target_tasks.h`, `safecracker/target_sensors.h`). The samples go to the ring on the FRAM chip, or to a ring of the same size in the Nano ESP32's PSRAM when no FRAM chip answers. The order in which the Load cell task reads a sample, turns its interrupt back on and handles a sample that became ready meanwhile is in the Devices library (`hx711_reader.h`) and is tested on the host against the simulated chip. The motor driver is the TMC2209 module with FastAccelStepper for the step pulses (`safecracker/target_tmc2209.h`); FastAccelStepper adds a fifth task, which refills the step commands. The tasks compile but **have not run on a board yet**.
- Wi-Fi: first-time setup over USB (Improv Wi-Fi), the protocol on a TCP server, and service discovery (mDNS and DNS-SD). The logic is in the Core and is tested on the host. The robot's side of it compiles but **has not run on a board yet**; "On-target checks" below lists what to check on the first board.
- Firmware update over Wi-Fi (OTA), with a signature check on every image, confirmation of a new image and rollback, and one command that builds and installs (`tools/update.sh`). The decisions are in the Core and in `tools/update_robot.py`, and are tested on the host. The robot's side compiles but **has not run on a board yet**.

Done by the Sensors work package, tested on the host against simulated chips and **not run on a board yet**: the AS5600 and HX711 drivers (`docs/firmware/sensors.md`). The sketch's Encoder and Load cell tasks use them.

Done by the Protocol schema and GitHub checks work package: the protocol's JSON Schema (`protocol/protocol.schema.json`), a test that checks every protocol example in this README and every line the simulator test and the unit tests produce against it, and a GitHub workflow that runs `check.sh` and `build.sh` on every pull request that changes the firmware (`docs/firmware/protocol-schema.md`).

Done by the Sample log work package, tested on the host against a simulated chip that loses power after any byte and **not run on a board yet**: the FRAM chip driver and the sample ring (`docs/firmware/sample-log.md`). The Core and the simulator use the ring in memory. The sketch uses the chip when it answers and the same ring in PSRAM otherwise.

Done by the Motor driver work package, tested on the host against a simulated chip and **not run on a board yet**: the TMC2209 driver, and the robot's side with FastAccelStepper for the step pulses and an ESP-IDF pulse counter for the commanded position (`docs/firmware/motor-driver.md`). The sketch uses it.

Run storage is connected to the state machine in part (`docs/firmware/run-storage.md`, "What the state machine must call"): the Storage task runs, the robot reads its checkpoint when it starts and reports what it found, and the laptop can list the stored runs (`runs`). **None of it has run on a board.** A new board's data partition holds no file system: the robot formats it at its first start, and never formats a file system that is there and does not mount (the host's `storage_format` does that).

The robot also stores what it was told and what it did in the sample ring, in order with the samples: every command and `hello` it receives, every `evt`, `done` and `ack` line it sends, and a boot record at each start (design, "Stored lines as built"). Until runs are saved to flash, these lines are released with the samples.

Not done yet, in the design's bring-up order: saving a run to flash, resume after a power cut and the laptop's copy commands. The Core does every phase of the procedure, 1 to 8 (`docs/firmware/dialing-procedure.md`): on the simulated wheel pack a run finds the combination and opens the lock. None of it has run on a lock.

## Layout

| Path | What it is |
| --- | --- |
| `libraries/SafecrackerCore/src/safecracker/` | Core. Plain C++20 with no Arduino, ESP-IDF or FreeRTOS headers, so it builds for the robot and for the host. `hal.h` holds the HAL interfaces. The folder has the name of the code's namespace, `safecracker`: headers in `src/` itself are a library's public face, and the Arduino library specification says to "place internal header files in a subfolder of the src/ folder" |
| `libraries/Improv/` | The Improv Wi-Fi C++ SDK 1.2.7, an unchanged copy (Apache 2.0). Its `README.md` says where it came from |
| `safecracker/` | Target layer: the Arduino sketch, the board header, the build profile (`sketch.yaml`), `target_tasks.h` (the FreeRTOS tasks and what passes between them), `target_net.h` (Wi-Fi, USB port, TCP server, service discovery), `target_ota.h` (firmware update over Wi-Fi) and `update_sign.h` (switches on the signature check for the build) |
| `libraries/SafecrackerDevices/src/safecracker/devices/` | Device drivers, one header and one source file per chip. Plain C++ like the Core. A driver reaches its chip through a small transport interface declared in its own header. The Target layer implements that interface with the Arduino core, and the host tests implement it with a simulated chip |
| `host/sim/` | Simulation layer: simulated lock, motor and sensors, and the simulator program |
| `host/tests/devices/` | Host tests of the device drivers, with their simulated chips |
| `../docs/firmware/` | One design note per work package (see Working in parallel) |
| `host/tests/` | Host tests |
| `protocol/` | The host protocol's JSON Schema, the machine-readable form of "Host protocol" below |
| `tools/` | `update.sh` (builds and installs on the robot), `build.sh` (robot build, signs the update image), `update_robot.py` (finds the robot and sends the image), `update_key.py` (the key that signs update images), `wifi_setup.py` (first-time Wi-Fi setup over USB), `check.sh` (every host check), `assert_density.py` (the assertion report that `check.sh` prints), `coverage.py` (the device drivers' coverage report that `check.sh` prints) and `reading_stop_check.py` (the calculation behind the stop rise of a reading) |

## Commands

Run from the repository root.

| To | Command |
| --- | --- |
| Run every host check | `firmware/tools/check.sh` |
| Run one group of tests | `firmware/host/build/safecracker_tests --gtest_filter='Faults.*'` |
| Run the simulator test only | `firmware/tools/check.sh -R sil_protocol` |
| Build the firmware and install it on the robot | `firmware/tools/update.sh` (over Wi-Fi; `--usb` for the cable and for the first install) |
| Build the robot firmware only | `firmware/tools/build.sh` |
| Give the robot its Wi-Fi network over USB | `firmware/tools/wifi_setup.py scan`, then `firmware/tools/wifi_setup.py join <network name>`. It asks for the passphrase |
| See the key that signs update images | `firmware/tools/update_key.py status`. The first build makes the key |
| Find the images after a build | `firmware/build/safecracker.ino.bin` for USB, `firmware/build/safecracker.signed.bin` for an update over Wi-Fi |
| Start the simulator | `firmware/host/build/safecracker_simulator --preset` |
| Format the code | `clang-format -i <files>` |

`check.sh` runs three things and stops at the first failure: formatting (clang-format), the build with warnings as errors followed by the tests, and static analysis (clang-tidy, findings as errors). It then prints the assertion report and, when gcov is installed, the line and branch coverage of each device driver from a separate build in `host/build-cov`. Neither report fails the check. It takes about two minutes, or one without gcov.

Tools: [Arduino CLI](https://docs.arduino.cc/arduino-cli/installation/) 1.3.0 or later (built with 1.6.0), CMake 3.20 or later, a C++20 compiler, clang-format and clang-tidy (checked with LLVM 18), Python 3 with the packages in `tools/requirements.txt` (`pip install -r firmware/tools/requirements.txt`: `cryptography` and `keyring` for the update key, `zeroconf` to find the robot, `pyserial` for the USB port) and in `protocol/requirements.txt` (`pip install -r firmware/protocol/requirements.txt`: `jsonschema` for the protocol schema test, which is skipped without it). The first robot build downloads the board package and the libraries pinned in `safecracker/sketch.yaml`. The first host build downloads ArduinoJson, and GoogleTest when it is not installed. The simulator test compares the robot's fit with the dashboard's package when `piecewise-regression` is installed (`pip install piecewise-regression`) and skips that comparison otherwise.

## Simulator

`safecracker_simulator` is the Core with a simulated lock. It serves the protocol on TCP port 50505 of this computer only. Its `hello` message carries `"sim":true`.

The TCP stream stands for the robot's USB serial port, so it also answers Improv Wi-Fi packets. pySerial opens it as `socket://127.0.0.1:50505`. The simulated station knows the network `SimNet` with the passphrase `simulator` and the open network `OpenNet`, and joins 2 s after it gets the right credentials.

| Option | Meaning |
| --- | --- |
| `--preset` | Fills in the robot settings for the simulated rig. Without it every unknown input is not set, as on a new robot. The run settings, `feed_mnps` among them, always come from the host |
| `--speed N` | Runs N times faster than real time (1 to 100) |
| `--port N` | TCP port (default 50505) |
| `--left N`, `--right N` | Contact points of the simulated lock, in degrees (default 36 and 72, numbers 10 and 20 on a 100-graduation dial) |
| `--hard-stop N` | Adds a hard stop at N degrees |
| `--wheel-pack` | Uses the wheel-pack model in place of the single contact region: three wheels with the combination 35-80-53, lost motion, gates and a bolt that retracts (`docs/firmware/lock-simulator.md`). `--left`, `--right` and `--hard-stop` then have no effect, and `--preset` sets the torque limit to 0.3 N·m, twice the model's running torque |
| `--seed N` | Seed of the simulated noise |
| `--angle-src 1` | Starts the robot with the setting `angle_src` at 1: the dial angle is the step count, as on a robot without an angle sensor ("Dial angle from the step count" below). The simulator keeps its settings over a `restart` command but not from one start of the program to the next, so the option stands for the setting and the restart that applies it |

The `restart` command starts the simulated firmware again and closes the connection, as the robot's links drop when its chip restarts. The settings, the Wi-Fi credentials, the host name, the dial's position and the Stop button stay as they were.

One line is for the simulator alone: `{"t":"sim","op":"stop_button","pressed":true}` presses the hardware Stop button, and `"pressed":false` releases it. The simulator answers with the same line plus `"ok":true`, or `"ok":false` for a line it does not understand. While the button is pressed the simulated driver does not answer, and after the release it reports a reset, as the real driver does when its supply is cut (design, "Hardware Stop button").

## Host protocol

JSON Lines, one object per line, at most 256 bytes ([dashboard document](https://claude.ai/artifact/VrA8VVpLCVSadChkMRLEP4)). The message types are that document's. The command names below are this implementation's and are the reference for the dashboard.

`protocol/protocol.schema.json` is the same protocol as a JSON Schema. The check `schema_protocol` holds this section, the schema and the firmware together: every example below, every line of the simulator test and every line the firmware writes in a unit test must fit the schema, and the schema refuses a message type, an event code or a field it does not know. A pull request that adds or changes a message, a field or a value therefore changes the schema and this section in the same pull request.

Host to robot:

| Message | Meaning |
| --- | --- |
| `{"t":"hello","proto":1}` | Asks for the robot's `hello`, state and settings |
| `{"t":"ping","n":7}` | Heartbeat. A move commanded by the host stops when no line arrives for 0.5 s. The dashboard sends a line at least every 125 ms |
| `{"t":"resend","from":800}` | Asks again for samples from sequence number 800 up to the newest at that moment (the last 10 s are kept). The robot sends them in portions over the next ticks, so live samples can arrive between them; each line carries its sequence number. A new `resend` replaces one in course, and a `hello` ends it |
| `{"t":"cmd","id":4,"op":"stop"}` | PackML command: `reset`, `start`, `stop`, `hold`, `unhold`, `abort`, `clear` |
| `{"t":"cmd","id":4,"op":"unhold","wheels":3}` | Unhold that names the wheel count the run goes on with. Accepted only while the robot is held with `why` `wheel_count`, and only for one of that hold's two counts: `meas` of the `wheel_count` event or the `wheels` setting. Any other count, or any other hold, is refused with `wheels_not_offered` and the hold stays. The robot sends the `wheel_count` event again with `n` set to the count in use |
| `{"t":"cmd","id":5,"op":"mode","mode":"manual"}` | Unit mode, `production` or `manual`. Accepted in Stopped only |
| `{"t":"cmd","id":6,"op":"set","k":"grad","v":100}` | Sets a setting. Accepted in Idle. Robot settings are also accepted in Aborted. A value outside the setting's range is refused with `out_of_range`. For the driver's settings the range is what the chip can take: `sc_toff` 1 to 15, `sc_tbl` 0 to 3, `sc_hstrt` 0 to 7, `sc_hend` 0 to 15 (−1 keeps the chip's own value), and `run_cur_ma` up to 1,795 on the robot, the driver's full scale with its 110 mΩ sense resistors |
| `{"t":"cmd","id":7,"op":"unset","k":"grad"}` | Returns a setting to its default, or to not set |
| `{"t":"cmd","id":8,"op":"settings"}` | Asks for every setting |
| `{"t":"cmd","id":9,"op":"dial","n":0}` | Dial position: the dial now shows number `n` (Set zero is `n` 0) |
| `{"t":"cmd","id":10,"op":"jog","dir":1,"nps":2.0}` | Jog toward rising (`1`) or falling (`-1`) numbers at `nps` numbers per second. Hold-to-run: repeat it within 0.5 s or the jog stops. The dashboard repeats it every 125 ms while the button is held, and sends `jog_stop` when it is released |
| `{"t":"cmd","id":16,"op":"jog_stop"}` | The jog button was released: a jog under way starts to stop on the robot's next pass (1 ms) and ends with `done`, `why` `released`. Accepted also when no jog is under way, as Grbl's Jog Cancel is. The 0.5 s rule stays for a host that goes quiet without sending it |
| `{"t":"cmd","id":11,"op":"goto","to":15,"dir":0,"turns":0}` | Go to number `to`. `dir` 0 is the shorter way; `turns` adds full turns |
| `{"t":"cmd","id":12,"op":"read","to":25,"dir":1,"nps":0,"stop_mNm":2.0}` | One reading: turn toward `to` at the measurement feed rate (`nps` 0 uses the setting) until the load has risen `stop_mNm` above the reading's own baseline (the first 1° of travel), then fit the contact point. `stop_mNm` 0 uses the setting `rd_stop_unm` |
| `{"t":"cmd","id":13,"op":"trial","n":[35,80,53]}` | Adds a trial combination to the run's list, first number first. Accepted in Idle. The list holds 16; one more is refused with `trials_full`. A run dials the list in order before anything else (phase 1) |
| `{"t":"cmd","id":14,"op":"trials_clear"}` | Empties the list of trial combinations. Accepted in Idle |
| `{"t":"cmd","id":15,"op":"driver_reg","reg":6}` | Reads one register of the motor driver (TMC2209), for the checks on a new board. `reg` is the register address in the datasheet's register map, 0 to 127. Accepted in every state. The 15 registers the datasheet marks R or RW are read: `0` GCONF, `1` GSTAT, `2` IFCNT, `5` OTP_READ, `6` IOIN, `7` FACTORY_CONF, `18` TSTEP, `65` SG_RESULT, `106` MSCNT, `107` MSCURACT, `108` CHOPCONF, `111` DRV_STATUS, `112` PWMCONF, `113` PWM_SCALE, `114` PWM_AUTO. Any other address is refused with `not_readable`, and a driver that does not answer (12 V off, Stop button pressed) with `no_answer`. There is no command that writes a register: the settings do that, within their limits |
| `{"t":"cmd","id":16,"op":"restart"}` | Restarts the robot, as the reset button on the Nano ESP32 does. Accepted in Idle, Stopped and Aborted, where the driver is disabled; refused with `wrong_state` in any other state, and with `updating` or `update_pending` during a firmware update. After the `ack` the robot sends what waits, restarts 0.1 s later, and the links drop. The next `hello` reports `"reset":"software"`. Between the `ack` and the restart, Start is refused with `restarting`. It applies a setting that is read at start (`restart_needed`) |
| `{"t":"cmd","id":17,"op":"runs"}` | Lists the run files in the robot's flash, for the laptop's copy. After the `ack` comes one `evt` `run` per file and a closing `evt` `runs` (below). Accepted in Idle, Stopped, Aborted and Complete, where the driver is disabled, because reading flash stops the sensor tasks for a moment; refused with `wrong_state` in any other state, with `no_storage` when the flash file system did not mount, and with `busy` while a list is in course. Start is refused with `busy` until the list has been read from flash, which takes a few milliseconds |
| `{"t":"cmd","id":18,"op":"storage_format"}` | Formats the robot's flash file system. **Every stored run and the checkpoint are deleted**, so the dashboard asks before it sends this. It is the way out of a file system that does not mount (`"fs_state":"damaged"` or `"failed"` in `storage`). After the `ack`, a new `evt` `storage` follows when the format has ended. Accepted where `runs` is, and also without a mounted file system; refused with `wrong_state` in any other state, with `busy` while a storage job or a list is in course, and with `no_storage` when the robot found no memory for the run store. Start and `restart` are refused with `busy` until the format has ended |

`dial`, `jog`, `jog_stop`, `goto` and `read` are accepted in Execute in Manual mode. Numbers in commands are in dial numbers and mN·m. Settings are whole numbers in the unit each `set` message names.

Speeds are set in two layers (design, "Speeds and accelerations"):

| Setting | Layer | Meaning |
| --- | --- | --- |
| `max_speed_mrps` | Robot | Maximum dial speed, in 0.001 rev/s. 4000 until you change it |
| `max_accel_mrps2` | Robot | Maximum acceleration, in 0.001 rev/s². 32000 until you change it |
| `feed_mnps` | Run | Measurement feed rate, in 0.001 number/s. Start is refused with `not_set:feed_mnps` without it, in both modes |
| `rapid_mrps` | Run | Rapid speed, in 0.001 rev/s. `goto` and the fast moves of a run use it. Not set means Max: the torque-limited speed described below |
| `accel_mrps2` | Run | Acceleration, in 0.001 rev/s². Not set means the ¼-turn rule: speed² ÷ 0.5 rev, at most the maximum acceleration |
| `angle_src` | Robot | Where the dial angle comes from: 0 the angle sensor (until you change it), 1 the step count. Read when the robot starts; see "Dial angle from the step count" |
| `rev_play_mdeg` | Robot | With the step count as the angle: the windup and play taken up after a reversal, in 0.001°. 1200 until you change it |

**Dial angle from the step count.** A robot with no angle sensor (AS5600) can run with the count of step pulses as its dial angle. It is for a test of the contact point detection before the sensor is fitted (design, "Dial angle from the step count").

1. In Idle or Aborted, send `{"t":"cmd","id":1,"op":"set","k":"angle_src","v":1}`. The robot answers with the `set` line and `evt` `restart_needed`.
2. Restart the robot: send `{"t":"cmd","id":2,"op":"restart"}`. The reset button on the Nano ESP32, or its power off and on, does the same.
3. `hello` now shows `"name":"steps"` for the angle sensor and `"ferr_check":false`.

What changes while it is on:

- The following error check is off, so a stalled motor or a slipping gripper raises no fault. The dial numbers are then wrong until the dial position is set again. The torque limit and the motion timeout work as before.
- `step_sign` and `ferr_lim_mdeg` are not needed for Start. A forward step counts up.
- After a reversal, samples are marked as not for fitting for 1° plus `rev_play_mdeg` of commanded travel.
- The self-test passes with no AS5600 connected, and the AS5600 is not read.

With `angle_src` at 0 a missing AS5600 is the fault `self_test`, as before. Nothing switches the robot to the step count except this setting.

With the rapid speed at Max, the robot sets it from the lock's running torque: the highest load cell torque of the moves at the rapid speed since Start. The speed is the fastest one at which the motor still has twice that torque, rounded to 0.1 rev/s and never above the maximum dial speed. Before the first such move it is 2.4 rev/s. The robot sends `rapid_limit` when the speed changes. A move that is under way only ever slows down (`rapid_slowed`); the next move takes the new speed. The motor's data is compiled in (`motor_model.h`, `board::kMotor`).

Start is refused with `over_limit:` and the setting's name when one of the three run values is above its machine limit. `jog` and `read` with a speed above the maximum dial speed are refused with `too_fast`. The run values are kept in memory only, so the host sends them again after the robot restarts.

Dialing settings, all in the Run layer (`docs/firmware/dialing-procedure.md`):

| Setting | Meaning |
| --- | --- |
| `open_up` | Direction of the turn that opens the lock: 0 toward lower numbers (to the right), 1 toward higher numbers. 0 until you change it. Every other direction of the dialing sequence follows from it |
| `wheels` | Wheel count of the lock profile, 2 to 4. 3 until you change it. A trial combination has one number for each wheel. After the wheel count (phase 3) the run goes on with the measured count instead, unless `count_wheels` is 0 or the turns gave no clear count |
| `count_wheels` | 1: the run goes on with the wheel count it measures. 0: it goes on with `wheels`, and holds with `why` `wheel_count` when the measured count differs; `unhold` then goes on with `wheels`, and `unhold` with `"wheels"` goes on with the count it names. 1 until you change it |
| `count_rise_unm` | Wheel count: the smallest rise of the mean running torque from one turn to the next that counts as a wheel picked up, in µN·m. 2000 until you change it; that value is preliminary |
| `rd_bo_mdeg` | Short back-off: the free-running line of a repeated reading, in 0.001°. The repeat starts the 1° reversal zone plus this line before the contact point that the side's locating reading found. 5000 until you change it, a preliminary value. 0: every reading starts from the middle of the contact region (the long approach) and there is no locating reading. Start is refused with `under_limit:rd_bo_mdeg` for a value from 1 to 1499 |
| `rd_bo_lo_mdeg`, `rd_bo_hi_mdeg` | The shorter and the longer line of the cycle of variants, in 0.001°. 3000 and 8000 until you change them |
| `rd_bo_cycle` | 1: the positions of a Mapping or a Narrowing take `rd_bo_lo_mdeg`, `rd_bo_mdeg` and `rd_bo_hi_mdeg` in turn, by position. 0: every position takes `rd_bo_mdeg`. 1 until you change it. The one position of phase 2 always takes `rd_bo_mdeg` |
| `rd_confirm_mdeg` | Confirmation travel, in 0.001°: a reading of a run goes on this far past the sample that reached the stop rise, and those samples are held against the rising line. 500 until you change it. 0: the reading ends at the stop rise and there is no line check |
| `rd_line_max` | Line check: the largest RMS distance of the confirmation samples from the rising line, in 0.001 of the load cell noise that the run's tare measured. Above it the reading's result is `line_check`. 2000 until you change it, a preliminary value. 0: nothing is rejected |
| `rd_slope_lo`, `rd_slope_hi` | Slope check: the range of the rising slope over this side's earlier slope, in 0.001. Outside it the reading's result is `slope_check`. 910 and 1110 until you change them, preliminary values. `rd_slope_hi` 0: no slope check. The earlier slope is the median of the last position's kept readings on that side, and before a position is complete the first accepted reading's. Start is refused with `over_limit:rd_slope_lo` when the low end is above the high one |
| `rd_slope_min`, `rd_slope_max` | Slope check for a reading with no earlier slope, the first of a run on its side: the range of the rising slope itself, in µN·m per degree. Not set until bench test T4 gives the range; such a reading then has no slope check |
| `rd_defer` | Defer: 1, a Mapping or Narrowing position or a test combination of Wheel identification whose reading fails is left out and read again at the end of its phase, and the robot holds only at the third position in a row to fail or when a position fails again; 0, the robot holds at the first position that fails. 0 until you change it. The contact region's readings always hold |
| `fin_margin_mnum` | Final-turn watch margin, in 0.001 number: the Final turn goes at the rapid speed to this far before the contact region, and is watched from there. 1000 until you change it |
| `fin_past_mnum` | How far past the contact region the watched part of a Final turn goes while the lock profile holds no opening stop position, in 0.001 number. Not set means just under one whole turn |
| `fin_mnps` | Final-turn watch speed, in 0.001 number/s. Not set means the measurement feed rate. Start is refused with `over_limit:fin_mnps` when it is above the maximum dial speed |
| `fin_stop_unm` | Final-turn stop rise, in µN·m: the rise of the load above the Final turn's own baseline (its first 1° of watched travel) that ends the turn as a hard stop. Not set means half the room between that baseline and the torque limit |
| `open_stop_mnum` | Opening stop position, in 0.001 number: where the dial stopped when the lock opened (`stop` of the `trial` event). Not set means not known. With it, the watched part of a Final turn ends the watch margin past it |

A Final turn ends at a hard stop when the load has risen by the Final-turn stop rise above the turn's own baseline, as a reading ends on its stop rise. The trial combinations are kept in memory only, as the run values are.

Robot to host:

| Message | Meaning |
| --- | --- |
| `{"t":"hello","proto":1,"fw":"…","sensors":{…},"ferr_check":true,"log":"ram","log_safe":false,"reset":"power_on"}` | Firmware version, sensor names and resolutions, whether the following error check (stall detection) runs, sample log, reset reason. `ferr_check` is `false` while the dial angle is the step count, and `sensors.angle.name` is then `steps`. The simulator adds `"sim":true`; the robot leaves `sim` out |
| `{"t":"ack","id":5,"ok":false,"why":"wrong_state"}` | Every command is accepted or refused with a reason. A command the robot cannot understand gets `bad_command`. A reading or a Start whose stop rise is below one load cell count gets `stop_too_small`. A `set` or `unset` that would leave two driver settings the TMC2209 rules out as a pair (TOFF 1 with TBL below 2, or HEND − 3 plus HSTRT + 1 above 16) gets `conflict:` with the other setting and the value it has now, as in `conflict:sc_tbl=0`; change that setting first |
| `{"t":"done","id":11,"why":"target","s0":15692,"s1":15732}` | A move ended: `target`, `torque_stop`, `released`, `heartbeat`, `stopped`, `held` or `fault`, with its first and last sample numbers. A reading adds `fit` and `cp`; `fit` is `ok`, `no_contact` (the turn reached `to` without the rise), `too_few_points`, `no_breakpoint`, `out_of_range` or `too_long` |
| `{"t":"d","s":801,"us":10025000,"st":0,"a":0,"raw":123731,"f":0}` | One sample: sequence number, time in µs, step count, dial angle in 0.001°, load cell counts, flags (1 not for fit, 2 late, 4 bad, 8 gap, 16 unpaired) |
| `{"t":"evt","code":"state","name":"Idle","sv":4,"mode":"Production","s":800}` | State change, with the PackML state value. In Holding and Held it adds `why`, the cause of the hold: `command` (the host's `hold`), or `reading_rejected`, `wheel_count`, `no_low_point` or `wheel_unclear` (the robot held by itself). A `hello` during a hold gets the same line again |
| `{"t":"evt","code":"fault","fault":"stop_button","bits":512,"state":"Execute","s":…,"us":…,"a":…,"raw":…}` | Fault record: first fault, all fault bits, the state it happened in, sample number, time, angle, load cell counts. The state goes to Aborted. `stop_button` is the hardware Stop button, in any state. A 12 V supply that is off reads the same, so a robot on USB power alone reports it too. Clear while it is still pressed sends the record again. After the `abort` command the record has `"fault":"none"` and `"bits":0`: the host asked for the stop and no fault was found. `driver_settings` means the driver refused its settings at Start or at Clear and wrote none of them: change the setting, then Clear. `driver_comm` means only that the driver does not answer over UART while its supply is on. `step_generator` means the step pulse generator did not start (no RMT channel or no pulse counter) or refused a move or a speed that the firmware asked for: an error in the firmware or its set-up, not in the wiring |
| `{"t":"evt","code":"self_test","driver":true,"encoder":true,"load_cell":true,"noise":1432,…}` | Self-test result |
| `{"t":"evt","code":"tare","counts":123448,…}` | Run tare value |
| `{"t":"evt","code":"lc_noise","unm":21,"lim_unm":110,…}` | Load cell noise over the tare's 80 samples, in µN·m: the RMS about a fitted straight line, with the limit `lc_noise_lim`. Sent at every Start, after `tare`. Over 1.16 times the limit, the fault `lc_noise` follows and the run does not start |
| `{"t":"evt","code":"reading","s":1488,"s0":1276,"side":"left","i":0,"fit":"ok","cp":9.984,"bo":5}` | One reading of a run. `left` is the contact point reached turning toward falling numbers. `s0` is the first sample of the reading's move and `s` the newest one when it ended. `i` counts the readings kept for the median on this side. `bo` is the free-running line of this position's repeated readings, in degrees; it is absent when every reading starts from the middle of the contact region (`rd_bo_mdeg` 0). A locating reading adds `"loc":true`: it says where the repeats start, the median leaves it out, and its `i` is that of the next kept reading. `fit` is one of the results of `done`, or `line_check` or `slope_check` when the fit gave a contact point and that false-contact check rejected it |
| `{"t":"evt","code":"fit","s":1488,"trig":1476,"base":-216450,"x":1475.953,"lf":-216497,"lr":-216480,"mf":7,"mr":9346,"nf":109,"nr":82,"rs":356,"lc":0.805,"nz":365,"sc":0.993,"ms":9406}` | The fit details of the reading whose `reading` line came just before, with the same `s`. Sent for every reading of a run whose load rose by the stop rise. `trig` is the sample that reached the stop rise and `base` the reading's baseline, in load cell counts. With a contact point: `x` is its dial angle in degrees, as `a` of the samples; the free-running line is `lf` + `mf` × (a − `x`) and the rising line `lr` + `mr` × (a − `x`), in counts, with the slopes in counts per degree; `nf` and `nr` are the samples on each line; `rs` is the RMS distance of the samples from the fit's two lines. `lc` is the line check's value, the RMS distance of the confirmation samples from the rising line over `nz`, the load cell noise of the run's tare in counts. `sc` is the slope check's value, `mr` over `ms`, this side's earlier slope; both are absent while no earlier slope is known. A ratio beyond 999.999 is sent as 999.999, and the check still uses the whole value |
| `{"t":"evt","code":"position","ph":4,"pos":2.5,"n":[2.5,2.5,59],"left":5.499,"right":12.504,…}` | Both contact points at one position (median of the readings). `ph` is the phase: 2 the contact region, 4 Mapping, 5 Narrowing, 6 a test combination of Wheel identification. `pos` is the number under test (in phase 2 the middle of the contact region setting, in phase 6 the gate number). `n` is the number dialed on each wheel, wheel 1 first; in phase 6 one unknown wheel is on a number 10 away from the gate. Phase 7 sends phases 4 to 6 again, with each known wheel on its number in `n` |
| `{"t":"evt","code":"low_point","ph":4,"n":53.75,"w":6.249,"high":7,…}` | Mapping (`ph` 4) or Narrowing (`ph` 5) has read all its positions. `n` is the low point; after Narrowing it is the gate number. `w` is the narrowest contact region width and `high` the Mapping's high level (the median of its 40 widths), in numbers. `"n":null` means no position stood out: the robot then holds with `why` `no_low_point`, and `unhold` maps again |
| `{"t":"evt","code":"wheel_id","ph":6,"n":53,"wheel":3,"w":[6.25,6.25,7],"high":7,"low":6.25,…}` | Wheel identification has read its test combinations for the gate number `n`. `w` is the contact region width of each wheel's test, wheel 1 first, `null` for a wheel already known. `high` is the Mapping's high level and `low` the Narrowing's narrowest width. A test above the level halfway between them reads high, and `wheel` is the one wheel whose test reads high: that wheel's number is `n`. `"wheel":null` means no test or more than one read high: the robot then holds with `why` `wheel_unclear`, and `unhold` dials the tests again |
| `{"t":"evt","code":"reading_rejected",…}` | A reading found no contact point, or it was rejected four times in a row by the fit or by a false-contact check; the robot is holding. With `rd_defer` 1 it is sent only when the robot holds: in the contact region, at the third position in a row to fail, and after a `redone` with `ok` false |
| `{"t":"evt","code":"deferred","s":9120,"ph":4,"pos":17.5,"n":1,"why":"reading_rejected"}` | Defer (`rd_defer` 1): a reading at this Mapping (`ph` 4) or Narrowing (`ph` 5) position, or of this test combination of Wheel identification (`ph` 6), failed. The position is left out and read again at the end of the phase, and the run goes on with the next position. In `ph` 6 `pos` is the gate number and the line also has `"wheel":1`, the wheel that test combination moves off the gate. `n` is the positions of the phase that are deferred now, and `why` the cause of the hold the robot would have made with `rd_defer` 0 |
| `{"t":"evt","code":"redo","s":51200,"ph":4,"n":2}` | The phase has read its last position and now reads its `n` deferred positions again, lowest first (in `ph` 6 lowest wheel first), before the widths are compared |
| `{"t":"evt","code":"redone","s":52480,"ph":4,"pos":17.5,"ok":true,"n":1}` | A deferred position was read again. `ok` true: its `position` line came just before with the same `s`. `ok` false: a reading failed again and the robot holds with `reading_rejected`; `unhold` takes the reading again. `n` is the positions still deferred. In `ph` 6 the line has `wheel` as `deferred` does |
| `{"t":"evt","code":"trial","ph":1,"n":[35,80,53],"opened":true,"stop":2.1,…}` | A trial combination was dialed and its Final turn has ended. `ph` is the phase that dialed it: 1 for the run's list, 8 for the search of the last number. `opened` true means the turn ended at a hard stop: the bolt is retracted, the dial stays there, and the run completes. `stop` is the dial number at the stop and is sent only then. A turn that met no stop sends `peak_unm` instead: the highest rise above the turn's own baseline, in µN·m. The rises of those turns set `fin_stop_unm` (`docs/firmware/dialing-procedure.md`, "How large the rise is") |
| `{"t":"evt","code":"wheel_count","n":3,"meas":3,"at":59,"unm":[30000,70000,110000,150000,150000,150000],"pick":[59,59,59],…}` | The wheel count has ended. `n` is the count the run goes on with. `meas` is the count the six turns gave, `null` when they gave no clear one. `at` is the number the wheels were parked on. `unm` is the mean running torque of each turn in µN·m. `pick` is the dial number at which each wheel was picked up, in steps of a hundredth of a turn |
| `{"t":"evt","code":"rapid_limit","mrps":3600,…}` | Rapid speed at Max: the speed the logged running torque now allows, in 0.001 rev/s |
| `{"t":"evt","code":"rapid_slowed","mrps":2100,…}` | Warning: the running torque rose during a move at the rapid speed, and the move slowed down to this speed |
| `{"t":"evt","code":"torque_margin","need_ma":1817,…}` | Warning, once per run: the motor run current cannot give twice the running torque at any speed. `need_ma` is the run current that would; the dashboard names it as the fix, with the note that the driver module needs its fan above 1.2 A. The robot goes on at the fastest speed at which the motor still gets its whole run current |
| `{"t":"set","k":"grad","v":null,"u":"graduations","layer":"run"}` | One setting. `null` means not set |
| `{"t":"pong","n":7}` | Answer to `ping` |
| `{"t":"evt","code":"driver_reg","reg":6,"v":553648455,…}` | Answer to `driver_reg`, after its `ack`: the register's 32 bits as a number. The simulator answers IOIN with version 0x21 in bits 31 to 24 and DRV_STATUS with the standstill bit (31) while its motor is at rest; every other readable register reads 0 |
| `{"t":"evt","code":"dial_zero","a":123.456,…}` | The dial position as the robot holds it: `a` is the angle, in the degrees of a sample's `a`, at which the dial shows number 0, and `null` while the dial position is not set. Sent after each `hello` and after each accepted `dial` command, so a host that connects later can turn sample angles into dial numbers: number = (sample `a` − this `a`) × `dial_sign` × `grad` ÷ 360, wrapped to 0 up to `grad` |
| `{"t":"evt","code":"restart_needed","key":"angle_src",…}` | The setting `key` is read only when the robot starts, and it now differs from the value in use. The robot goes on with the old value until it restarts. Sent after the `set` line of the change |
| `{"t":"evt","code":"boot","n":17,"reset":"power_on","fw":"…","log":"fram","unsaved":0,…}` | The boot record: the first line the robot stores in its own log after every restart (Status, above). `n` counts the robot's starts and is kept in settings memory. `reset` is the reason of the restart, as in `hello`. `at` is the place of a failed assertion, when there was one. `unsaved` is the number of ring slots still unsaved from before the restart. It is sent once, when the robot starts, so a host that connects later finds it in the stored run and not on the link |
| `{"t":"evt","code":"storage","fs":true,"fs_state":"ready","ck":"valid","ck_other_bad":false,"run":12,"ended":false,…}` | Run storage as the robot found it when it started. Sent after each `hello`, and after each format that `storage_format` ran. `fs` false means runs are not stored, and `runs` is refused with `no_storage`. `fs_state` says why: `ready` (the file system mounted), `formatted` (the partition held no file system, as on a new board, and the robot formatted it at this start; or `storage_format` did since), `damaged` (a file system is there and does not mount: the robot leaves it alone, and `storage_format` is the way out), `failed` (the partition is missing or cannot be read, or a format failed). `ck` says what the two checkpoint copies held: `valid`, `none` (no run was ever saved), `damaged` or `other_version` (written by a firmware with another checkpoint format). `ck_other_bad` is true when one copy fails its check, as after a power cut during a save. `run` and `ended` come only with `valid`: the number of the run the checkpoint names, and whether that run has ended |
| `{"t":"evt","code":"run","run":12,"bytes":1873204,"copied":false,…}` | One run file in flash, in the answer to `runs`. `run` is the run's number: the robot has no clock, so it counts its runs. `copied` is true once the laptop has confirmed its copy of the whole file |
| `{"t":"evt","code":"runs","ok":true,"n":3,"more":false,"free":7340032,…}` | The end of the answer to `runs`: `n` `run` lines came before it. `more` is true when flash holds more run files than the 128 the list can hold. `free` is the free room in flash, in bytes. `ok` false means the directory could not be read; `n` is then 0 |
| `{"t":"evt","code":"assert","at":"machine.cpp:811",…}` | The restart that `hello` reports as `"reset":"panic"` followed a failed assertion at this file and line. Sent after each `hello` until the next restart |
| `{"t":"evt","code":"update","phase":"status","last":"none","key":true,"key_id":"…",…}` | Firmware update. `status` follows each `hello`: `last` is `none`, `pending` (a new image is not confirmed yet), `confirmed` or `rolled_back`, `key` says whether this firmware was built with an update key, and `key_id` gives that key's fingerprint (16 hex digits, the value `update_key.py status` prints). With `"key":false` the robot takes no update over Wi-Fi. During an update: `start`, `receiving` with `pct` every 10%, `written` (the restart follows) or `failed` with `why` (`signature` for an image that is unsigned or signed with another key, `auth`, `begin`, `connect`, `receive`, `end`, or `unknown`). The signature is checked after the last byte, so `receiving` reaches 100 before `signature` |
| `{"t":"evt","code":"wifi","online":true,"ip":"192.168.1.23","host":"safecracker","port":50505,…}` | Where the robot is on the network. Sent on a change and after each `hello`. `ip` is absent while the robot is not online |

Start is refused with `not_set:<key>` while a setting it needs has no value (F20), and a run is refused with `dial_position_not_set` until the dial position is set. A run is also refused with `trial_wheels` when a trial combination does not have one number for each wheel, and with `trial_out_of_range` when one of its numbers is not on the dial.

## Links and Wi-Fi

Design: "Host communication". The sources of each choice are in the design document; the code comments name the source files.

**Which link the robot obeys.** USB and each TCP client are separate links. The robot obeys the link that sent the latest `hello` and sends everything to that link. A line from any other link is ignored unless it is a `hello`. At power-on the USB link is the active one.

**TCP.** The robot listens on port 50505 and serves two clients at once, so a new connection is never refused while an old one is still open. The simulator uses the same port.

**Service discovery.** The host name is a setting. A robot that was never named is `safecracker`, so its address is `safecracker.local`. Service type `_safecracker._tcp`, with the host name as the instance name, as ESPHome does ([mdns\_esp32.cpp](https://github.com/esphome/esphome/blob/dev/esphome/components/mdns/mdns_esp32.cpp)). TXT record `txtvers=1`, `fw=<version>`, `proto=1`, `key=<fingerprint of the update key>` (absent when the firmware has none) and `update=<result of the last update>` (`none`, `pending`, `confirmed` or `rolled_back`). `tools/update_robot.py` reads the record, so an update needs no `hello` and leaves the active link alone.

**Host name.** Set over USB with `wifi_setup.py hostname <name>`: letters, digits and hyphens, 1 to 32 characters, no hyphen at the start or the end ([RFC 952](https://www.rfc-editor.org/rfc/rfc952.txt) and [RFC 1123](https://www.rfc-editor.org/rfc/rfc1123.txt), 2.1; 32 is the limit of the Wi-Fi interface, `esp_netif_set_hostname`). The robot saves the name, then announces it, and reports it in a `wifi` event. If another device on the network already has the name, Espressif's mDNS component picks the next free one, such as `safecracker-2`. The robot then uses that name, reports it in a `wifi` event and saves it once the motor driver is disabled, as [RFC 6762](https://www.rfc-editor.org/rfc/rfc6762.txt), section 9, asks. Design: "Details settled while writing the Wi-Fi code", row "Host name".

**First-time Wi-Fi setup.** [Improv Wi-Fi over serial](https://www.improv-wifi.com/serial/) on the USB port, which it shares with the JSON lines. A packet can start only at the start of a line.

| Improv command | Answer |
| --- | --- |
| `0x01` Send Wi-Fi settings | State Provisioning, then Provisioned and an empty result once the network is joined (the name and passphrase are saved at that moment). After 30 s without joining: error "unable to connect", state Ready, and the robot goes back to the network it had |
| `0x02` Request current state | Ready (`0x02`), Provisioning (`0x03`) or Provisioned (`0x04`). Stopped (`0x00`) while the motor driver is enabled |
| `0x03` Request device information | `safeCracker`, the firmware version, `Arduino Nano ESP32`, the host name |
| `0x04` Request scanned Wi-Fi networks | One result per network name (name, signal in dBm, `YES` or `NO` for "needs a passphrase"), then an empty result. A scan takes a few seconds |
| `0x05` Get/Set hostname | The host name. With a name as data, the robot sets it first. Error "bad hostname" for a name that is not a host name, and "unknown error" while the motor driver is enabled or Wi-Fi settings are being tried; the reply then holds the name the robot kept |
| `0x07` Get network state | `2` (has Wi-Fi) or `3` (has Wi-Fi and is online). No URL, because the robot has no web page |
| Any other | Error "unknown RPC command" |

`tools/wifi_setup.py` sends these commands from a terminal: `info`, `state`, `scan`, `join <network name>`, `network` and `hostname [name]`. It finds the Nano ESP32 on USB by itself, asks for the passphrase without showing it, and never takes it as an argument. `--port socket://127.0.0.1:50505` points it at the simulator. The dashboard will do the same job with a screen.

Wi-Fi settings, scans and a new host name are refused while the motor driver is enabled, because saving a passphrase or a name writes flash ("No flash access while the motor turns"). The passphrase is kept in the robot's non-volatile storage, in plain text as ESPHome keeps it, and never in this repository.

**Firmware update.** Design: "Firmware update" and "How an update is started".

- `firmware/tools/update.sh` builds the firmware and installs it. Over Wi-Fi it finds the robot by its DNS-SD service, sends the signed image, waits until the robot is back with the new version and has confirmed it, and prints the version. `--usb` installs over the cable; the command also does that by itself when the robot is not on the network, or needs this computer's key, and a Nano ESP32 is on the cable. `--host <address>` names the robot when discovery does not work, `--name <host name>` picks one robot when several are on the network, and `--force` sends a version the robot already runs.
- Exit codes: 0 installed and confirmed, or already current; 1 the upload failed or a tool is missing; 3 no update key on this computer and no Nano ESP32 on USB; 4 robot not found; 5 the robot needs one install over USB (no key, or another key); 6 the robot did not take the update (not in Idle, Stopped or Aborted, or still confirming the last one); 7 the new firmware was not confirmed and the robot runs the previous one; 8 several robots are on the network and none was named with `--name`.
- Every update image is signed, and the robot installs only an image whose signature matches the public key built into its firmware (design, "Update signature"). The key is ECDSA P-256. There is no update password (design, "One key, not two").
  - The first build on a computer makes the key. The private half goes into the operating system's credential store (Keychain, Credential Locker or Secret Service, through the `keyring` package) and is never written to a file. It never goes into the repository or a cloud session: a computer with no credential store gets no key, and its builds take no update over Wi-Fi.
  - `build.sh` writes the public half into `safecracker/update_public_key.h` (not in version control) and signs the image: `firmware/build/safecracker.ino.bin` is for USB, `firmware/build/safecracker.signed.bin` for Wi-Fi.
  - A new key reaches the robot with one install over USB. `update_key.py status` shows the key's fingerprint and age; `new --replace` destroys the key and makes another, which is due after three years or at once if the laptop is lost.
  - `build.sh` passes `safecracker/update_sign.h` to the compiler to switch on the Arduino core's signature check. That file explains why the core's documented switch (`build_opt.h` with `-DUPDATE_SIGN`) does not build for the Nano ESP32. The build stops if the check is not inside the image.
- The robot listens for an update (ArduinoOTA, UDP port 3232) only in Idle, Stopped and Aborted, with Wi-Fi online and a key built in. In those states the motor driver is disabled. Aborted is included so that a robot kept there by a fault can still take the firmware that repairs it. It connects back to the host for the image, so the host's firewall must allow that connection.
- Start is refused with `updating` while an image is written and with `update_pending` until a new image has confirmed itself. A `set` or `unset` of a robot setting is also refused with `updating` while an image is written, because both write flash; send it again after the update. A new image confirms itself once its settings store opens and, if it arrived over Wi-Fi, it is back on Wi-Fi. After 60 s without that, the previous firmware returns and reports `rolled_back`. It reads that from the bootloader's record of the image that failed (`esp_ota_get_last_invalid_partition()`), so the report also follows a USB upload, and it stays until the next update.

### On-target checks

None of the robot's network code has run on a board. On the first Nano ESP32 (no carrier board or motor needed), check in this order:

1. USB: `hello` is answered, and the `evt` `wifi` line shows `"online":false`. To type the line: `arduino-cli monitor -p <port> --config 115200`, then `{"t":"hello","proto":1}`. Close the monitor before the next step, because one program holds the port at a time.
2. Improv: `wifi_setup.py info`, `wifi_setup.py scan`, which must list the home network, then `wifi_setup.py join <network name>`. Expect "The robot has joined ..." within 30 s and an `evt` `wifi` line with the robot's address.
3. `wifi_setup.py join <network name>` with a wrong passphrase prints "unable to connect" after 30 s. `wifi_setup.py state` then shows that the robot is back on the network it had.
4. After a power cycle the robot joins the network by itself.
5. Discovery: `dns-sd -B _safecracker._tcp` (macOS) lists the instance `safecracker`, and `dns-sd -L safecracker _safecracker._tcp` shows port 50505 and a TXT record that starts with `txtvers=1`. The order depends on Espressif's mDNS code, which the firmware assumes puts the newest pair first.
6. TCP: `nc safecracker.local 50505`, send `{"t":"hello","proto":1}`, and the reply arrives there and no longer on USB.
7. Router off and on again: the robot comes back and a new TCP connection works.
8. `wifi_setup.py scan` and `wifi_setup.py join` while the stored network is out of reach. The firmware stops the driver's own connection attempts first, because the driver refuses both while it is connecting.
9. Host name: `wifi_setup.py hostname vault-robot` prints "Host name: vault-robot (address vault-robot.local)", an `evt` `wifi` line carries the new name, `nc vault-robot.local 50505` connects and `dns-sd -B _safecracker._tcp` lists `vault-robot`. This is the first run of `mdns_hostname_set` on a board. After a power cycle the name is still `vault-robot`. `wifi_setup.py hostname safecracker` sets it back.
10. Name conflict, with a second board, or with a computer that announces the same name: start both as `safecracker`. Expect the second robot to report `safecracker-2` in a `wifi` event and to keep that name after a power cycle. This is the first run of the component's rename and of its callback (`mdns_register_hostname_changed_callback`).

The firmware update has not run on a board either. With the same bare Nano ESP32:

1. First install: `update.sh --usb`. This is the first run of `arduino-cli upload` from the command, and of its search for the board on USB. Expect `"last":"pending"`, then `"last":"confirmed"`, also with Wi-Fi switched off.
2. On Wi-Fi, before any update: `evt` `update` shows `"phase":"status","last":"none"`, with `"key":true` and the `key_id` that `update_key.py status` prints. `dns-sd -L safecracker _safecracker._tcp` shows `fw`, `key` and `update=none` in the TXT record.
3. Change a comment, then `update.sh`. Expect "Robot at ... runs ...", the upload bar, `start`, `receiving` from 0 to 100 and `written` on the dashboard's link, a restart, and then "The robot runs <version>." The TXT record then shows `update=confirmed`. This also shows that the bootloader on the board supports rollback (design, "What the board already provides"). With the dashboard connected, check that it keeps its link until the restart: the command's lookups must not take it.
4. With a clean checkout that the robot already runs, `update.sh` says "The robot already runs <version>." and sends nothing. A checkout with uncommitted changes is always sent.
5. Signature: send the unsigned `build/safecracker.ino.bin`, then an image signed with another key, with `espota.py -i <address> -f <file> -r` from the Arduino core's `tools` folder. Expect `failed` with `"why":"signature"` both times, the same version in `hello` after a restart by hand, and `"last":"none"`. This is the first run of the signature check on a board.
6. A firmware built with a test key (`SAFECRACKER_TEST_KEY_FILE`) and installed over USB: `update.sh` with the real key stops with "The robot trusts another update key", exit code 5, and installs over USB when the cable is in.
7. Rollback: send a build whose `OtaUpdate::service()` never confirms (comment out the `Confirm` branch). Expect "The new firmware did not confirm itself. The robot went back to <version>.", exit code 7, after about 60 s, and `"last":"rolled_back"`. Then restart the robot by hand: `"last":"rolled_back"` must still be reported, because it is read from the bootloader's record. After the next good update it must be gone.
8. Rollback after a crash: send a build with `SAFECRACKER_ASSERT(false);` in `setup()`. Expect the previous version back at once, and the same report from the command.
9. A firmware built on a computer without the key shows `"key":false` and no `key` in the TXT record, and `update.sh` stops with exit code 5.
10. In Manual mode with the driver enabled (needs the driver, later): `update.sh` reports after 10 s that the robot did not take the update, exit code 6.
11. Stop a USB install part-way (Ctrl-C during `update.sh --usb`). Expect the previous firmware after a restart. Restart the robot before the next USB install: the core's USB code ignores the stop (`tud_dfu_abort_cb` in `dfu_callbacks.cpp`) and would carry on from the stopped transfer.

The torque-limited rapid speed needs the motor, the driver, the load cell and a lock:

1. With the rapid speed at Max, Start and send a `goto` of four turns. Expect the move at 2.4 rev/s and one or more `rapid_limit` lines. Compare the last one with the dial speeds document's table for the torque the load cell shows.
2. Send the same `goto` back. Expect the new speed, no following error fault, and the dial on the number.
3. Set the run current so low that twice the running torque is out of reach. Expect `torque_margin` once, and `rapid_slowed` if the first move was faster than the new speed. This also checks that the driver module changes the speed of a move that is under way.

The hardware Stop button needs the carrier board, the driver and the button (design, "Hardware Stop button"):

1. Press during a jog. Expect the motor to drop out at once, `evt` `fault` with `"fault":"stop_button"`, and state Aborted.
2. Clear while it is pressed. Expect the same fault record again and state Aborted.
3. Release, then Clear. Expect Stopped. Then Reset, Start and a jog: read the driver's run current back over UART and compare it with the setting.
4. Press in Idle, and again in Stopped. Expect `stop_button` and Aborted within a tenth of a second each time, with no command sent.
5. With the button released and the USB cable connected, switch the 12 V supply off. Expect `stop_button`.
6. With the button released, unplug the driver's UART wire and Start. Expect `driver_comm`.

The sensor drivers have 13 on-target checks of their own, 6 for the AS5600 and 7 for the HX711, in `docs/firmware/sensors.md`, "On-target checks". One decides a design point: whether the AS5600's status and angle can be read in one transfer.

The motor driver has 11 on-target checks in `docs/firmware/motor-driver.md`, "On-target checks": the chip answers over UART with Wi-Fi on, its power-up values against the datasheet's two tables, the configuration read back, the run current from UART whatever the trimmer, the Stop button in Idle and while enabled, the supply reading, the pulse counter past 32,767 steps, a speed change during a move, the DIAG wire, and the fault reaction within 1 ms.

The sample log has 8 on-target checks in `docs/firmware/sample-log.md`, "On-target checks": the chip's device ID, the times to open the ring and to append a sample, the clock line shared with the built-in LED on D13, 20 power cuts and 20 resets during appends, the power-off sequence on a scope, and the fall-back to the ring in memory with no chip.

The dialing procedure has its on-target checks in `docs/firmware/dialing-procedure.md`, "On-target checks". They need the robot on the vault: the wheel count as torque steps, the pickup numbers in both directions, a known combination ending at a hard stop inside the watch zone and below the torque limit, a wrong combination passing the contact region without ending, the spread of the stopping position over 10 approaches, Mapping beside a parked wheel, an opening noticed during phase 7, a known combination whose last number lies past the contact region, a Mapping and Narrowing with the combination known, the short back-off's contact points, and a Wheel identification with the combination known.

Run storage lists its on-target checks in `docs/firmware/run-storage.md`, "On-target checks". They need a bare Nano ESP32 and no motor. The lock simulator has none: it runs only on the laptop.

Failed assertions have not run on a board either. With the same bare Nano ESP32:

1. Build once with `SAFECRACKER_ASSERT(false);` as the first line of `loop()` and upload it. Expect the board to restart, `hello` to report `"reset":"panic"`, and an `evt` `assert` line that names `safecracker.ino` and the line. This shows that the record survives the restart.
2. With a meter on the driver's enable pin (`kPinEnableCommand`), expect the disabled level before the restart.

The FreeRTOS tasks have not run on a board. With the same bare Nano ESP32, build with the task report switched on, `firmware/tools/build.sh --build-property build.code_debug=3`, upload, and read the USB port with `arduino-cli monitor`. Every 10 s the firmware then logs a line that starts `stack free:`.

1. Start-up: the start-up lines and the answer to `hello` arrive as before. They were written before the tasks existed and waited in the queue.
2. Send `hello` and `{"t":"cmd","id":1,"op":"settings"}` together, in one paste. Both answers arrive whole. The log line shows `0 lines dropped` and the most bytes that waited in the queue, which the host test puts at about 4.2 kB for one answer.
3. Stack: after the Wi-Fi checks above and one update, record `stack free` for all five tasks, out of 8192 bytes each. The figures decide the stack sizes.
4. Leave the board connected over Wi-Fi for 10 minutes. No restart: `hello` still reports the same `"reset"` value, and no task watchdog message appears in the log. The task watchdog watches the Procedure, Encoder and Load cell tasks with the build's 5 s timeout, and the log has no line `the task watchdog does not watch`. Its reaction to a stuck task (enable line to disabled, panic, restart with `"reset":"watchdog"`) has no check yet: that needs a build that stops a task on purpose.
5. Update while the tasks run: `firmware/tools/update.sh` installs as in the update checks above, and `evt` `update` lines arrive during the transfer, which shows that the Procedure task runs while the Communication task receives the image.

The Encoder and Load cell tasks have not run on a board. Use the same build with the task report switched on. Checks 1 and 2 need only the bare Nano ESP32; the others need the sensors, on the carrier board or on a breadboard wired to the board's pins (`safecracker/board_nano_carrier.h`).

1. Bare board: no `d` lines arrive, because the DOUT pin's pull-up reads as "not ready" with no HX711 connected. The task report shows `data-ready interrupt on core -1`, and the robot answers `hello` as before. This shows that the two sensor tasks leave the Procedure task its time with no sensor connected.
2. Sample ring with no FRAM chip: the start-up log shows `sample ring ram: 8190 slots`, and `hello` reports the log as `ram`. A line `no PSRAM block` means the ring fell back to 512 slots, which a Nano ESP32 should never show.
3. Sample ring with the FRAM chip: the start-up log shows `sample ring fram`. With a FRAM part the driver does not know (not 1, 2 or 4 Mbit SPI), expect `ram` and a line with the chip status.
4. With the HX711 and a load cell connected: `d` lines arrive at about 80 a second, their `raw` value follows a push on the load cell, and the task report shows `data-ready interrupt on core 1` and `samples dropped 0`.
5. With the AS5600 and its magnet: the angle in the `d` lines follows the dial turned by hand, by 360 for one turn, with no jump at the sensor's zero.
6. Late and bad samples: over 10 minutes with Wi-Fi and USB traffic, count the `d` lines with the late flag (2) or the bad flag (4) set in `f`. Expect none. One or more means a read was held up for a whole sample period, 12.5 ms.
7. Timing: on a logic analyser, record the time from DOUT falling to the first PD\_SCK pulse, with Wi-Fi and USB traffic. The torque limit check runs right after the read, so this time plus the read is the firmware's part of F6, which allows 12.5 ms from the torque passing the limit to the stop.
8. Encoder period: toggle a spare pin in the Encoder task for this check and measure the period of the reads, with the same traffic. Expect 1 ms.
9. Unplug the HX711's DOUT wire while the samples run: the samples stop and nothing else changes. Plug it back in: the samples resume, the first ones after it discarded as settling if the chip lost power.
10. New image: after an update over Wi-Fi the image is confirmed, which now also needs one pass of the Encoder task and of the Load cell task.

The motor driver in the sketch has not run on a board. Use the same build with the task report switched on. Check 1 needs only the bare Nano ESP32. The others need the driver module, the motor and 12 V, on the carrier board or on a breadboard wired to the board's pins. A breadboard needs the motor supply divider on A0 (100 kΩ from the driver's motor supply, 10 kΩ and 100 nF to ground) and the driver's enable pin wired to D8 as well as to D4, because the firmware reads the Stop button from those two inputs.

1. Bare board: `hello` reports state Aborted with the fault `stop_button`, the task report shows `motor supply 0 mV` or a few tens of mV, and the start-up log has no line `Pin is not configured as analog channel` and no line `the step pulse generator did not start`.
2. With the driver and 12 V: the task report shows `motor supply` between 11,500 and 12,000 mV. Clear, then Reset: `evt` `self_test` shows `"driver":true`, and the state goes to Idle.
3. Manual mode, Start, then a jog: the dial turns, and the step count `st` in the `d` lines changes by 3,200 for one turn of the motor.
4. Fault reaction from the Load cell task: set `torque_lim_unm` low, jog, and push on the load cell. Expect the motor to drop out at once, `evt` `fault` with `"fault":"torque_limit"`, and `st` unchanged in the `d` lines that follow. Clear, Reset, Start and a jog work again.
5. Fault reaction from the Encoder task: jog and hold the dial until the motor stalls. Expect `following_error` in the same way.
6. Encoder period with the motor running: repeat check 8 of the sensor tasks during a jog at 2.4 rev/s. FastAccelStepper's task has the highest priority on the same core, so this shows what it takes from the Encoder task.
7. Stack and time: after a run of several minutes, record `stack free` for the Procedure task, which now also makes the driver's UART calls.

8. Restart on the host's command: in Idle send `{"t":"cmd","id":1,"op":"restart"}`. Expect the `ack`, the USB port and the TCP connection to drop, and after reconnecting `hello` with `"reset":"software"` and the state Idle. Over Wi-Fi the `ack` may be lost with the connection; the `hello` after it is the proof. Then Start, and send it again in Execute: expect `wrong_state` and the motor still enabled.
9. Dial angle from the step count, on a board with no AS5600: follow "Dial angle from the step count" under "Host protocol". Expect `hello` to name `steps`, Reset to reach Idle with `"encoder":true` in `self_test`, and after Start a jog to change `a` in the `d` lines by 360 for one turn of the motor, with the same sign as `st`.

10. Run storage on a new board: at the first start the log shows `the data partition held no file system: it was formatted`, and the `storage` line after `hello` has `"fs":true`, `"fs_state":"formatted"` and `"ck":"none"`. Record how long that start takes. After a restart the line has `"fs_state":"ready"` and the log line is gone. `{"t":"cmd","id":1,"op":"runs"}` answers with a `runs` line with `"n":0`. Then `{"t":"cmd","id":2,"op":"storage_format"}` is acknowledged and a `storage` line with `"fs_state":"formatted"` follows. Everything else works as before. The task report's `stack free` line now also names the Storage task; record its figure after the first `runs` that is accepted. The start-up log has no line `no PSRAM block for the run store`.
11. Stored lines: after a start, a run file or a ring dump begins with the `boot` line, and its `n` is one more than at the start before. Time `SampleLog::appendLine()` for a line of 100 bytes and for one of 256 bytes on the FRAM ring, in the Procedure task, with `esp_timer_get_time()`: it runs inside the state machine's pass, and the Load cell task waits for the ring's write lock while it does. Record the longest of 100 calls for each.

Then the motor driver's own 11 checks (`docs/firmware/motor-driver.md`, "On-target checks"). Where a check reads a register, send `driver_reg` with the register's address ("Host protocol"). One check has no command yet: check 10 (the DIAG wire) needs the stall output test switched on and pin A2 read.

A stalled TCP client can hold the Communication task for up to 10 s, because the Arduino core's `NetworkClient::write` tries 10 times with a 1 s wait each before it closes the connection. In that time no command is read from either link. Host-commanded motion stops by itself after the 0.5 s heartbeat timeout, and a run carries on. Checking this on a board needs the stream of samples to fill the connection, so that check comes with the sensor tasks. So does the check of a `resend` of all 800 samples: none missing, `0 lines dropped` in the task report, and every command sent meanwhile answered.

## Working in parallel

Several threads write the firmware at the same time. Each has a work package with files of its own, so that pull requests do not collide. GitHub runs the checks on every pull request and on every push to `main` (workflow "Firmware checks", `.github/workflows/firmware.yml`). Its jobs are "Find firmware changes", "Host checks (check.sh)" and "Robot build (build.sh)". When a pull request changes no file under `firmware/` and not the workflow, the two check jobs are skipped and report success.

| Work package | Files it owns | Design note |
| --- | --- | --- |
| Integration | `libraries/SafecrackerCore/`, `host/sim/`, `host/tests/` outside `devices/`, `safecracker/safecracker.ino` and the `target_*` files of today, `tools/`, this README, `docs/firmware-architecture.md`, each apart from the files another package owns | The design document |
| Sensors | `as5600.*` and `hx711.*` in the devices folder and in `host/tests/devices/`, `safecracker/target_as5600.*`, `safecracker/target_hx711.*` | `docs/firmware/sensors.md` |
| Motor driver | `tmc2209*` in the devices folder and in `host/tests/devices/`, `safecracker/target_tmc2209.*` | `docs/firmware/motor-driver.md` |
| Sample log | `fram*` and `sample_ring*` in the devices folder and in `host/tests/devices/`, `safecracker/target_fram.*` | `docs/firmware/sample-log.md` |
| Dialing procedure | In the Core: `procedure.*` (what the run does next), `procedure_block.cpp` (its part of the checkpoint), `reading.*` (one reading), `moves.*` (the dialing sequence and the Final turn), `wheel_count.*` (the wheel count), `low_point.*` (the low point of Mapping and Narrowing) and `wheel_id.*` (which wheel a gate belongs to). `host/tests/procedure_test.cpp`, `host/tests/reading_test.cpp`, `host/tests/moves_test.cpp`, `host/tests/trial_test.cpp`, `host/tests/wheel_count_test.cpp`, `host/tests/count_run_test.cpp`, `host/tests/low_point_test.cpp`, `host/tests/mapping_run_test.cpp`, `host/tests/wheel_id_test.cpp`, `host/tests/wheel_id_run_test.cpp` | `docs/firmware/dialing-procedure.md` |
| Lock simulator | `host/sim/lock_model.*`, `host/tests/lock_model_test.cpp` | `docs/firmware/lock-simulator.md` |
| Run storage | In the Core: `checkpoint.*`, `run_store.*`, `crc32.*`. `host/tests/run_store_test.cpp`, `safecracker/target_run_store.*` | `docs/firmware/run-storage.md` |
| Design document evidence | The passages of `docs/firmware-architecture.md` it is rewriting (its brief lists them) | The design document |
| Protocol schema and GitHub checks | `firmware/protocol/`, `host/tests/schema_*`, `.github/` | `docs/firmware/protocol-schema.md` |

1. Change only the files of your package. Two shared files take additions: a block of your own in `safecracker/board_nano_carrier.h` for your pins, and one line in `safecracker/sketch.yaml` for a library you need, pinned to a version.
2. A change in a file you do not own goes to the Integration thread as a message with the exact change and the reason. The HAL interfaces in `hal.h`, the protocol and the Core are what the other packages build against, so one thread changes them. The protocol schema is the exception: whoever changes the protocol changes `protocol/protocol.schema.json` in the same pull request ("Host protocol").
3. One step per pull request, from your own branch. Merge `origin/main` into the branch before the last push. Merge the pull request yourself once the checks pass on GitHub (Stuart, 28 Nov: "Merge each step on its own pull request automatically"). `main` takes a change only through a pull request whose three checks have passed, with no way around it (`docs/repository-security.md`), so a merge before that is refused. Turn on auto-merge for the pull request and GitHub merges it when they pass. Running `firmware/tools/check.sh` and `firmware/tools/build.sh` before you push finds a failure sooner.
4. A driver class implements its HAL interface from `hal.h`. Its code for the Arduino core goes in `safecracker/target_<chip>.h` and `.cpp`. Arduino CLI compiles every `.cpp` in the sketch folder, so `build.sh` checks that code before anything uses it. The Integration thread connects the drivers to the sketch when it writes the FreeRTOS tasks.
5. Write your decisions, their sources and your on-target checks in your design note. The Integration thread links it from the design document and carries the on-target checks into this README.
6. Everything else in this README and in the design document applies: the coding rules, the assertion rules, and "has not run on a board" stated wherever it is true.

### How the procedure connects to the state machine

The state machine (`machine.*`) carries out moves and owns the PackML states. Two classes decide and measure, and neither commands motion or reads a clock, so both are tested with scripted input:

- `Procedure` (`procedure.h`) is a sequencer. The state machine asks `step()` what to do next and gets one of five answers: go to a dial number, take a reading with a given travel, watch a given travel (for a hard stop in the Final turn, or to read the six turns of the wheel count), hold with a cause, or complete. It reports the end of a move with `moveDone()`, the outcome of a reading with `readingDone()` and the end of a watched travel with `watchDone()`; during a watched travel it passes every sample past the reversal zone to `watchSample()`, which says when the move must stop. After a hold it calls `resume()`, and the interrupted reading or trial combination starts again. For the checkpoint, `save()` fills the procedure's block whenever the motor is still, `accepts()` is the resume check of that block, and `restore()` puts the procedure back at the first unfinished position or trial combination, with a hold it was asking for (`docs/firmware/dialing-procedure.md`, "What a checkpoint must hold"). The state machine does not call them yet. `Procedure` gets the torque limit in load cell counts, and any torque converted to counts, from the state machine through `TorqueLevels`.
- `Reading` (`reading.h`) takes the samples of one reading's move. It keeps them for the fit, finds the baseline, says when the move must stop, and gives the outcome. The `read` command in Manual mode uses the same class.

A new kind of step, or a new input a step needs from the state machine, is a change to `ProcStep` in `procedure.h` plus a few lines in `Machine::tickProcedure`: the Dialing procedure thread sends the Integration thread those lines.

## Coding rules

The design's "Coding rules" section applies: the [Power of Ten](https://spinroot.com/gerard/pdf/P10.pdf) rules, checked by tools where a tool can check them.

| Rule | How it is checked |
| --- | --- |
| 3. No dynamic memory after initialization | ArduinoJson takes its memory from a fixed arena (`protocol.cpp`); the Core has no `new` or `malloc`. Libraries are outside the rules (design, "Coding rules"): the Improv SDK builds two strings while it reads a Wi-Fi settings packet, and the Wi-Fi and network libraries allocate as they run |
| 4. Functions of at most about 60 lines | clang-tidy `readability-function-size`, limit 60 |
| 5. Assertions | `SAFECRACKER_ASSERT` (`safecracker/assert.h`); a failed one disables the motor driver, stores its file and line, and is a panic, so the firmware restarts in Aborted and sends the place in an `assert` event. The rules for what to assert are in the design ("Assertions"). `tools/assert_density.py` reports the count at every check and never fails one. The design lists the reasons a function has none |
| 7. Return values checked | clang-tidy `cert-*` and `bugprone-*`; every HAL call returns a `Status` |
| 10. All warnings, static analysis | `-Wall -Wextra -Wpedantic -Wshadow -Werror` on the host, `--warnings all` on the robot build, clang-tidy with findings as errors |

Formatting is the [Google C++ Style Guide](https://google.github.io/styleguide/cppguide.html), applied by clang-format (`.clang-format`). Tests cover every PackML transition and force each fault ([ISTQB Foundation Level syllabus 4.0.1](https://www.istqb.org/wp-content/uploads/2024/11/ISTQB_CTFL_Syllabus_v4.0.1.pdf), section 4.2.4, all transitions coverage). Tests and the simulator are host tools and are outside the function-size and assertion rules.

## Values that are judgment, not sourced

Each is a named constant, and its comment says what was searched.

- **250 ms of load cell samples in the self-test** (`machine.h`). In this window the self-test checks that samples arrive and reports their peak-to-peak range. It must be longer than the HX711's 50 ms settling time ([datasheet](https://cdn.sparkfun.com/datasheets/Sensors/ForceFlex/hx711_english.pdf), Table 2). Prusa's MK4 self-test waits 200 ms for new samples before it judges its load cell ("osDelay(200); // wait for some samples", [selftest_loadcell.cpp](https://github.com/prusa3d/Prusa-Firmware-Buddy/blob/master/src/common/selftest/selftest_loadcell.cpp)), so 250 ms covers the arrival check. The analogs measure noise over longer windows: Prusa over a 5 s countdown (`countdown_sec = 5`, [selftest_MK4.cpp](https://github.com/prusa3d/Prusa-Firmware-Buddy/blob/master/src/common/selftest/selftest_MK4.cpp)) against a 60 g range, Klipper over a 10 s diagnostic run by hand ([load\_cell.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/load_cell.py)). At 80 samples/s the range of 20 samples scatters by 20% (one standard deviation) from one self-test to the next, 13% for 1 s and 9% for 5 s, and its mean grows with the window (3.7, 4.9 and 5.9 times the RMS noise), so a future pass mark is tied to the window length (calculation: `tools/selftest_window_check.py`). No source gives a window for a check that runs at every start. The length stays judgment until a noise pass mark is set from bench data.
- **10 s for a Wi-Fi scan** (`improv_serial.h`). A scan here runs at the Arduino core's 300 ms a channel ([WiFiScan.h](https://github.com/espressif/arduino-esp32/blob/master/libraries/WiFi/src/WiFiScan.h), `max_ms_per_chan = 300`), so 14 channels take up to 4.2 s. The limit is a fallback for a scan that never reports done, as ESPHome's 31 s `WIFI_SCAN_TIMEOUT_MS` is: "a fallback in case we don't receive a scan done callback from the WiFi driver" ([wifi\_component.cpp](https://github.com/esphome/esphome/blob/dev/esphome/components/wifi/wifi_component.cpp)). The Arduino core's own limit is 60 s ([WiFiScan.cpp](https://github.com/espressif/arduino-esp32/blob/master/libraries/WiFi/src/WiFiScan.cpp)). Improv's reference client stops waiting after 30 s, so a limit above 30 s ends after the client has given up; at 10 s the robot sends its list (empty if the scan hung) and rejoins its stored network first (`improv_serial.cpp`). No source gives a value between 4.2 s and 30 s, so 10 s stays judgment.

- **80 samples in the queue from the Load cell task to the state machine** (`target_tasks.h`, `kSampleQueueLength`): one second of samples. The state machine takes the samples on every pass, so the queue fills only while one call holds the Procedure task. The longest such call is a save to flash at standstill, and its time is not measured yet (run storage, on-target check 1). A sample that finds the queue full is counted and left out of the live stream; it is in the sample ring already, and the host gets it with `resend`. Searched: the design's task rules and FreeRTOS's queue documentation give no length.
- **8192 bytes of stack for the Encoder and Load cell tasks** (`target_tasks.h`, `kTaskStackBytes`): the same as the other two tasks, until the on-target check has recorded what they use.
- **512 slots for the ring in internal RAM** (`target_sensors.h`, `kSmallRingSlots`): the last resort when the Nano ESP32's PSRAM gives no block. It is the size the ring had before the FRAM chip was connected, 6.4 s of samples.
- **16384 bytes for the queue of lines to the host** (`links.h`, `kOutboundQueueBytes`). A `resend` uses only the half above `kAnswerReserveBytes`, so the answer to a message that arrives meanwhile still fits; the half is judgment. The longest answer to one message, the answer to `hello`, must fit the other half, and a host test fails when it no longer does. That answer is 4.2 kB with the 55 settings of 28 Nov, about 58 bytes a setting, so the 8192 bytes the queue had until then no longer gave it room. The size is the next power of two that does. Above that bound, the size only changes how many live samples are dropped while the Communication task is held up, and the host asks for those again with `resend`. On-target check 2 above records how full it gets.

Four values that were on this list now have a source: the tare is the mean of one second of samples, as Klipper's `LOAD_CELL_TARE` takes it (load\_cell.py, `avg_counts`); the 10 s of samples kept for `resend` is the controller document's figure; and a scan reads the 16 strongest entries, where it read 32 with no source. 16 is the default of Espressif's own Wi-Fi provisioning manager, "the maximum number of entries of Wi-Fi scan results that will be kept by the provisioning manager", in a range of 1 to 255 ([Kconfig](https://github.com/espressif/esp-idf/blob/v5.5/components/wifi_provisioning/Kconfig), `WIFI_PROV_SCAN_MAX_ENTRIES`). The driver's list "is sorted in descending order based on RSSI" ([esp\_wifi.h](https://github.com/espressif/esp-idf/blob/v5.5/components/esp_wifi/include/esp_wifi.h)), so the 16 are the strongest. Stuart chose 16 on 28 Nov. A network name carried by several access points takes one entry for each of them and is listed once.

The simulated lock's numbers (`host/sim/sim.h`) are test inputs, not measurements.

## Open design points

- The fit reports `ok` for any reading with a breakpoint inside the sampled range. A reading of a run then passes the line check and the slope check (`docs/firmware/dialing-procedure.md`, "False contact points"), whose cutoffs are preliminary run settings until labelled readings exist. The `read` command in Manual mode has neither check and no confirmation travel.
