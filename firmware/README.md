# Robot firmware

Firmware for the safe-manipulation robot's controller, an Arduino Nano ESP32. The design is in [docs/firmware-architecture.md](../docs/firmware-architecture.md). This code implements it and adds no design of its own.

## Status

Done (steps 1 and 2 of the design's "Next steps", USB only):

- The Core: PackML state machine with Production and Manual modes, the host protocol, settings, sample pairing, the protection checks, and the contact-point fit.
- The Simulation layer and a simulator the dashboard can connect to.
- Host tests of the Core, and a test that drives the simulator over TCP.
- A sketch that builds for the Nano ESP32, starts with the motor driver disabled, reports its version, and answers the protocol on the USB serial port. It has no device drivers yet, so its self-test fails and it stays in Aborted.

Not done yet, in the design's bring-up order: Wi-Fi, Improv, mDNS and OTA; the AS5600, HX711, TMC2209 and FRAM drivers; the FreeRTOS tasks; run storage, checkpoints and resume; procedure phases 1 and 3 to 8 (the Core does phase 2, the readings at one position); the check of every message against the dashboard's JSON Schema.

## Layout

| Path | What it is |
| --- | --- |
| `libraries/SafecrackerCore/src/sc/` | Core. Plain C++17 with no Arduino, ESP-IDF or FreeRTOS headers, so it builds for the robot and for the host. `hal.h` holds the HAL interfaces |
| `safecracker/` | Target layer: the Arduino sketch, the board header and the build profile (`sketch.yaml`) |
| `host/sim/` | Simulation layer: simulated lock, motor and sensors, and the simulator program |
| `host/tests/` | Host tests |
| `tools/` | `check.sh` (every host check) and `build.sh` (robot build) |

## Commands

Run from the repository root.

| To | Command |
| --- | --- |
| Run every host check | `firmware/tools/check.sh` |
| Run one group of tests | `firmware/host/build/sc_tests --gtest_filter='Faults.*'` |
| Run the simulator test only | `firmware/tools/check.sh -R sil_protocol` |
| Build the robot firmware | `firmware/tools/build.sh` |
| Build and upload over USB | `firmware/tools/build.sh --upload -p <port>` (`arduino-cli board list` shows the port) |
| Start the simulator | `firmware/host/build/sc_simulator --preset` |
| Format the code | `clang-format -i <files>` |

`check.sh` runs three things and stops at the first failure: formatting (clang-format), the build with warnings as errors followed by the tests, and static analysis (clang-tidy, findings as errors). It takes about a minute.

Tools: [Arduino CLI](https://docs.arduino.cc/arduino-cli/installation/) 1.3.0 or later (built with 1.6.0), CMake 3.20 or later, a C++17 compiler, clang-format and clang-tidy (checked with LLVM 18), Python 3. The first robot build downloads the board package and the libraries pinned in `safecracker/sketch.yaml`. The first host build downloads ArduinoJson, and GoogleTest when it is not installed. The simulator test compares the robot's fit with the dashboard's package when `piecewise-regression` is installed (`pip install piecewise-regression`) and skips that comparison otherwise.

## Simulator

`sc_simulator` is the Core with a simulated lock. It serves the protocol on TCP port 8765 of this computer only. Its `hello` message carries `"sim":true`.

| Option | Meaning |
| --- | --- |
| `--preset` | Fills in the robot settings for the simulated rig, so Start is not refused. Without it every unknown input is not set, as on a new robot |
| `--speed N` | Runs N times faster than real time (1 to 100) |
| `--port N` | TCP port (default 8765) |
| `--left N`, `--right N` | Contact points of the simulated lock, in degrees (default 36 and 72, numbers 10 and 20 on a 100-graduation dial) |
| `--hard-stop N` | Adds a hard stop at N degrees |
| `--seed N` | Seed of the simulated noise |

## Host protocol

JSON Lines, one object per line, at most 256 bytes ([dashboard document](https://claude.ai/artifact/VrA8VVpLCVSadChkMRLEP4)). The message types are that document's. The command names below are this implementation's and are the reference for the dashboard.

Host to robot:

| Message | Meaning |
| --- | --- |
| `{"t":"hello","proto":1}` | Asks for the robot's `hello`, state and settings |
| `{"t":"ping","n":7}` | Heartbeat. A move commanded by the host stops when no line arrives for 1 s |
| `{"t":"resend","from":800}` | Asks again for samples from sequence number 800 (the last 10 s are kept) |
| `{"t":"cmd","id":4,"op":"stop"}` | PackML command: `reset`, `start`, `stop`, `hold`, `unhold`, `abort`, `clear` |
| `{"t":"cmd","id":5,"op":"mode","mode":"manual"}` | Unit mode, `production` or `manual`. Accepted in Stopped only |
| `{"t":"cmd","id":6,"op":"set","k":"grad","v":100}` | Sets a setting. Accepted in Idle only |
| `{"t":"cmd","id":7,"op":"unset","k":"grad"}` | Returns a setting to its default, or to not set |
| `{"t":"cmd","id":8,"op":"settings"}` | Asks for every setting |
| `{"t":"cmd","id":9,"op":"dial","n":0}` | Dial position: the dial now shows number `n` (Set zero is `n` 0) |
| `{"t":"cmd","id":10,"op":"jog","dir":1,"nps":2.0}` | Jog toward rising (`1`) or falling (`-1`) numbers at `nps` numbers per second. Hold-to-run: repeat it within 300 ms or the jog stops |
| `{"t":"cmd","id":11,"op":"goto","to":15,"dir":0,"turns":0}` | Go to number `to`. `dir` 0 is the shorter way; `turns` adds full turns |
| `{"t":"cmd","id":12,"op":"read","to":25,"dir":1,"nps":0,"stop_mNm":22.5}` | One reading: turn toward `to` at the measurement feed rate (`nps` 0 uses the setting) until the torque rises by `stop_mNm`, then fit the contact point |

`dial`, `jog`, `goto` and `read` are accepted in Execute in Manual mode. Numbers in commands are in dial numbers and mN·m. Settings are whole numbers in the unit each `set` message names.

Robot to host:

| Message | Meaning |
| --- | --- |
| `{"t":"hello","proto":1,"fw":"…","sim":false,"sensors":{…},"log":"ram","log_safe":false,"reset":"power_on"}` | Firmware version, simulated or not, sensor names and resolutions, sample log, reset reason |
| `{"t":"ack","id":5,"ok":false,"why":"wrong_state"}` | Every command is accepted or refused with a reason. A command the robot cannot understand gets `bad_command` |
| `{"t":"done","id":11,"why":"target","s0":15692,"s1":15732}` | A move ended: `target`, `torque_stop`, `released`, `heartbeat`, `stopped`, `held` or `fault`, with its first and last sample numbers. A reading adds `fit` and `cp` |
| `{"t":"d","s":801,"us":10025000,"st":0,"a":0,"raw":123731,"f":0}` | One sample: sequence number, time in µs, step count, dial angle in 0.001°, load cell counts, flags (1 not for fit, 2 late, 4 bad, 8 gap, 16 unpaired) |
| `{"t":"evt","code":"state","name":"Idle","sv":4,"mode":"Production","s":800}` | State change, with the PackML state value |
| `{"t":"evt","code":"fault",…}` | Fault record: first fault, all fault bits, state, sample number, time, angle, load cell counts |
| `{"t":"evt","code":"self_test","driver":true,"encoder":true,"load_cell":true,"noise":1432,…}` | Self-test result |
| `{"t":"evt","code":"tare","counts":123448,…}` | Run tare value |
| `{"t":"evt","code":"reading","side":"left","i":0,"fit":"ok","cp":9.984,…}` | One reading of a run. `left` is the contact point reached turning toward falling numbers |
| `{"t":"evt","code":"position","pos":15,"left":9.984,"right":19.983,…}` | Both contact points at one position (median of the readings) |
| `{"t":"evt","code":"reading_rejected",…}` | A reading failed four times in a row; the robot is holding |
| `{"t":"set","k":"grad","v":null,"u":"graduations","layer":"run"}` | One setting. `null` means not set |
| `{"t":"pong","n":7}` | Answer to `ping` |

Start is refused with `not_set:<key>` while a setting it needs has no value (F20), and a run is refused with `dial_position_not_set` until the dial position is set.

## Coding rules

The design's "Coding rules" section applies: the [Power of Ten](https://spinroot.com/gerard/pdf/P10.pdf) rules, checked by tools where a tool can check them.

| Rule | How it is checked |
| --- | --- |
| 3. No dynamic memory after initialization | ArduinoJson takes its memory from a fixed arena (`protocol.cpp`); the Core has no `new` or `malloc` |
| 4. Functions of at most about 60 lines | clang-tidy `readability-function-size`, limit 60 |
| 5. Assertions | `SC_ASSERT` (`sc/assert.h`); a failed one is a panic and the firmware restarts in Aborted. 54 assertions in about 110 functions, under the rule's average of two per function |
| 7. Return values checked | clang-tidy `cert-*` and `bugprone-*`; every HAL call returns a `Status` |
| 10. All warnings, static analysis | `-Wall -Wextra -Wpedantic -Wshadow -Werror` on the host, `--warnings all` on the robot build, clang-tidy with findings as errors |

Formatting is the [Google C++ Style Guide](https://google.github.io/styleguide/cppguide.html), applied by clang-format (`.clang-format`). Tests cover every PackML transition and force each fault ([ISTQB Foundation Level syllabus 4.0.1](https://www.istqb.org/wp-content/uploads/2024/11/ISTQB_CTFL_Syllabus_v4.0.1.pdf), section 4.2.4, all transitions coverage). Tests and the simulator are host tools and are outside the function-size and assertion rules.

## Values that are judgment, not sourced

Each is a named constant with a comment saying so: 250 ms of load cell samples in the self-test, 80 samples for the tare, 3 repeats of a rejected reading before the robot holds, 10 s of samples kept for `resend` (`machine.h`); at least 3 points on each line of the fit (`fit.h`). The simulated lock's numbers (`host/sim/sim.h`) are test inputs, not measurements.

## Open design points

- What ends the slow turn of a reading. The design does not say. This code stops when the torque is `rd_stop_unm` above the run tare, so the setting has to be above the free-running drag. A stop on the rise above the reading's own free-running level would not depend on the drag.
- The fit reports `ok` for any reading with a breakpoint inside the sampled range. Thresholds for rejecting a poor fit wait for bench tests T3 and T4.
