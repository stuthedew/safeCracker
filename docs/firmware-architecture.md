# Firmware architecture

28 Nov 2026. Design document, no code yet. The readable page, with the two diagrams, is the [Firmware architecture](https://claude.ai/artifact/YcKEYFyJ2TpSfynVkuuHb6) Claude Doc. This file is its version-controlled copy.

**Circuit.** Every "circuit board document" or "circuit board" cited below is the November 2026 carrier board design, which is parked. Circuit v2, the breadboard circuit in [breadboard-wiring.md](breadboard-wiring.md), is the current circuit: where the two differ, the breadboard document is the circuit ([versions.md](design-process/versions.md), "Circuit versions").

## Summary

This document sets the architecture of the robot's firmware before any code is written. Every choice cites its source. The one trade-off, the build tool, is decided: you chose Arduino CLI on 27 Nov.

### Main choices

| Topic | Choice |
| --- | --- |
| Platform | Arduino core for ESP32 on the Nano ESP32. The FastAccelStepper library generates the step pulses |
| Tasks and cores | Wi-Fi and the network on core 0. Sensors, step pulses and the procedure on core 1, above the network tasks |
| Timing | The load cell amplifier sets the pace at 80 samples/s. Each sample is timestamped in the interrupt service routine, paired with a dial angle, and checked against the torque limit. No flash access while the motor turns |
| State machine | PackML states and commands. A fault always ends in Aborted, and only Clear leaves it. Jog and Set zero run in PackML's Manual mode |
| Manipulation procedure | Contact-point graphing in eight phases, built from four moves. The robot fits each reading itself |
| Faults and stop | Hold, Stop and Abort are stop categories 2, 1 and 0 of IEC 60204-1. The task that detects a fault disables the motor driver itself, and the fault latches |
| Settings | Robot settings in the ESP32's non-volatile storage. Lock profiles on the host. Each run carries a full copy of its settings |
| Host communication | Wi-Fi by default: the robot joins your network, the dashboard finds it by service discovery, and the same protocol runs over USB as the backup. No cloud and no sign-in |
| Firmware update | Over the air (OTA) on Wi-Fi. A new firmware must confirm itself within 60 s, or the previous one returns. USB upload stays |
| Testing | The logic sits behind a hardware abstraction layer and builds for the robot and for the host. The host build runs unit tests and a simulator that the dashboard can connect to |

### Your requests of 27 Nov

- Wi-Fi as the default, with the dashboard finding, monitoring and controlling the robot: see Host communication. The mechanism comes from Internet standards and from ESPHome, not from Bambu's implementation.
- OTA updates: see Firmware update. The Nano ESP32 already has the two firmware partitions and the rollback support this needs.
- Standard industry nomenclature: each term is the standard term from its source, and the few with no standard found are listed as such. The list is in Terms and their sources.

### What is new against the earlier documents

- The flash rule now covers reads as well as writes. Stored data therefore downloads only while the motor is stopped, and a download during a run advances in steps.
- Some words changed to the standard terms: torque limit (was torque cap), following error and stall detection (was stall check), measurement feed rate (was approach speed), reading (was sweep), position (was start position), fault data (was black box).
- The firmware reports each state by its PackML name and state value. The name shown on the dashboard stays a dashboard decision.

### Changes after the independent review of 28 Nov

A second reviewer read the first version and found 23 points, 3 of them serious. All are fixed in this version. The last one, the driver's reset values, was closed with the datasheet you supplied (see Faults and stop).

- Firmware update: a USB upload takes the same rollback path as a Wi-Fi update. The confirmation test now checks only the firmware itself, within 60 s.
- Faults: the task that detects a fault now disables the driver itself and sets a fault latch. Before, the driver stayed enabled until a lower-priority task reacted.
- Flash rule: one flash mutex now enforces it, and the sensor fault checks pause while flash is busy at standstill.
- Torque limit: two-sided, and measured from the reference tare value stored at calibration.
- Following error: the commanded position now comes from a pulse counter on the step pin.
- Jog and Set zero moved from Idle to PackML's Manual mode.
- Corrected facts: the board's default partition table, the priorities of two library tasks, and the load cell amplifier's settling time.

### Changes of 28 Nov from the other design documents

Two other threads revised values this document inherits, and Stuart asked for the update process to fit a developer who owns the robot. The firmware follows.

- Step timing jitter (F2): under 25 µs, was 31 µs. The figure is under half an encoder count at the maximum dial speed, and Klipper reaches it.
- Measurement feed rate (R4): the fastest speed that meets the contact-point target, chosen from the contact slope that test T4 measures. It stays a setting.
- Contact-point target (R6, test T3): a standard deviation of 0.13° or less, was 0.15°.
- Load cell sample rate (R7): no target of its own. The R6 calculation counts the samples.
- Reversal log (test T9): a fixed boundary now tells a mechanical ramp from an electronic one. See Pairing samples.
- Firmware update: one command builds and installs, the first build makes the update key, and the update password is removed. See How an update is started.
- Host heartbeat timeout: 0.5 s, was 1 s. Hold-to-run timeout: 0.5 s, was 300 ms. The dashboard sends a line at least every 125 ms. See Watchdog timers and timeouts.
- Hardware Stop button: it now also cuts the motor driver's 12 V supply. The driver then stops answering and loses its settings, so the firmware names the button as the cause and writes the settings again. The circuit board gained a reading of the motor supply, so the firmware sees the button in every state. See Hardware Stop button.
- Aborted now takes robot settings and firmware updates. A robot with the Stop button pressed, on USB power alone, or with no devices connected stays in Aborted, and could take neither before. See Settings storage and Update sequence.
- Speeds: the robot settings keep two machine limits, maximum dial speed and maximum acceleration. Measurement feed rate, rapid speed and acceleration moved to the lock profile. A rapid speed left at Max follows the running torque the robot logs. See Speeds and accelerations.

### What is not decided here

Pin map, load cell calibration, motor current, torque limit, following error limit and the contact-detection thresholds stay settings with no default. The list, with the source of each value, is in Unknown inputs, premortem and next steps.

## Requirements

The firmware inherits these from the earlier design documents and from your messages of 27 Nov. It does not re-decide them.

| ID | Requirement | Value | Source |
| --- | --- | --- | --- |
| F1 | Step rate | Up to 3,200 steps/s (1 rev/s). 16 to 32 steps/s at the measurement feed rate, which is 0.5 to 1 dial number per second: the fastest speed that meets the contact-point target at the contact slope test T4 measures (R4, revised 28 Nov) | [Controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf); R4 in the [design document](https://claude.ai/artifact/9Q9X86SykJi6WSMuqWM3oy) |
| F2 | Step timing jitter | Under 25 µs | At the maximum dial speed of 4 rev/s, 25 µs is 0.036° of dial (4 × 360° × 25 µs). That is under half a count of the encoder (360° ÷ 4,096 = 0.088°), so step timing cannot move a sample by a whole count (my arithmetic, with the [analog audit](https://claude.ai/artifact/NrZULgK8qwNxkXkipfkZbF)). Klipper, a published stepper controller, reaches the same figure: "Each stepper event is scheduled with a precision of 25 micro-seconds or better" ([Klipper features](https://www.klipper3d.org/Features.html)). Revised 28 Nov, was 31 µs in the [controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf) |
| F3 | Load cell sample rate | 80 samples/s, the HX711's top rate. Every sample taken where something uses the samples is kept (Storing samples where they are used). The rate each question needs: How many samples a second the robot needs | [Controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf) |
| F4 | Dial angle sample rate | About 1,000 samples/s | [Controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf) |
| F5 | Timestamp accuracy | Dial angle and load on the same clock, error under 1 ms. The timestamp is taken when the load cell amplifier signals data ready | [Controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf) |
| F6 | Torque limit | Motion stops within one load cell sample period, 12.5 ms, once the measured torque passes the limit | [Controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf); R11 in the [design document](https://claude.ai/artifact/9Q9X86SykJi6WSMuqWM3oy) |
| F7 | Stall detection | Following error (commanded position minus encoder position) checked about every 1 ms | [Controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf) |
| F8 | Standalone operation | The robot runs the whole procedure without a host. The host downloads what it missed when it reconnects | U9 and U10 in the [dashboard document](https://claude.ai/artifact/VrA8VVpLCVSadChkMRLEP4) |
| F9 | No stored sample lost on power loss | Every sample that is stored goes to FRAM (ferroelectric RAM) first. Flash memory is written only while the motor is stopped | [Controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf) |
| F10 | Safe state at power-up | Motor driver disabled. No motion until a command | [Controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf); [circuit board document](https://claude.ai/artifact/TYr7gVWuGocac9M3DFAktv) |
| F11 | Host communication | Wi-Fi is the default. USB is the backup. Same protocol on both. Station mode only: the robot joins your network and never runs as an access point | Your message, 27 Nov 6:33 PM; [controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf) |
| F12 | Service discovery and remote monitoring | The dashboard finds the robot on the home network, connects, shows live state and controls it | Your messages, 27 Nov 6:33 PM and 6:35 PM |
| F13 | Message format | JSON Lines (one JSON object per text line), at most 256 bytes per line | [Dashboard document](https://claude.ai/artifact/VrA8VVpLCVSadChkMRLEP4) |
| F14 | State model | PackML states and commands. Pause is Hold, Stop is Stop, a fault is Abort. A fault latches until you clear it | [Control-screen review](https://claude.ai/artifact/6HyeS3oPJsQHrruJ18SEAC) |
| F15 | Settings | Changed at run time, without reflashing, only in the Idle and Held states. Robot settings also in Aborted (added 28 Nov, see Settings storage) | [Dashboard document](https://claude.ai/artifact/VrA8VVpLCVSadChkMRLEP4); [control-screen review](https://claude.ai/artifact/6HyeS3oPJsQHrruJ18SEAC) |
| F16 | Over-the-air (OTA) firmware update | Wanted ("ideally") | Your message, 27 Nov 6:43 PM |
| F17 | Hardware abstraction layer (HAL) | Three interfaces, so a sensor or the driver can be swapped: AngleSensor, LoadCellAdc, StepperDriver | [Controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf) |
| F18 | Firmware version | The firmware reports its `git describe --dirty` string when a host connects. Tags are left out (`--exclude='*'`), so the text is the abbreviated commit name plus `-dirty`. Releases are annotated tags `v0.y.z` on versions that passed a bench test; the robot never sends the tag, and the dashboard reads the release from the laptop's repository copy (`fw_release` in meta.json, `dashboard_git` for its own code). Rule: firmware/README.md, "Firmware version". Stuart chose this on 29 Nov | [Controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf) |
| F19 | No sign-in, no secrets in the repository | Open-source libraries only | U22 in the [dashboard document](https://claude.ai/artifact/VrA8VVpLCVSadChkMRLEP4) |
| F20 | Unknown inputs stay settings | Final pin map, load cell scale and capacity, motor current, contact-detection thresholds | Task brief for this document |

PackML is the packaging-industry state model, ISA-TR88.00.02, published for OPC UA as [OPC 30050](https://reference.opcfoundation.org/specs/OPC-30050/6.3.6).

The host is the laptop that runs the dashboard.

Three terms replace words used in the earlier documents:

- Measurement feed rate: the slow dial speed used while taking a contact point reading. Earlier documents say approach speed. The term comes from CNC touch probing ([control-screen review](https://claude.ai/artifact/6HyeS3oPJsQHrruJ18SEAC)).
- Torque limit: the measured torque above which the firmware stops the motor. Earlier documents say torque cap. The CiA 402 drive profile names the setting "torque limit value", "the configured maximum positive torque/force in the motor" ([Beckhoff AX8000 object 60E0](https://infosys.beckhoff.com/content/1031/ax8xxx_objects/18798591627.html)). IEC 61800-5-2, the safety standard for drives, uses "limit" for the same action, a value that stops the motor when it is passed: "This is achieved by initiating a motor stop as a reaction function if a limit value is violated" ([Pilz on IEC 61800-5-2](https://www.pilz.com/en-AU/support/lexicon/articles/200448)). That page lists limits for speed, position, increment and acceleration, and none for torque. The torque function of that standard is named in a drive patent: machinery standards "require the torque exerted by the motor to be limited a fail-safe manner; this is termed Safely Limited Torque, hereafter termed 'SLT', as defined in the standard IEC 61800-5-2", and in the prior art it describes, "If the calculated torque exceeds the threshold value, then the drive is shut down" ([US 11,387,767](https://image-ppubs.uspto.gov/dirsearch-public/print/downloadPdf/11387767), columns 1 and 4). That is a stop when a torque value is passed, as here. The standard itself is sold, not published, and was not read.
- Following error: "the difference between commanded and sensed position" ([LinuxCNC, FERROR](https://linuxcnc.org/docs/html/config/ini-config.html)). A stalled motor shows as a growing following error. Earlier documents say stall check.

The full list is in Terms and their sources.

## Platform and build

The firmware uses the Arduino framework for ESP32, which is your stated intent ("mainstream and well documented, with an Arduino-style toolchain", [controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf)). The build tool was a real trade-off. You chose Arduino CLI on 27 Nov.

### What the board and the Arduino core already fix

The Arduino core for ESP32 ships as prebuilt libraries. Their system options are set in Espressif's build configuration, not in the sketch.

| Fact | Value | Source |
| --- | --- | --- |
| Arduino `setup()` and `loop()` | Run in one task at priority 1, on core 1 for this board | [main.cpp](https://github.com/espressif/arduino-esp32/blob/master/cores/esp32/main.cpp); `nano_nora.build.loop_core` in [boards.txt](https://github.com/espressif/arduino-esp32/blob/master/boards.txt) |
| Tick rate | 1,000 Hz (tick period 1 ms) | `CONFIG_FREERTOS_HZ=1000`, [defconfig.common](https://github.com/espressif/esp32-arduino-lib-builder/blob/master/configs/defconfig.common) |
| Network stack task (lwIP) | Pinned to core 0 | `CONFIG_LWIP_TCPIP_TASK_AFFINITY_CPU0=y`, same file |
| App rollback after a failed update | Compiled in | `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y`, same file |
| Core dump | Saved to flash | `CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y`, same file |
| Interrupt watchdog timer (IWDT) timeout | 300 ms | `CONFIG_ESP_INT_WDT_TIMEOUT_MS=300`, same file |
| Partition table | Two OTA app partitions of 3 MB and 2.98 MB, a 20 kB encrypted NVS partition `wifisec`, a 9.8 MB data partition labelled `ffat`, a 512 kB factory app partition (the recovery firmware), a 64 kB core dump partition. The board's default table, with `wifisec` cut from the end of the second app partition (`firmware/safecracker/partitions.csv`, Wi-Fi password storage as built) | `nano_nora.build.partitions=app3M_fat9M_fact512k_16MB` in [boards.txt](https://github.com/espressif/arduino-esp32/blob/master/boards.txt); [the partition file](https://github.com/espressif/arduino-esp32/blob/master/tools/partitions/app3M_fat9M_fact512k_16MB.csv) |
| File system on the data partition | LittleFS, mounted by the label `ffat` | Arduino's `LittleFS.begin()` looks for the label `spiffs` unless given another ([LittleFS.h](https://github.com/espressif/arduino-esp32/blob/master/libraries/LittleFS/src/LittleFS.h)). The library finds a partition by its label alone ([esp\_littlefs.c](https://github.com/joltwallet/esp_littlefs/blob/master/src/esp_littlefs.c)) |
| USB task (TinyUSB) | Highest priority, not pinned to a core | `xTaskCreate(usb_device_task, "usbd", 4096, NULL, configMAX_PRIORITIES - 1, NULL)` in [esp32-hal-tinyusb.c](https://github.com/espressif/arduino-esp32/blob/master/cores/esp32/esp32-hal-tinyusb.c) |
| Arduino network event task | Priority 19, core 1 for this board | `ESP_TASKD_EVENT_PRIO - 1` in [NetworkEvents.cpp](https://github.com/espressif/arduino-esp32/blob/master/libraries/Network/src/NetworkEvents.cpp), one below the system event loop's 20; `nano_nora.build.event_core` in [boards.txt](https://github.com/espressif/arduino-esp32/blob/master/boards.txt) |
| Pin numbers in code | Arduino pin names (D2, A4), translated by the core | `BOARD_HAS_PIN_REMAP` and "By Arduino pin (default)" in [boards.txt](https://github.com/espressif/arduino-esp32/blob/master/boards.txt) |
| USB upload | DFU (device firmware upgrade). The running firmware writes the upload through the `Update` library and then restarts ([dfu\_callbacks.cpp](https://github.com/espressif/arduino-esp32/blob/master/variants/arduino_nano_nora/dfu_callbacks.cpp)). A double tap on reset starts the recovery firmware | `nano_nora.upload.tool=dfu-util` in [boards.txt](https://github.com/espressif/arduino-esp32/blob/master/boards.txt); [variant.cpp](https://github.com/espressif/arduino-esp32/blob/master/variants/arduino_nano_nora/variant.cpp) |
| OTA upload | Defined for this board | `nano_nora.upload.tool.network=esp_ota` in [boards.txt](https://github.com/espressif/arduino-esp32/blob/master/boards.txt) |

### Build tool: three options

| Option | For | Against |
| --- | --- | --- |
| A. Arduino CLI with a `sketch.yaml` build profile | A profile is "a complete description of all the resources needed to build a sketch", so the build is "portable and reproducible" ([Arduino CLI](https://docs.arduino.cc/arduino-cli/sketch-project-file/)). The Nano ESP32 is defined in Espressif's own Arduino core ([boards.txt](https://github.com/espressif/arduino-esp32/blob/master/boards.txt)) | No test runner. Host unit tests and the simulator need a second, small build with CMake and GoogleTest. FastAccelStepper, an Arduino library, tests the same way with a separate PC build ([README](https://github.com/gin66/FastAccelStepper)) |
| B. PlatformIO with the pioarduino platform | One tool builds the firmware, builds a host program and runs "the same tests on the local host machine (native)" and on the board ([PlatformIO](https://github.com/platformio/platformio-docs/blob/develop/advanced/unit-testing/index.rst)). Two stepper firmwares that run on ESP32 chips build this way: FluidNC ([platformio.ini](https://github.com/bdring/FluidNC/blob/main/platformio.ini)) and Marlin ([ini/esp32.ini](https://github.com/MarlinFirmware/Marlin/blob/bugfix-2.1.x/ini/esp32.ini), "PlatformIO Configuration File") | pioarduino: "No support for the Arduino Nora Nano board, issues needs to be solved by the community" ([README](https://github.com/pioarduino/platform-espressif32)). Nora is the Nano ESP32. The official PlatformIO platform "still pins Arduino core 2.0.17" (comment in FluidNC's [platformio.ini](https://github.com/bdring/FluidNC/blob/main/platformio.ini)) |
| C. ESP-IDF with Arduino added as a component | "The full flexibility of the ESP-IDF": every system option can be changed ([Espressif](https://docs.espressif.com/projects/arduino-esp32/en/latest/esp-idf_component.html)). grblHAL's ESP32 driver builds with plain ESP-IDF ([README](https://github.com/grblHAL/ESP32)) | "Recommended for advanced users" (same Espressif page). Not an Arduino-style toolchain |

Decision: option A, which you chose on 27 Nov. It was my recommendation because it is the only one of the three where the tool's maintainers support this board and the toolchain is Arduino-style. Its cost is one extra CMake file for host unit tests.

The build profile for option A pins four things:

- The board and its options, as one fully qualified board name.
- The Arduino core version, 3.1.0 or later. "Arduino core v3.0.x uses esp-idf v5.0 up to v5.1 and FastAccelStepper will fail to compile" ([FastAccelStepper README](https://github.com/gin66/FastAccelStepper)).
- Each library with its version.
- The Improv SDK as a local library in the repository. The profile's `dir:` entry "is available since Arduino CLI 1.3.0" ([Arduino CLI](https://docs.arduino.cc/arduino-cli/sketch-project-file/)).

The profile has no field for the Arduino CLI version itself, so the repository's build instructions name it.

The fixed system options in option A are acceptable because the firmware never touches flash memory while the motor turns (see Motion and sampling timing). That rule removes the need for the IRAM-safe interrupt options that only option C can switch on (my reasoning).

The choice is reversible. The logic is plain C++ behind a hardware abstraction layer (see Module structure and testing), and it builds under all three tools.

### Step pulse generation: two concepts

| Concept | How | Fit |
| --- | --- | --- |
| 1. Hardware pulse peripheral through the FastAccelStepper library | The ESP32-S3's RMT or MCPWM peripheral times each pulse. The library is "fully interrupt/task driven" and does "no float calculation" ([README](https://github.com/gin66/FastAccelStepper)) | Up to 200,000 steps/s on the ESP32-S3 against 3,200 steps/s needed, a 62× margin (my arithmetic). Speed can change during a move. `forceStop()` "can be called from an interrupt" ([FastAccelStepper.h](https://github.com/gin66/FastAccelStepper/blob/master/src/FastAccelStepper.h)) |
| 2. Own timer interrupt service routine that schedules every step | Klipper's microcontroller code works this way: timer functions "run with interrupts disabled" and "should always complete within a few micro-seconds" ([Klipper](https://www.klipper3d.org/Code_Overview.html)) | Meets the timing, but the step scheduler, acceleration ramp and tests would all be new code |

Concept 1 is used, with the RMT peripheral: "If the interrupt load is not an issue, then rmt is the better choice ... less complex and way more straightforward" ([FastAccelStepper ESP32 notes](https://github.com/gin66/FastAccelStepper/blob/master/extras/doc/platforms/esp32.md)). The firmware asks for it by name, `stepperConnectToPin(pin, DRIVER_RMT)`, and checks `driverType()` at initialization ([FastAccelStepperEngine.h](https://github.com/gin66/FastAccelStepper/blob/master/src/FastAccelStepperEngine.h), [FastAccelStepper.h](https://github.com/gin66/FastAccelStepper/blob/master/src/FastAccelStepper.h)).

The same notes list one gap for the library's other ESP32 driver, MCPWM/PCNT: "No queue-progress watchdog. A lost drain interrupt is runaway motion". That driver is not used here. The firmware still does not rely on the library to notice a runaway: stall detection, the torque limit and a motion timeout are independent of it (see Faults and stop).

## Tasks and cores

Wi-Fi and the network run on core 0. Everything that times the motor or reads a sensor runs on core 1, above the network tasks. One task owns the state machine, and other tasks reach it only by posting events to its queue.

Diagram (task layout · 2 cores, 7 tasks): see the [readable page](https://claude.ai/artifact/YcKEYFyJ2TpSfynVkuuHb6).

Arrows show who posts events to whom. The Communication task and the Procedure task exchange commands and state. The Encoder and Load cell tasks report to the Procedure task, which commands the step generator.

The ESP32-S3 has two processor cores, 0 and 1. A task is an independent thread with a priority, and the scheduler always runs the highest-priority task that is ready. Pinning a task to a core sets its core affinity: "a thread that is pinned to a particular core is only able to run on that core" ([ESP-IDF FreeRTOS](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/freertos_idf.html)).

### Rules

| Rule | Source |
| --- | --- |
| Time-critical work goes on core 1 | "Assign the interrupt on a CPU where built-in Wi-Fi/Bluetooth tasks are not configured to run, which means assigning the interrupt on Core 1 by default." Wi-Fi driver task: priority 23, core 0. High-resolution timer task: 22, core 0. Event loop: 20, core 0. Network stack: 18 ([ESP-IDF speed guide](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/performance/speed.html)) |
| Time-critical tasks run at priority 19 or higher | "Using priority 19 or higher will guarantee an application task can run on Core 1 without being preempted by any built-in task" ([ESP-IDF v5.1 speed guide](https://docs.espressif.com/projects/esp-idf/en/v5.1/esp32s3/api-guides/performance/speed.html)). Later versions of the page dropped the sentence but kept the priority table it follows from. The sentence covers ESP-IDF's own tasks. The Arduino core and FastAccelStepper add three more, listed under Tasks |
| Tasks that use the network run below priority 18 | "Any task that does TCP/IP network operations should run at lower priority than the lwIP TCP/IP task (18) to avoid priority inversion issues" (same v5.1 page) |
| Among time-critical tasks, the shorter period gets the higher priority | "Assign the priority of each task according to its period, so that the shorter the period the higher the priority" ([Barr Group, rate monotonic scheduling](https://barrgroup.com/blog/introduction-rate-monotonic-scheduling)) |
| Deferred interrupt processing: the interrupt service routine (ISR) records the event and unblocks a task, and the task does the work | "It is normally considered best practice to keep ISRs as short as possible" ([FreeRTOS kernel book, 7.3](https://github.com/FreeRTOS/FreeRTOS-Kernel-Book/blob/main/ch07.md)) |
| The ISR unblocks its task with a direct-to-task notification | "Significantly faster" and "significantly less RAM than using a queue, semaphore or event group" ([FreeRTOS kernel book, 10.2](https://github.com/FreeRTOS/FreeRTOS-Kernel-Book/blob/main/ch10.md)) |
| Periodic tasks use `vTaskDelayUntil()` | "The API function to use when a fixed execution period is required" ([FreeRTOS kernel book, 4.7.5](https://github.com/FreeRTOS/FreeRTOS-Kernel-Book/blob/main/ch04.md)) |
| Data shared between tasks sits in a short spinlock critical section | "In an SMP system, disabling interrupts is not a valid method of ensuring mutual exclusion. Critical sections that utilize a spinlock should be used instead" ([ESP-IDF FreeRTOS](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/freertos_idf.html)) |
| No floating point in ISRs. No `double` in time-critical code | ESP-IDF "does not support the usage of FPU within an interrupt context", and `double` "is implemented via software" (same ESP-IDF FreeRTOS page) |
| Active object with run-to-completion event handling: one task owns the state machine and takes one event at a time from its own event queue | "Each Active Object has its own event queue" and "must always complete the processing of the previous event before it can start processing the next" ([Quantum Leaps, active objects](https://www.state-machine.com/active-object)) |
| No dynamic memory allocation after initialization | "Do not use dynamic memory allocation after initialization" ([Holzmann, The Power of Ten, rule 3](https://spinroot.com/gerard/pdf/P10.pdf)). Tasks and queues are created once, at initialization |

### Tasks

| Task | Core | Priority | Runs | Job |
| --- | --- | --- | --- | --- |
| Encoder | 1 | 21 | Every 1 ms | Read the dial angle and timestamp it. Run stall detection |
| Load cell | 1 | 20 | When the load cell amplifier signals data ready, 80 times/s | Read the load cell. Pair the reading with the dial angle. Check the torque limit. Write the sample to FRAM. Queue it for the host |
| Step generator | 1 | Highest (`configMAX_PRIORITIES - 1`), set by the library | Every 4 ms, plus the pulse peripheral's interrupt | FastAccelStepper's own task refills the step command queue. `engine.init(1)` pins it to core 1 ([FastAccelStepperEngine.h](https://github.com/gin66/FastAccelStepper/blob/master/src/FastAccelStepperEngine.h), [esp32\_queue.cpp](https://github.com/gin66/FastAccelStepper/blob/master/src/pd_esp32/esp32_queue.cpp)) |
| USB stack (TinyUSB) | Not pinned | Highest, set by the Arduino core | On USB events | Serves the USB serial port and USB uploads |
| Arduino network events | 1 | 19, set by the Arduino core | On Wi-Fi and network events | Passes network events to the firmware's handlers |
| Procedure | 1 | 10 | On each event | Owns the state machine. Runs the manipulation procedure. Commands motion |
| Communication | 0 | 5 | When bytes arrive or samples wait | Wi-Fi and USB protocol, service discovery, heartbeat |
| Storage | 0 | 3 | Only at standstill, under the flash mutex | Copy FRAM to the flash file system. Save settings. Serve downloads |
| Arduino loop | 1 | 1 | Initialization | Creates the tasks, then idles |

The priority numbers of the firmware's own tasks are proposals inside the limits in the rules table. The limits are what the sources fix.

Two library tasks outrank the Encoder and Load cell tasks: the step generator, which must, and the USB stack, which can run on either core. The on-target timing check therefore runs with USB traffic as well as Wi-Fi traffic (see Module structure and testing).

Events flow one way. The load cell amplifier's data-ready interrupt notifies the Load cell task. The Load cell, Encoder and Communication tasks post events (sample result, fault, command) to the Procedure task's event queue. The Procedure task is the only code that changes state or commands the motor, with one exception: the task that detects a fault stops the step pulses and disables the driver itself (see Faults and stop).

### Procedure and Communication tasks as built (28 Nov)

The Procedure task and the Communication task are in the firmware. The Encoder and Load cell tasks followed (next section), and the Storage task with its first job on 29 Nov (Storage task as built). None of this has run on a board; the [firmware README](https://github.com/stuthedew/safeCracker/blob/main/firmware/README.md) lists the on-target checks.

| Detail | Choice | Source |
| --- | --- | --- |
| How the Communication task reaches the state machine | It hands the Procedure task one call at a time and waits until the call has run. The Procedure task takes at most one call between two passes of the state machine, so the active-object rule above holds: one task owns the state machine and handles one event at a time. Only the lower-priority caller waits, for at most one pass | lwIP, the network stack under this firmware, reaches its own thread the same way: `tcpip_callback_wait()` "Sends a message to TCPIP thread to call a function. Caller thread blocks until the function returns" ([lwIP, tcpip.c](https://github.com/lwip-tcpip/lwip/blob/master/src/api/tcpip.c)) |
| How lines reach the host | The state machine writes each line into a queue and never waits. The Communication task sends them. The queue is a FreeRTOS message buffer, which is made for one writer and one reader | It "assumes there is only one task or interrupt that will write to the buffer (the writer), and only one task or interrupt that will read from the buffer (the reader)", and "The calling task will never block if xTicksToWait is zero" ([message\_buffer.h](https://github.com/FreeRTOS/FreeRTOS-Kernel/blob/main/include/message_buffer.h)) |
| A full queue | The line is dropped and counted. The host fills a gap in the samples with `resend` | ArduPilot does the same with a telemetry message that does not fit its transmit space, and counts it: `HAVE_PAYLOAD_SPACE` and `out_of_space_to_send_count` ([GCS.h](https://github.com/ArduPilot/ardupilot/blob/master/libraries/GCS_MAVLink/GCS.h)). ESPHome logs "%s dropped, TCP buffer full" ([api\_connection.cpp](https://github.com/esphome/esphome/blob/dev/esphome/components/api/api_connection.cpp)) |
| A long answer | `resend` can ask for 800 samples. At the 66 bytes of an average sample line in the laptop tests, plus 5 bytes each in the queue, that is about 57 kB, seven times what the queue holds (my arithmetic). The state machine sends them in portions: one portion with the request and one on each later pass, each ending when the queue has only its reserve left or after 1 ms. The reserve is half the queue, kept for the answer to a message that arrives meanwhile. Live samples can arrive between the portions, and each line carries its sequence number | ArduPilot streams a requested parameter list the same way: per loop it sends what fits `txspace()`, may "use at most 30% of bandwidth on parameters", and stops with "don't use more than 1ms sending blocks of parameters" ([GCS\_Param.cpp](https://github.com/ArduPilot/ardupilot/blob/master/libraries/GCS_MAVLink/GCS_Param.cpp)). ESPHome sends its list of entities in batches, and a pass "stops early on a refused send and resumes next loop pass" (api\_connection.cpp, `process_iterator_batch_`) |
| Queue size | 16,384 bytes. A resend in portions uses only half of the queue, and the longest answer to one message must fit the other half: `hello` with the settings, 4,239 bytes with the 55 settings of 28 Nov. A laptop test fails when the answer no longer fits. Above that bound the size is judgment: a larger queue only means fewer live samples dropped while the Communication task is held up | The queue was 8,192 bytes, the next power of two above the TCP send buffer it empties into (5,744 bytes, `CONFIG_LWIP_TCP_SND_BUF_DEFAULT` in the Nano ESP32's `sdkconfig.h`), until the settings of 28 Nov made the answer longer than its half. 16,384 is the next power of two whose half holds the answer. It costs 8,192 bytes more of the 327,680 bytes of memory for variables |
| Flash mutex | A FreeRTOS mutex with priority inheritance, not recursive. A robot setting sent while an image is written is refused with `updating`, because the update holds the mutex and saving the setting would take it a second time | "Mutexes created using this function can be accessed using the xSemaphoreTake() and xSemaphoreGive() macros. The xSemaphoreTakeRecursive() and xSemaphoreGiveRecursive() macros must not be used" ([semphr.h](https://github.com/FreeRTOS/FreeRTOS-Kernel/blob/main/include/semphr.h)) |
| Stack of each task | 8,192 bytes, the stack of the Arduino loop task that ran the same code before (`CONFIG_ARDUINO_LOOP_STACK_SIZE` in `sdkconfig.h`). A build with the log level at Info reports the unused stack of both tasks every 10 s | The on-target check records the figures, and they set the sizes when the sensor tasks are added |
| A host that stops reading | The Arduino core's `NetworkClient::write` tries 10 times with a 1 s wait each, then closes the connection (`WIFI_CLIENT_MAX_WRITE_RETRY`, `WIFI_CLIENT_SELECT_TIMEOUT_US`). The Communication task can be held for those 10 s. The Procedure task runs on: motion commanded by the host stops at the 0.5 s heartbeat timeout, and a run carries on | [NetworkClient.cpp](https://github.com/espressif/arduino-esp32/blob/master/libraries/Network/src/NetworkClient.cpp), read in version 3.3.13 |

Two points differ from the task table above until the sensor tasks exist. The Procedure task makes one pass every millisecond instead of waking on each event, because the simulated sensors are still read inside the pass. The Communication task also runs every millisecond.

## Motion and sampling timing

The load cell amplifier (HX711) sets the pace at 80 samples/s. Each sample gets its timestamp in the interrupt service routine, its dial angle from the two nearest encoder samples, and a torque limit check before anything else happens. No flash memory is touched while the motor turns.

### Numbers

| Item | Value | Basis |
| --- | --- | --- |
| Steps per dial revolution | 3,200 | 200 full steps × 16 microsteps ([controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf)) |
| Steps per dial number | 32 | 3,200 ÷ 100 graduations (my arithmetic; the graduation count is a lock-profile setting) |
| Step rate at the measurement feed rate | 16 to 32 steps/s | 0.5 to 1 dial number per second (my arithmetic from R4) |
| Dial travel per load cell sample, measurement feed rate | 0.0225° to 0.045° | 1.8 to 3.6°/s ÷ 80 samples/s (my arithmetic) |
| Load cell samples per 1/8 dial number | 10 at 1 number per second | 0.45° ÷ 0.045° (my arithmetic). R7 sets no count of its own since 28 Nov: the R6 calculation counts the samples at each speed |
| Dial travel per load cell sample, 1 rev/s | 4.5° | 360°/s ÷ 80 samples/s (my arithmetic) |
| Encoder resolution | 0.088° | 360° ÷ 4,096; the AS5600 is a 12-bit sensor ([datasheet](https://www.infineon.com/assets/row/public/documents/24/49/infineon-as5600-datasheet-en.pdf)) |
| Encoder sampling period | 150 µs | Sampling rate in the timing table of the same datasheet |
| Time to read the angle and the magnet status over I²C | About 141 µs at 400 kHz | The driver reads both in one transfer of 3 bytes ([sensor drivers note](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/sensors.md)). The angle alone takes about 118 µs ([controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf)) |
| Encoder task share of core 1 | About 14% | 141 µs every 1,000 µs (my arithmetic) |
| Load cell read | 25 clock pulses, about 50 µs | High and low phase each 0.2 µs minimum, 1 µs typical ([HX711 datasheet](https://cdn.sparkfun.com/datasheets/Sensors/ForceFlex/hx711_english.pdf)); 25 × 2 µs (my arithmetic) |

### Encoder and Load cell tasks as built (28 Nov)

The Encoder task and the Load cell task are in the firmware, with the AS5600, HX711 and FRAM drivers. The motor driver followed (next section). None of this has run on a board; the [firmware README](https://github.com/stuthedew/safeCracker/blob/main/firmware/README.md) lists the on-target checks.

| Detail | Choice | Source |
| --- | --- | --- |
| How the data-ready time reaches the Load cell task | The interrupt service routine sends the low 32 bits of `esp_timer_get_time()` as the value of the task notification that wakes the task. The task adds the upper bits. Nothing is shared in memory between the two | A notification can carry a value: with `eSetValueWithOverwrite` "The task's notification value is set to the value of ulValue" ([task.h](https://github.com/FreeRTOS/FreeRTOS-Kernel/blob/main/include/task.h), `xTaskNotify`). The interrupt was at most 2^32 µs, 71 minutes, before the task runs (my arithmetic) |
| Which core runs the data-ready interrupt | Core 1. The Load cell task attaches the interrupt itself, as its first action | An interrupt "will always be allocated on the core that runs this function" ([esp\_intr\_alloc.h](https://github.com/espressif/esp-idf/blob/release/v5.5/components/esp_hw_support/include/esp_intr_alloc.h)), and the first `attachInterrupt()` of a program installs the pin interrupt service (Arduino core, [esp32-hal-gpio.c](https://github.com/espressif/arduino-esp32/blob/master/cores/esp32/esp32-hal-gpio.c)). The task report prints the core the interrupt ran on |
| The order of a read | In the Devices library (`hx711_reader.h`), apart from the processor's own parts, so the laptop tests run it against the simulated chip: one sample per edge, a sample with no edge, a sample that became ready during the read, DOUT held high and held low, and 10 s of samples with every 50th read held up | Module structure and testing: "The Devices layer follows the same rule, so that each driver is tested on the host against a simulated chip before a board exists" |
| A sample whose edge was missed | When the task wakes with no notification and DOUT is low, it reads the sample at once and marks its time as late (step 5 of Reading the load cell amplifier). A sample that is ready again right after a read is bad only when no edge was reported for it: then it became ready during the read. The check is needed because an edge that arrives while the pin interrupt is off is not delivered later | Turning the pin interrupt back on first clears what the pin collected: `gpio_hal_intr_enable_on_core()` calls `gpio_ll_clear_intr_status()` before it enables ([gpio\_hal.c](https://github.com/espressif/esp-idf/blob/release/v5.5/components/hal/gpio_hal.c)) |
| Reads per pass | At most 2: a sample, and the one that became ready during its read. After a pass with a read the task waits one tick, 1 ms. That is when the encoder sample it pairs with arrives, and it limits the task to 2 reads a tick whatever the DOUT pin does | The Load cell task outranks the Procedure task on the same core, so a DOUT pin that carried noise could otherwise keep the state machine from running (my reasoning) |
| DOUT pin with no HX711 connected | The processor's pull-up is on, so the pin reads "not ready" and no samples arrive | Klipper and Rob Tillaart's HX711 library set the pull-up. bogde's library sets it on every chip but Espressif's, for a fault it describes on the ESP8266 ([sensor drivers note](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/sensors.md), HX711, "What the tasks must do"; on-target check 7 there) |
| Encoder task period | `xTaskDelayUntil()` with a period of one tick. After a read that overran the period, such as one that waited for the 50 ms I²C timeout, the period starts again from now, so the missed reads do not follow in one burst | `xTaskDelayUntil()` returns "pdTRUE if the task way delayed and pdFALSE otherwise" (task.h; the spelling is the header's) |
| Samples to the state machine | A FreeRTOS queue of 80 samples, one second. The Load cell task never waits on it: a sample that finds it full is counted and left out of the live stream. It is in the sample ring by then, and the host gets it with `resend` | The event queue of the active-object rule above. The length is judgment ([firmware README](https://github.com/stuthedew/safeCracker/blob/main/firmware/README.md), "Values that are judgment, not sourced") |
| What wakes the Procedure task | Its task notification: a call from the Communication task, a sample in the queue, or a fault's own bit, as in Fault reaction, step 4. It waits at most one tick, so the state machine still runs every 1 ms with nothing to do | FreeRTOS kernel book, chapter 10, as cited in Fault reaction |
| Sampler data shared by the tasks | A spinlock critical section around the newest encoder samples and the time of each task's newest sample | The rule in the table above. The two times are 64 bits wide and the processor stores them in two steps, so an unguarded read could see half of each (my reasoning) |
| Sample ring write lock | A FreeRTOS mutex. The Load cell task writes samples and the Procedure task writes lines | [Sample log note](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/sample-log.md), "What the tasks must do": an append holds the lock for a whole SPI transfer, and a mutex has priority inheritance |
| Which ring | The FRAM chip's when the chip answers and its ring opens. Otherwise the same ring in the Nano ESP32's PSRAM, at the size of the board's FRAM chip: 5,038 slots, 63 s of samples, with the fault window beside it as on the chip (The fault window as built). The start-up log names the choice and `hello` reports it | SampleLog row in Firmware parts. The Nano ESP32's module "includes 8 MB of embedded PSRAM" ([Arduino Nano ESP32 datasheet](https://docs.arduino.cc/resources/datasheets/ABX00083-datasheet.pdf), section 6.4), and its build has `-DBOARD_HAS_PSRAM` (Arduino core, `boards.txt`, `nano_nora`). 5,038 = (262,144 − 100,848 − 64) ÷ 32, rounded down, and 5,038 ÷ 80 = 63 s (my arithmetic) |
| AS5600 power-up time | The firmware waits until its own timer reads 10 ms before it starts the I²C bus | "Power-up time ... 10 ms" (AS5600 datasheet, p. 7; [driver review](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/driver-review.md), AS5600, item 1). The timer starts after the 3.3 V supply is up, so the wait is on the long side |
| The check "all its tasks run" | The Procedure, Encoder and Load cell tasks have each made one pass | Firmware update, step 6 |

### Motor driver in the tasks as built (28 Nov)

The TMC2209 driver module and FastAccelStepper are in the firmware in place of the stand-in. None of this has run on a board; the [firmware README](https://github.com/stuthedew/safeCracker/blob/main/firmware/README.md) lists the on-target checks.

| Detail | Choice | Source |
| --- | --- | --- |
| Which task calls the driver | The Procedure task makes every call that uses the driver's UART or the analog input: configure, status, enable, the moves and the Stop button reading. The Encoder task reads the pulse counter. The Encoder and Load cell tasks run the fault reaction | [Motor driver note](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/motor-driver.md), "What the tasks must do" |
| The forced stop is called from tasks only | Step 1 of the fault reaction runs in the task that found the fault, never in an interrupt service routine. On this Arduino core the library's forced stop ends with a FreeRTOS queue call that is made for tasks | FastAccelStepper 2.0.1 stops the pulses with the processor's `rmt_disable()` ([StepperISR\_rmt\_v2.cpp](https://github.com/gin66/FastAccelStepper/blob/master/src/pd_esp32/StepperISR_rmt_v2.cpp), `forceStop_rmt`). ESP-IDF's `rmt_tx_disable()` stops the transmitter with `rmt_ll_tx_stop()` inside a critical section, then returns the interrupted transfer with `xQueueSend()` ([rmt\_tx.c](https://github.com/espressif/esp-idf/blob/release/v5.5/components/esp_driver_rmt/src/rmt_tx.c)). The ESP32-S3 has the asynchronous stop: `SOC_RMT_SUPPORT_ASYNC_STOP 1` (`soc_caps.h` of the installed core) |
| A move command that a fault reaction interrupts | A sensor task can run the fault reaction while the Procedure task is inside a move command, which then starts after the forced stop. The driver is disabled by then, so the motor does not turn. Step pulses can leave the pin until the Procedure task's own fault reaction, on its next pass, at most 1 ms later. The latch refuses every command after that | Fault reaction, steps 3 and 5. Only FastAccelStepper's own task fills the step queue (`FastAccelStepperEngine.cpp`, `manageSteppers`), and it outranks both sensor tasks on the same core, so a forced stop never interrupts a transfer to the pulse peripheral (my reasoning) |
| A step pulse generator that did not start | The robot reports the fault `step_generator` when it starts, and again at Start, because the driver refuses every enable | [Motor driver note](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/motor-driver.md), "What the tasks must do", item 1 |
| Motor supply reading | The analog input is set to the 0 to 1,600 mV range for all pins, and one reading is taken at initialization, where the converter and its calibration are created | Arduino core 3.3.13 changes one pin's range only after that pin's first read, and converts to millivolts with the range set for all pins ([esp32-hal-adc.c](https://github.com/espressif/arduino-esp32/blob/3.3.13/cores/esp32/esp32-hal-adc.c)). "Do not use dynamic memory allocation after initialization" (Power of Ten, rule 3) |
| With the 12 V supply off | The robot reports `stop_button` and stays in Aborted: a motor supply that is off reads as a pressed Stop button. It still answers the host and takes settings and updates | Hardware Stop button |
| Reading the driver's registers from the laptop | The host command `driver_reg` reads one register and the robot answers with its 32 bits. Only the 15 registers the datasheet marks as readable are read, in every state. There is no command that writes a register: the settings write them within their limits | Klipper's [`DUMP_TMC`](https://www.klipper3d.org/G-Codes.html#dump_tmc) reads one register or all, from the same list of 15. RepRapFirmware's [`M569.2`](https://docs.duet3d.com/User_manual/Reference/Gcodes#m5692-read-or-write-stepper-driver-register) names the register by number and warns that writing "may result in damage to the stepper drivers, for example from excessive motor current". Marlin's [`M122`](https://marlinfw.org/docs/gcode/M122.html) reports "raw register data". [Motor driver note](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/motor-driver.md), "On-target checks" |
| Checking the driver's DIAG wire from the laptop | Two host commands for on-target check 10 of the motor driver. `diag_test` switches the driver's stall output test on or off: with it on, the driver reports a stall on every full step while the motor turns in StealthChop, so its DIAG output goes high in a slow jog. `diag` reports the level of pin A2. The answer to both is the event `diag` with `test`, `high` and `seen`; `seen` keeps a high level from any 1 ms pass since the test was switched on, so the laptop can ask after the jog. The switch is accepted only in Execute in Manual mode with no move, save, Manual cycle or skipped-step test under way, the same busy rule as every other Manual command, and refused with SpreadCycle chosen. The configuration written before every enable switches the test off, so it cannot reach a run. The firmware still does not use DIAG as a fault input (motor driver note, "DIAG on A2") | Other firmwares give the two halves as two commands. Klipper's `SET_TMC_FIELD` changes a driver field and "is intended for low-level diagnostics and debugging only because changing the fields during run-time can lead to undesired and potentially dangerous behavior"; its `QUERY_ENDSTOPS` reports a pin's state and "is typically used to verify that an endstop is working correctly" ([Klipper G-Codes](https://www.klipper3d.org/G-Codes.html)). Marlin's `M119` reports pin states, "useful for setup and troubleshooting", and warns that "Trinamic's Sensorless Homing only sends a short pulse" ([Marlin M119](https://marlinfw.org/docs/gcode/M119.html)), which is why `seen` exists. Unlike `SET_TMC_FIELD`, the switch writes two fixed values and no other, in keeping with `driver_reg`, which only reads. No real downside was found: the two registers are 0 in every run |

### Storage task as built (29 Nov)

The Storage task is in the firmware, with its first job: the list of stored runs for the laptop. The robot also reads its checkpoint when it starts and reports what it found. Saving a run is built since (Saving a run as built, below); resume and the laptop's copy commands follow as further jobs of the same task ([run storage note](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/run-storage.md), "What the state machine must call"). None of this has run on a board.

| Detail | Choice | Source |
| --- | --- | --- |
| Who works on the flash file system | Once the tasks run, only the Storage task. The state machine asks it for one job, goes on with its passes, and picks the result up on a later pass. The state machine must make a pass at least every 10 ms, and this way it does not depend on how long a flash job takes (none has been timed on a board yet) | This is a gatekeeper task: "A gatekeeper task is a task that has sole ownership of a resource. Only the gatekeeper task is allowed to access the resource directly" ([FreeRTOS kernel book, 8.4](https://github.com/FreeRTOS/FreeRTOS-Kernel-Book/blob/main/ch08.md)). ArduPilot writes its log from a thread of its own: `thread_create(..., "log_io", HAL_LOGGING_STACK_SIZE, AP_HAL::Scheduler::PRIORITY_IO, 1)` ([AP\_Logger.cpp](https://github.com/ArduPilot/ardupilot/blob/master/libraries/AP_Logger/AP_Logger.cpp), `start_io_thread`) |
| How a job changes hands | One job at a time. A job is asked for, running or done, and its data belongs to one task in each of these: the state machine's task writes it before it asks and reads it after the job is done, and the Storage task touches it only in between. The request wakes the Storage task with a direct-to-task notification | The notification is the rule in Tasks, Rules. The hand-over of the data is my reasoning: each value has one writer at a time, so it needs no lock |
| Core, priority, stack | Core 0, priority 3, as in the Tasks table. The stack is 8,192 bytes, as for the other four tasks, until the on-target check has recorded what it uses | Tasks |
| The answer to `runs` | One line per run file (`run`: number, bytes, copied or not), then a closing line (`runs`: how many lines came, whether flash holds more runs than the list's 128, the free room, and whether the directory could be read). The lines go out in portions, as a resend does, so a long list cannot fill the queue | MAVLink lists logs with one message per log: LOG\_ENTRY is the "Reply to LOG\_REQUEST\_LIST" and carries the "Total number of logs" ([common.xml](https://github.com/mavlink/mavlink/blob/master/message_definitions/v1.0/common.xml), messages 117 and 118). ArduPilot sends one entry per pass, and none when the link has no room: `if (!HAVE_PAYLOAD_SPACE(_log_sending_link->get_chan(), LOG_ENTRY))` ([AP\_Logger\_MAVLinkLogTransfer.cpp](https://github.com/ArduPilot/ardupilot/blob/master/libraries/AP_Logger/AP_Logger_MAVLinkLogTransfer.cpp)). PX4 does the same while `get_free_tx_buf()` is above one packet ([mavlink\_log\_handler.cpp](https://github.com/PX4/PX4-Autopilot/blob/main/src/modules/mavlink/mavlink_log_handler.cpp)). Marlin, whose protocol is lines of text like this one, frames its file list with a first and a last line: "Begin file list" and "End file list" ([M20](https://marlinfw.org/docs/gcode/M020.html)) |
| Where the sources differ | MAVLink puts the count in every entry; Marlin ends the list with a line. The closing line is used here, because it can also carry the free room and a failed read. Marlin sends "no other output between" its two lines; here live samples can arrive between the lines of a list, and every line names its kind (`run`, `runs`, `d`) | Same sources. The choice between them is mine |
| When a list is taken | In Idle, Stopped, Aborted and Complete, with the driver disabled, because a flash read suspends the sensor tasks (No flash access while the motor turns). Start is refused with `busy` until the job has ended, so the driver is never enabled during the read. Since 29 Nov the list is also taken in Held with the motor at a stand, as a run's file is read there (Copying a run as built): a dashboard opened during a `flash_full` hold needs the list to know which run to copy. The Sampler is told of the read, so the samples taken during it carry the gap flag, and an Unhold waits for it | Held: asked for by the dashboard thread, 29 Nov, after `runs` got `wrong_state` in a `flash_full` hold. ArduPilot sends its log list and log data only while disarmed: `if (hal.util->get_soft_armed()) { // might be flying return; }` (AP\_Logger\_MAVLinkLogTransfer.cpp, `handle_log_send`). MAVLink's own text warns that a list request "may stop on-board logging" on some systems (common.xml, message 117) |
| A second request | Refused with `busy` while a list is in course. A `hello` ends a list, as it ends a resend | ArduPilot answers "Log download in progress" (AP\_Logger\_MAVLinkLogTransfer.cpp, `handle_log_request_list`) |
| A partition with no file system, as on a new board | The robot formats it at that start, before the tasks exist, and says so: `"fs_state":"formatted"` in `storage`, and a line in the start-up log. A new board needs no action | littlefs's own example: "reformat if we can't mount the filesystem / this should only happen on the first boot" ([README](https://github.com/littlefs-project/littlefs/blob/master/README.md)). Zephyr formats unless told not to: `LOG_WRN("can't mount (LFS %d); formatting", ret)`, with `FS_MOUNT_FLAG_NO_FORMAT` as the "Flag prevents formatting device if requested file system not found" ([littlefs\_fs.c](https://github.com/zephyrproject-rtos/zephyr/blob/main/subsys/fs/littlefs_fs.c), [fs.h](https://github.com/zephyrproject-rtos/zephyr/blob/main/include/zephyr/fs/fs.h)). PX4 formats a memory card that does not mount, logs "INFO [init] formatting /dev/mmcsd0" and plays a start-up tune for it ([rcS](https://github.com/PX4/PX4-Autopilot/blob/main/ROMFS/px4fmu_common/init.d/rcS)). ArduPilot, on its littlefs log flash: "maybe not formatted? try formatting it", with the notice "Formatting flash" ([AP\_Filesystem\_FlashMemory\_LittleFS.cpp](https://github.com/ArduPilot/ardupilot/blob/master/libraries/AP_Filesystem/AP_Filesystem_FlashMemory_LittleFS.cpp)) |
| A file system that is there and does not mount | The robot leaves it as it is and reports `"fs_state":"damaged"`. Runs are not stored, and `runs` is refused with `no_storage`, until the host sends `storage_format` | NuttX formats by itself only with the mount option "autoformat - format if mount fails", and then only when littlefs reports no valid file system (`LFS_ERR_CORRUPT`), not one it cannot use: `if (ret != -EFAULT \|\| !autoformat)` ([lfs\_vfs.c](https://github.com/apache/nuttx/blob/master/fs/littlefs/lfs_vfs.c)). The Arduino library formats only when asked: `bool begin(bool formatOnFail = false, ...)` ([LittleFS.h](https://github.com/espressif/arduino-esp32/blob/master/libraries/LittleFS/src/LittleFS.h)) |
| How the two cases are told apart | The firmware reads 8 bytes at offset 8 of the partition's blocks 0 and 1. The text `littlefs` in either means a file system was written there once | "the magic string "littlefs" will always reside at offset=8 in a valid littlefs superblock", and the superblock is kept in "metadata pairs rooted on the blocks 0 and 1" ([SPEC.md](https://github.com/littlefs-project/littlefs/blob/master/SPEC.md)). The check is mine: the Arduino library's `begin()` reports only that the mount failed. littlefs itself reports `LFS_ERR_CORRUPT` ("Corrupted dir pair") when neither block holds a valid entry, and `LFS_ERR_INVAL` for a file system of another version or size ([lfs.c](https://github.com/littlefs-project/littlefs/blob/master/lfs.c), `lfs_mount_`, `lfs_dir_fetchmatch`) |
| Where the sources differ | Zephyr, PX4, ArduPilot and littlefs's example format after any failed mount. NuttX and the Arduino library format only when asked. The robot formats by itself in the one case all of them cover, a partition that never held a file system, and asks first where a format could delete stored runs. The price is one confirmed action on the dashboard after a file system has gone bad; a silent format there would also hide a failing flash chip | Same sources. The weighing is mine |
| The format command | `storage_format`, on the host's word only. It runs as a job of the Storage task, at standstill like the list, and a `storage` event follows when it has ended. It is also accepted when the file system did not mount. Start and `restart` are refused with `busy` until it has ended | MAVLink has the command: "Format a storage medium. Once format is complete, a STORAGE\_INFORMATION message is sent" ([common.xml](https://github.com/mavlink/mavlink/blob/master/message_definitions/v1.0/common.xml), command 526). ArduPilot runs its format from the I/O thread and reports "Format flash: OK" (AP\_Filesystem\_FlashMemory\_LittleFS.cpp, `format_handler`) |
| What a format does | The Arduino library's `format()` calls esp\_littlefs, which calls littlefs's `lfs_format` and does not erase the partition first. How long it takes on the board is not known yet; on-target check 10 records it | [LittleFS.cpp](https://github.com/espressif/arduino-esp32/blob/master/libraries/LittleFS/src/LittleFS.cpp), [esp\_littlefs.c](https://github.com/joltwallet/esp_littlefs/blob/master/src/esp_littlefs.c) (`format_from_efs`) |
| Where the run store's memory is | The run store and the checkpoint copies (about 28 kB) and the stage buffer (256 kB) are built once at start-up in the board's 8 MB PSRAM. Flash can be written from there: `esp_flash_write()` first copies data that is not in internal memory, "when the cache is disabled, only the DRAM can be read, check whether we need to copy the data first" ([esp\_flash\_api.c](https://github.com/espressif/esp-idf/blob/v5.5/components/spi_flash/esp_flash_api.c)) | Measured on this build with the compiler's `size` tool. The linker gives fixed variables one segment of 341,760 bytes (`dram0_0_seg` in the core's `memory.ld`, version 3.3.13). Code that must run from RAM takes 71,680 of them, which leaves 270,080. With the run store in PSRAM the firmware uses 221,861 (82%); with it in fixed memory it used 29,800 more (93%). The Arduino build prints its percentage against 327,680 (`nano_nora.upload.maximum_data_size` in [boards.txt](https://github.com/espressif/arduino-esp32/blob/master/boards.txt)), which is not the linker's limit |
| A new firmware image | Its confirmation now also needs the Storage task to have started (Firmware update, step 6) | Firmware update |

### Stored lines as built (29 Nov)

The robot now keeps what it was told and what it did in the sample ring, in order with the samples, as What is saved besides samples decided. With the run saved to flash (Saving a run as built, below) the lines go into the run's file with the samples. None of this has run on a board.

| Detail | Choice | Source |
| --- | --- | --- |
| Lines the robot sends | Every `evt`, `done` and `ack` line is stored as sent, with the robot's time: state and mode changes, holds, faults, reading results, acknowledgements | What is saved besides samples, "Store every event the firmware sends, in order with the samples" |
| Lines the robot receives | Every command, with the link it came from, and every `hello`. A command that could not be understood is stored with its `bad_command` refusal. A line that is no command is counted, not stored | Same section: "Commands from the host, accepted or refused". ArduPilot logs CMD; F Prime has COMMAND events "tracing the execution of commands" |
| Lines left out | Samples (`d`): they are stored as samples. Heartbeats (`ping`, `pong`). The status lines that answer a `hello`, and the list that answers `runs`: nothing happened on the robot, and the `hello` or the command that asked is stored | My reasoning. The sources store what the machine did and was told, and none was found that stores its answers to status queries |
| The boot record | The first stored line after every restart, event `boot`: the count of starts, the reset reason, the place of a failed assertion, the firmware version, the ring in use and the slots it still holds unsaved. The event `ring`, the `storage` event and the first state follow it | What is saved besides samples, "A boot record as the first event after every restart, with a boot count kept in settings memory". 49 CFR 563 defines the count: "the number (count) of power cycles applied to the recording device". Memfault records "reboot reasons" |
| What the ring's opening found | The stored event `ring`, the line after `boot`: the ring in use, its size in slots, the slots it held, and whether it was emptied (`formatted`), its saved mark was unreadable (`mark_lost`), an incomplete record was cleared (`torn`, with the count `cleared`) or the mark named records that are not there (`mark_ahead`). A ring in RAM is emptied at every start, so `formatted` is true there every time. The line is sent at every start, also when nothing was found, so that a reader of the run need not tell a clean opening from a firmware without the line. It is a line of its own because the boot line has no room: at their longest the boot line is 192 characters and these fields 129, against the limit of 256 (calculated from the lines in `Reporter.EveryMessageIsValidAndFits`). Not in the line: a FRAM chip whose ring has another layout is left as it is and the ring in RAM is used; the line then describes the ring in RAM | The sample log note asks for it ("Put the `RecoveryReport` flags in the boot record", `docs/firmware/sample-log.md`, "What the tasks must do"). Databases log a recovery as its own entry: SQLite, "SQLITE_NOTICE messages are logged whenever a database has to be recovered because the previous writer crashed without completing its transaction" ([SQLite error log](https://www.sqlite.org/errlog.html)). SQLite logs only when it recovers; this line is sent at every start, as the `storage` event already reports run storage as found at every start, with `ck` `valid` when nothing is wrong. No outside source was found for sending it when nothing was found |
| Where the count is kept | Key `boot_n` in the settings store, written once at each start, before a task exists. It is not a setting: no command reads or writes it | The flash rule (No flash access while the motor turns) |
| A line the ring does not take | It still goes to the host. The firmware counts it (`Machine::linesNotStored()`), and the health record carries the count as `lines_ns` (The health record as built). The ring refuses a line when it is full of unsaved records | PX4 counts "dropouts # number of failed buffer writes due to buffer overflow" ([LoggerStatus.msg](https://github.com/PX4/PX4-Autopilot/blob/main/msg/LoggerStatus.msg)) |
| The Wi-Fi passphrase | No stored line can hold it: no protocol command carries it, because Improv has its own packets on the USB port | F19 |
| Time a stored line takes | Calculated, not measured: about 73 µs of SPI transfer for each ring slot, so about 0.4 ms for a line of 100 bytes (5 slots) and about 0.9 ms for the longest line (256 bytes, 12 slots). The line is written inside the state machine's pass, under the ring's write lock, so the Load cell task can wait that long to store a sample; the sample's time stamp is taken before. On-target check 11 in the firmware README measures it | [Sample log note](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/sample-log.md), "Write lock": "an append holds it for about 73 µs of SPI transfer, and a line up to 12 times that". Slots per line: Where the events go |

### Saving a run as built (29 Nov)

Every Start now makes a run file in the robot's flash, and the robot saves the sample ring to it at each save point. Resume is in Resume as built, and the laptop's copy in Copying a run as built. None of this has run on a board.

| Detail | Choice | Source |
| --- | --- | --- |
| Start when run storage cannot be used | Start is refused: with `no_storage` when the flash file system is not usable, with `flash_full` when a whole run (2.0 MB and the 24 KB margin) does not fit after every copied run is deleted. The robot setting `run_store` at 0 switches run storage off: Start is then accepted and nothing is stored on the robot | ArduPilot refuses to arm: `check_failed(Check::LOGGING, report, "Logging failed")` and `"No SD card"`, and its check can be skipped by a parameter whose text says "For most users it is recommended to leave this at the default of 0 (no checks skipped)" ([AP\_Arming.cpp](https://github.com/ArduPilot/ardupilot/blob/master/libraries/AP_Arming/AP_Arming.cpp), `logging_checks` and `SKIPCHK`, bit "10:Logging Available"). PX4 refuses to arm with "Missing FMU SD Card" unless the board is built without a card ([sdcardCheck.cpp](https://github.com/PX4/PX4-Autopilot/blob/main/src/modules/commander/HealthAndArmingChecks/checks/sdcardCheck.cpp)). The two agree. The room figure is the run storage note's ("A 150-position run takes about 2.0 MB") |
| What you give up either way | With `run_store` at 1 a robot whose flash has gone bad, or is full of runs the laptop never copied, does not start until you format it or set `run_store` to 0. With 0, a run's data exists only on the laptop: a laptop or link failure during the run loses it | My reasoning from the two rows above |
| One file per Start | Every Start makes a new file, in Manual mode too. A Manual session's checkpoint says the run has ended, because there is nothing to resume | PX4: "By default, logging is automatically started when arming, and stopped when disarming. A new log file is created for each arming session on the SD card" ([PX4, Logging](https://docs.px4.io/main/en/dev_log/logging.html)) |
| When the file is made | In Starting, before the driver is enabled, as one job of the Storage task: it ends the run before this one in the checkpoint, makes room, takes the next run number, writes the file with its header, and saves once. Everything the ring held before Start goes into the file, the boot record included. The event `run_file` reports it. A file that cannot be made is the fault `run_store`, with the driver never enabled | States table, Starting: "Opens the run log with the driver still disabled". The fault follows the other checks of Starting (tare, noise), which end in a fault too |
| The header | Text lines `key=value`: firmware version, protocol version, boot count, unit mode, the laptop's time, the robot's time, angle sensor and counts per turn, load cell, sample log, steps per turn, dial position, every setting by name, run number | What is saved besides samples: "A run header with every setting at Start", and identity "In the run header" |
| The laptop's clock | `start` may carry `time`, a date and time as RFC 3339 writes them. The robot checks its shape and stores it as text. The robot has no clock that survives power-off, so this is the file's only wall-clock time | RFC 3339, 5.6: `date-time = full-date "T" full-time`; 5.8: "1985-04-12T23:20:50.52Z" ([RFC 3339](https://www.rfc-editor.org/rfc/rfc3339.txt)). What is saved besides samples: "The host sends its clock time with Start, and the run header stores it beside the robot's own time". PX4 also uses the time only when it has one: it "stores logs in directories named with one of two formats, depending on whether the system has valid time" ([PX4, Logging](https://docs.px4.io/main/en/dev_log/logging.html)) |
| Save points | After each finished position or trial combination; in Holding; in Stopping; in Completing, which also finishes the file; after a fault, once the motor stands. A finished position is found by a change in the procedure's block of the checkpoint | Data logging, item 3, and Checkpoints and resume: "The firmware saves a checkpoint after each position, while the motor is stopped". The block holds "the phase and the place in it, everything the phases have found, the positions Defer has left out, the hold being asked for, and the run's list of trial combinations" (`procedure.h`, `save()`), so it changes when one of these does |
| The 75% rule | When three quarters of the ring are unsaved and the motor stands between two moves, the robot saves and the next move waits. The state stays Execute, or Held. This departs from item 5 of Data logging, which holds: an Unhold makes the procedure locate the contact point again or dial a trial combination again, and a save needs neither. `log_save` is therefore never a hold cause | The departure is mine: tell me if you want the Hold state shown for these saves. PackML leaves the choice open: "The decision to hold may be made automatically by the unit/machine itself or by an operator" (6.3.8, quoted in Commands) |
| A move longer than the ring | Flash is not written while the motor turns. Once three quarters of the ring are unsaved during a move, the Storage task copies the ring's records into the run store's 256 kB buffer in PSRAM and the ring takes new ones. The save after the move writes them. A jog held for a minute, or a Final turn watched over a whole turn (100 s at 1 number/s), would otherwise fill the ring and end in the fault `sample_log` | A log that cannot be written out is given more room. PX4: "It causes a dropout if the write buffer fills up during this time" and "Increasing the log buffer helps" ([PX4, Logging](https://docs.px4.io/main/en/dev_log/logging.html), "Dropouts"). SQLite, while a checkpoint cannot complete: "the WAL file will grow without bound" ([SQLite, write-ahead logging](https://www.sqlite.org/wal.html)). The flash rule is No flash access while the motor turns |
| What that costs | Records in the PSRAM buffer are lost by a power cut until the next save; the file then names the gap. The buffer holds about 4 minutes of jogging at 8 repeats a second, or about 20 minutes of a move without commands (calculated: 262,144 bytes at about 1,100 and 190 bytes a second). Past that the ring fills and the move ends in the fault `sample_log` | PX4's buffer is RAM too. SQLite's log is on disk and survives a power cut: the two analogs differ here, and FRAM cannot be made larger on this board |
| A save that fails | In a run: the robot holds with `why` `flash_full` or `save_failed`, and Unhold tries the save again. In Manual mode, which has no Hold: the session goes on and is not stored from there. In Stopping or after a fault: the ring keeps the records, `restart` and a firmware update are refused (`log_unsaved`), and the next Start puts the records into its file | [Run storage note](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/run-storage.md), item 8: "A save that returns `Status::Full`: hold with `why` = `flash_full`". The rest is my reasoning and has no source |
| Samples during a save | A save made with the driver enabled stops the sensor tasks for the time of each flash write. The Sampler's checks pause for the save, and the first sample after it carries the gap flag | No flash access while the motor turns, item 4 |
| Storing while Held | No sample is stored in Held since Storing samples where they are used. Commands and events are, and the 75% rule goes on saving them. Before, a hold stored about 0.7 MB an hour (calculated: 80 samples a second at 2.4 bytes) | Storing samples where they are used |
| Until the copy commands exist (they do since Copying a run as built) | Nothing marks a run as copied, so the robot has no run it may delete. Once flash is full, Start is refused with `flash_full` until `storage_format` has run or `run_store` is 0. At 2.0 MB a run the 9.8 MB partition holds about four | Full flash in the run storage note: Stuart, 28 Nov, "Delete copied runs"; "The robot deletes only runs the laptop has copied, oldest first" |
| Fixed memory | The step adds 6,576 bytes: 228,469 of 270,080 bytes (85%) | Build output of `firmware/tools/build.sh`, 29 Nov; the limit is in Storage task as built |

### Resume as built (29 Nov)

A run that was stopped, met a fault or lost power can now go on from its last save, or be ended. The laptop's copy is in Copying a run as built. None of this has run on a board.

A run in Production mode stays "in progress" in the checkpoint until it completes, End run ends it, or a new run starts. Stopped then offers Resume and End run, as the Commands table says.

| Detail | Choice | Source |
| --- | --- | --- |
| Resume is a command of its own | `run_resume`, accepted in Stopped in Production mode. The robot issues Reset and then Start itself and runs the resume checks between them | Commands: "Resume, after a stop or a fault: Reset, then Start". Marlin: "Connect a host and send M1000 to resume or M1000 C to cancel" ([Power-Loss Recovery](https://marlinfw.org/docs/features/power_loss_recovery.html)). RepRapFirmware: "M916: Resume print after power failure" ([Duet G-code reference](https://docs.duet3d.com/User_manual/Reference/Gcodes)) |
| End run | The host's `reset` in Production mode. The ring's records go into the run's file, the checkpoint says the run has ended, and the robot goes to Idle. In Manual mode Reset leaves the run in progress | Commands: "End run: Reset" in Stopped or Complete, "Resetting, then Idle" |
| Power-on with a run in progress | The robot stays in Stopped and issues no Reset. It first saves what the ring still held into the run's file (event `save`) | Initial state: "Stopped, with Resume and End run offered". SQLite recovers its log the same way: "If the last connection to a database crashed, then the first new connection to open the database will start a recovery process" ([SQLite, write-ahead logging](https://www.sqlite.org/wal.html)) |
| The checks | In Resetting, after the self-test: the 11 checks of the run storage note, as one job of the Storage task. The first one that fails is named in the event `run_resume`, and PackML's Stop takes the robot back to Stopped with the run still in progress | [Run storage note](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/run-storage.md), "Resume". Checkpoints and resume: "Before it resumes, the firmware repeats the self-test and compares the dial angle with the checkpoint" |
| What goes back | The run settings and the procedure, as the checkpoint holds them. The run goes on with the first position or trial combination that was not finished, from its first move, into the same file | Checkpoints and resume: "a run resumes at the first unfinished position" |
| The dial position | Set since this start-up (a Stop with no power cut, or Set zero again): that position is used. After a stall or a hard stop there is none until Set zero, and the resume is refused with `dial_position_lost` (Dial position after a stall or a hard stop). Otherwise the checkpoint's position is used, and the resume is refused with `dial_moved` when the angle sensor's reading differs from the one at the last save by more than `resume_tol_mdeg` | Stuart, 28 Nov: "Set zero, then resume". The AS5600 "measures the absolute angle of a diametric magnetized on-axis magnet" ([datasheet](https://look.ams-osram.com/m/7059eac7531a86fd/original/AS5600-DS000365.pdf)); "An absolute encoder maintains position information when power is removed from the encoder" ([Wikipedia, Rotary encoder](https://en.wikipedia.org/wiki/Rotary_encoder)) |
| Open question on that row | Asked on 29 Nov, not answered yet: should a resume use the angle sensor's reading to correct the dial position by the measured move, in place of the refusal? The code keeps the refusal until Stuart answers | This thread, 29 Nov |
| Angle from the step count | With `angle_src` 1 the angle starts at 0 at every start-up, so there is nothing to compare. `run_resume` is refused with `dial_position_not_set` until the dial position is set | Dial angle from the step count |
| Setting the dial position before a resume | A Manual session: mode change, Reset, Start, jog, Set zero, Stop, mode change back. It leaves the run in progress and makes no run file of its own | RepRapFirmware asks for the same before M916: "You should put commands in this file to home the printer as best as you can without disturbing the print on the bed" (Duet G-code reference, M916) |
| Automatic resume | The run setting `auto_resume`, read from the checkpoint. At 1 the robot resumes by itself after a power-on or a software restart, never after a watchdog reset, a panic or a brownout | Initial state: "the one case where motion starts without a command (F10)". Marlin asks first: "At the next power-up it finds that file and asks whether you want to resume" (Power-Loss Recovery) |
| A sample ring in RAM | The ring is empty after a power cut. It now gets a new id at each start-up, so its records are never taken for ones the file holds. The records after the last save are lost and `run_resume` reports `gap` true. The loss is reported once, by the resume that goes on from it: a later resume of the same run answers for the saves since then (corrected in the copy step, after the dashboard's browser test showed `gap` true on every later resume). Before this fix a blank ring had the same id every time, and a resumed run on a robot without the FRAM chip would have dropped records | Found by the test `RunResume.ARingLostInThePowerCutLeavesAGapAndTheRunGoesOn` |
| A lost ring and a second restart before the resume | The checkpoint holds a "ring lost" flag. The save at a restart, which puts the new ring's id into the checkpoint, sets it; the run's first save after the resume clears it. Before, only the robot's working memory held the fact, so a second restart before the resume answered `gap` false when the ring was kept that time (a ring in FRAM that had been formatted). The checkpoint grew by one byte to 2,274 bytes; its format version stays 1 because no board has stored one | ext4 keeps what it found in its stored record: the superblock's state holds "Errors detected" ([ext4 super block](https://docs.kernel.org/filesystems/ext4/super.html)), and "a file system error will cause e2fsck(8) to check the file system on the next boot" ([tune2fs(8)](https://man7.org/linux/man-pages/man8/tune2fs.8.html), option -e). Test `RunResume.ARingLostIsStillReportedAfterAnotherRestart` |
| Fixed memory | The step adds 344 bytes: 228,813 of 270,080 bytes (85%) | Build output of `firmware/tools/build.sh`, 29 Nov; the limit is in Storage task as built |

### Copying a run as built (29 Nov)

The laptop can now copy a run's file from the robot and confirm the copy. The robot deletes a run only after that, and only when a later run needs the room. None of this has run on a board, and the copy rate is not measured yet.

| Detail | Choice | Source |
| --- | --- | --- |
| Asking for the bytes | `run_read` with the run's number, the first byte (`at`) and how many (`len`). The answer is a row of `run_data` lines and a closing `run_read` event | MAVLink's log download: LOG_REQUEST_DATA, "Request a chunk of a log", with "Offset into the log" and "Number of bytes", answered by LOG_DATA messages ([common.xml](https://github.com/mavlink/mavlink/blob/master/message_definitions/v1.0/common.xml), messages 119 and 120) |
| Bytes as text | Base 64 with padding, in a JSON string | [RFC 4648](https://www.rfc-editor.org/rfc/rfc4648.txt), section 4. Protocol Buffers' JSON form does the same: "JSON value will be the data encoded as a string using standard base64 encoding with paddings" ([ProtoJSON](https://protobuf.dev/programming-guides/json/)) |
| Bytes in a line | 144, the most that fits a line of 256 characters in whole groups of three | MAVLink carries 90 bytes a message: `uint8_t[90]` (common.xml, LOG_DATA) |
| What that costs | A 2.0 MB run is about 13,900 lines and 3.5 MB on the link (calculated). A longer line limit or a second, binary channel would send less; the first makes every line buffer larger, the second puts two protocols on each link. The time of a copy is on-target check 14 | Firmware README, "Runs stored on the robot" |
| One read at a time | A second `run_read`, `runs`, `run_resume` and Start are refused with `busy` while a read is in course. A `hello` ends a read, and so does `run_read_stop` (Stopping a read, below) | ArduPilot answers a second request "Log download in progress" ([AP\_Logger\_MAVLinkLogTransfer.cpp](https://github.com/ArduPilot/ardupilot/blob/master/libraries/AP_Logger/AP_Logger_MAVLinkLogTransfer.cpp)) |
| Where a run is read | With the driver disabled (Idle, Stopped, Aborted, Complete), and in Held with the motor at a stand. In Held the Sampler is told of each flash read, as for a save. Since 7 Dec also at each stop for a save in a run (Copying during a run as built) | Consequence of the flash rule for downloads. ArduPilot: "Disarm for log download", and "if (hal.util->get\_soft\_armed()) { // might be flying return; }" (same file) |
| Sending | In portions: lines go out while the link has room beyond its reserve, for at most 1 ms a pass. The Storage task reads 8,064 bytes at a time into memory of the run store, which is in PSRAM | PX4 sends log data "while (\_mavlink.get\_free\_tx\_buf() > MAVLINK\_PACKET\_SIZE && bytes\_sent < max\_bytes\_to\_send)" ([mavlink\_log\_handler.cpp](https://github.com/PX4/PX4-Autopilot/blob/main/src/modules/mavlink/mavlink_log_handler.cpp)) |
| Confirming the copy | `run_copied` with the copy's size and CRC-32. The robot computes both from its file and renames the file only when they match (`copy_mismatch` otherwise) | [Run storage note](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/run-storage.md), "Full flash": Stuart, 28 Nov, "Delete copied runs" |
| The run in progress | Not marked (`run_open`): the robot still writes its file. Since 7 Dec it is read as far as its last save (Copying during a run as built) | Run storage note: "An open run is refused until `closeRun()`, because the robot may still write to it" |
| A Manual session's file | Finished at the session's Stop, so `save` then has `end` true and the laptop can copy it. Before this step it stayed open until the next Start | Nothing resumes a Manual session (Saving a run as built, "One file per Start"). PX4: logging is "stopped when disarming" ([PX4, Logging](https://docs.px4.io/main/en/dev_log/logging.html)) |
| A full-flash hold | Once the laptop has copied an older run in Held, the robot tries the save again, the save deletes the copied run, and the robot issues Unhold | Commands: "It issues Unhold by itself when the condition clears". Run storage note, item 8 |
| A hold in which the save has failed | It waits as long as it takes: no sample is stored in Held, so the ring does not fill. Before, the ring filled within 102 s and the hold ended in the fault `sample_log` with the motor's power cut (found by the dashboard thread on the simulator, 29 Nov) | Storing samples where they are used. Stuart, 29 Nov, on the decision card: "Stop storing samples, stay held" |
| The start count in `hello` | `hello` carries `boot_n`, the number of times the robot has started, so the dashboard can tell a restart from a reconnect when a ring in RAM has started its sample numbers again. The line limit is 256 characters and `hello` is the longest status line, so the robot leaves `boot_n` out where the line would pass the limit with it. A build from this repository always sends it, because the two sensor latency settings end at 999,999 µs (Pairing each load cell sample with a dial angle) | Asked for by the dashboard thread, 29 Nov. Leaving out the part a reader can do without: "the entire RRSet that will not fit in the response should be omitted, and the reply sent as is" ([RFC 2181, section 9](https://www.rfc-editor.org/rfc/rfc2181#section-9)). The stored boot record holds the same count. Test `Reporter.HelloLeavesTheStartCountOutWhereItWouldNotFit` |
| Stopping a read | `run_read_stop` ends the read in course. It is accepted in every state, and also when no read is in course. The read's closing `run_read` event follows with `ok` false and `why` `stopped`. Its `at` and `n` say how far the read went, and the bytes sent before it are good, so the next read can go on from there. A Start during a read is still refused with `busy`: the dashboard stops the read first | MAVLink has the same message: LOG\_REQUEST\_END, "Stop log transfer and resume normal logging" ([common.xml](https://github.com/mavlink/mavlink/blob/master/message_definitions/v1.0/common.xml), message 122). ArduPilot and PX4 handle it whether or not a transfer is in course and only set the transfer idle ([`end_log_transfer`](https://github.com/ArduPilot/ardupilot/blob/master/libraries/AP_Logger/AP_Logger_MAVLinkLogTransfer.cpp); [`handle_log_request_end`](https://github.com/PX4/PX4-Autopilot/blob/main/src/modules/mavlink/mavlink_log_handler.cpp)). Neither answers it. The closing event is this protocol's own rule: every read ends with one, except after a `hello`. One difference: ArduPilot handles no log message while the vehicle is armed ("Disarm for log download"). Here the command is taken in every state because it reads no flash |
| Fixed memory | The step adds 72 bytes: 228,885 of 270,080 bytes (85%). The 8,064-byte read buffer is part of the run store, which is in PSRAM | Build output of `firmware/tools/build.sh`, 29 Nov; the limit is in Storage task as built |

### Copying during a run as built (7 Dec)

The laptop now keeps its copy of the run in progress up to the robot's last save. This is the "download of older data during a run" in bursts at the end of each position (Consequence of the flash rule for downloads), which F8 and U10 ask for: a laptop that reconnects during a run gets what it missed. Not run on a board.

| Detail | Choice | Source or reason |
| --- | --- | --- |
| When flash is read in a run | At each stop for a save between two moves: the end of each position, and a save by the 75% rule. After the save, the next move also waits for one part of a read in course. No read makes a stop of its own | The flash rule: no flash access while the motor turns (No flash access while the motor turns). The save stop is the run's "idle moment" (Ring length) |
| What a part costs | One flash read of up to 64,512 bytes, about 0.86 s at the rate below. Sensor samples are missed during it and flagged, as during a save | esp_littlefs, "Reading 5 88KB files": 5,874,931 µs for 440,000 bytes with the default cache, about 75 kB/s, on an ESP32 at 160 MHz with flash at 80 MHz QIO ([esp_littlefs README](https://github.com/joltwallet/esp_littlefs), "Performance"). The robot's ESP32-S3 is not measured: on-target check 14 |
| Part size | 64,512 bytes (448 lines). It must exceed what the run adds between two saves, or a copy that is behind never catches up: 7.5 to 11.4 kB a position on the simulator's wheel pack with one reading a side (run of 7 Dec, 30 positions). The total flash time of a catch-up is the bytes missed over the read rate whatever the part size; the size only spreads it. 64,512 bytes keeps one stop's addition below the longest save, 1.0 s (Data logging, item 3) and catches up an hour away (about 1.4 MB at 0.4 kB/s of run) in about 26 positions | My arithmetic from the figures in this row. A part is also the unit of a read at rest, which took 8,064 bytes before |
| Lines of a part | Sent from memory during the moves that follow, within the link's reserve, as a resend's are. A part not yet sent at the next stop is not followed by another there | PX4 sends log data "while (\_mavlink.get\_free\_tx\_buf() > MAVLINK\_PACKET\_SIZE && bytes\_sent < max\_bytes\_to\_send)" (Copying a run as built, "Sending") |
| `run_read` in a run | Taken in every state. Where flash cannot be read, the read waits for the next place where it can; `run_read_stop` and `hello` end it as before. `runs` and `run_copied` stay where they were: they read the directory or the whole file | ArduPilot refuses log download while armed: "Disarm for log download" (AP\_Logger\_MAVLinkLogTransfer.cpp). On PX4's forum a download in flight was reported with a failsafe ("If I try to download the file during flight the flight status changes from in air to fail safe mode"), a maintainer replied that "pulling a log while in-air should be no problem", and no cause was found ([PX4 discussion, April 2026](https://discuss.px4.io/t/px4-enters-failsafe-if-a-new-flight-starts-while-mavsdk-log-download-is-still-running-from-an-onboard-computer/48797)). Here the motor never waits for the link, and the lines keep the link's reserve free for every other line |
| The run in progress | Read as far as its last save. Each save appends whole chunks and closes the file, and a read is a job of the same Storage task, so a read never meets a save half done. The read ends at the file's end; the host asks again after the next save. `run_copied` stays refused (`run_open`) | `RunStore::writeStaged`. MAVLink's LOG\_DATA answers one request with the bytes there are (common.xml, message 120) |
| The file's size | The `save` event carries `bytes`, the file's size after the save, so the laptop knows how far behind its copy is and can show a progress bar (U10) | U10: "downloads the sweeps it missed, with a progress bar" (dashboard document) |
| Dashboard | After each `save` of the run in progress it asks from the end of its part file; a save that came while its read waited is asked for at once after the read. After the run's last save the copy is whole, so the copy before the next Start only confirms it | Dashboard README, "The run in progress" |
| Tests | `RunCopy.ARunInProgressIsReadAtTheNextStopForASave`, `RunCopy.ACopyBehindTheRunCatchesUpAPartAStop`, `RunCopy.AReadThatWaitsForAStopCanBeStopped`; dashboard `test_each_save_of_the_run_in_progress_brings_the_copy_up_to_it` and the whole wheel-pack run on the simulator | |

### Storing samples where they are used (29 Nov)

Stuart, 29 Nov: "In general it shouldn't be storing samples when not actively manipulating lock", and "If we are using the samples for something we should be storing them. If we are in a hold state or whatever and aren't looking at them then we shouldn't". Until then every sample was stored in every state. Not run on a board.

| Item | As built | Source or reason |
| --- | --- | --- |
| The rule | A sample is stored, in the ring and then in the run's file, when it is taken in a state in which the robot acts: Clearing, Resetting, Starting, Execute, Holding, Unholding, Stopping, Completing, Aborting. It is not stored in a state that waits for a command with the dial at a stand: Stopped, Idle, Held, Complete, Aborted. A sample taken while the motor still turns is stored in any state | PackML sorts its states this way: "Generally, there are two types of states: Wait and Acting", and "Transitioning from a wait state requires a command" ([Beckhoff SPT library, PackML modes and states](https://beckhoff-usa-community.github.io/SPT-Libraries/SPT%20Training/PackMLModeAndStates.html)). Flight controllers log while the vehicle is armed: "logging is automatically started when arming, and stopped when disarming" ([PX4, Logging](https://docs.px4.io/main/en/dev_log/logging)). A data logger table with a condition: "If the TrigVar is 0, a new record will not be saved to the datatable" ([Campbell Scientific, DataTable](https://help.campbellsci.com/crbasic/cr6/Content/Instructions/datatable.htm)) |
| What uses the samples | Resetting: the load cell self-test. Starting: the tare and the noise check. Execute: the readings, the watch for the stop, the torque-limited moves, the jog. Holding, Stopping and Aborting: the dial slowing down, which a reading or a fault record ends with | `Machine::onSample` and `Machine::samplesInUse` |
| Sending | Every sample still goes to the host in every state, so the dial angle and the live view on the dashboard go on. A sample that is not stored carries flag 32 in `f`. Whether the laptop records those is the dashboard's rule | The dashboard shows the dial angle in every state (dashboard document) |
| The checks | The torque limit and the sensor checks run on every sample, stored or not | Fault reaction |
| When it is settled | When the sample is taken, not when its angle is known 12.5 ms later. A sample taken in Execute is stored even if the state has ended by then | My reasoning: the rule is about the state the reading was made in |
| Sample numbers | One counter for all samples. The stored numbers jump over the samples not stored. A jump without a Gap chunk is this rule; lost records are named by a Gap chunk. After a restart the numbers go on from the last stored sample, so the number of a sample that was not stored can come again; `boot_n` in `hello` tells the dashboard | Resume as built; Copying a run as built, "The start count in `hello`" |
| A hold after a failed save | Covered by the rule. Stuart chose "Stop storing samples, stay held" on the decision card of 29 Nov before he gave the rule | Loggers that must keep their oldest records stop taking new ones when memory is full: Solinst's Slate mode "will stop recording ... so that the beginning of the current log will not be written over" ([AquaVent 5 user guide, 4.6](https://solinst.com/products/dataloggers-and-telemetry/3500-aquavent/instructions/user-guide/4-6-0-datalogger-memory-mode.php)); Campbell Scientific's FillStop makes a table "fill and stop instead of ringing" ([Campbell Scientific](https://www.campbellsci.com/blog/datalogger-memory-getting-full)) |
| What changes in earlier text | F3, F9 and "every sample" in the storage phases now mean every sample taken where something uses it. Storage phase 1 is still lossless for those | Stuart, 28 Nov, "current store everything for debugging", and his rule of 29 Nov above |
| A Manual session at a stand | Stored, because it is in Execute: about 0.7 MB an hour (calculated: 80 samples a second at 2.4 bytes). The stricter reading, only while the dial turns, would leave a bench recording of the load cell at rest to the laptop alone | My reading of the rule. Put to Stuart, 29 Nov |
| What is not kept | The samples at a stand in the five waiting states, unless a fault or a restart comes within 60 s of them: the fault window keeps the newest 60 s and the next save files them (The fault window as built) | Put to Stuart, 29 Nov |
| Tests | `Sampling.EverySampleIsNumberedSentAndResendable`, `Sampling.SamplesAreStoredWhereSomethingUsesThem`, `Sampling.ASampleWithoutAnAngleIsNotStoredWhileWaitingEither`, `RunCopy.AFullFlashHoldWaitsWithoutStoringSamples` | `firmware/host/tests` |

### How many samples a second the robot needs (8 Dec)

Stuart asked for the sample rate worked out from what the questions need, without starting from the HX711's 80 a second. Result: contact point readings need at least about 11 load samples per degree of dial travel, 40 a second at 1 dial number per second. Above that floor, a faster rate does not make contact points more precise; lower noise per second of reading does. One standard's rule of thumb (50 points on every fitted line) asks for up to 120 a second on steep contacts. 80 a second sits in this band, so nothing changes. The dial angle is read every 1 ms for the following error check and stored once per load sample.

**What sets the rate, signal by signal.**

| Signal and question | What sets the rate | Rate needed | Source |
| --- | --- | --- | --- |
| Load, contact point fits and false-contact checks | Points on each fitted line, and noise | 40/s at 1 number/s, about 30/s at 0.5 number/s | Simulation below |
| Load, same, by a test standard's rule | "a minimum of 50 measured values ... in the relevant range" of a least-squares line | Up to 120/s at 1 number/s (steep contact, 1.5° rising line) | ISO 6892-1:2019, G.5.3.2 |
| Load, stop of a reading | Overshoot past the stop rise: speed × (sample period + filter delay) | Any rate above the floor: at 80/s, 0.135° and at most 0.27 mN·m past a 2 mN·m stop (my arithmetic, 25 ms filter delay assumed) | What ends a reading |
| Load, wheel count | 4 samples within S&G's 2-number pickup tolerance | 2 × speed in numbers per second: 80/s at 0.4 rev/s; 480/s would allow 2.4 rev/s and save about 13 s of a 2 h run | `docs/firmware/dialing-procedure.md`, 3. Wheel count |
| Load, impact at a hard stop during a fast move | An impact lasts 0.1 to 0.5 ms | Over 2,000/s; no load cell converter here protects such a move, the speed limit does | Torque limit |
| Dial angle, following error check | How soon a skip is caught | 1,000/s. LinuxCNC's example servo period, where its following error is checked, is "SERVO_PERIOD = 1000000", in nanoseconds | [LinuxCNC INI configuration](https://linuxcnc.org/docs/html/config/ini-config.html) |
| Dial angle, stored | Pairing with each load sample | One per load sample, interpolated from the 1 ms reads | Pairing each load cell sample with a dial angle |

**Simulation.** `firmware/tools/sample_rate_check.py` models a sigma-delta converter with a sinc4 filter at each output rate, the design of the ADS1232 bridge converter (the HX711 datasheet does not name its design), and the firmware's stop rule and two-line fit. Inputs: 3° of free-running line, a 2 mN·m stop rise, 0.5° confirmation travel, and 0.11 mN·m RMS noise per sample at 80/s, the noise figure the readings are designed for. Two noise models bracket real converters:

- White noise at a fixed density: a faster rate gives more samples, each noisier. This is how sigma-delta converters behave: "the input-referred noise drops when reducing the output data rate because more samples of the internal modulator are averaged" ([ADS1220 datasheet](https://www.ti.com/lit/gpn/ads1220), 7.1).
- The same noise per sample at every rate: the best case for a faster rate.

Standard deviation of the contact point, degrees, 400 readings each (pass mark R6: 0.13°):

| Model | Speed, slope | 20/s | 32/s | 40/s | 64/s | 80/s | 128/s | 160/s |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| White noise | 1 number/s, 0.6 mN·m/° | 0.110 | 0.108 | 0.102 | 0.110 | 0.100 | 0.108 | 0.106 |
| White noise | 0.5 number/s, 0.45 mN·m/° | 0.090 | 0.096 | 0.096 | 0.091 | 0.099 | 0.099 | 0.103 |
| Same noise per sample | 1 number/s, 0.6 mN·m/° | 0.192 | 0.133 | 0.120 | 0.083 | 0.072 | 0.058 | 0.052 |
| Same noise per sample | 0.5 number/s, 0.45 mN·m/° | 0.150 | 0.114 | 0.098 | 0.071 | 0.062 | 0.052 | 0.044 |

The mean error stays under 0.03° at every rate from 20/s, with the filter delay corrected by the latency setting (T9). At 10/s, 1 number/s and 0.55 mN·m/° the error was 0.09° and the scatter 0.18° in an earlier run of 200 readings: the converter's filter then spans 1.4° of dial and bends the corner. The floor, 40/s at 1 number/s, is where the second model first passes R6. With white noise the rate does not matter above 20/s (differences within the simulation's ±4%).

**Which model fits real converters.** Datasheets show noise per sample rising about as the square root of the rate, the white model:

- HX717, same family as the HX711, 80 to 320/s: noise-free bits fall from 16.7 to 15.8 ([HX717 datasheet](https://atta.szlcsc.com/upload/public/pdf/source/20210715/C575394_3F35F481ABCC74526D49FDD1DF959803.pdf), p. 3), so peak-to-peak noise grows 2^0.9 = 1.87 times for 4 times the rate; the square root of 4 is 2 (my arithmetic).
- ADS1220 at gain 128: 0.09 µV RMS at 20/s, 0.18 at 90/s, 0.34 at 330/s, 0.70 at 1,000/s (Table 7-1).
- HX711: 50 nV at 10/s, 90 nV at 80/s ([HX711 datasheet](https://cdn.sparkfun.com/datasheets/Sensors/ForceFlex/hx711_english.pdf), p. 3).

The HX711's 90 nV is about 0.016 to 0.020 mN·m on this load cell (Breadboard wiring), a sixth of the 0.11 mN·m the readings allow. The rest of that allowance is for the lock's own drag ripple, which is tied to dial angle, not time, so no sample rate averages it away. The bench logs of storage phase 1 and test T5 measure it.

**Where the sources disagree.**

- ISO 6892-1 asks for 50 points on a fitted line. At 80/s and 1 number/s a steep contact (2 mN·m/°) gives its rising line 33 points; 120/s would give 50. The rule fits the second noise model, where more points always help. The simulation gives that contact 0.036° at 80/s, 3.6 times inside R6, so the rule's extra points are not needed here.
- Instron's note on test data gives "a data rate of 20 × 31 = 620 points per second" for a 1 s test and "a 10 Hz bandwidth" for tests over 1 to 2 s, from ASTM STP 1208 ([Instron, Data Acquisition: Bandwidth, Accuracy, and R&R](https://instron.com/-/media/literature-library/whitepapers/2012/11/bandwidth-whitepaper.pdf?la=en-in)). The note does not derive the 31. Reading a value between two stored points by a straight line errs by about (π ÷ 31)² ÷ 2 = 0.5% on a sine at the bandwidth (my arithmetic), which matches a 0.5% accuracy aim. The contact point comes from a fit over many points, not from reading one value between two, so that rule does not apply. Its bandwidth advice does: a reading's rising line lasts 0.4 to 2 s, and 10 to 20 Hz covers it. A converter like the ADS1232 at 80/s has a "–3-dB cutoff frequency ... 19 Hz" ([ADS1232 datasheet](https://www.ti.com/document-viewer/lit/html/SBAS350G/GUID-3831B368-D235-4B0E-A9EA-E944C1836089)); the HX711 datasheet gives no filter figures.
- Klipper prefers faster converters, 350 to 2,000/s, for probe contact, and limits the HX711 to "less than 2mm/s" ([Klipper, load cells](https://www.klipper3d.org/Load_Cell.html)). Its reason is force: slow rates "increase the force on the toolhead due to longer delays between measurements". At the measurement feed rate that overshoot is the 0.27 mN·m above.

**What a faster rate would take.** A different converter: the HX717 (10, 20, 80 or 320/s, rate set on two pins) or the ADS1220 (up to 2,000/s, SPI), both supported by Klipper ([configuration reference](https://www.klipper3d.org/Config_Reference.html#load_cell)). By their datasheets neither lowers noise per second of reading, so contact points would not improve. Storing every sample at 320/s would shorten the FRAM ring from 63 s to about 16 s (my arithmetic, 32-byte slots); averaging four samples before storing would give back 80/s.

**How a stored sample is built (checked in the code, 8 Dec).**

- The Encoder task reads the AS5600 every 1 ms (`EncoderTask::run` in `target_sensors.h`). Each read goes to `Sampler::onEncoder`, which keeps the newest 16 reads with their times.
- The Load cell task takes each HX711 reading with the time of its data-ready edge (`Sampler::onLoadCell`) and reads the step pulse counter.
- `Sampler::service` gives the reading its dial angle by linear interpolation between the two 1 ms encoder reads on either side of its time, after subtracting the two latency settings (`Sampler::interpolate`).
- The stored record (`struct Sample` in `hal.h`) holds the sequence number, the time, the step count, the interpolated dial angle, the raw load and the flags. Comparing the step count with the angle across stored samples shows a skipped step.
- The 1 ms reads are used live and then dropped: the following error check (F7), the check that load samples still arrive, the end of the reversal zone, and the current dial angle used by moves, holds, zeroing, checkpoints and the fault record. At the measurement feed rate 959 to 980 of each 1,000 reads repeat the count before them, because the dial crosses one 0.088° count every 24 to 49 ms (my arithmetic).

**What other recorders do.** Measure as fast as control needs and store at the rate each question needs. Campbell Scientific separates the "execution, or scan, interval" from the table's storage interval, which holds "the output processing (i.e., sample, average, min, max, etc.)" ([LoggerNet manual](https://help.campbellsci.com/loggernet-manual/ln_manual/datalogger_program_intervals.htm)). PX4 sets "the minimum interval in ms between two logged messages" per topic ([PX4, Logging](https://docs.px4.io/main/en/dev_log/logging)). ArduPilot records raw 1 kHz sensor data only when switched on for an analysis: "be sure to reset the INS_LOG_BAT_MASK to "0" when finished with analysis flights" ([ArduPilot, IMU batch sampler](https://ardupilot.org/copter/docs/common-imu-batchsampling.html)).

### The health record as built (29 Nov)

The event `health` records how the robot itself ran, apart from what it measured. It carries out the row "Health" of What is saved besides samples. Tested on the host against the simulator; the board's four figures have not run on a board.

| Item | As built | Source or reason |
| --- | --- | --- |
| When a record is written | After each `position` and `trial` line, before the save of that save point. Once a minute in Execute when none came, so a Manual session and a long position have records too. Where the run stops, completes or faults, before the save of that state | What is saved besides samples: "One record at the end of each position". The minute is my figure: the run storage note takes a position as 4,800 samples, 60 s. The analogs differ by their own budgets and set no figure for the robot: ArduCopter every 10 s ([Copter.cpp](https://github.com/ArduPilot/ardupilot/blob/master/ArduCopter/Copter.cpp), `update_logging, 0.1`), Klipper every second ([statistics.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/statistics.py)), Memfault "the default 3600 seconds" ([Memfault, metrics](https://docs.memfault.com/docs/mcu/metrics-api)) |
| No record while waiting | None in Stopped, Idle, Held, Complete and Aborted. The first record after a hold covers the hold | My reading of Stuart's rule of 29 Nov (Storing samples where they are used): a state that waits has no run data for the record to explain |
| What a record covers | The time since the record before it, or since Start. `ms` gives that time. The counts start again after each record | ArduPilot's scheduler calls `perf_info.reset()` after each performance record ([AP\_Scheduler.cpp](https://github.com/ArduPilot/ardupilot/blob/master/libraries/AP_Scheduler/AP_Scheduler.cpp), `update_logging`) |
| Longest gap between samples, `gap_us` | The longest time between the timestamps of two samples that followed each other. The pause of a flash write is left out, because its first sample carries flag 8 and the run file names it | ArduPilot PM, "MaxT: Maximum loop time" (What is saved besides samples) |
| Samples missed, `missed` | Sample numbers that never reached the state machine. On the robot these are the samples that found the queue from the Load cell task full; they are in the ring already | PX4, "dropouts # number of failed buffer writes due to buffer overflow" (What is saved besides samples) |
| Fill of the ring, `ring` | The most slots of the sample ring that were unsaved, read on every pass of the state machine | ArduPilot DSF, "FMn: Minimum free space in write buffer in last time period" (What is saved besides samples) |
| Lines, `bad` and `lines_ns` | Damaged lines received, and lines the ring did not take (Stored lines as built) | ArduPilot RAD, "RxErrors: damaged packet count" (What is saved besides samples) |
| Lowest free memory, `mem` | `heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)`: internal memory only, the figure the Arduino core's `ESP.getMinFreeHeap()` returns. It is the lowest since the robot started and cannot be started again for each record | [Esp.cpp](https://github.com/espressif/arduino-esp32/blob/master/cores/esp32/Esp.cpp), `getMinFreeHeap`. Internal memory because the stacks and the Wi-Fi buffers come from it |
| Processor load, `load` | One figure for each of the two cores: 100% less the share of the record's time that the core's idle task ran, from `ulTaskGetIdleRunTimeCounterForCore()` at the record before and at this one. -1 until two reads exist | "Get the total execution of a particular core's idle task" ([idf\_additions.h](https://github.com/espressif/esp-idf/blob/master/components/freertos/esp_additions/include/freertos/idf_additions.h)). `ulTaskGetIdleRunTimePercent()`, which the row above named on 28 Nov, is not used: it gives the share since start-up, and "If configNUMBER\_OF\_CORES > 1, calling this function will query the idle task of the current core" (`task.h` of the installed core) |
| What limits the load figure | The counter is 32 bits of microseconds and wraps after 71.6 minutes (2^32 µs), so two reads must be closer than that; a run reads every minute at least. FreeRTOS: "the amount of idle time is only a good measure of the slack time in a system if there are no other tasks executing at the idle priority, tickless idle is not used" | `CONFIG_FREERTOS_RUN_TIME_COUNTER_TYPE_U32` in the `sdkconfig` of the installed core; `task.h` of the installed core. Whether a task of the core runs at the idle priority is not checked yet (on-target check 15 records the figures) |
| Lines and connections lost, `tx_drop` and `links` | Lines that found the queue to the host full, and TCP connections that ended by a failed write or by the host going away. A connection the robot closes itself is not counted | `OutboundLines::dropped()` and `TcpServer::lost()` in the sketch |
| Where the board's figures come from | The Target layer gives them through `SystemMonitor` (`hal.h`). Without one the record leaves `mem`, `load`, `tx_drop` and `links` out. The simulator has one with set values | The Core does not call the chip's functions (Layers) |
| Not in the record | The free stack of each task, which a build with the task report prints. Samples the ring refused, which end in the fault `sample_log` | Procedure and Communication tasks as built |
| Cost | About 9 kB an hour in the run's file at one record a minute, against about 0.7 MB an hour of samples (calculated: 60 lines of 156 bytes). 8 ring slots a record | Length of the simulator's line; Where the events go, for the slots of a line |
| Tests | `Health.ARunWritesARecordForEachPositionAndOneAtItsEnd`, `Health.AManualSessionGetsARecordAMinuteAndOneAtStop`, `Health.NoRecordIsWrittenBeforeTheFirstStart`, `Health.ARecordCountsOnlyWhatCameSinceTheRecordBefore`, `Health.ASampleThatNeverArrivedIsCountedAndWidensTheGap`, `Health.AFaultWritesTheRecordIntoTheSaveAfterIt`, `Health.WithoutAMonitorTheRecordLeavesTheBoardsFiguresOut` | `firmware/host/tests/health_test.cpp` |

### The fault window as built (29 Nov)

The samples that Storing samples where they are used does not store also go to an area of their own on the FRAM chip, the fault window. It keeps the newest 60 s of them, so that a fault raised while the robot waits, such as the torque limit when the dial is knocked in Held, is stored with the seconds before it. Stuart asked on 29 Nov why such data would leave the FRAM chip for RAM; this keeps it on the chip. Tested on the host against a simulated chip that loses power after any byte; not run on a board.

| Item | As built | Source or reason |
| --- | --- | --- |
| What goes in | Every sample that is not stored (flag 32), as the Load cell task stores the others: in the five waiting states with the dial at a stand. Samples that are stored are in the ring already | Storing samples where they are used. A data logger keeps "a number of records to store before and/or after the event" ([Campbell Scientific, DataEvent](https://help.campbellsci.com/crbasic/cr6/Content/Instructions/dataevent.htm)) |
| Where it is | On the FRAM chip, after the ring: 100,848 bytes, 4,800 records of 21 bytes and a 48-byte head. Without a FRAM chip, in the same place in the PSRAM block, where a power cut loses it. The small ring in internal RAM has none | FRAM keeps its data without power and is written in place with no erase, so a rolling log "is ideal" there, which is "problematic for floating gate memory devices because of their limited endurance"; "When a serious accident occurs the power is most likely to be lost" (Mike Alwais of Ramtron, [Electronic Design, 2007](https://www.electronicdesign.com/automotive/fram-technology-puts-intelligence-smart-airbag-systems)) |
| A record | Sequence number, the low 32 bits of the time, the step count, the dial angle, the load cell's 24 bits, the flags, and a CRC-8. The high half of the time is kept once, in the head. A cut during a write spoils at most the record being written, and its CRC then fails | The ring's slot of 32 bytes holds a record number and a CRC-32 the window does not need. The step count is kept whole because the window can span two waits with a move between them |
| A fault | Freezes the window: it takes no new sample until its samples are in a run's file, so the seconds before the first fault stay. The freeze is written to the chip | "The memory for the air bag deployment event must be locked to prevent any future overwriting of the data" ([49 CFR 563.9](https://www.ecfr.gov/current/title-49/section-563.9)) |
| A restart | Every start of the robot freezes the window too, so the seconds before a power cut stay. Sample numbers go on above the window's newest | The same rule. After a power cut the robot cannot tell a cut from a fault |
| Filing | The next save of a run writes the frozen samples into the run's file as chunks of type 6 (run storage note), then releases the window, which takes samples again. A fault in Held or Execute is saved at once, as every fault is. A fault in Idle or Stopped, or a restart, waits for the next Start's file. A cut between the file's sync and the release files them a second time; a reader keeps one copy of each number | Saving a run as built |
| What it costs | The ring: 5,038 slots, 63 s, where it held 102 s (Ring length). The 75% rule acts after 47 s instead of 77 s, so a 58 s position of 3 readings now pauses once to save. While the window is frozen and not yet filed, waiting samples are not kept: in Idle after a power cut, until the next Start. With `run_store` at 0 it stays frozen | My arithmetic |
| A chip of the earlier layout | Its ring covers the whole chip. At the first start it is laid out afresh when all its records are saved, which a firmware update over Wi-Fi ensures. A chip flashed over USB with unsaved records keeps the earlier ring for that start, without a window, so the next run files them | Sample log note, Decisions: another layout is refused, not wiped, because its records may be unsaved |
| Tests | `FaultWindow.AFaultInAHoldFilesTheSixtySecondsBeforeIt`, `FaultWindow.AFaultInExecuteFilesTheHoldBeforeIt`, `FaultWindow.APowerCutInAHoldKeepsTheSecondsBeforeItForTheResume`, `FaultWindow.AFaultInIdleWaitsForTheNextRunsFile`, `FaultWindow.WithoutAWindowTheRobotRunsAsBefore`, and `SampleWindow.*` (10 tests) for the area itself, among them a power cut after every byte | `firmware/host/tests/fault_window_test.cpp`, `firmware/host/tests/devices/sample_window_test.cpp` |

### Reading the load cell amplifier

1. The HX711 signals new data on its DOUT pin: "When DOUT goes to low, it indicates data is ready for retrieval" ([datasheet](https://cdn.sparkfun.com/datasheets/Sensors/ForceFlex/hx711_english.pdf)).
2. The interrupt service routine (ISR) on that edge stores `esp_timer_get_time()`, turns off its own pin interrupt and notifies the Load cell task. That function "is fast and has no locking mechanisms" and gives "the accuracy of 1 μs, in tasks as well as in ISR routines" ([ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/esp_timer.html)). The ISR turns its interrupt off because DOUT is also the chip's data line, "Serial data output" (datasheet, pin description): the data bits of the read would otherwise trigger the ISR again (my reasoning).
3. The Load cell task checks that DOUT is still low, then clocks out the 24 data bits plus 1 gain pulse. Interrupts are off only for the duration of each single clock pulse, as Klipper's HX711 driver does ([sensor\_hx71x.c](https://github.com/Klipper3d/klipper/blob/master/src/sensor_hx71x.c)).
4. The reason for step 3: if the clock stays high longer than 60 µs, the HX711 powers down in the middle of the read and the remaining bits read as 1 ([bogde/HX711 source comment](https://github.com/bogde/HX711/blob/master/src/HX711.cpp); [datasheet](https://cdn.sparkfun.com/datasheets/Sensors/ForceFlex/hx711_english.pdf), Fig. 3).
5. After pulse 25 the task clears any waiting notification and turns the pin interrupt back on. If DOUT is already low at that moment, the next sample became ready during the read and its edge was missed. The task then reads it at once and marks its timestamp as late (my reasoning).
6. Three checks mark a bad sample. The first two are Klipper's.
   - DOUT is not high after pulse 25. "The 25th pulse at PD\_SCK input will pull DOUT pin back to high" (datasheet), so anything else means the transfer slipped.
   - The next sample became ready before this read finished.
   - The value sits at either end of the range. "When input differential signal goes out of the 24 bit range, the output data will be saturated" (datasheet).
7. The 24-bit value is sign-extended to 32 bits ([one-load-cell review](https://claude.ai/artifact/G86qf3kXFi3g3Z5kmbzMKD)).

The driver for this chip is written (28 Nov). Its [design note](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/sensors.md) adds two things to the steps above:

- Samples for 50 ms after the chip restarts are discarded, counted by time, because its output takes 50 ms to settle at 80 samples/s (HX711 datasheet V2.0, p. 3; [driver review](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/driver-review.md)).
- The first check has a limit. A clock pulse the chip misses is caught about half the time, and an extra pulse is not caught. Either one doubles or halves the value, which the torque limit check or the fit sees as a step.

### Pairing each load cell sample with a dial angle

- The Encoder task stores every angle sample with its own `esp_timer_get_time()` timestamp.
- For a load cell sample taken at time t, the firmware interpolates linearly between the encoder samples before and after t. The samples are 1 ms apart, which meets F5.
- The later of those two samples does not exist yet when the load cell read ends. Pairing therefore happens up to 1 ms after the read. The torque limit check does not wait for it (my reasoning).
- At the measurement feed rate the dial moves at most 0.0036° between encoder samples (3.6°/s × 1 ms, my arithmetic). That is 1/24 of the encoder resolution, so interpolation adds no visible error.
- Load cell latency is a setting, in milliseconds, default 0. The firmware subtracts it from t before pairing. It corrects for the load cell amplifier's step response time: the "duration between the instant when an input quantity value ... is subjected to an abrupt change ... and the instant when a corresponding indication settles within specified limits around its final steady value" ([VIM 4.23](https://jcgm.bipm.org/vim/en/4.23.html)). The HX711 datasheet gives an output settling time of 50 ms at 80 samples/s, defined as "the time from power up, reset, input channel change and gain change to valid stable output data" ([datasheet](https://cdn.sparkfun.com/datasheets/Sensors/ForceFlex/hx711_english.pdf), Table 2). It gives no figure for a change of the input signal, so 50 ms is only the expected size (my reasoning). The reversal log, test T9, gives the value. T9 compares the torque ramp after a reversal at two speeds, one twice the other. A mechanical ramp covers the same motor angle at both speeds. A delay in the electronics lasts the same time, so its angle doubles. The boundary, fixed before the data, is a ratio of 1.41 between the two ramp angles, halfway between 1 and 2 on a log scale: below it the ramp is mechanical, and at or above it the ramp is latency ([design document](https://claude.ai/artifact/9Q9X86SykJi6WSMuqWM3oy), T9, revised 28 Nov). At 1 dial number per second, every 10 ms of latency moves a contact point by 0.036° (my arithmetic).
- Both latency settings take 0 to 999,999 µs (since 29 Nov; before, any value up to the 32-bit limit). The slowest settling time of either chip is 400 ms, the HX711's at 10 samples a second ([datasheet](https://cdn.sparkfun.com/datasheets/Sensors/ForceFlex/hx711_english.pdf), Table 2, "Output settling time", RATE = 0), so nothing a sensor does is shut out. The limit also keeps the `hello` line, which carries both figures, within 256 characters. A tighter limit at each chip's own datasheet figure would catch a mistyped value, and would refuse a measured value that came out above the datasheet's typical one.
- Encoder latency is a second setting, subtracted the same way. The AS5600's output filter has a settling time of 2.2 ms at its default setting and 0.286 ms at its fastest ([datasheet](https://www.infineon.com/assets/row/public/documents/24/49/infineon-as5600-datasheet-en.pdf), timing table). The filter setting is a robot setting that starts at the chip's default, and the encoder latency starts at the settling time of that setting. In 2.2 ms the dial turns 0.008° at the measurement feed rate and 0.79° at 1 rev/s (my arithmetic).

### Torque limit

- The Load cell task compares each raw sample with the limit, as integers, before pairing or logging.
- The check is two-sided: it takes the distance of the sample from the reference tare value, in either direction. One load cell carries both directions ([one-load-cell review](https://claude.ai/artifact/G86qf3kXFi3g3Z5kmbzMKD)).
- The reference tare value is the load cell's zero-force reading stored at calibration, a robot setting. Klipper's load cell probe works the same way. Its `force_safety_limit` is described as "The safe limit for probing force relative to the reference\_tare\_counts on the load\_cell. The default is +/-2Kg.", and `reference_tare_counts` is "the baseline tare value that is set by LOAD\_CELL\_CALIBRATE" ([Klipper configuration reference](https://www.klipper3d.org/Config_Reference.html), [Klipper load cell](https://www.klipper3d.org/Load_Cell.html)).
- The limit is therefore active whenever the driver is enabled, in Manual mode as well as in a run. The tare taken in the Starting state sets only the zero of the logged torque, so a bad tare cannot move the limit. Starting refuses to go on if that tare is further from the reference tare value than a set amount (see Load cell health checks).
- Over the limit, it calls FastAccelStepper's `forceStopAndNewPosition()`: "No further step will be issued" ([FastAccelStepper.h](https://github.com/gin66/FastAccelStepper/blob/master/src/FastAccelStepper.h)). Plain `forceStop()` lets the stepper "stop within approx. 20ms" (same file), which is longer than F6 allows. The Load cell task then disables the driver itself (see Fault reaction in Faults and stop).
- That call discards the library's step position. The dial angle always comes from the encoder, so nothing is lost.
- Reaction time to a measured value is one sample period, 12.5 ms, plus the read. The dial travels 0.045° in that time at 1 dial number per second (my arithmetic). The amplifier's own response time comes on top (see load cell latency above): 50 ms would add 0.18° (my arithmetic).

At 1 rev/s the dial travels 4.5° in one sample period, and at 2.4 rev/s it travels 10.8°, so the torque limit cannot protect a move at the rapid speed that meets a hard stop. Two faster protections cover those moves:

- Stall detection checks the following error every 1 ms (F7).
- The driver's run current bounds the motor's torque ([circuit board document](https://claude.ai/artifact/TYr7gVWuGocac9M3DFAktv)).

Neither of the two limits the first impact, which comes from the inertia of the moving parts (my reasoning). Speed is the only protection there, so the maximum dial speed is a setting. The torque logs cannot give its upper bound: an impact lasts about 0.1 to 0.5 ms, and the load cell samples every 12.5 ms. The bound is calculated once the dial holder is designed ([dial speeds document](https://claude.ai/artifact/PdmwYNfszf2C1TBCoD49bp), limit 4), with the model in `firmware/tools/hard_stop_check.py` (corrected 10 Dec). Three loads arise at a hard stop, and the bound must cover all three:

- First impact: the running torque plus speed × √(holder stiffness × rotor inertia). The holder already carries the running torque when the dial meets the stop, because the wheel pack's drag has been holding it twisted. The earlier formula left that torque out; with it the ceiling at a given stiffness is about a third lower.
- Later impacts: the motor keeps driving until stall detection switches the driver off, a few milliseconds later. Before then the following error passes 1.8°, where the motor gives its full stall torque, 0.44 N·m at 1.68 A ([motor drawing](https://www.omc-stepperonline.com/download/17HS19-1684D.pdf)). The ringing left by the first impact adds to it, so these impacts can be higher than the first. The model has no damping, because the damping of the printed holder and of the motor is not known. In the model a damping ratio of 0.05 lowers these peaks by 0% to 20% in 15 of the 16 cases in its section 2 and raises one by 20% (200 N·m/rad at 2.4 rev/s), so the undamped figure is a working upper bound, not a proof. The run current sets the stall torque, so the ceiling is worked out at the run current in use.
- The dial side: the dial, the holder's dial end and the spindle meet the lock's stop through the spindle, not through the holder, so the holder's stiffness cannot soften their impact. It is the running torque plus speed × √(lock-side stiffness × dial-side inertia). Both inputs are unknown; a metal dial can carry several times the rotor's 68 g·cm².

The lock does not set the bound. Stuart decided on 11 Dec that the robot cannot damage the lock, and every published lock torque figure is a pass level, a floor a lock must survive, not a damage limit ([lock-torque.md](lock-torque.md)). Until 12 Dec this paragraph used FF-L-2937 3.12.1, a wheel-center slip test with the wheel held still. The bound is the peak torque the rig's parts survive, which rig v2 design sets. Section 2 of `hard_stop_check.py` gives the peak torques at each speed and holder stiffness, and section 3 turns a limit into a speed ceiling when it is run with `--limit`.

Any move that is expected to end at a hard stop, such as the final turn of a trial combination, runs at the measurement feed rate. The speed of each phase is a setting.

### Load cell health checks (28 Nov)

Stuart asked for the best-practice checks of the load cell, and of raw sensor data in general, and agreed to them on 28 Nov ("Agree with best practice").

**Evidence.** Two functional-safety standards give the same list of sensor checks, each with the share of faults it can find (its diagnostic coverage): IEC 61508-2 Table A.14, "Sensors" ([IS/IEC 61508-2:2000](https://law.resource.org/pub/in/bis/S05/is.iec.61508.2.2000.pdf)), and ISO 26262-5:2018 Table D.9 (listed by [Microchip](https://onlinedocs.microchip.com/oxy/GUID-19E56E84-992B-48CE-9AA5-0B6DAB59D2D6-en-US-1/GUID-90F02565-0E6C-4997-ADA4-ADE0CDE34715.html)). Load cell makers' fault guides say which beam-cell fault each symptom points to.

| Check | Coverage | Beam-cell fault it finds | In the firmware |
| --- | --- | --- | --- |
| Valid range | Low ("Sensor valid range", ISO 26262-5) | A broken wire: "Scale reads overload, incorrect or not at all" points to bridge integrity ([VPG TN VPGT-08](https://docs.ampnuts.ru/eevblog.docs/VPG/vpgt-docs/11867.pdf), test 3) | A saturated sample is invalid (Reading the load cell amplifier) |
| Data on time | Low to medium ("Failure detection by on-line monitoring", both standards) | Amplifier stopped | Sample age and the self-test |
| Zero against calibration | Medium ("Sensor rationality check", ISO 26262-5) | Overload: "Changes in Zero Balance usually occur if the load cell has been permanently deformed by overloading" (VPG, test 1) | The tare check in Starting, limit below |
| Noise against a limit | Medium (same) | Leakage from moisture, which gives "unstable/unreliable readings" (VPG, test 2) | The noise check in Starting, below |
| Known test input | High ("Test pattern", both standards) | A change of gain in the cell, the cable or the amplifier. For strain gauges this is shunt calibration, the "industry accepted method of in field calibration" ([PCB TN-9](https://www.pcb.com/techsupport/docs/ftq/TN-9-0202_Shunt_Calibration.pdf)) | Needs a resistor and a switch on the circuit board. Sent to the circuit board work |

Klipper's load cell code has the first and third kinds: it warns when a tare is "more than 2% away from 0" of the converter's range and refuses a calibration reading that is saturated or "the same" as the tare ([load\_cell.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/load_cell.py)).

**Noise check in Starting.**

- Window: the 80 samples of the 1 s tare, with the driver enabled, so the noise includes the driver's. One second is 60 cycles of 60 Hz mains, a whole number of cycles as in Klipper's tare ("Collect 4 x 60hz power cycles of data to average across power noise", [load\_cell\_probe.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/load_cell_probe.py)).
- Figure: the RMS of the samples about a fitted straight line, so slow creep does not count as noise.
- Limit: 0.11 mN·m RMS, the noise per sample that the reading calculation assumes (What ends a reading). It is the robot setting `lc_noise_lim`, default 110 µN·m, replaced by the measured noise once phase 1 bench data exist. That figure will need a margin: with the limit equal to the true noise, the rule below refuses about 1.5% of Starts (chi-squared with 78 degrees of freedom above 80 × 1.16²; my arithmetic, found on the simulator on 29 Nov). The size of the margin is an open choice. The name has no unit at its end, as `lc_tare_tol` has none, because a key name has at most 15 characters (Settings storage).
- Decision rule: guarded rejection. A noise figure from n samples has a relative standard uncertainty of about 1/√(2(n − 1)) (GUM 4.3.2, [JCGM 100:2008](https://www.bipm.org/documents/20126/2071204/JCGM_100_2008_E.pdf)), 8% for 80 samples. Starting refuses only when the figure exceeds the limit by twice that, 1.16 times the limit. JCGM 106 describes the rule: "Such a guarded rejection decision rule is often employed when one wants clear evidence that a limit has been exceeded prior to taking a negative action" ([JCGM 106:2012](https://www.bipm.org/documents/20126/2071204/JCGM_106_2012_E.pdf), 8.3.3), with the guard band "w = U = 2u" as its common choice (8.3.2.3). Its real-world cost: a run can start with noise up to 16% over the limit. The readings' own shape checks still apply to each reading.
- Fault: `lc_noise`. An `lc_noise` event carries the figure and the limit at every Start, whether the check passes or not, so the host has both beside the fault. Coded on 28 Nov and tested on the laptop.

**Limit of the tare check (`lc_tare_tol`).** It is the zero drift the load cell's datasheet allows between calibration and a run: the zero temperature coefficient times the room's temperature swing, plus creep, as a torque at the arm. For the TAL221 that is "temperature coefficient of ZERO ± 0.1 %FS/10℃" and "creep ± 0.05 %FS/3min" ([TAL221 datasheet](https://cdn.components.ru/media/PDF/2459570.pdf)). For the 500 g cell on the 82 mm arm, full scale is 0.40 N·m, so a 10 °C swing gives 0.15% of it, 0.6 mN·m (my arithmetic). A larger shift points to damage: Interface reads a zero offset of 10% to 20% of rated output as "an indication of probable overload" ([Interface troubleshooting guide](https://www.interfaceforce.com/wp-content/uploads/Trouble-Shooting-Guide.pdf), 2.1). The setting is entered at calibration from the datasheet of the cell fitted.

**Gain.** No check here finds a loss of gain, and the torque limit would then trip late by the same factor. Shunt calibration finds it. PCB's formula for the resistor is Rcal = 25000 × Rb / (Output FS × Lcal), with Lcal in % of capacity (PCB TN-9). For the TAL221's 1000 Ω output resistance and 0.7 mV/V at 50% of capacity that is about 714 kΩ (my arithmetic).

### Following error

Stall detection compares two positions every 1 ms: the commanded position and the encoder position.

- The commanded position comes from a pulse counter on the step pin, not from the library's own position. "While a move is running, this value leads the step pin", and "If the pulses that have already left the pin are what matters, attach a pulse counter and use readPulseCounter()" ([FastAccelStepper.h](https://github.com/gin66/FastAccelStepper/blob/master/src/FastAccelStepper.h)). The firmware sets the counter up itself, as an ESP-IDF pulse counter (PCNT) unit on the step pin. FastAccelStepper 2.0.1 removes its own `attachToPulseCounter()` on ESP-IDF 5.5 and later, and Arduino core 3.3.13 is built on ESP-IDF 5.5.6 ([motor driver note](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/motor-driver.md), Decisions).
- The encoder position lags by the encoder latency and by up to one sample period.
- The encoder's own error is ±1°: "System INL", the deviation from the best line fit with no zero-programming ([AS5600 datasheet](https://www.infineon.com/assets/row/public/documents/24/49/infineon-as5600-datasheet-en.pdf)).

| Term at 1 rev/s | Size |
| --- | --- |
| Encoder filter settling time, default setting | 0.79° |
| One encoder sample period, 1 ms | 0.36° |
| Encoder nonlinearity | ±1° |
| Drive windup and gripper play | About 1.2° ([controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf)) |

The following error limit stays a setting. These terms give its floor at 1 rev/s: about 3.4°, or about 2.6° once the encoder latency is subtracted (my arithmetic). The floor grows with speed, to 6.8° at 4 rev/s, or 3.6° with the latency subtracted. A stalled motor loses 7.2° ([dial speeds document](https://claude.ai/artifact/PdmwYNfszf2C1TBCoD49bp), limit 2). At the measurement feed rate the two speed-dependent terms are each below 0.01°, and the floor is about 2.2°.

**A limit that rises with speed (8 Dec, Stuart chose it on a card).** A skip of one step cycle, 7.2°, can read as little as 7.2 − 1 − 1.2 = 5.0° once the motor is at rest, because the nonlinearity and the play can take 2.2° of it (my arithmetic). A fixed limit therefore has to stay under 5.0° to see a skip at rest, but the floor above is about 5° at the rapid speed of 2.4 rev/s. One fixed limit cannot do both. LinuxCNC's answer is a limit that grows with speed: "MIN_FERROR … the joint is permitted to deviate from commanded position at very low speeds. If MIN_FERROR is smaller than FERROR, the two produce a ramp of error trip points", with "FERROR applying to the rapid rate" ([LinuxCNC INI configuration](https://linuxcnc.org/docs/html/config/ini-config.html)).

- **As built.** The robot setting `ferr_min_mdeg` is the limit at rest. The limit rises in a straight line from it to `ferr_lim_mdeg` at `max_speed_mrps`, and is `ferr_lim_mdeg` above that. The speed is the step rate over the last 8 encoder samples, from the pulse counter: LinuxCNC uses the commanded speed (`vel_cmd`). Not set, the limit is `ferr_lim_mdeg` at every speed, as before (`ferrLimitAt` in `sampler.h`).
- **One difference from LinuxCNC.** LinuxCNC's line starts at 0 and is floored at MIN_FERROR: `ferror_limit = max_ferror * fabs(vel_cmd) / vel_limit`, then raised to `min_ferror` if below it ([control.c](https://github.com/LinuxCNC/linuxcnc/blob/master/src/emc/motion/control.c)). Here the error has a part that does not depend on speed, 2.2°, and a part that grows 1.15° per rev/s. A line from 0 that clears 6.8° at 4 rev/s falls below that floor at mid speeds unless the floor value is above 4.4°, and then leaves as little as 0.15° between the limit and the error (my arithmetic, for example 4.7° at rest and 9.2° at 4 rev/s). A line that starts at the limit at rest keeps the same room at every speed.
- **Values** (my arithmetic, from the terms above): `ferr_min_mdeg` 3600 and `ferr_lim_mdeg` 8200 at `max_speed_mrps` 4000. The limit is then 1.4° above the floor and at least 1.4° below the reading of a skip at every speed up to 4 rev/s: 3.6° against 2.2° and 5.0° at rest, 8.2° against 6.8° and 9.6° at 4 rev/s. With another encoder latency the slope is (latency + 1 ms) × 360° per rev/s: 1.15° per rev/s for the default 2.2 ms. If `max_speed_mrps` changes, `ferr_lim_mdeg` is set again for the new top: 3.6° + 1.15° × the new speed in rev/s.
- **The skipped-step test** takes its top speed from the ramp: the fastest test speed at which the limit still lies above the error at every test speed (`stallTopMrps`). With the values above it is 5.2 rev/s.
- **Tests.** `machine_test.cpp`: a 5° slip at rest passes a flat 7.2° limit and trips the ramp's 3.6°; a move at the rapid speed runs within the ramp; a limit at rest above the top refuses Start. `stall_test_test.cpp`: the top with the ramp.

### Backlash at reversals

Backlash is "the amount of 'play' or lost motion that occurs when direction is reversed" ([LinuxCNC glossary](https://linuxcnc.org/docs/html/common/glossary.html)). Every reversal starts at the measurement feed rate. Samples are marked as not for fitting until the encoder has moved 1° ([one-load-cell review](https://claude.ai/artifact/G86qf3kXFi3g3Z5kmbzMKD)).

### Dial angle from the step count (28 Nov)

A robot with no angle sensor can take the dial angle from the count of step pulses. You agreed to this on 28 Nov, for a test of contact point detection on a breadboard before the AS5600 is fitted. It is a stand-in: the count shows where the motor was told to go, so a stalled motor or a slipping gripper does not show in it.

Machines with stepper motors and no position sensor work this way:

| Source | What it does |
| --- | --- |
| LinuxCNC | On its stepper machines "the motors run open-loop (no feedback comes back from the motors)" ([Stepper Configuration](https://linuxcnc.org/docs/html/config/stepper.html)). The step generator's `position-fb` pin is "The current position, in length units", and its function `capture-position` "Captures position feedback value from the high speed code and makes it available on a pin" ([stepgen](https://linuxcnc.org/docs/html/man/man9/stepgen.9.html)) |
| Grbl | Its position is `sys_position`, "Real-time machine (aka home) position vector in steps" ([system.h](https://github.com/gnea/grbl/blob/master/grbl/system.h)) |
| Marlin | "Normally M114 reports the 'projected position' which is the last position Marlin was instructed to move to", and with the `R` option the position "comes directly from the steppers in the midst of motion" ([M114](https://marlinfw.org/docs/gcode/M114.html)) |

All three take the position from the steps they issued. None of them fits a torque curve against that position, as a reading does here; whether the step count is good enough for that is what the test on the breadboard shows.

What changes while the stand-in is in use:

| Item | With the angle sensor | With the step count |
| --- | --- | --- |
| How it is chosen | The default | The robot setting `angle_src` at 1, read once when the robot starts. A missing AS5600 never selects it: that stays the fault `self_test` |
| `hello` | The sensor's name and resolution | Name `steps`, resolution 0.1125° (one microstep of 3,200 a turn), latency 0, and `"ferr_check":false` |
| Self-test of the angle sensor | Magnet status | Passes. The AS5600 is not read |
| Following error (stall detection, F7) | Checked every 1 ms | Off, and reported as off. The settings `step_sign` and `ferr_lim_mdeg` are not needed |
| After a reversal | Samples are marked until the encoder has moved 1° | Samples are marked until the commanded travel is 1° plus the setting `rev_play_mdeg`. Its default is 1.2°, the windup and play in Following error. Test T9 measures it |
| Latency used for pairing | `enc_latency_us` | 0: the counter is read at the moment of the sample and has no filter (my reasoning) |

Where the two choices of method come from:

- **Read once at start, changed by a restart.** ArduPilot marks its sensor choices this way: `RNGFND1_TYPE`, "Type of connected rangefinder", carries "Note: Reboot required after change" ([Copter parameters](https://ardupilot.org/copter/docs/parameters.html)). Klipper reads its hardware from a file at start: "Be sure to issue a RESTART command after every change to the config file to ensure that the change takes effect" ([Configuration checks](https://www.klipper3d.org/Config_checks.html)). The robot sends `restart_needed` when the setting differs from the source in use. The host's `restart` command does it (Host communication); the reset button on the Nano ESP32 and a power cycle do the same.
- **The play as a setting that acts at each reversal.** LinuxCNC has `BACKLASH`, "Backlash in machine units" ([INI configuration](https://linuxcnc.org/docs/html/config/ini-config.html)). Marlin "will add extra steps to one or more segments whenever a motor reverses direction" ([M425](https://marlinfw.org/docs/gcode/M425.html)). Both add steps. This firmware adds none: it waits until the play is taken up before it counts samples, which is the rule above with a longer travel.

What the stand-in costs:

1. **A stall or a slip raises no fault.** Every dial number after it is wrong by the lost angle, until the dial position is set again. The torque limit and the motion timeout still act, and since 11 Dec a torque limit fault clears the dial position (Dial position after a stall or a hard stop): a host test stalls the simulated motor below the torque limit and finds no fault and a reported angle 44° from the dial, and a second test finds the torque limit fault when the stop is harder.
2. **The driver's own stall detection does not fill the gap at measuring speed.** StallGuard4 "is developed for operation in conjunction with StealthChop", and "Very low motor velocities (for many motors, less than one revolution per second) generate a low back EMF and make the measurement unstable" ([TMC2209 datasheet](https://www.analog.com/media/en/technical-documentation/data-sheets/TMC2209_datasheet_rev1.09.pdf), sections 11 and 11.5). A measurement feed rate of 1 number a second is 0.01 rev/s on a 100-number dial.
3. **The windup and play stay in the angle.** The step count leads the dial by the windup in the direction of travel. A contact point approached from the left and one approached from the right can therefore be apart by up to the windup and play, about 1.2°, more than the angle sensor would show (my reasoning from the Following error table).

### No flash access while the motor turns

The earlier rule covered flash writes. Espressif's documentation extends it to reads.

- "For all SPI1 operations (read/write), caches are disabled during these operations by default" ([ESP-IDF SPI flash concurrency](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/peripherals/spi_flash/spi_flash_concurrency.html)). SPI1 is the bus of the main flash chip.
- While the caches are off, "all non-IRAM-safe interrupts will be disabled, and all other tasks are suspended. The other core will be polling in a busy loop" (same page).
- Erases "can take tens or hundreds of milliseconds to complete" ([ESP-IDF interrupt allocation](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/intr_alloc.html)).

The firmware applies this in seven ways:

1. All settings are read into memory at initialization.
2. One flash mutex guards every flash access. A mutex "is used to control access to a resource that is shared between two or more tasks" ([FreeRTOS kernel book, 8.3](https://github.com/FreeRTOS/FreeRTOS-Kernel-Book/blob/main/ch08.md)). The Procedure task holds it for the whole of every move. Every flash user takes it for one flash operation at a time: the Storage task, a settings save, Wi-Fi credentials arriving through Improv, a firmware update and the update confirmation.
3. The Storage task works only at standstill. File downloads to the host wait for the same condition.
4. Flash access at standstill with the driver enabled (between positions, in Holding and in Held) still suspends the sensor tasks while it lasts, so samples are missed. The flash user sets a flag for that time. While the flag is set, the checks that count missed or late samples are paused and the log marks the gap. The torque limit and the following error check act again on the first sample after it (my reasoning from the quotes above).
5. Stopping and Completing disable the driver before they save.
6. The Wi-Fi driver is told to keep its configuration in memory only (`WIFI_STORAGE_RAM`). Its default, `WIFI_STORAGE_FLASH`, stores "in both memory and flash" ([ESP-IDF Wi-Fi API](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/network/esp_wifi.html)). The firmware keeps the network name and password in its own settings.
7. Samples go to FRAM during motion. FRAM sits on its own SPI bus, and "there are no such constraints and impacts for flash chips connected to other SPI buses" (SPI flash concurrency page).

One flash user is outside the firmware's control. The Arduino core writes a USB upload to flash whenever the host sends one, in any state ([dfu\_callbacks.cpp](https://github.com/espressif/arduino-esp32/blob/master/variants/arduino_nano_nora/dfu_callbacks.cpp)). A USB upload during a run therefore ends the run the way a power loss does: the samples already in FRAM are kept, and the run can resume from its checkpoint after the restart.

### StealthChop automatic tuning and speed

StealthChop is the TMC2209's quiet chopper mode. Its automatic tuning has two steps, AT#1 at standstill and AT#2 in motion. AT#2 needs the motor to turn at typically 60 to 300 RPM ([TMC2209 datasheet](https://www.analog.com/media/en/technical-documentation/data-sheets/TMC2209_datasheet_rev1.09.pdf) rev 1.09, section 6.1, p. 39). The rapid speed is 144 RPM until a run has logged a running torque and at most 240 RPM (2.4 and 4 rev/s, see Speeds and accelerations), and the measurement feed rate is 0.3 to 0.6 RPM (my arithmetic from R4).

The chopper mode and a tuning move in the Starting state are therefore settings. The first torque logs decide them, not this document.

### SpreadCycle settings and motor current

SpreadCycle is the TMC2209's other chopper mode, "a cycle-by-cycle current control" ([TMC2209 datasheet](https://www.analog.com/media/en/technical-documentation/data-sheets/TMC2209_datasheet_rev1.09.pdf) rev 1.09, section 7, p. 49). The datasheet names Trinamic's application note [AN001](https://www.analog.com/media/en/technical-documentation/app-notes/an-001.pdf) (V1.03) as the "detail procedure" for its settings (p. 51). The note lists the TMC220X drivers on its first page.

- Settings: TOFF (off time), TBL (blank time), HSTRT and HEND (hysteresis) are robot settings. They start at the driver's own defaults, because "The SpreadCycle will provide superior microstepping quality even with default settings" (datasheet 7.1, p. 50).
- Ranges: a value is refused when it is set if its register field cannot hold it. TOFF is 1 to 15, TBL 0 to 3, HSTRT 0 to 7 and HEND 0 to 15 (datasheet pp. 33-34), and −1 keeps the driver's own value. The run current stops at the lower of the motor's rated current, 1.68 A ([motor drawing](https://www.omc-stepperonline.com/download/17HS19-1684D.pdf)), and the driver's full scale with the module's 110 mΩ sense resistors, 1,795 mA ([motor driver note](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/motor-driver.md), Current). The motor's rating is the lower, so 1,680 mA is the largest value accepted (10 Dec). Three reasons: Trinamic's guideline below tops out at 100% of nominal current; the drawing's 80 °C winding rise is given at the rated current and grows with the square of the current, to 91 °C at 1,795 mA; and the motor's stall torque bounds the hard-stop torque (see Torque limit). Its real-world cost is small: 2× a running torque is reached up to 0.185 N·m instead of 0.198 N·m, both above the federal specification's highest wheel-pack torque, 24 ozf·in = 0.169 N·m ([FF-L-2937](https://exwc.navfac.navy.mil/Portals/88/Documents/EXWC/DoD_Locks/PDFs/FF-L-2937.pdf) 3.12.3). The rule is MITRE's: "Reject any input that does not strictly conform to specifications" ([CWE-20](https://cwe.mitre.org/data/definitions/20.html)). Two controllers do it at the same moment: Klipper refuses a driver field outside its range when it reads its configuration ([tmc.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/tmc.py), `set_config_field`), and grblHAL returns `Status_SettingValueOutOfRange` when a setting is written ([settings.c](https://github.com/grblHAL/core/blob/master/settings.c), `validate_value`).
- Pairs (added 28 Nov, asked for by the dashboard; Stuart: "Whatever best practice says"): the datasheet rules out two combinations, TOFF 1 "use only with TBL ≥ 2" and "Effective HEND+HSTRT ≤ 16" (pp. 33-34). A `set` or `unset` that would leave such a pair is refused with `conflict:` and the other setting with the value it has, for example `conflict:sc_tbl=0`. The check is made on the settings as they would stand after the one change, which is when the configuration standard for network devices checks its rules between values: "these constraints MUST be enforced at the end of the <edit-config>" ([RFC 7950](https://www.rfc-editor.org/rfc/rfc7950.txt), 8.3.3). Its cost is an order: from TOFF 3 with TBL 0 to TOFF 1 with TBL 2, TBL has to change first. A valid order always exists between two valid pairs, because each rule can be met by changing first the setting that moves away from the limit (my reasoning from the two rules). The refusal names the other setting so the dashboard can say which to change first. A setting left at −1 is checked with the chip's own value, which the firmware reads from the chip at that moment (register OTP\_READ). If the chip does not answer, the value from the last read since start-up is used. If it has never answered, a rule that needs that value is left to Start, where the driver checks every setting again (`driver_settings`). I found no source for this last case: Klipper writes every field itself and has no chip values to wait for ([tmc2209.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/tmc2209.py)), and RFC 7950 has no value that is unknown at the time of the check.
- One difference from Klipper: it lowers a run current above the driver's full scale to full scale without a message ([tmc2130.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/tmc2130.py), `_calc_current_bits`). The robot refuses the value, because the rapid speed is worked out from the run current setting (see Speeds and accelerations), so the setting must be the current the motor gets (my reasoning).
- Why robot settings: the note's procedure changes a value, runs the motor and repeats, and "one or more iterations might be taken" (AN001, section 2). A robot setting changes from the host without a firmware build (see Settings storage).
- Which speed counts: the note's low velocity range is "slow, a few microsteps per second", where "the microstep performance is most important for equidistant steps" (AN001, Table 1). The measurement feed rate is 16 to 32 microsteps per second (F1). Tuning is therefore judged at the measurement feed rate first, then at the rapid speed (my reasoning).
- How it is judged: the note checks "motor vibrations at different velocities" and "microstep equidistance at very low velocities" (AN001, 2.2). The torque log of a slow move is the robot's record of that vibration (my reasoning).
- Run current: "As a guideline operate a stepper at 50% to 100% of nominal current" (AN001, Table 1). For the motor's 1.68 A rating that is 0.84 to 1.68 A (my arithmetic).
- Hold current: to keep a microstep position at standstill, "the motor current cannot be reduced to zero, but typically to 25% to 75% of operating current" (AN001, 2.4).

The tuning is part of bring-up step 5 in Next steps. It is needed only if the first torque logs choose SpreadCycle.

## State machine

The firmware has one state machine with PackML states, commands and nesting. A fault from any state leads to Aborted, and only the Clear command leaves it. The phases of the manipulation procedure are sub-states of Execute.

Diagram (state machine · PackML states and commands): see the [readable page](https://claude.ai/artifact/YcKEYFyJ2TpSfynVkuuHb6).

Abort can come from any state inside Cleared, and Stop from any state inside Running. The firmware raises Abort itself on a fault.

### PackML nesting

PackML defines three nested levels ([OPC 30050, 6.3.6](https://reference.opcfoundation.org/specs/OPC-30050/6.3.6), [6.3.7](https://reference.opcfoundation.org/specs/OPC-30050/6.3.7), [6.3.8](https://reference.opcfoundation.org/specs/OPC-30050/6.3.8)).

1. Top level: Aborting, Aborted, Cleared. "The ABORTING state can be entered at any time in response to the Abort command or on the occurrence of a machine fault." "The machine can only exit the ABORTED state after an explicit Clear command."
2. Inside Cleared: Clearing, Stopped, Stopping, Running.
3. Inside Running: Resetting, Idle, Starting, Execute, Holding, Held, Unholding, Completing, Complete, and three Suspend states.

The firmware codes this as a hierarchical state machine. An event that a nested state does not handle "is automatically handled at the higher level context" ([Barr Group, hierarchical state machines](https://barrgroup.com/embedded-systems/how-to/introduction-hierarchical-state-machines)). Abort and Stop are therefore each written once, at the level where PackML defines them.

### States

The firmware reports each state by its PackML name and its state value from [OPC 30050 Annex B, Table B.1](https://reference.opcfoundation.org/specs/OPC-30050/annex-b).

| PackML state | State value | What the firmware does | Motor driver |
| --- | --- | --- | --- |
| Stopped | 2 | Waits. At power-up: loads settings and copies any samples left in FRAM to flash | Disabled |
| Resetting | 15 | Runs the self-test: driver communication, encoder magnet status, load cell noise (U2). "No hazardous motion should happen in this state" (6.3.8) | Disabled |
| Idle | 4 | Waits for Start. Settings changes and firmware update happen here | Disabled |
| Starting | 3 | Opens the run log with the driver still disabled (Saving a run as built), then enables the driver and tares the load cell | Enabled |
| Execute | 6 | Runs the procedure phases (next section) | Enabled |
| Holding | 10 | Ends the current reading with a controlled stop and saves a checkpoint | Enabled |
| Held | 11 | Waits for Unhold. During-run settings may change | Enabled, holding the dial at standstill |
| Unholding | 12 | Repeats the self-test and compares the dial angle with the checkpoint | Enabled |
| Completing | 16 | Disables the driver, then writes the result and copies FRAM to flash | Enabled, then disabled |
| Complete | 17 | Keeps the result on show until Reset | Disabled |
| Stopping | 7 | Controlled stop, then driver disabled, then checkpoint and copy FRAM to flash | Enabled, then disabled |
| Aborting | 8 | Uncontrolled stop (stop category 0, see Faults and stop). Records the fault | Disabled |
| Aborted | 9 | Holds the fault until Clear | Disabled |
| Clearing | 1 | Checks that the fault condition is gone, then goes to Stopped | Disabled |

The torque limit, the following error check and the sensor fault checks run in every state where the driver is enabled. Flash access follows the flash mutex (see No flash access while the motor turns).

Annex B recommends the state name itself as the English display name. The dashboard documents use other words for some states: Ready for Idle, Paused for Held, Fault for Aborted, Self-check for Resetting ([control-screen review](https://claude.ai/artifact/6HyeS3oPJsQHrruJ18SEAC)). The firmware sends the PackML name and value, and the display name stays a dashboard decision.

The three Suspend states are not used. PackML reserves them for "conditions external to the unit/machine", such as a blocked production line (6.3.8). A machine may leave out states it has no use for ([Beckhoff, PackML overview](https://beckhoff-usa-community.github.io/SPT-Libraries/Getting_Started/PackML%20Overview.html)).

### Unit modes

PackML groups states into unit modes: "a manual mode may be used when the unit is being manually controlled for troubleshooting" ([OPC 30050, 4.2.4](https://reference.opcfoundation.org/specs/OPC-30050/4.2.4)). The firmware has two.

| Unit mode | Used for | States |
| --- | --- | --- |
| Production | A run | All states in the table above |
| Manual | Jog, Set zero, Go to number, one reading, and the Manual cycles (below) | The same, without the Hold and Complete states |

- Every mode must support "Aborted, Stopped, Idle, and Execute. Of these states only Aborted and Stopped allow for a mode change" ([Beckhoff, PackML overview](https://beckhoff-usa-community.github.io/SPT-Libraries/Getting_Started/PackML%20Overview.html)). The firmware accepts a mode change in Stopped.
- In Manual mode, Execute is the only state that accepts jog and Set zero. The driver is enabled there, with the same torque limit, following error check and fault reaction as in a run.
- The firmware reports the unit mode with every state.

**Evidence for a Manual mode of its own (revised 28 Nov).** The sources agree that jogging is kept apart from a run. They differ on whether it needs a mode change.

| Source | Kind | What it says |
| --- | --- | --- |
| PackML | Standard for this state model | Manual is one of its example modes. "The states that a unit can be in depends on the mode", and its maintenance example leaves out the Complete state, as the robot's Manual mode does ([OPC 30050, 4.2.4](https://reference.opcfoundation.org/specs/OPC-30050/4.2.4)) |
| NFPA 79, the US counterpart of IEC 60204-1 | Standard for machine controls | "Mode selection by itself shall not initiate machine operation. A separate action by the operator shall be required" (9.2.3.2, quoted by [Industrial Monitor Direct](https://industrialmonitordirect.com/blogs/knowledgebase/nfpa-79-9232-and-bs-en-60204-12006-requirements-for-machine-mode-selection-and-start-initiation); the standard itself is not free) |
| Axelent safety book | Machine safety guidance | "Hold-to-run can only be used in a separate, selectable control mode. It must not be part of an automatic operating cycle" ([Axelent](https://www.axelent.com/safety-book/machine-safety/safe-enabling-solutions/)) |
| CNC machine controls | Analog: CNC machine tools | The mode switch has a manual group: "The physical positions of the mode switch that are included as manual modes include manual or jog, handwheel, and reference return" ([Modern Machine Shop](https://mmsonline.com/articles/key-cnc-concept-8the-modes-of-machine-operation)) |
| Grbl | Analog: stepper motion firmware on a microcontroller | Jogging is a state of its own. "A jog command will only be accepted when Grbl is in either the 'Idle' or 'Jog' states" ([Grbl jogging](https://github.com/gnea/grbl/blob/master/doc/markdown/jogging.md)) |
| LinuxCNC | Analog: open machine controller | Three task modes, `MODE_MDI`, `MODE_AUTO` and `MODE_MANUAL` ([Python interface](https://linuxcnc.org/docs/html/config/python-interface.html)). Jog commands are accepted in Manual mode, and in Auto mode only while no program runs; otherwise: "can't do that (%s) in auto mode with the interpreter reading" ([emctaskmain.cc](https://github.com/LinuxCNC/linuxcnc/blob/master/src/emc/task/emctaskmain.cc)) |

- Where they agree: no source lets a jog run during a program, and the firmware accepts jog only in Manual mode. A mode change alone starts nothing: the firmware changes mode only in Stopped, and motion needs Reset and Start after it, which meets NFPA 79 9.2.3.2.
- Where they differ: Grbl and LinuxCNC start a jog from their idle state with no mode change. PackML, the CNC mode switch and the Axelent guidance put manual motion in a mode of its own. The difference follows from what idle means. Grbl may keep its motors powered in Idle ("you can keep all axes always enabled by setting `$1=255`", [Grbl settings](https://github.com/gnea/grbl/blob/master/doc/markdown/settings.md)). In this firmware Idle always has the driver disabled (States table), so a jog from Idle would break that rule.
- Decision: kept as designed. It has no real-world downside found: the dashboard sends Stop, the mode change, Reset and Start before the first jog by itself, so you see one Jog control either way.

### Manual cycles

A Manual cycle is one step of the manipulation procedure that a Manual-mode command runs on its own, so that each step can be tried by hand on a lock before a run uses it (Stuart, 8 Dec: "manual control of stepper/lock (e.g. go to number, test specific combo, find contact points, count wheels, etc)").

| Command | The step | Event |
| --- | --- | --- |
| `try` | One trial combination with its Final turn, as phase 1 dials each one | `trial` with `"ph":0` |
| `position` | One position with the wheels on the numbers given: the Reset or the combination, the turn into the contact region, and the readings of both contact points with the run's repeats, short back-off and false-contact checks, as a Mapping position | `position` with `"ph":0` |
| `wheel_count` | The wheel count of phase 3 | `wheel_count` |

- **The same code as a run.** The procedure (`procedure.h`, `Procedure::startCycle`) gives the cycle's moves as it does in a run, and `machine_cycle.cpp` carries them out as `tickProcedure` does. What is tried by hand is what a run does.
- **Where it ends.** Where a run would go on to its next step, the cycle ends with `cycle` `"end":"complete"`. Where a run would hold and ask, the cycle ends with the cause, because Manual mode has no Hold: `reading_rejected`. The wheel count never holds outside a run. A hard stop leaves the dial at the stop, with the driver on, in Execute.
- **The host commands it.** Like a manual move, a cycle stops when the host goes quiet (`heartbeat`), and Stop ends it (`stopped`). Another manual command meanwhile is refused with `busy`.
- **What it leaves.** The run's list of trial combinations stays as it is. A Manual session stores no procedure state in the checkpoint (Saving a run as built), so a run in progress resumes from its own checkpoint after a session with cycles.

Evidence. Machine controls run a stored measuring cycle from the operator's manual entry as one command. A Renishaw probing cycle is called on a CNC control's manual data input line, for example `G65 P9812` for the web measuring cycle, which "measures along a single axis using two contact points" ([Renishaw Inspection Plus web cycle notes](https://industrialmonitordirect.com/blogs/knowledgebase/configuring-renishaw-omv-inspection-plus-web-measurement)); a position is the same measurement on the dial. LinuxCNC's Touchy screen "can invoke O-word macros using the MDI interface" ([Touchy](https://linuxcnc.org/docs/html/gui/touchy.html)). Klipper's `PROBE_ACCURACY` "will run the probe ten times" from the console ([Klipper, probe calibration](https://www.klipper3d.org/Probe_Calibrate.html)). PackML's Manual mode is for a unit "manually controlled for troubleshooting" ([OPC 30050, 4.2.4](https://reference.opcfoundation.org/specs/OPC-30050/4.2.4)). Two other ways were weighed. The laptop could chain `goto` and `read` itself, but a manual move cannot detect the hard stop or count the wheels, and the laptop would hold a second copy of the dialing sequence. A run limited to some phases cannot take the numbers to test.

The first version of this document put jog and Set zero in Idle, which left Idle with the driver sometimes enabled. A note goes to the dashboard work: before the first jog the dashboard now sends Stop, the mode change, Reset and Start, and the reverse before a run. What you see on the screen does not have to change.

### Commands

| Dashboard control | PackML command | Accepted in | Result |
| --- | --- | --- | --- |
| Start | Start | Idle | Starting, then Execute |
| Pause | Hold | Execute | Holding, then Held |
| Resume, while Held | Unhold | Held | Unholding, then Execute |
| Stop | Stop | Any state inside Running | Stopping, then Stopped |
| Stop, pressed again in Stopping | None | Stopping | Driver disabled at once ([control-screen review](https://claude.ai/artifact/6HyeS3oPJsQHrruJ18SEAC)) |
| Jog, Set zero, Go to number, one reading, Try combination, Read contact points, Count wheels | None. They are the activity of Execute in Manual mode | Execute, Manual mode | The move or Manual cycle runs. The host heartbeat timeout applies, and to a jog the hold-to-run timeout |
| None. The dashboard sends it around the dial position step | Mode change | Stopped | The unit mode changes |
| Clear fault | Clear | Aborted | Clearing, then Stopped |
| Resume, after a stop or a fault | Reset, then Start | Stopped | Resetting, then the run continues from its checkpoint. The dashboard sends one command, `run_resume`, and the robot issues both (Resume as built) |
| End run | Reset | Stopped, Complete. In Production mode it ends a run in progress (Resume as built) | Resetting, then Idle |

The firmware issues two commands by itself:

- Abort, on any fault. "The Hold and Stop commands are issued by the operator, while the Abort command is given by the code" (Beckhoff).
- Hold, when a condition inside the robot needs a pause, such as a save to flash that failed (the FRAM log reaching 75% full was the example here until 29 Nov; that save is now taken without a hold, see Saving a run as built). "The decision to hold may be made automatically by the unit/machine itself or by an operator" (6.3.8). It issues Unhold by itself when the condition clears. The state line of Holding and Held carries the cause as `why`: `command` for the host's hold command, `reading_rejected` for the robot's own hold after a rejected reading (added 28 Nov), `flash_full` and `save_failed` for a save that failed (added 29 Nov). PackML keeps the same fact as the stop reason, "the first event captured during an abort, held, suspended or stop event" ([OPC 30050, 6.3.4](https://reference.opcfoundation.org/specs/OPC-30050/6.3.4)). RepRapFirmware, a motion controller that reports to a host as the robot does, sends its host the cause of each pause: `user`, `gcode`, `filamentChange`, `trigger`, `heaterFault`, `filamentError`, `stall`, `lowVoltage`, `driverError` ([PrintPausedReason.h](https://github.com/Duet3D/RepRapFirmware/blob/3.6-dev/src/Platform/PrintPausedReason.h)). Grbl reports only how far a hold has got, `Hold:0` and `Hold:1`, and gives a cause only for its safety door ([Grbl interface](https://github.com/gnea/grbl/blob/master/doc/markdown/interface.md)). An abort already has its fault record, and only the host stops the robot, so those two states need no cause.

Reset also runs by itself once at power-up, so the robot goes from Stopped through Resetting to Idle without a command (U1). With a run in progress it does not: the robot waits in Stopped (Initial state).

A command sent in a state that does not accept it is refused with a reason in the `ack` message. The standard and the analogs agree on this. PackML's own command methods return `Bad_InvalidState`, "The operation cannot be completed because the Object is closed, uninitialized or in some other invalid state" ([OPC 30050, 6.7](https://reference.opcfoundation.org/specs/OPC-30050/6.7), for example Start in Table 43). Grbl's error 8 is "Grbl '$' command cannot be used unless Grbl is IDLE" ([Grbl interface](https://github.com/gnea/grbl/blob/master/doc/markdown/interface.md)). LinuxCNC answers "can't do that (%s) in auto mode with the interpreter idle" ([emctaskmain.cc](https://github.com/LinuxCNC/linuxcnc/blob/master/src/emc/task/emctaskmain.cc)).

### Initial state

PackML leaves the initial state open: "typically the state machine uses either the Aborted or Stopped State as an initial State" (6.3.6). The firmware picks by the reset reason, which `esp_reset_reason()` reports ([ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/misc_system_api.html)).

| Reset reason | Initial state |
| --- | --- |
| Power-on with no run in progress | Stopped, then Resetting and Idle |
| Power-on with a run in progress (power loss) | Stopped, with Resume and End run offered. Automatic resume is a setting, default off ([controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf)). Switched on, it is the one case where motion starts without a command (F10) |
| Software restart, `ESP_RST_SW`: after a firmware update, a USB upload or a rollback | As for power-on, in Production mode |
| Watchdog reset, panic or brownout | Aborted, with the reset reason as the fault |
| Any other reset reason | Aborted, with the reset reason as the fault |

**Evidence for treating an unexplained restart as a fault (28 Nov).** On the ESP32-S3 the other reasons are a wake from deep sleep, which the firmware never enters, a reset by the USB peripheral (`ESP_RST_USB`) and `ESP_RST_UNKNOWN` ([reset\_reason.c](https://github.com/espressif/esp-idf/blob/master/components/esp_system/port/soc/esp32s3/reset_reason.c)). The firmware asked for none of them.

| Source | Kind | What it says |
| --- | --- | --- |
| ISO 12100:2010 | Standard for machine risk reduction | Has a clause of its own, 6.2.11.4, "Restart following power failure/spontaneous restart" (listed by [ABB](https://help.plc.abb.com/sf_emergencystop.html)). The text is sold and was not read |
| Memfault | Analog: reboot tracking for embedded devices | Lists "The CPU reset pin was toggled" among the expected reasons, and as unexpected "kMfltRebootReason\_UnknownError: Flags an unexpected reset path, like the CPU reset without any reboot logic being invoked" ([reboot reasons](https://docs.memfault.com/docs/platform/reference-reboot-reason-ids)) |
| Klipper | Analog: printer host and its microcontroller | A microcontroller that starts again on its own shuts the printer down: "MCU '%s' spontaneous restart" ([mcu.py](https://github.com/Klipper3d/klipper/blob/master/klippy/mcu.py)) |
| Grbl | Analog: stepper motion firmware on a microcontroller | Alarm 3: "Reset while in motion. Grbl cannot guarantee position. Lost steps are likely. Re-homing is highly recommended." ([Grbl interface](https://github.com/gnea/grbl/blob/master/doc/markdown/interface.md)) |

- Where they agree: a restart the firmware did not ask for ends in a state that needs your action, because what the firmware knew about position is gone.
- Where they differ: Grbl raises its alarm only for a reset during motion. Klipper and Memfault count every unexplained restart. The firmware does as Klipper does, so an unexplained restart in Idle also ends in Aborted.
- Decision: kept as designed. Its real-world cost is one Clear after such a restart in Idle.

## Manipulation procedure

The procedure is the contact-point graphing method in the [design document](https://claude.ai/artifact/9Q9X86SykJi6WSMuqWM3oy), from [Blaze 2004, section 3.3.3](https://www.mattblaze.org/papers/safelocks.pdf). The firmware runs it as a sequence of phases inside the Execute state. This section sets how the firmware structures the method and does not change it.

### Phases

| Phase | What the robot does | Ends when |
| --- | --- | --- |
| 1. Trial combinations | Dials each trial combination in the run settings (U8) | The final turn ends at a hard stop, which means the lock is open, or the list is finished |
| 2. Contact region | Parks all wheels, turns into the drive cam gate and takes a reading of the left and right contact points | Both contact points are found |
| 3. Wheel count | Starts opposite the contact region, turns 6 times in one direction and counts the steps in running torque | A count is found. If the steps are unclear, the profile's default count is used and the result is flagged (U6) |
| 4. Mapping | At each of 40 positions (0, 2.5, 5 … 97.5): parks all wheels on the position, then takes a reading. A position inside a reading's travel would be pushed by the reading itself, so there the robot dials p, …, p, q: every wheel but the last on the position p, and the last wheel on q, the number opposite the contact region. Blaze, p. 26: "the last wheel could simply be moved out of the way to a fixed position before readings are taken" ([dialing procedure note](firmware/dialing-procedure.md), "4. Mapping") | 40 positions are done |
| 5. Narrowing | Finds the low point, the position where the contact region is narrowest. Takes readings at the 11 whole numbers within ±5 of it | 11 positions are done |
| 6. Wheel identification | Dials three test combinations, each with the low point on two wheels and a distant number on the third | The wheel that owns the gate is known |
| 7. Remaining wheels | Holds the found wheel at its gate and repeats phases 4 to 6 for the others | All numbers but one are known |
| 8. Last number | Dials trial combinations with the last number at every 2.5, then, if none opens, at the 40 numbers halfway between ([procedures](firmware/procedures.md), "Searching the last number") | The final turn ends at a hard stop, or every number is tried |

The phase names Mapping, Narrowing and Wheel identification, and the words reading, position, contact region and low point, are the lock-trade terms listed in the [control-screen review](https://claude.ai/artifact/6HyeS3oPJsQHrruJ18SEAC). Earlier documents call a reading a sweep and a position a start position.

The firmware holds no built-in list of trial combinations. The host sends the list with the run settings.

### Moves

Every phase is built from four moves.

| Move | What it is | Speed |
| --- | --- | --- |
| Reset | Wheel count + 1 full turns, ending on a number, so that every wheel is parked there. The direction is the first number's when a combination follows. When all wheels are read on one number it is against the opening direction, so that the turn to the contact region moves no wheel ([dialing procedure note](firmware/dialing-procedure.md), "The four moves"). On the Sparrows vault: "Reset the dial by turning it CCW at least four complete turns" (manual p. 3, quoted in the control-screen review) | Rapid speed |
| Go to number | A turn to a dial number, with a set direction and number of full turns | Rapid speed |
| Reading | One measurement of the left and right contact points (next heading) | Measurement feed rate |
| Final turn | The last turn of a trial combination, in the opening direction, watched for a hard stop | Measurement feed rate |

Every direction comes from one lock-profile setting, the opening direction: the last number is dialed against it, and directions alternate back to the first number ([dialing procedure note](firmware/dialing-procedure.md), "The dialing sequence"). Blaze (p. 15), the Sargent & Greenleaf and AMSEC dialing instructions and the Sparrows manual (p. 10) give the same sequence for a three-wheel lock, and Sargent & Greenleaf's four-wheel instructions start to the right and still open to the right. The Sparrows manual's one clockwise reset (p. 6) fits the rule: it parks the wheels so that the next counterclockwise turn carries only wheel 3. An earlier version of this section made the direction of each phase a setting.

### One reading

These steps are the design document's "How the robot reads one contact point".

1. Go to the middle of the contact region.
2. Turn at the measurement feed rate toward one side of the drive cam gate. Every sample carries dial angle and load. The turn ends as set out in What ends a reading. After the reversal, samples are marked as not for fitting until the encoder has moved 1° (see Backlash at reversals).
3. Fit one line to the free-running samples and one to the rising samples. The breakpoint where they meet is the contact point. This is segmented regression ([Muggeo, segmented](https://search.r-project.org/CRAN/refmans/segmented/html/segmented.html)).
4. Back off and repeat. The number of readings per contact point is a setting, 3 to 5 in the design document. Keep the median. With the short back-off (run setting `rd_bo_mdeg`, 5° to start with) the first reading on a side only locates the contact point, and each repeat starts the reversal zone plus that free-running line before it; the median is of the repeats (`firmware/dialing-procedure.md`, "Short back-off").
5. Repeat on the other side. Store the position, the left contact point and the right contact point.

### What ends a reading

A reading of a run goes on for a confirmation travel of 0.5° past the stop rise described here (run setting `rd_confirm_mdeg`; `firmware/dialing-procedure.md`, "False contact points"). A reading ends when the load has risen a set amount above that reading's own free-running level. The starting value is 2 mN·m. The earlier documents did not say what ends the slow turn, and you asked for best practice (28 Nov).

**Requirement.** The turn must end at the same place on the torque rise every time, whatever the lock's free-running drag is. Blaze: "The important thing here is consistency; given the same lock and wheel pack state, one must be able to recognize the contact point as being at the same point every time" ([Blaze 2004](https://www.mattblaze.org/papers/safelocks.pdf), p. 26). Running torque on federal-specification locks is 0.13 to 0.17 N·m (design document), a spread of 40 mN·m. The rise to detect is about 2 mN·m.

**What the closest instruments do.** Each one approaches a contact slowly and has to decide when to stop.

| Instrument | Why it is close | What ends its approach |
| --- | --- | --- |
| Klipper load cell probe (3D printer bed probing) | Same parts: stepper motor, HX711-family load cell amplifier, microcontroller. Same two-line fit | "When a homing move starts the endstop tares itself with the current reading from the load cell. `trigger_force` is measured from that tare value." A separate limit, `force_safety_limit`, is "the maximum absolute force, relative to `reference_tare_counts`" ([Klipper, Load Cell](https://www.klipper3d.org/Load_Cell.html)) |
| Atlas Copco tightening controller | Same signal: torque against angle, with a running torque before the rise | "The torque compensation point is set by referring back to a specified angle from Rundown complete and calculating a value for the torque used during rundown", which is then added to the target torque ([Power Focus 8, Torque Compensation](https://picontent.atlascopco.com/cont/external/short/html/Power_Focus_8/en-US/61335179.html)) |
| Atomic force microscope, force curve | A slow approach to contact on a baseline that drifts | Relative trigger: "relative to the data at the right of the plot where the cantilever is typically undeflected ... the total force is maintained, even as the system drifts". Absolute trigger: "as the system drifts ... total force increases" ([Bruker NanoScope help](https://www.nanophys.kth.se/nanolab/afm/icon/bruker-help/Content/Force%20Imaging/Mode%20Parameter%20List.htm)) |
| CNC touch probing, G38.2 | A motion controller's move to contact | "probe toward workpiece, stop on contact, signal error if failure". "If the probe is not tripped before the destination is reached G38.2 and G38.4 will signal an error" ([LinuxCNC](https://linuxcnc.org/docs/html/gcode/g-code.html#gcode:g38)) |
| Kaba-Mas automatic dialer (patent application) | Same task: reading contact points on a safe lock | No force level. It starts "approximately four dial positions from the contact point" and moves "toward the contact point at predetermined acceleration and velocity settings"; a vibration sensor picks up the contact ([US 2005/0261804 A1](https://patents.google.com/patent/US20050261804A1/en)) |

**Options, with this rig's numbers.**

| Option | Result |
| --- | --- |
| A. A fixed level above the run tare (the first code) | Fails. The level has to sit above the drag, and the drag is not known to better than 40 mN·m. At a contact slope of 0.55 mN·m/°, the gentlest the design accepts at 0.75 number/s (T4), that is 40 ÷ 0.55 = 73° of dial travel |
| B. A rise above the reading's own baseline (Klipper, Atlas Copco, the microscope's relative trigger) | Works. Calculation below |
| C. A continuous tare, which is a high-pass filter (Klipper's optional drift filter) | Fails here. The rise is slow: 0.55 mN·m/° × 3.6°/s = 2 mN·m/s. Behind a 0.5 Hz filter, Klipper's suggested starting value, a ramp settles at rate ÷ (2π × 0.5 Hz) = 0.63 mN·m, 6 times the noise, and stays there, so there is no long rising line to fit. Klipper warns that the filter can "filter out a probe event" |
| D. A fixed travel from a known start (Kaba-Mas) | Needs the contact point before the reading. In phase 2 it is not known. The torque at the end of the turn is not set by anything |

**Calculation for B.** Inputs from the design document: noise 0.11 mN·m RMS per sample, one sample every 0.045° at 1 number/s, slope 0.55 mN·m/°, and the pass mark of test T3, a standard deviation of 0.13° or less (R6, revised 28 Nov). The slope is on the safe side: at 1 number/s the design asks for 0.6 mN·m/°. I simulated 2,000 readings for each stop rise and fitted them with the firmware's fit.

| Stop rise | Standard deviation of the contact point | Dial travel past the contact point |
| --- | --- | --- |
| 0.5 mN·m | 1.78°, fails | 0.8° |
| 1.0 mN·m | 0.098° | 1.7° |
| 1.5 mN·m | 0.078° | 2.6° |
| 2.0 mN·m | 0.067° | 3.5° |
| 3.0 mN·m | 0.059° | 5.3° |

At 2 mN·m the result is 1.9 times inside the pass mark, the rise is 18 times the noise, and the dial goes about 1 number past the contact point. A larger rise gains little. At a steeper slope of 2 mN·m/° the same setting gives 0.030° and 1° of travel. The simulation assumes white noise and 5° of free-running travel before the contact point (my assumptions). The design document's own R6 figure, 0.129° at 0.6 mN·m/°, comes from shorter lines: 1° of free running and 1.5° past the contact point. With this section's lines the same slope gives 0.063°. It leaves out drag ripple, which test T5 measures. Test T3 on the real lock sets the final value. The script is `firmware/tools/reading_stop_check.py`.

**Rules.**

- Baseline: the mean load over the first 1° of dial travel after the reversal zone. At 1 number/s that is 22 samples and 17 cycles of 60 Hz mains. Klipper averages its tare over 4 mains cycles "to cancel power line noise" ([Klipper, Configuration reference](https://www.klipper3d.org/Config_Reference.html#load_cell_probe)). The noise of the mean is 0.11 ÷ √22 = 0.023 mN·m.
- The reading ends at the first sample that differs from the baseline by the stop rise. The stop rise is a run default, sent with Start.
- The torque limit stays as it is, measured from the reference tare value. It is the separate protection that Klipper calls `force_safety_limit`.
- A reading that reaches the end of its travel without the rise has found no contact point. It is not fitted and not repeated: the robot holds at once and reports `reading_rejected` (changed 28 Nov; before, it repeated the reading 3 times). The same move would end the same way, and motion controllers report a probing move that met nothing at once. Grbl, alarm 5: "Probe fail. Probe did not contact the workpiece within the programmed travel for G38.2 and G38.4" ([Grbl alarm codes](https://github.com/gnea/grbl/blob/master/doc/csv/alarm_codes_en_US.csv)). LinuxCNC: "If the probe is not tripped before the destination is reached G38.2 and G38.4 will signal an error" ([LinuxCNC G-codes, G38.n](https://linuxcnc.org/docs/html/gcode/g-code.html#gcode:g38)). Klipper: "No trigger on %s after full movement" ([Klipper homing.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/homing.py)). These fit because each is a controller whose probing move runs until a sensor trips, as a reading does.
- A reading whose fit is rejected is repeated up to 3 times, and then the robot holds and asks. Marlin's retry option for bed probing: "Stop after G29_MAX_RETRIES attempts", with `#define G29_MAX_RETRIES 3` ([Marlin Configuration_adv.h](https://github.com/MarlinFirmware/Marlin/blob/bugfix-2.1.x/Marlin/Configuration_adv.h)). The Voron 2.4 printer's published configuration sets `samples_tolerance_retries: 3` ([Voron 2.4 Octopus configuration](https://github.com/VoronDesign/Voron-2/blob/Voron2.4/firmware/klipper_configurations/Octopus/Voron2_Octopus_Config.cfg)). Klipper's own default is 0, "which causes an error to be reported on the first sample that exceeds samples_tolerance" ([Klipper configuration reference, probe](https://www.klipper3d.org/Config_Reference.html#probe)). These fit because each repeats a touch measurement whose result failed a quality check. Their check is the spread between samples, and the robot's is the fit of one reading.
- The travel of a reading has to cover the distance to the contact point plus stop rise ÷ slope.
- The torque on the lock at the end of a reading is drag + stop rise + overshoot. The overshoot is one sample of travel, 0.045° (0.025 mN·m at the gentlest slope), plus the stopping distance, which the acceleration setting fixes. Klipper: "There is always some overshoot of this value".
- The fit needs at least 3 samples on each line. Two points always lie exactly on a line, so 3 is the fewest that can show a bad fit. Klipper's fit has the same minimum: "at least 3 samples each below and above the contact point are required".

### Where the fit runs

- The robot fits each reading itself, because the next move depends on the result and the host may be away (F8).
- The fit runs in the Procedure task, outside the time-critical tasks. The controller document budgets about 5 ms per fit in software double precision ([controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf)).
- The host repeats the fit with the piecewise-regression package, which also gives the standard error of the breakpoint ([dashboard document](https://claude.ai/artifact/VrA8VVpLCVSadChkMRLEP4)).
- Recorded readings are run through both fits before the robot's results are trusted (controller document). The host-side test for this is in Module structure and testing.

### Checkpoints and resume

- The firmware saves a checkpoint after each position, while the motor is stopped: finished positions, settings, dial position offset and the sequence number of the last saved sample ([dashboard document](https://claude.ai/artifact/VrA8VVpLCVSadChkMRLEP4)).
- "Each reading is independent" (Blaze, quoted in the design document), so a run resumes at the first unfinished position (D8 in the dashboard document).
- Before it resumes, the firmware repeats the self-test and compares the dial angle with the checkpoint (U16). As built: Resume as built.

### Conditions the procedure handles

| Condition | Response | Source |
| --- | --- | --- |
| Wheel count unclear | Use the profile's default count and flag the result | U6 |
| A measured value disagrees with your override | Hold, and ask on the dashboard | U6 |
| Mapping or Narrowing shows no low point: the narrowest contact region does not stand out from the scatter of the Mapping's 40 widths (modified Z-score above 3.5) | Hold with the cause `no_low_point`. Resume maps the wheel pack again | [dialing procedure note](firmware/dialing-procedure.md), "4. Mapping" |
| Wheel identification shows no owner: no test combination, or more than one, reads high (above the level halfway between the Mapping's high level and the gate's width) | Hold with the cause `wheel_unclear`. Resume dials the test combinations again | [dialing procedure note](firmware/dialing-procedure.md), "6. Wheel identification" |
| A reading is rejected | Repeat it up to 3 times and report the reason. A reading with no contact point holds at once (see Rules, under One reading). The rejection thresholds are settings (F20). With the run setting `rd_defer` 1, a Mapping or Narrowing position or a test combination of Wheel identification that fails is left out and read again at the end of its phase; the robot holds at the third position in a row to fail, or when a position fails again ([dialing procedure note](firmware/dialing-procedure.md), "Defer") | U14 |
| Hard stop on a final turn | Result: opened. Go to Completing. The Final turn ends on a torque rise, as a reading does: the load has risen by the Final-turn stop rise (`fin_stop_unm`) above the turn's own baseline, the mean load over its first degree of watched travel. The driver stays enabled. While the setting is not set, the rise is half the room between that baseline and the torque limit; the half has no source and is preliminary, and the first logged opening on the vault sets the value. At the measurement feed rate the load at the stop rises at most 13 mN·m per sample, because the stepper motor's own stiffness is in series (calculation in the note), so the turn ends on the stop rise before the torque limit is reached | Design document, open detection; [dialing procedure note](firmware/dialing-procedure.md), "How the Final turn sees the hard stop" |
| In phases 4 to 7, the lock can open: the vault's installed lever opens on two numbers, and the Sparrows manual (p. 6) says "the points become extremely close the leaver has fallen into the gate: If you now rotate CW the VAULT will open" | Nothing tests for it yet (Stuart, 29 Nov: wait for on-target check 7, which shows the vault's sign). Until then the run goes on and such a lock opens on the first trial of phase 8 | [dialing procedure note](firmware/dialing-procedure.md), "Opening before phase 8" |
| Hard stop or torque limit in any other move | Abort | Faults and stop |

## Faults and stop

Every fault ends the same way: the step pulses stop, the motor driver is disabled, and the state machine stays in Aborted until you send Clear. The task that detects the fault does the first two itself. Hold, Stop and Abort are three different stops, and each matches one stop category of IEC 60204-1.

### Stop categories

| Command | IEC 60204-1 stop category | What the firmware does |
| --- | --- | --- |
| Hold | 2: "a controlled stop with power left available to the machine actuators" | Decelerates to standstill. The driver stays enabled and holds the dial |
| Stop | 1: "a controlled stop (see 3.11) with power available to the machine actuators to achieve the stop and then removal of power when the stop is achieved" | Decelerates to standstill, disables the driver, then saves |
| Abort, a second Stop, the hardware Stop button | 0: "stopping by immediate removal of power to the machine actuators (i.e. an uncontrolled stop)" | Stops the step pulses and sets the driver's ENN pin high. The hardware Stop button also opens the driver's 12 V supply, without any firmware |

The category definitions are from IEC 60204-1 as quoted by [Machinery Safety 101](https://machinerysafety101.com/2010/09/27/emergency-stop-categories/). The same page says category 2 "may only be used for operational or 'normal' stopping functions", so only Hold uses it.

ENN high is the TMC2209's own power-off: "The power stage becomes switched off (all motor outputs floating) when this pin becomes driven to a high level" ([datasheet](https://www.analog.com/media/en/technical-documentation/data-sheets/TMC2209_datasheet_rev1.09.pdf) rev 1.09, p. 10).

### Fault reaction

The reaction to a fault does not wait for the Procedure task. The task that detects the fault acts in this order:

1. It stops the step pulses with `forceStopAndNewPosition()`.
2. It drives the driver's enable line to its disabled level with `gpio_set_level()` ([ESP-IDF GPIO](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/peripherals/gpio.html)).
3. It sets the fault latch, a flag in the motor driver's HAL module. While the latch is set, that module refuses every enable and every move. Only the Clearing state resets it.
4. It sets the fault's bit in the Procedure task's notification value. Setting bits this way "allows a task notification to be used as a faster and lighter-weight alternative to an event group" ([FreeRTOS kernel book, chapter 10](https://github.com/FreeRTOS/FreeRTOS-Kernel-Book/blob/main/ch10.md)). A fault therefore never waits behind samples in the event queue, and it is not lost if the queue is full.
5. The Procedure task raises Abort, which records the fault and latches the state.

This order applies to every fault detected in the Load cell task or the Encoder task. A fault detected in the Procedure task gets steps 1 to 3 there, then Abort.

The latch is the firmware's own because the library's does not hold. After a forced stop FastAccelStepper refuses new commands only on its low-level interface: "The high-level API needs no call -- the ramp clears the latch itself on the next fill\_queue() pass" ([FastAccelStepper.h](https://github.com/gin66/FastAccelStepper/blob/master/src/FastAccelStepper.h)). The enable pin is also kept out of the library's hands, so the library cannot enable the driver again (my reasoning).

### Faults

| Fault | Detected in | Detection | Response |
| --- | --- | --- | --- |
| Torque limit exceeded | Load cell task | Sample further from the reference tare value than the limit, in either direction, every sample (12.5 ms) | Fault reaction by the Load cell task, then Abort. The dial position is cleared until Set zero (Dial position after a stall or a hard stop) |
| Following error (stall) | Encoder task | Pulse counter position minus encoder position over the following error limit, every 1 ms | Fault reaction by the Encoder task, then Abort. The dial position is cleared until Set zero (Dial position after a stall or a hard stop) |
| Load cell data fault | Load cell task | Repeated bad samples (the three checks in Reading the load cell amplifier), or no data-ready signal within a timeout. The Encoder task also raises it when the newest load cell sample is older than a set age | Abort |
| Encoder fault | Encoder task | AS5600 STATUS register: MD ("Magnet was detected") clear, ML ("magnet too weak") or MH ("magnet too strong") set ([datasheet](https://www.infineon.com/assets/row/public/documents/24/49/infineon-as5600-datasheet-en.pdf)); or an I²C error or timeout. The Load cell task also raises it when the newest encoder sample is older than a set age | Abort |
| Driver fault | Procedure task, polled every 1 s and before every move | TMC2209 DRV\_STATUS flags ot (overtemperature), s2ga and s2gb (short to ground), s2vsa and s2vsb (low-side short); GSTAT flags reset, drv\_err and uv\_cp (datasheet pp. 25, 38) | Abort. The overtemperature prewarning flag, otpw, is reported as a warning only |
| Driver communication fault | Procedure task | A register write that does not increase IFCNT, the driver's count of successful UART writes (datasheet pp. 19, 26), or a read with no answer | Retry, then Abort. If the Stop button is pressed, the fault is the Stop button instead (see Hardware Stop button) |
| Driver settings refused | Procedure task, in Starting and in Clearing | The driver checks every value before it writes a register ([motor driver note](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/motor-driver.md)). What is left after the checks at entry: two SpreadCycle values that the datasheet rules out together, where one of them is the chip's own value and the chip had not answered since start-up when the other was set, or where both were stored by a firmware older than the check at entry; or a stored run current above the driver's full scale | Abort with `driver_settings`. No register was written. The fault returns at Clear until the setting is changed, and robot settings change in Aborted |
| Step generator fault | Procedure task | The step pulse generator did not get its RMT channel or its pulse counter at start-up, so the driver cannot be enabled, or it refuses a move or a speed that the firmware asks for ([motor driver note](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/motor-driver.md), What the tasks must do, item 1) | Abort with `step_generator`. The cause is in the firmware or its set-up, not in the wiring, so it is kept apart from the driver communication fault |
| FRAM fault | Load cell task | A write that fails its check | Abort, because F9 no longer holds |
| Run file not made | Procedure task, in Starting | The Storage task could not make the run's file or save to it (`run_store`). The driver is not enabled yet. See Saving a run as built | Abort |
| Load cell zero or noise out of limit | Procedure task, in Starting | The tare further from the reference tare value than `lc_tare_tol` (`tare`), or the noise figure over 1.16 times `lc_noise_lim` (`lc_noise`). See Load cell health checks | Abort |
| Motion timeout | Procedure task | A move that runs longer than its expected time plus a margin | Abort |
| Hardware Stop button | Procedure task, on every pass and in every state | The motor supply behind the button's contact, measured on pin A0, is below its threshold. While the driver is enabled, also: pin D8 reads the driver's EN line high while the firmware drives it low ([circuit board document](https://claude.ai/artifact/TYr7gVWuGocac9M3DFAktv)) | The button has already opened the enable line and the motor supply in hardware. It is a latching button, so both stay open until you release it (circuit board document). Abort, so that the state is latched and shown |
| Watchdog reset, panic or brownout | Next power-up | `esp_reset_reason()` | Initial state is Aborted (see State machine) |

Notes on the table:

- The driver polling follows Klipper, which reads DRV\_STATUS and GSTAT every 1 s, treats the same flags as errors and otpw as a warning, and checks every register write through IFCNT with up to 5 retries ([tmc.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/tmc.py), [tmc\_uart.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/tmc_uart.py)). Marlin, a second firmware for the same driver, reads its status every 0.5 s (`MONITOR_DRIVER_STATUS_INTERVAL_MS 500U`, [tmc\_util.h](https://github.com/MarlinFirmware/Marlin/blob/bugfix-2.1.x/Marlin/src/feature/tmc_util.h)). The poll only reports a fault. The chip protects itself: on a short "The driver becomes disabled", and on overtemperature "Drivers become disabled until otpw is also cleared due to cooling down of the IC" (TMC2209 datasheet, DRV\_STATUS table; wording read in rev 1.03, p. 34).
- A set reset flag in GSTAT means "All registers have been cleared to reset values" (datasheet p. 25). Klipper reads it as "the driver has reset itself" ([Klipper TMC drivers](https://www.klipper3d.org/TMC_Drivers.html)). The Clearing state therefore rewrites the whole driver configuration.
- Between a driver reset and its detection the driver runs on its reset values, not the configured ones. The following error check and the torque limit do not depend on the driver's registers, so they still act in that interval (my reasoning).
- Run current after a driver reset: IRUN has "Reset default=31", the top of its range, and I\_scale\_analog has "Reset default=1", which means "Use voltage supplied to VREF as current reference" ([TMC2209 datasheet rev 1.09](https://www.analog.com/media/en/technical-documentation/data-sheets/TMC2209_datasheet_rev1.09.pdf), pp. 24, 29). The driver module's reference voltage then sets the run current (my reasoning). The circuit board document leaves it as shipped: "VREF 1.2 V ± 0.1 V, about 0.9 A RMS" ([circuit board document](https://claude.ai/artifact/TYr7gVWuGocac9M3DFAktv), section 3).
- Microstep resolution after a driver reset: mstep\_reg\_select resets to 0, "Microstep resolution selected by pins MS1, MS2" (datasheet pp. 23, 24). The circuit board ties both pins to 3.3 V, which the datasheet lists as "16 microsteps" (p. 15). That is the firmware's own setting, so a driver reset does not change the step size. The same row of the datasheet table gives UART address 3, which goes into the board header file.
- The two sensor tasks check each other. Each one looks at the age of the other's newest sample, so a stuck sensor task is caught by its neighbour within milliseconds, long before the task watchdog (my reasoning). The age limits are settings.
- The motion timeout does not rely on the library noticing a stalled step command queue (see Platform and build).
- Fault thresholds, repeat counts and timeouts are settings (F20).

### Hardware Stop button (28 Nov)

The Stop button now removes the motor's power as well as the enable signal. Stuart chose this on 28 Nov. The firmware reads the button in every state and names it as the cause. After the release it writes the driver's settings again before it accepts a move. The code is tested on the laptop against a simulated button. Nothing has run on a board.

**What the button does** ([circuit board document](https://claude.ai/artifact/TYr7gVWuGocac9M3DFAktv), section 6). It is a latching button with two normally closed contacts.

- J10 "sits in series between the +12V rail and the driver's VM pin". "Pressing the button removes motor power. The Nano's VIN stays on +12V, so the controller keeps logging and the dashboard keeps its link."
- J6 "sits in series between D4 and the driver's EN pin". When it opens, "R6 pulls EN high, which turns the driver off whatever the firmware is doing. D8 reads the EN line".

**What that does to the driver.**

- It stops answering. Klipper's manual, on a TMC2209 that does not answer: "Make sure that the motor power is enabled, as the stepper motor driver generally needs motor power before it can communicate with the micro-controller" ([Klipper TMC drivers](https://www.klipper3d.org/TMC_Drivers.html)).
- It loses its settings. "In order to reset the chip to power on defaults, any of the supply voltages monitored by internal reset circuitry (VS, +5VOUT or VCC\_IO) must be cycled" ([TMC2209 datasheet rev 1.03](https://pcbparts.dev/mcp/datasheet/C2150710), section 17, p. 71). VS is the motor supply. The datasheet's answer is to "store configuration in the CPU and transfer it to the on-chip registers following each power-up" (p. 5).

**What the firmware does.**

| Moment | Firmware |
| --- | --- |
| Pressed, in any state | The Procedure task reads the button on every pass. Fault reaction and Abort on the pass that sees it. The fault is `stop_button`, and the fault record names the state the robot was in |
| The driver does not answer | The firmware reads the button before it names the fault: `stop_button` if it is pressed, `driver_comm` if not |
| Clear while it is still pressed | The same fault again. The state stays Aborted |
| Clear after the release | Writes every driver register again and confirms each write, reads the driver's flags, then goes to Stopped |
| Every Start | Writes every driver register before the driver is enabled |

- Writing the registers before every enable is Klipper's method. Its enable handler calls `_init_registers()` and then starts the driver checks (`_do_enable` in [tmc.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/tmc.py)).
- Clear accepts a reset flag that is still set when a new robot has no settings to write yet. Starting writes them before the driver is enabled, so a Stop on a new robot can still be cleared (my reasoning).
- Reading the button in every state, and refusing Clear while it is pressed, follows ISO 13850's rule for an emergency stop function: it "shall be available and operational at all times and override all other functions and operations in all operating modes of the machine", and no start command may take effect "until the emergency stop function is manually reset" ([ISO 13850:2006 preview](https://cdn.standards.iteh.ai/samples/13178/13a8daf1760e484b87e07e3a408f3bf6/ISO-13850-2006.pdf), 4.1.1). grblHAL is a worked example of that rule for its emergency stop input. Its handler for the control inputs resets the machine on that signal in every state but its own E-stop state (`control_interrupt_handler` in [system.c](https://github.com/grblHAL/core/blob/master/system.c)). The alarm text is "EStop asserted. Clear and reset" ([alarms.c](https://github.com/grblHAL/core/blob/master/alarms.c)). While the input is still on, the unlock command is refused with "Emergency stop active." ([errors.c](https://github.com/grblHAL/core/blob/master/errors.c)). grblHAL fits because it is open-source firmware for a hobby CNC controller with a latching stop button on an input pin.
- A fault before the first Reset cancels the automatic Reset at power-up. After Clear the robot waits in Stopped for your Reset. The standards say that clearing a stop must not start the machine: "The reset of the command shall not restart the machinery but only permit restarting" (IEC 60204-1:2016, 9.2.3.4, quoted by [ABB](https://help.plc.abb.com/sf_emergencystop.html)). The automatic Reset at power-up leads on to automatic resume when that setting is on (Initial state, F10). If Clear went on to that Reset, your Clear would end in motion. The analogs differ in the number of steps. LinuxCNC takes two: "Release the E-STOP button (F1) and turn the Machine Power on (F2)" ([axis.adoc](https://github.com/LinuxCNC/linuxcnc/blob/master/docs/src/gui/axis.adoc)). Grbl's `$X` unlock and Klipper's `FIRMWARE_RESTART` take one. The firmware takes two, Clear and then Reset, as LinuxCNC does. Its real-world cost is one more command from you after a fault at power-up.

**How the firmware sees the button.** The Core asks the motor driver's HAL module, and the module has two readings ([circuit board document](https://claude.ai/artifact/TYr7gVWuGocac9M3DFAktv), section 6).

| Reading | Works | Delay |
| --- | --- | --- |
| Pin D8 reads the enable line behind the first contact. It is high while the firmware drives it low | Only while the driver is enabled. When it is disabled the firmware itself holds that line high | None |
| Pin A0 measures the motor supply behind the second contact, through a divider of 11 (R9 100 kΩ over R10 10 kΩ) | In every state | About 30 ms: the time the supply takes to fall from 11.5 V to 9.5 V with the driver disabled (circuit board document) |

- The supply reading is RepRapFirmware's method on Duet boards. It sets a "minimum voltage at which we initialise the drivers" of 10.0 V, and "voltages below this flag the drivers as unusable" of 9.5 V ([Platform.cpp](https://github.com/Duet3D/RepRapFirmware/blob/3.5-dev/src/Platform/Platform.cpp), lines 141 to 142). The driver module uses the same two levels: pressed below 9.5 V, released at 10.0 V or more. The two levels only detect the button. The 0.5 V between them is 4.5 times the ±0.11 V that the input's ±10 mV error makes behind the divider of 11 ([motor driver note](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/motor-driver.md), Stop button), so a reading near one level cannot flip back and forth. The 1% resistors shift both levels together and do not close the gap (my arithmetic). The levels do not check the 11.5 V that the motor model assumes.
- The circuit board thread added the divider on 28 Nov. The two ways without it were worse. Reading D8 only while the driver is enabled shows a press in Idle as a driver that does not answer. Driving the enable line low for the length of one reading was my own design with no source.
- A 12 V supply that is switched off reads the same as a pressed button, and the firmware reports `stop_button` for both. A robot powered only through its USB cable is therefore in Aborted with `stop_button`.
- The driver module is a later step. It sets the range of the analog input then.

Two conditions look like faults and are not:

| Condition | Response | Source |
| --- | --- | --- |
| FRAM log 75% full | At the end of the current move, copy to flash before the next move; no state change (Saving a run as built). During a move, copy to PSRAM | [Controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf) |
| Hard stop on the final turn of a trial combination | Result: opened | Manipulation procedure |

### Watchdogs and timeouts

| Mechanism | Watches | Timeout | Response |
| --- | --- | --- | --- |
| Interrupt watchdog timer (IWDT) | Interrupts blocked for too long | 300 ms, fixed in the Arduino build | Panic, core dump, reset |
| Task watchdog timer (TWDT) | The Encoder, Load cell and Procedure tasks | 5 s by default (`CONFIG_ESP_TASK_WDT_TIMEOUT_S`, [ESP-IDF Kconfig](https://github.com/espressif/esp-idf/blob/v5.5/components/esp_system/Kconfig)). Lowered at initialization to a value set at implementation from measured task times. As built (28 Nov): the three tasks are subscribed with the 5 s of the build, because no task time has been measured on a board yet | The driver's enable line goes to disabled, then panic, core dump, reset (`CONFIG_ESP_TASK_WDT_PANIC=y`) |
| Sensor sample age | Each sensor task, checked by the other | A setting | Fault reaction, then Abort |
| I²C timeout | Each encoder read | 50 ms by default ([Wire.h](https://github.com/espressif/arduino-esp32/blob/master/libraries/Wire/src/Wire.h)). Lowered with `Wire.setTimeOut()` to a value set at implementation from the measured read time | Encoder fault |
| Host heartbeat timeout | Messages from the host | 0.5 s | Stops motion the host commands directly, such as jog. A run carries on (F8) |
| Hold-to-run timeout | Repeats of the jog command while the button is held | 0.5 s | Stops the jog ([dashboard document](https://claude.ai/artifact/VrA8VVpLCVSadChkMRLEP4)) |
| Motion timeout | Each move | Expected time plus a margin | Abort |

- "By default the TWDT watches the Idle Tasks of each CPU, however any task can subscribe to be watched by the TWDT." A task subscribes with `esp_task_wdt_add()` and feeds the watchdog with `esp_task_wdt_reset()` ([ESP-IDF watchdogs](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/wdts.html)).
- The task watchdog timeout can be changed while the firmware runs: "It is also possible to change this timeout at runtime" (same ESP-IDF page).
- When the task watchdog runs out, its interrupt first calls a function of the firmware, which drives the driver's enable line to disabled, as a failed assertion does. ESP-IDF provides the hook: `esp_task_wdt_isr_user_handler` "is called by task_wdt_isr function (ISR for when TWDT times out). It can be defined in user code to handle TWDT events" ([esp\_task\_wdt.h](https://github.com/espressif/esp-idf/blob/release/v5.5/components/esp_system/include/esp_task_wdt.h)); the interrupt calls it before the panic ([task\_wdt.c](https://github.com/espressif/esp-idf/blob/release/v5.5/components/esp_system/task_wdt/task_wdt.c), `task_wdt_isr`). Without it, a stuck Procedure task would leave a jog turning until the restart, because the step library's own task keeps sending the pulses (my reasoning).
- Until the timeout is lowered, a stuck Procedure task is found after 5 s. In that time a jog goes on, at most 20 turns of the dial at the 4 rev/s maximum (my arithmetic), and the torque limit still acts, because it is checked in the Load cell task. A stuck sensor task is found by the other one within milliseconds (above).
- The I²C default is too long for stall detection: at 1 rev/s the dial turns 18° in 50 ms (my arithmetic).
- A reset leaves the driver disabled without any firmware. With the Nano in reset, the 1 kΩ pull-up on the EN line (R6) "turns the driver off whatever the firmware is doing" ([circuit board document](https://claude.ai/artifact/TYr7gVWuGocac9M3DFAktv)).
- Stopping when the host falls silent is the standard behavior of a cableless control. IEC 62745 calls it a passive stop: a "safety-related stop resulting from absence of a valid signal at the base station" ([IEC 62745:2017 preview](https://cdn.standards.iteh.ai/samples/19183/285e012d625845c99e51c4d6a72e0c20/IEC-62745-2017.pdf), 3.18). The free preview gives no time, so the 0.5 s and 125 ms below come from the analogs.
- Klipper works the same way. Its microcontroller "goes into a 'shutdown' state which is designed to turn off all heaters and stepper motors" when the host stops confirming ([Klipper FAQ](https://www.klipper3d.org/FAQ.html)). Here the host heartbeat timeout stops only host-commanded motion, because the run lives on the robot.
- The two 0.5 s values come from the dashboard document (D3, revised 28 Nov), which took them from devices that move on a host's command. ROS 2's wheeled-robot controller drops a command after `cmd_vel_timeout`, "Timeout in seconds after which a command received on the cmd\_vel topic is considered stale", default 0.5 ([ros2\_controllers](https://control.ros.org/jazzy/doc/ros2_controllers/diff_drive_controller/doc/userdoc.html)). PX4's manual control loss timeout, `COM_RC_LOSS_T`, defaults to 0.5 s: "This must be kept short as the vehicle will use the last supplied setpoint until the timeout triggers" ([PX4 parameter reference](https://docs.px4.io/main/en/advanced_config/parameter_reference.html)).
- The host sends every 125 ms, so four messages in a row must be lost before a timeout. MAVLink systems commonly "consider another system to have disconnected if four or five messages are not received" ([MAVLink heartbeat](https://mavlink.io/en/services/heartbeat.html)).
- With both timeouts equal, a jog that loses its host ends with the reason `heartbeat`, and a jog whose button is released ends with `released`.

### What is kept after a fault

- Fault data: the newest 60 s of samples. Those stored are already in the FRAM ring, and those not stored are in the fault window beside it, which the fault freezes (The fault window as built). Nothing has to be written to flash at the moment of the fault ([controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf), where it is called the black box).
- A fault record: fault code, state, phase, dial angle, last load cell sample, timestamp. Each fault record is also an event in the stored log, so earlier faults are kept (see What is saved besides samples).
- After a panic, a core dump in its flash partition. "A core dump contains snapshots of all tasks in the system at the moment of failure" ([ESP-IDF core dump](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/core_dump.html)).
- The firmware reports the reset reason, the fault record and the presence of a core dump when the host next connects.

### Clearing a fault

1. The fault latches. "The machine can only exit the ABORTED state after an explicit Clear command" ([OPC 30050, 6.3.6](https://reference.opcfoundation.org/specs/OPC-30050/6.3.6)).
2. Clear starts the Clearing state. It checks that the fault condition is gone. The Stop button is read on every pass, so a Clear while it is pressed ends in the same fault. Then the magnet must be detected.
3. It resets the fault latch, because the driver module refuses every write while the latch is set.
4. It rewrites the driver configuration and confirms each write through IFCNT. After a Stop the driver is back at its reset values, because the button cut its supply (see Hardware Stop button).
5. It reads the driver's flags, which must be clear. A check that fails in step 4 or 5 sets the latch again.
6. The state machine goes to Stopped. Resume or End run follow as in State machine.

### Dial position after a stall or a hard stop (11 Dec)

A stall or a hard stop now clears the dial position. Until you Set zero again, the robot refuses everything that dials a number. The reason is the dial holder: in a hard fault it may slip on the motor shaft or on the knob, and nothing on the robot can see that slip. The code is tested on the laptop. Nothing has run on a board.

**Why it is needed.** In a hard fault the dial holder may slip on the motor shaft or on the knob. The AS5600 reads the motor's rear shaft, so a slip leaves the motor angle right and the dial number wrong by the slip. The following error check compares the steps with the motor too, so it cannot see the slip either. Before this change the robot kept its dial position after a fault, and a resume after Clear used it.

**Which events clear it.** Only an event that can load the holder past the motor's own torque. In steady driving the motor cannot pass more than its 0.44 N·m holding torque at 1.68 A ([motor drawing](https://www.omc-stepperonline.com/download/17HS19-1684D.pdf)). Above it only an impact loads the holder, when the dial or the motor is stopped suddenly while the other keeps turning.

| Event | Clears the dial position | Why |
| --- | --- | --- |
| Following error fault | Yes, `why` `following_error` | A stall: the motor was stopped against something, as at a hard stop, or lost its steps. In the simulator a hard stop trips this check when the motor stalls below the torque limit (test `Faults.FollowingErrorWhenTheMotorStalls`) |
| Torque limit fault | Yes, `why` `torque_limit` | A hard stop met when the motor does not stall first trips this instead (test `Faults.TorqueLimitActsWithinOneSample`). The load cell samples every 12.5 ms, and an impact lasts about 0.1 to 0.5 ms (Torque limit), so the peak the holder took can be well above the sample that tripped. With the step count as the angle (`angle_src` 1) it is the only sign of a stall |
| A loss the skipped-step test finds at rest | Yes, `why` `stall_test` | The same stall as a following error, found by the test's comparison at rest instead (The skipped-step test as built). The test stays in Execute, so Set zero can follow at once |
| Every other fault, Stop, Abort, the Stop button | No | The driver is switched off and the dial coasts with the rotor. The holder then carries only the share of the lock's drag that slows the rotor, less than the running torque of up to about 0.17 N·m ([FF-L-2937](https://exwc.navfac.navy.mil/Portals/88/Documents/EXWC/DoD_Locks/PDFs/FF-L-2937.pdf) 3.12.3), so it stays below the motor's 0.44 N·m (my reasoning: with no motor torque, the holder's torque is the drag times the rotor's share of the total inertia) |
| Hard stop on a Final turn (opened) | No | It is met at the measurement feed rate, where the load rises at most 13 mN·m per sample and the turn ends on its stop rise (Conditions the procedure handles) |

**What the robot does.**

1. The fault clears the dial position as it is recorded, also when the robot is already Aborting or Aborted from another fault.
2. After the `fault` line it sends `dial_zero` with `am` `null` and `why`, the cause above. Every `dial_zero` repeats the `why` until Set zero, so a host that connects later sees it.
3. The save after the fault stores the run's checkpoint with no dial position, so the fact survives a power cut.
4. Until Set zero: Start in Production mode, `goto`, `read`, the Manual cycles and `run_resume` are refused with `dial_position_lost`. `jog` and `dial` are accepted, so you can line the dial up and Set zero in a Manual session, as before a resume.
5. A resume after Set zero uses the position you set, as after a restart (the resume check now accepts a checkpoint with no dial position when one was set since).

**How comparable machines do it.**

| Source | What it does after an event that may have lost the position |
| --- | --- |
| Grbl, a hobby CNC firmware | Alarm 1, hard limit: "Machine position is likely lost due to sudden halt. Re-homing is highly recommended." Alarm 2, soft limit, stops before any motion: "Machine position retained" ([alarm codes](https://github.com/gnea/grbl/blob/master/doc/csv/alarm_codes_en_US.csv)). The alarm "will lock all G-code commands until the '$H' homing cycle has been performed"; its override `$X` is for moves off a switch: "The position has likely been lost ... use G91 incremental mode to make short moves. Then, perform a homing cycle" ([commands](https://github.com/gnea/grbl/blob/master/doc/markdown/commands.md)) |
| LinuxCNC | A following error switches the machine off (`check_for_faults()` in [control.c](https://github.com/LinuxCNC/linuxcnc/blob/master/src/emc/motion/control.c): "joint %d following error", then `enabling = 0`). With `VOLATILE_HOME` "this joint becomes unhomed whenever the machine transitions into the OFF state. This is appropriate for any joint that does not maintain position when the joint drive is off" ([homing configuration](https://github.com/LinuxCNC/linuxcnc/blob/master/docs/src/config/ini-homing.adoc)) |
| Klipper | Motors off clears the homing state (`motor_off()` calls `clear_homing_state("xyz")`, [stepper_enable.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/stepper_enable.py)); a move then fails with "Must home axis first" ([cartesian.py](https://github.com/Klipper3d/klipper/blob/master/klippy/kinematics/cartesian.py)) |
| Marlin | `HOME_AFTER_DEACTIVATE`: "Require rehoming after steppers are deactivated" ([Configuration.h](https://github.com/MarlinFirmware/Marlin/blob/bugfix-2.1.x/Marlin/Configuration.h)) |
| Schneider Electric Lexium T delta robot | After a collision: "Verify the calibration by moving the upper arms to the calibration tool" ([Repairing After Collisions](https://product-help.schneider-electric.com/Machine+Expert/V2.1/zh/LXMTHG/LXMTHG/D-SE-0059477.html)) |

Where they agree: after an event that may have lost the position, the machine forgets it and refuses moves to a position until it is referenced again, and hand moves stay possible. Where they differ, and why this robot follows Grbl's split rather than the motors-off rule: the 3D printer and CNC firmwares forget the position whenever the motors are off, because an open-loop stepper keeps no position without power. This robot's angle sensor is absolute on the motor shaft and keeps the motor's angle through a power cut (Resume as built), so only an impact can break the link it cannot see, the one between motor and dial. Grbl's own split is by the same test: a sudden halt loses the position, a limit met before moving does not. The delta robot is the closest fit, with its position measured at the motor and checked again after a collision.

No override like Grbl's `$X` is offered. Its purpose, moving off a switch, is served by jog, which stays allowed. Set zero itself is the re-reference here and takes a few seconds; skipping it would trust a position that can be wrong without any sign.

**What it costs.** One Set zero after each stall or hard-stop fault, including those with no slip. The Production run's checkpoint then needs a Manual session before the resume.

**Gaps it leaves.**

- A power cut between the fault and the save after it (the save starts once the motor stands) leaves the old checkpoint, and a resume after the restart uses its position.
- A Manual session while a run waits stores no checkpoint. A stall there blocks the resume until Set zero, but a restart before Set zero loses that fact; the resume then compares the motor's angle with the checkpoint (`dial_moved`), which catches it only if the motor stopped more than `resume_tol_mdeg` from where the last save left it.
- A slip with no fault, such as a joint creeping at running torque, raises no fault. Since 11 Dec the dial slip check catches it from the contact points once the run's first Mapping has set the reference, and holds with `why` `dial_slip` after clearing the dial position the same way (`dial_zero` `why` `dial_slip`; [dialing-procedure.md](firmware/dialing-procedure.md), "Dial slip check"). Unhold then waits for Set zero.

## Settings storage

Robot settings live in the ESP32's non-volatile storage (NVS). Lock profiles and run defaults stay on the host. Each run carries a full copy of its settings, so the robot can finish or resume a run without the host. Values this document cannot know stay unset until you enter them.

### Where each layer lives

The six settings layers are those in the [control-screen review](https://claude.ai/artifact/6HyeS3oPJsQHrruJ18SEAC). Board configuration is added below them.

| Layer | Examples | Stored | Changed |
| --- | --- | --- | --- |
| Board configuration | Pin map, driver UART address | Compiled in, as one board header file | Rebuild, then firmware update |
| Robot settings | Load cell calibration factor, reference tare value, capacity and latency. Encoder filter setting and latency. Motor run current and hold current. Chopper mode and SpreadCycle settings. Torque limit. Following error limit. Maximum dial speed and maximum acceleration. Wi-Fi credentials | NVS on the robot. The Wi-Fi credentials in an encrypted NVS partition of their own (Wi-Fi password storage as built) | From the host, in Idle or Aborted |
| Run defaults and Lock profile | Readings per contact point, dial graduations, default wheel count, logging. Measurement feed rate, rapid speed and acceleration | On the host (U20) | On the host |
| This run | The full copy of the lock profile and run defaults, and the trial combinations | Sent with Start. Saved with the run's data in the robot's flash file system | At Start |
| During run | The settings that U13 lets you change in the middle of a run | With the run's data. Each change is logged | In Held |
| After run | Analysis settings | On the host | On the host |

### Rules

| Rule | Source |
| --- | --- |
| Robot settings are key-value pairs in NVS, written through the Arduino Preferences library | "NVS works best for storing many small values" ([ESP-IDF NVS](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/storage/nvs_flash.html)). "Preferences data is stored in NVS in sections called a 'namespace'. Within each namespace are a set of key-value pairs" ([Arduino Preferences](https://docs.espressif.com/projects/arduino-esp32/en/latest/tutorials/preferences.html)) |
| Namespace and key names have at most 15 characters | "Limited to a maximum of 15 characters" (same Preferences page) |
| A power loss during a save costs at most the value being written | "One should be able to power off the device at any point and time and then power it back on. This should not result in loss of data, except for the new key-value pair if it was being written at the moment of powering off" (ESP-IDF NVS) |
| Every setting with a known value has a compiled-in default, used when its key is missing | The Preferences `getX` methods "return a default value if an error is encountered", and the caller supplies that value (Preferences page) |
| An unknown input has no default. It reads as not set, and the firmware refuses Start, or the move that needs it, with the reason in the `ack` message | F20 |
| Settings are read into memory at initialization and written to flash only under the flash mutex | Motion and sampling timing |
| Robot settings change only in Idle and Aborted. During-run settings change only in Held | F15. Grbl's message is "'$' command cannot be used unless Grbl is IDLE" ([Grbl interface](https://github.com/gnea/grbl/blob/master/doc/markdown/interface.md)), and its code takes these commands in two states: "Block any system command that requires the state as IDLE/ALARM. (i.e. EEPROM, homing)" ([system.c](https://github.com/gnea/grbl/blob/master/grbl/system.c)). Aborted is this firmware's Alarm. Without it, a setting that keeps a fault from clearing could not be corrected, and a board with no devices connected could not be set up |
| Settings persist across power cycles | Grbl: "All of these settings are persistent and kept in EEPROM" ([Grbl settings](https://github.com/gnea/grbl/blob/master/doc/markdown/settings.md)). Marlin's M500 saves "all configurable settings to EEPROM" ([Marlin M500](https://marlinfw.org/docs/gcode/M500.html)) |
| The pin map is a compile-time board file | grblHAL: "Pin assignments and board specific config is in `*_map.h` files for each individual board" ([grblHAL ESP32](https://github.com/grblHAL/ESP32)) |
| Wi-Fi credentials are stored in NVS, encrypted, and never in the code or the repository | F19; Wi-Fi password storage as built |
| The source of the dial angle (`angle_src`) is read once at initialization. A change is saved and waits for the next restart, and the robot says so with `restart_needed` | Dial angle from the step count |
| On connection, the firmware reports every robot setting and marks the ones not set | Grbl answers `$$` with "a list of the current system settings" (Grbl settings) |

FluidNC handles the pin map the other way: "There is no need to compile the firmware", and a configuration file on the ESP32 describes the machine ([FluidNC](https://github.com/bdring/FluidNC)). That suits one firmware serving many machines. This robot has one circuit board, and its wiring is fixed by that board (my reasoning), so the pin map stays a board file.

The Nano ESP32's NVS partition is 20 kB ([partition table](https://github.com/espressif/arduino-esp32/blob/master/tools/partitions/app3M_fat9M_fact512k_16MB.csv)).

The settings with no default are listed in Unknown inputs, premortem and next steps.

### Wi-Fi password storage as built (29 Nov)

Stuart chose on 29 Nov to keep the Wi-Fi passphrase encrypted, with the key burned into an eFuse of this board ("Key fuse now, on this board"), knowing that this board may not be the project's final one. Before that, the passphrase sat in plain text in the default NVS partition, as ESPHome keeps it.

| Decision | As built | Source |
| --- | --- | --- |
| Encrypt the stored passphrase | Encrypted NVS, ESP-IDF's HMAC peripheral-based scheme | ETSI EN 303 645 provision 5.4-1 (mandatory): "Sensitive security parameters in persistent storage shall be stored securely by the device", for example "encrypted storage associated with the hardware" ([EN 303 645 v2.1.1](https://www.etsi.org/deliver/etsi_en/303600_303699/303645/02.01.01_60/en_303645v020101p.pdf)). OWASP ISVS 3.2.5: "Verify that persistent filesystem storage volumes are encrypted" ([ISVS V3](https://owasp.org/IoT-Security-Verification-Standard-ISVS/en/V3-Software_Platform_Requirements)). The hobby firmwares disagree: WLED, "Your unencrypted WiFi password is stored in the module's EEPROM" ([WLED security](https://kno.wled.ge/advanced/security)); Tasmota, it is "still possible to obtain the MQTT or WLAN password from a device" ([Tasmota](https://tasmota.github.io/docs/Securing-your-IoT-from-hacking)); ESPHome assumes "Physical access to devices is controlled" ([ESPHome](https://esphome.io/guides/security_best_practices/)) |
| The scheme | The key that encrypts the partition is derived by the chip's HMAC peripheral from a 256-bit key in an eFuse key block, purpose `HMAC_UP`. No flash encryption is switched on | "This scheme enables us to achieve secure storage on ESP32-S3 without enabling flash encryption" ([NVS Encryption](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/storage/nvs_encryption.html)). The calls (`nvs_sec_provider_register_hmac`, `nvs_flash_generate_keys_v2`, `nvs_flash_read_security_cfg_v2`, `nvs_flash_secure_init_partition`) are compiled into the Arduino core 3.3.13 and linked with `-lnvs_sec_provider` (checked in the installed core) |
| Which eFuse block | The first block that already holds an `HMAC_UP` key, else the first unused one. A block that holds anything else is never touched, and the JTAG purposes are never written | `safecracker/credentials.h`, `chooseHmacKeyBlock`; project rule on JTAG eFuses |
| When the key is burned | At the first start of a firmware that finds the partition `wifisec` and no `HMAC_UP` key. It cannot be undone, and it uses one of the six key blocks | Stuart's choice above |
| Where | Its own NVS partition, `wifisec`, 20 kB, cut from the end of the second app partition. Every other partition keeps its offset, so the robot settings and the stored runs stay where they are. The firmware image may be at most 3,125,248 bytes (it was 1,308,460 bytes on 29 Nov) | Partition table above. A partition table reaches the board only through an install that writes it: the Nano ESP32's Esptool programmer pattern writes it at 0x8000, and its normal DFU install writes only the app (`boards.txt`, `nano_nora.tools.esptool_py.program.pattern_args`) |
| A robot without the partition | Keeps the passphrase in the old unencrypted store, burns no key, and says so in the start-up log. An update over Wi-Fi cannot add the partition | An over-the-air update writes only the app partition (design, Firmware update) |
| A passphrase stored by earlier firmware | Copied into the encrypted store, then erased from the old one. If the copy fails the old one stays, so the robot still joins | `moveCredentials`, host tests `Credentials.*` |
| What is left of the old copy | The erased entries stay in flash until NVS reuses their page. The README gives the step that erases them, at the cost of the robot settings | ESP-IDF NVS, for a namespace opened with `NVS_READWRITE`: "Erased data is marked as deleted but remains in flash". Its `NVS_READWRITE_PURGE` mode, which purges it, is not in ESP-IDF 5.5, which the Arduino core 3.3.13 is built on (checked in the installed core's `nvs.h`) ([NVS](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/storage/nvs_flash.html)) |
| What it protects against | A copy of the flash chip read out without running the firmware. It does not stop someone with the board from installing firmware over USB that reads the passphrase, because without secure boot any firmware can ask the HMAC peripheral for the key | My reasoning from the HMAC page: the upstream mode's result "is given out to the software" ([HMAC](https://docs.espressif.com/projects/esp-idf/en/v4.4.8/esp32s3/api-reference/peripherals/hmac.html)) |


### Speeds and accelerations (28 Nov)

The speeds are set in two layers, as on a 3D printer. Stuart asked for this on 28 Nov: "Make these speeds and accelerations adjustable in settings. Won't be used often but should be adjustable like a 3d printer and savable to a profile". The values and the reasons for them are in the [dial speeds document](https://claude.ai/artifact/PdmwYNfszf2C1TBCoD49bp).

| Setting | Key | Unit | Layer | Value until you change it |
| --- | --- | --- | --- | --- |
| Maximum dial speed | `max_speed_mrps` | 0.001 rev/s | Robot setting (machine limit) | 4000, which is 4 rev/s |
| Maximum acceleration | `max_accel_mrps2` | 0.001 rev/s² | Robot setting (machine limit) | 32000, which is 32 rev/s² |
| Measurement feed rate | `feed_mnps` | 0.001 number/s | Lock profile | None. Start is refused without it |
| Rapid speed | `rapid_mrps` | 0.001 rev/s | Lock profile | Not set, which means Max |
| Acceleration | `accel_mrps2` | 0.001 rev/s² | Lock profile | Not set, which means the ¼-turn rule |

- The two layers are Klipper's. Its machine limits `max_velocity` and `max_accel` are in the printer configuration, and the speed of each kind of move is in a profile ([dial speeds document](https://claude.ai/artifact/PdmwYNfszf2C1TBCoD49bp), Settings).
- The machine limits come from the robot's skipped-step test. Grbl's manual describes the same test for its maximum rate: "You'll know you've hit the max rate threshold when your steppers stall", then "Enter a setting a 10-20% below this value" ([Grbl settings](https://github.com/gnea/grbl/blob/master/doc/markdown/settings.md)). Until the test has run the limits are 4 rev/s and 32 rev/s² (dial speeds document).
- The skipped-step test also checks the motor model. Stuart chose this on 28 Nov (option A on the [analog audit](https://claude.ai/artifact/NrZULgK8qwNxkXkipfkZbF)'s decision card): the back-off of 10 to 20% stays. On its own that back-off leaves 1.17 to 1.56 times the running torque on this motor (audit, `backoff_margin.py`, run again here with the same result). The 2× margin is kept by the torque-limited rapid speed below, which trusts the model. So at each test current the test compares the measured stall speed with the speed the model predicts for that current at the measured supply voltage. If the measured stall speed is clearly lower, the model overstates the motor. Then the model's constant KV is fitted again, or the limits are not saved until it is, before any run uses the torque-limited rapid speed. "Clearly lower" is set from the model's own fit error or from the speed step of the test, not from a chosen number. The test as built is described in "The skipped-step test as built" below.
- Start is refused when a profile value is above a machine limit. The `ack` names the setting, for example `over_limit:rapid_mrps` (dial speeds document, Settings). A manual move faster than the maximum dial speed is refused with `too_fast`.
- Rapid speed not set means Max. A CNC controller's rapid rate is the machine's maximum and not a value in the program. The G-code standard text is NIST's: G0 moves "at the current traverse rate (or slower if the machine will not go that fast)" ([NISTIR 6556](https://tsapps.nist.gov/publication/get_pdf.cfm?pub_id=823374), RS274/NGC, 3.5.1). Two controllers set it that way. Grbl: "This max rate setting also sets the G0 seek rates" (Grbl settings). LinuxCNC: "The MAX_VELOCITY setting in the INI file [TRAJ] section defines the maximum rapid traverse rate" ([LinuxCNC G-code](https://linuxcnc.org/docs/html/gcode/g-code.html)).
- Max is limited by the motor's torque (dial speeds document, Torque-limited speed). A move at the rapid speed runs at the fastest speed where the motor still has 2× the highest running torque logged in the run, and never above the maximum dial speed. Until the run has logged a running torque, that is 2.4 rev/s. The log starts again at each Start.
  - The motor's torque at a speed comes from that document's model of this motor, driver and supply. Its numbers are compiled in with the board configuration (`motor_model.h`). A host test checks the firmware's speeds against the document's script.
  - Running torque is the highest load cell torque of the run's moves at the rapid speed. Atlas Copco calls the same quantity prevailing torque, "also known as running torque" ([prevailing torque article](https://www.atlascopco.com/en-us/itba/expert-hub/articles/prevailing-torque-compensation-strategies)), and its controllers measure it either way: "The calculated prevailing torque value is the mean or peak torque value (depending on the parameter set by the user)" ([ToolsTalk 2, PrT](https://picontent.atlascopco.com/cont/external/short/html/ToolsTalk_2/en-US/21901847051.html)). The peak is the cautious one of the two.
  - The samples taken while a move speeds up and slows down count too. Oriental Motor: "The required torque is calculated by multiplying the sum of load torque and acceleration torque by the safety factor" ([motor sizing calculations](https://www.orientalmotor.com/technology/motor-sizing-calculations.html)). The load cell reads that sum.
  - A reading does not count, because it presses on the contact point on purpose.
  - The speed is rounded to 0.1 rev/s, the step in which the [dial speeds document](https://claude.ai/artifact/PdmwYNfszf2C1TBCoD49bp) states its limits. Near 3.6 rev/s that step is about 3% of the speed and about 4 mN·m of running torque (my arithmetic from the model), and one sample's noise is 0.11 mN·m (One reading), so sample noise does not move the speed from step to step. The driver treats its own speed thresholds the same way, with a band of about 6%: "The TSTEP related threshold uses a hysteresis of 1/16 of the compare value to compensate for jitter in the clock or the step frequency" ([TMC2209 datasheet rev 1.03](https://www.trinamic.com/fileadmin/assets/Products/ICs_Documents/TMC2209_Datasheet_V103.pdf), p. 25, register TSTEP). The running torque used here is the highest seen in the run, so the speed only falls and needs no band of its own.
  - The robot sends `rapid_limit` when the speed changes. When the running torque rises during a move and the speed it allows falls below the move's speed, the move slows down to it and the robot also sends `rapid_slowed`. A move never speeds up on the way.
  - When the run current cannot give 2× at any speed, the robot sends `torque_margin` once in the run, with the run current that would give it, and goes on at the fastest speed at which the motor still gets its whole run current. Below that speed the motor's torque does not rise further, so a slower move would gain nothing. A short margin is a warning and the stall itself is the fault (following error). The driver's temperature is handled the same way: the prewarning flag is a warning and overtemperature is the fault (Faults and stop, after Klipper). The dashboard's text for the warning names the fix: the run current to set, and that the driver module needs its fan above 1.2 A ([circuit board document](https://claude.ai/artifact/TYr7gVWuGocac9M3DFAktv)).
- Acceleration not set follows the rapid speed, so that a fast move slows down over its last ¼ turn: acceleration = speed² ÷ (2 × ¼ turn). That is 11.5 rev/s² at 2.4 rev/s (dial speeds document, Acceleration). It is never above the maximum acceleration. The rule rests on the physics and not on an analog: the [analog audit](https://claude.ai/artifact/NrZULgK8qwNxkXkipfkZbF) finds that nothing limits the acceleration below about 34 rev/s², so ¼ turn is at the gentle end of the allowed range, and that the only device with the same rule is one patent, US 4,905,490.
- The three profile values were robot settings before. `reset_mrps` is now `rapid_mrps`, after the CNC term rapid traverse, and `accel_sps2` is now `accel_mrps2`, in the unit of its limit.
- The robot keeps the profile values in memory only. The lock profile on the laptop stores them and sends them before Start.
- The profile's other lengths (reversal zone, free-running line, extra lead, final-turn watch margin and speed, opening stop position) belong to procedure phases that are not written yet.

### The skipped-step test as built (7 Dec)

The host command `stall_test` runs the test in Execute in Manual mode, at the run current that is set. It finds the maximum dial speed and checks the motor model at that current. To test another current, Stop, change `run_cur_ma`, Start and run it again. Code: `stall_test.h` (numbers and arithmetic) and `machine_stall.cpp` (the moves).

How it runs:

1. A lead-in of wheels + 1 turns in the test's direction picks up every wheel, as a Reset does, so each test move carries the whole wheel pack.
2. Then one move of 2 turns at each test speed, from 1 rev/s up in steps of 0.1 rev/s. Each move speeds up and slows down by the ¼-turn rule, so at least one whole turn runs at the test speed. Whole turns in one direction bring the dial back to the same angle, where the AS5600's nonlinearity and the drive's play cancel.
3. After each move the robot waits 1 s at standstill and compares the dial with the steps. Ellis's speed test does the same: it compares the position before and after the moves and checks that the difference "has not exceeded a full step" ([Ellis' Print Tuning Guide](https://ellis3dp.com/Print-Tuning-Guide/articles/determining_max_speeds_accels.html)), and its macro waits `G4 P1000`, 1 s, after the moves end and before it reads the position ([TEST_SPEED.cfg](https://github.com/AndrewEllis93/Print-Tuning-Guide/blob/main/macros/TEST_SPEED.cfg)). A loss above 3.6° ends the test (`end` `lost`). A stalled TMC2209 motor "always means the loss of four full steps" ([TMC2209 datasheet](https://www.analog.com/media/en/technical-documentation/data-sheets/TMC2209_datasheet_rev1.09.pdf), section 11.3): 360° ÷ 50 rotor teeth = 7.2° on this motor. 3.6° is half of that, as far from no loss as from one stall.
4. A stall during a move usually trips the following error check first. That is the fault `following_error` with the cause `stall_test` (`end` `ferr`), and the robot goes to Aborted as for any stall.
5. The test also ends at its top speed (`end` `top`), and on Stop, Hold, Abort, a quiet host or another fault, with no result.

The top speed: above it the following error check cannot tell a stall from the encoder's lag (dial speeds document, limit 2). The following error at speed v is v × (encoder latency + 1 ms sample period), plus the AS5600's ±1° nonlinearity ([AS5600 datasheet](https://look.ams-osram.com/m/7059eac7531a86fd/original/AS5600-DS000365.pdf), System INL) and the play `rev_play_mdeg`. The top is the fastest test speed where that stays inside `ferr_lim_mdeg`, and never above the speed where the motor's back EMF takes the whole supply (9.9 rev/s on this motor, from the model). With `ferr_lim_mdeg` at 7.2° and the default latency of 2.2 ms the top is 4.3 rev/s. A limit too small for 1 rev/s refuses the test with `ferr_lim_low`. The test also needs the angle sensor: with `angle_src` 1 it is refused with `no_angle_sensor`, because the step count cannot show a skipped step.

The result (event `stall_test`):

- The maximum dial speed it proposes is 15% below the fastest speed that ran clean, rounded down to 0.1 rev/s. Ellis: "~15% lower often works for me", applied to the highest value that passed. Grbl asks for "10-20% below" the stall speed ([Grbl settings](https://github.com/gnea/grbl/blob/master/doc/markdown/settings.md)). 15% below the last clean speed is 16 to 19% below the first speed that skipped at the test's speeds, inside Grbl's range. The robot sends the value; the host sets `max_speed_mrps`.
- The model check uses the highest load cell torque of the moves that ran clean. The model gives the speed at which the motor stops giving that torque at the run current (`pred_mrps`). The motor skipped somewhere above the last clean speed and at or below the speed that skipped. "Clearly lower" is one test step, 0.1 rev/s: the result's own resolution. The model's fit error does not set it, because that error is one-sided: the model's torque is at or under the maker's 24 V curve at all four points of the fit (0.37 against 0.37 N·m at 5 rev/s, 0.295 against 0.36 at 7.5, 0.256 against 0.33 at 8.33, 0.19 against 0.19 at 10; the dial speeds document's script, run again here). A model that understates the motor never makes a skip look early. A skip a step or more below `pred_mrps` is `over`.
- With `over`, the robot fits the model's usable share of the supply again (`kv_pm`), so that the model gives the torque up to the last clean speed and no faster, by the same bisection the dial speeds document's script uses. The host sets it as the robot setting `motor_kv_pm`. The torque-limited rapid speed then uses it. Not set means the compiled fit, 737 per mille.
- The check compares with the model at the supply the model assumes, 11.5 V, because that is the model the torque-limited rapid speed uses. The design asked for the measured supply. The robot reports both: `pred_vm_mrps` is the prediction at the lowest supply measured during the moves (the driver's A0 reading). When `over` comes with a measured supply well below 11.5 V, the supply is the first suspect, not the model.

Two more points:

- **No acceleration test.** Grbl tunes acceleration by the same method. Here a stall from acceleration is far above anything the dial needs: the motor's torque margin at 1.04 A, about 0.115 N·m, over the rotor and dial inertia of 168 to 1,068 g·cm² gives 171 to 1,090 rev/s², and the dial speeds document's bound for the wheels to stay picked up is 34 rev/s². The test would stop on wheel overrun long before a stall, so `max_accel_mrps2` stays at the dial speeds document's value.
- **The settling time.** The physics needs far less than Ellis's 1 s: the encoder's filter (2.2 ms), one sample (1 ms), and the rotor's ringing after the ¼-turn slow-down, about 0.07° at 72 Hz or more, 1/50 of the loss limit (27 mN·m to slow 1,068 g·cm² at 40 rev/s², over a stiffness of about 22 N·m/rad for a 0.44 N·m motor with 50 rotor teeth). The 1 s costs about 35 s over a whole test and no more.

The simulator's motor (`host/sim/sim.h`, `World::motor`) skips steps when the lock's torque is above the model's torque at the speed. The host tests in `stall_test_test.cpp` run the test on it: a motor that matches the model, a motor weaker than the model that is fitted again and then agrees, a loss seen only at rest, a run to the top speed, the refusals, and Stop and a quiet host. On-target checks are in the firmware README.

## Data logging

The logging design is in the [controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf). This section says which firmware parts carry it, and adds one consequence of the flash rule. The ring is written (28 Nov), and its record is larger than the controller document assumed, so the ring is shorter: see Ring length below.

### What the controller document fixes

1. Every load cell sample goes into a ring in FRAM as it arrives. FRAM here is a write-ahead log: the sample is safe before anything else uses it.
2. The firmware records the sequence number of the last sample saved to flash. After a power loss it copies every newer sample from FRAM to flash.
3. At the end of each position, with the motor stopped, the position's samples are compressed and saved to the LittleFS file system in the 9.8 MB data partition. One position takes 0.15 to 1.0 s to save at the design speeds.
4. Fault data is the newest 60 s of the same ring. As built (29 Nov) the samples that are not stored have an area of their own beside the ring (The fault window as built).
5. If unsaved samples pass 75% of the ring, the firmware holds at the end of the current reading, saves, and carries on. As built (29 Nov) the save is taken between two moves without a change of state (Saving a run as built).
6. The newest 10 s of samples also sit in RAM, so the host can ask for a resend after a short link drop.

### Firmware parts

| Part | Job |
| --- | --- |
| SampleLog interface | The ring. FramLog writes to the FRAM chip. The same ring code keeps it in PSRAM if no FRAM chip answers. F9 does not hold then: PSRAM "loses the unsaved samples and the black box on a power cut", and the self-test result says which store is in use ([dashboard document](https://claude.ai/artifact/VrA8VVpLCVSadChkMRLEP4)) |
| Load cell task | Appends each sample to the SampleLog and to the 10 s RAM buffer |
| Storage task | Copies FRAM to LittleFS, writes checkpoints, serves stored data to the host. Works only at standstill, under the flash mutex |
| Sequence numbers | One counter for all samples, with no gap. It links the FRAM ring, the flash files and the host's resend requests. After a restart the count goes on from the newest sample in the ring |
| Record numbers | One counter for every 32-byte slot of the ring, samples and stored lines alike. It never repeats, so the newest record after a power loss is the valid slot with the highest number |

At initialization the firmware reads the FRAM chip's device ID and sizes the ring from its density code ([controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf)).

The chip driver and the ring are written and tested on the host, with a simulated chip that loses power after any byte. They have not run on a board. The [sample log note](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/sample-log.md) has the record format, each decision with its source, and 8 on-target checks.

### Ring length (28 Nov, shortened 29 Nov)

The ring holds about 63 s of samples on the board's 256 KB chip, beside the fault window's 100,848 bytes (The fault window as built). Before the window it held 102 s. The controller document worked out 6.8 minutes, for a record of 8 bytes (sample log note, Summary). The chip stays (Stuart, 28 Nov): "For now, assume 512 fram chip is off the table and we have what we have in 256". The ring is the same in both storage phases (see Storage phases below), because every sample passes through it on the way to flash.

- Why the record grew: a slot of 32 bytes holds the whole sample (sequence number, time, step count, dial angle, load, flags), a record number and a CRC-32 check value. The 8-byte record was sized before a sample carried time, step count and flags (sample log note, Decisions).
- The arithmetic: (262,144 − 100,848 − 64 bytes) ÷ 32 bytes = 5,038 slots, rounded down. 5,038 ÷ 80 samples/s = 63 s. Without the window: 8,190 slots, 102 s.
- Fault data: the newest 60 s, in the ring for samples that are stored and in the fault window for those that are not.
- What changes: the 75% rule (item 5 above) acts after about 47 s of unsaved samples (77 s before the window). A position slower than that pauses to save, once for each 47 s. The pause was designed as a Hold at the end of a reading, a save of 0.15 to 1.0 s, and Unhold. As coded on 29 Nov it is the save alone, between two moves (Saving a run as built).
- The ring stops when it is full of unsaved records and does not overwrite them (sample log note, Decisions: "stop when full"). While no run is being stored (before the first Start, or with `run_store` at 0), the firmware releases records without saving them once half the ring is unsaved, so the ring keeps taking samples. During a move that outlasts the ring, the records go to a buffer in PSRAM (Saving a run as built).
- The general practice for a write-ahead log is a save on a timer or a fill threshold, whichever comes first, and at idle moments where the application has them. PostgreSQL: "A checkpoint is begun every checkpoint_timeout seconds, or if max_wal_size is about to be exceeded, whichever comes first" ([PostgreSQL manual, WAL configuration](https://www.postgresql.org/docs/current/wal-configuration.html)). SQLite: "By default, SQLite does a checkpoint automatically when the WAL file reaches a threshold size of 1000 pages", and an application can "run checkpoints during idle moments" ([SQLite, write-ahead logging](https://www.sqlite.org/wal.html)). The robot's idle moment is the motor stop at the end of each position, and its threshold is the 75% rule. When the threshold acts often, PostgreSQL's advice is to give the log more room: such a message "is not cause for alarm, but if it appears often then the checkpoint control parameters should be increased". On a fixed chip, more room means a shorter position or a smaller record.

#### A position longer than 47 s: the options

Position times are from the dial speeds model (`speed_limits.py` of the [dial speeds document](https://claude.ai/artifact/PdmwYNfszf2C1TBCoD49bp), run 28 Nov). Scatter is the standard deviation of the contact point from the firmware's own fit, simulated with `firmware/tools/reading_stop_check.py` over 6,000 readings at 0.55 mN·m/°, 0.75 number/s and a 2 mN·m stop rise, with 18° of free-running line for the long approach and 3° for the short back-off. The requirement R6 is 0.13°. The table gives each option's gain and cost. Which to use is Stuart's call, and the first three can be combined.

| Option | Position | Save pauses | Gain | Cost | State |
| --- | --- | --- | --- | --- | --- |
| Long approach, 5 readings, pause to save | 93 s | 1 | Scatter 0.026°. Keeps the long logged approaches that phase 1 needs to set the fit window | One Hold, save and Unhold in each position: 0.15 to 1.0 s, which is 0.2% to 1.1% of the position (my arithmetic) | Today's method. The pause is coded (29 Nov) as a save between two moves, with no Hold |
| 3 readings | 58 s | 1 | 35 s less per position. No pause before the fault window shortened the ring | Scatter 0.032° | `n_read` is a run setting, 1 to 9 |
| Short back-off before repeat readings | 42 s | 0 | No pause, and 51 s less per position | Scatter 0.036° with 5 readings. The repeat readings no longer log a long approach | Not coded. Planned as profile settings |
| Change-based records in the ring | 93 s | 0 | About 100 s of ring beside the fault window (my arithmetic: 161,232 bytes at about 20 bytes a sample) | One damaged record costs up to 1 s of samples, not 1 sample. Up to 1 s at the old end of the fault data cannot be read. New record format, start-up recovery and power-cut tests (sample log thread, 28 Nov) | Not built |

With all three mapping changes of the dial speeds document a position takes 37 s.

- Whole records and change-based records (researched 28 Nov, after Stuart asked). Loggers with room to spare write whole records: PX4 puts a 64-bit timestamp in microseconds in every message and does not compress ([ULog format](https://github.com/PX4/PX4-Autopilot/blob/main/docs/en/dev_log/ulog_file_format.md)), and ArduPilot writes fixed whole records ([LogStructure.h](https://github.com/ArduPilot/ardupilot/blob/master/libraries/AP_Logger/LogStructure.h)). Loggers short of room store the change from the last sample, with a whole record at intervals. The standard for space data: "periodic insertion of reference samples may be required ... to prevent transmission channel errors from propagating excessively through the decompressed data" ([CCSDS 121.0-B-3](https://public.ccsds.org/Pubs/121x0b3.pdf), section 3). Cleanflight's Blackbox does it "in order to reduce the required datarate", and names the cost: "When one interframe fails to decode, all following interframes will be undecodable up until the next intraframe" ([Blackbox internals](https://github.com/cleanflight/cleanflight/blob/master/docs/development/Blackbox%20Internals.md)). Whole records are what is built and tested. Change-based records with a whole sample at intervals would take about 20 bytes a sample and hold about 164 s on the whole 256 KB chip, about 100 s beside the fault window (my arithmetic, not built). The table above has both.

### Storage phases (28 Nov)

Every storage figure in this document belongs to one of two phases. Stuart, 28 Nov: "When we talk about storage space, can we make clear current store everything for debugging and researched best practice storage once kinks worked out".

| | Phase 1: now, while building and bench testing | Phase 2: once the robot works |
| --- | --- | --- |
| What flash keeps | Every sample taken where something uses the samples (Storing samples where they are used), lossless | The tiers of the [dashboard document](https://claude.ai/artifact/VrA8VVpLCVSadChkMRLEP4), "How much to keep at full rate": full rate for each fit window and the first wheel-count turn, "min, mean and max load per dial number" for parking turns and travel, and the newest 60 s as fault data |
| Flash size | About 1.75 bytes a sample after prediction and Rice codes (dashboard document, Storage on the robot; [CCSDS 121.0-B-3](https://public.ccsds.org/Pubs/121x0b3.pdf)). About 8.4 kB of samples and 2 kB of events a position, so about 940 positions in the 9.8 MB partition: 6 to 9 three-wheel runs at 100 to 150 positions a run (sample log thread's estimate) | No figure yet. The bench logs of phase 1 set the tier sizes |
| FRAM ring | Every stored sample: 63 s, saved by 47 s. Beside it the fault window: the newest 60 s of samples not stored | The same |
| Events, commands, run header, health records | All stored (see What is saved besides samples) | The same |
| Approach to each contact point | Long, on every reading, so the logs can set the fit window | A length the logs support. "Record everything" stays a run setting |

The compression and the run files in flash are not coded yet. They come with run storage.

### What is saved besides samples (28 Nov)

Samples are not enough. Every recorder below also saves what the machine was told, what it did and how it was set up, in the same log as the sensor data. This design sent those records to the host and stored only the samples, so a run left alone lost them. The firmware will store them too.

#### What the sources record

The sources are of four kinds: a standard (PackML), a regulation (49 CFR 563), embedded-device practice (Memfault) and four analog systems that log their own work (ArduPilot, PX4, Klipper, F Prime).

| Source | Why it fits | What it records besides sensor data |
| --- | --- | --- |
| [ArduPilot onboard log](https://ardupilot.org/copter/docs/logmessages.html) | An open flight controller: a microcontroller that logs to its own memory with no computer attached | PARM "parameter value". MODE "vehicle control mode information". EV "Specifically coded event messages". ERR "Specifically coded error messages". MSG "Textual messages". CMD "Uploaded mission command information". VER "Ardupilot version". PM: "Main loop rate", "Number of long loops detected", "Maximum loop time" |
| [PX4 ULog file format](https://docs.px4.io/main/en/dev_log/ulog_file_format.html) | The same kind of device, with a published file format | "software version, message format, initial parameter values". A parameter message again "if a parameter dynamically changes during runtime". "Logged string message, i.e. printf() output". "Mark a dropout (lost logging messages)". Crash data appended to the log. `sys_uuid`, `time_ref_utc` |
| Klipper ([contact page](https://www.klipper3d.org/Contact.html), [debugging page](https://www.klipper3d.org/Debugging.html)) | The motion-control firmware this design already follows | A log "engineered to answer common questions the Klipper developers have about the software and its environment (software version, hardware type, configuration, event timing, and hundreds of other questions)". "Statistics on bandwidth, micro-controller load, and host buffer load" |
| [NASA F Prime](https://fprime.jpl.nasa.gov/latest/docs/user-manual/overview/04-cmd-evt-chn-prm) | Flight software for a machine that works out of contact, as the robot does when the laptop is away | "Events represent a log of activities taken by the embedded system." "They should all be captured for downlink." Severity COMMAND: "events tracing the execution of commands" |
| [PackML Admin tags](https://reference.opcfoundation.org/specs/OPC-30050/6.3.4) | The state model this firmware uses | AlarmHistory. Warning. StopReason: "the first event captured during an abort, held, suspended or stop event". StateCumulativeTime. ProdProcessedCount. ProdDefectiveCount |
| [Event data recorder rule, 49 CFR 563.7](https://www.ecfr.gov/current/title-49/part-563) | The legal minimum for a car's black box: what must survive around a fault | Operator inputs ("Service brake, on/off"). "Ignition cycle, crash", defined as "the number (count) of power cycles applied to the recording device at the time when the crash event occurred". "Complete file recorded (yes, no)" |
| [Memfault firmware SDK](https://docs.memfault.com/docs/mcu/introduction) | Embedded-device practice, already used for the assertion rules | "Coredumps (including backtraces, fault registers, etc.), logs, reboot reasons, and metrics" |

**Where they agree.** Beside the sensor data, the sources keep the same few kinds of record:

- State and mode changes: ArduPilot MODE, PackML StopReason, F Prime events.
- Faults and restarts: ArduPilot ERR, PackML AlarmHistory, Memfault "coredumps" and "reboot reasons", the power-cycle count of 49 CFR 563.
- Commands and operator inputs: ArduPilot CMD, F Prime COMMAND events, the "Service brake, on/off" input of 49 CFR 563.
- Setup and identity: ArduPilot PARM and VER, PX4 "software version" and "initial parameter values", Klipper "software version, hardware type, configuration".
- Health counters: ArduPilot PM, PX4 dropouts, Klipper load statistics, Memfault metrics.
- Completeness: PX4 marks a dropout, 49 CFR 563 records "Complete file recorded (yes, no)".

**Where they differ, and why.**

- Where the log lives. Klipper writes its log on the host computer, at `~/printer_data/logs/klippy.log` ([Klipper contact page](https://www.klipper3d.org/Contact.html)), because Klipper's main program, Klippy, "is intended to run on a low-cost computer" beside the microcontroller ([Klipper code overview](https://www.klipper3d.org/Code_Overview.html)). ArduPilot, PX4 and F Prime keep the log on the device, because the device works with no computer attached. The robot works on when the laptop is away (F Prime row), so the device-side practice fits it.
- How much is kept. 49 CFR 563 keeps a window around the event, for example vehicle speed from 20 s before it to the event ([49 CFR 563.7](https://www.ecfr.gov/current/title-49/part-563), Table I). The flight logs keep the whole flight. This firmware is in storage phase 1, which keeps everything (Storage phases). A window like 563's is one option for phase 2.
- Debug text. PX4 keeps "printf() output". F Prime says of its DIAGNOSTIC events: "Usually not sent to the ground". The firmware follows F Prime while the motor turns: a line of text takes ring slots that the samples need (Where the events go gives the size of a line).

The regulation and Memfault fit the robot less closely than the flight controllers, so they carry less weight. They add nothing that the closer sources leave out.

#### What this design saves today, and what changes

"Saved" means kept on the robot through a power loss. Each change below adds a kind of record on which the sources above agree.

| Kind of record | Saved today | Change |
| --- | --- | --- |
| Samples | Yes, every one (F9) | None |
| Events: state and mode changes, holds, each reading with its fit result, rejected readings, tare, self-test result, faults | No. They go to the host as they happen. Only the newest fault record is kept | Store every event the firmware sends, in order with the samples |
| Commands from the host, accepted or refused | No | Store each one as an event, with the link it came from |
| Settings | The checkpoint holds the current values | A run header with every setting at Start. Each later change is an event |
| Identity: firmware version, protocol version, sensors, log store, board | No. Sent in `hello` only | In the run header |
| Restarts: reset reason, place of a failed assertion | Held only until the next restart | A boot record as the first event after every restart, with a boot count kept in settings memory |
| Clock time | No. The robot has no clock, only time since start-up | The host sends its clock time with Start, and the run header stores it beside the robot's own time |
| Health: longest gap between samples, samples missed, lowest free memory, processor load, link drops, damaged lines received, highest fill of the FRAM ring | No | One record at the end of each position. Each item has a counterpart in a flight controller's log. ArduPilot PM: "MaxT: Maximum loop time", "Mem: Free memory available", "Load: System processor load". ArduPilot DSF: "Dp: Number of times we rejected a write to the backend", "FMn: Minimum free space in write buffer in last time period". ArduPilot RAD: "RxErrors: damaged packet count" ([ArduPilot LogStructure.h](https://github.com/ArduPilot/ardupilot/blob/master/libraries/AP_Logger/LogStructure.h)). PX4: "dropouts # number of failed buffer writes due to buffer overflow", "message_gaps", "buffer_used_bytes" ([LoggerStatus.msg](https://github.com/PX4/PX4-Autopilot/blob/main/msg/LoggerStatus.msg)). Lowest free memory is `heap_caps_get_minimum_free_size()`, which "gives a "worst case" indication for all-time minimum free heap" ([ESP-IDF heap memory](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/mem_alloc.html)). Processor load was added on 28 Nov: the Arduino core is built with FreeRTOS run-time statistics on (`CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS=y` in the `sdkconfig` of the installed ESP32-S3 libraries), so `ulTaskGetIdleRunTimePercent()` needs no build change. Built on 29 Nov with one figure for each core: The health record as built |
| Completeness | Sequence numbers show a gap | A "complete" flag in the run's result, and an event wherever samples are missing |
| Lifetime counts: power cycles, runs, positions, rejected readings, motor running time | No | Kept in settings memory. Lowest priority |

Not saved: debug text while the motor turns (F Prime calls this severity DIAGNOSTIC, "Usually not sent to the ground"), and the Wi-Fi passphrase in any log (F19).

#### Where the events go

Events go into the same FRAM ring as the samples. ArduPilot and PX4 both put every message type in one log. One log means one order of events and one download for the host. Each stored line carries its own time, and the ring's record numbers give the order. The samples keep their own sequence numbers, so that those stay without a gap for the host's resend (sample log note).

The cost is small (my arithmetic, with sizes from the [controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf)):

- A position gives about 20 events: 3 to 5 readings at each of two contact points, the position result, and the moves between them. At about 100 bytes each as JSON text, that is 2 kB.
- In FRAM, one minute of samples is 80 samples/s × 60 s = 4,800 slots. A line of 100 bytes takes 5 slots (14 bytes of text in its first slot, 23 in each later one), so 20 events take 100 slots. The events add 2%.
- In flash, in phase 1 (every sample kept), a position's compressed samples take about 8.4 kB. With 2 kB of events the 9.8 MB partition holds about 940 positions, down from about 1,170.

In the ring a stored line is the protocol line itself, as JSON text (`SampleLog::appendLine`). The format of the flash files is decided with the run storage code.

### Consequence of the flash rule for downloads

Reading stored data from flash suspends both cores in the same way as writing it (see No flash access while the motor turns). Stored data therefore reaches the host only while the motor is stopped.

- Live samples are not affected. They come from RAM.
- A resend of the last 10 s is not affected. It comes from RAM.
- A download of older data during a run moves in bursts: at the end of each position, and in Held, Stopped, Idle and Complete.

U10 asks for a progress bar on that download. The bar will advance in steps during a run. This goes to the dashboard work as a note.

## Host communication

The robot joins your home Wi-Fi as a station, announces itself by mDNS and DNS-SD, and runs a TCP server that the dashboard connects to. The same protocol runs over USB as the backup. No cloud service, no message broker and no sign-in are involved.

You asked for the experience of Bambu Studio finding and monitoring a printer over Wi-Fi, with the mechanism taken from best practice. The mechanism below comes from Internet standards (RFC 6762 and RFC 6763 for discovery), from Espressif's documentation for the chip, and from several analogs that are compared row by row in the tables below: ESPHome, FluidNC, RepRapFirmware and Espressif's own provisioning manager. Bambu's own mechanism (SSDP and MQTT) is not copied.

### What you will see

1. First use: plug in USB once and enter your Wi-Fi name and password in the dashboard.
2. After that: power the robot, open the dashboard, and the robot appears and connects without an address.
3. If discovery fails on your network: type the robot's host name or IP address.

### Choices and their sources

| Topic | Choice | Source |
| --- | --- | --- |
| Wi-Fi mode | Station mode only. The robot never runs as an access point | F11 |
| Provisioning (first Wi-Fi credentials) | Improv Wi-Fi over the USB serial port | "Improv Wi-Fi is an open standard for connecting devices to Wi-Fi using Bluetooth LE or Serial" ([Improv](https://www.improv-wifi.com/)). The serial form needs only the USB cable the robot already has ([Improv via Serial](https://www.improv-wifi.com/serial/)) |
| Service discovery | mDNS host name plus a DNS-SD service, type `_safecracker._tcp` | [RFC 6762](https://www.rfc-editor.org/rfc/rfc6762.txt) and [RFC 6763](https://www.rfc-editor.org/rfc/rfc6763.txt). "Both Home Assistant and the ESPHome dashboard use mDNS to identify the IP address of all ESPHome nodes on the network" ([ESPHome mDNS](https://esphome.io/components/mdns/)) |
| Service name length | 11 characters | Service names "may be no more than fifteen characters long" (RFC 6763) |
| TXT record | `txtvers=1` first, then firmware version (`fw`), protocol version (`proto`), the fingerprint of the update key (`key`, absent without one) and the result of the last update (`update`). The update command reads them without connecting | "It is recommended that authors defining DNS-SD profiles include an attribute of the form 'txtvers=x' ... and require it to be the first key/value pair in the TXT record" (RFC 6763, 6.7) |
| Fallback when discovery fails | Typed host name or IP address | ESPHome: wait for discovery "or add the device manually" ([ESPHome native API](https://esphome.io/components/api/)) |
| Transport | The robot is a TCP server. The host is the client | "In the ESPHome native API each ESP is its own server. With MQTT, when the broker shuts off nothing can communicate anymore" (ESPHome native API) |
| Protocol | JSON Lines, the messages defined in the dashboard document, the same on TCP and USB | F11, F13; [dashboard document](https://claude.ai/artifact/VrA8VVpLCVSadChkMRLEP4) |
| Which link commands | The link that sent the latest `hello` message | Dashboard document |
| Heartbeat | The host sends a message at least every 125 ms and repeats a held jog every 125 ms. The firmware's host heartbeat timeout and hold-to-run timeout are both 0.5 s | D3 in the dashboard document, revised 28 Nov |
| A jog ends when its button is released | The host sends `jog_stop` on release, and the jog starts to stop on the robot's next pass (1 ms). The 0.5 s hold-to-run timeout stays for a host that goes quiet. Without the command a released jog ran on for up to 0.5 s, about half a number at 1 number per second (my arithmetic) | Hold-to-run is a control that acts "as long as it is pressed or touched" (Axelent, in the Glossary). Grbl: when the joystick returns to neutral, "stop the jog loop and simply send Grbl a jog cancel real-time command"; Jog Cancel "is ignored, if not in a JOG state" ([jogging.md](https://github.com/gnea/grbl/blob/master/doc/markdown/jogging.md), [commands.md](https://github.com/gnea/grbl/blob/master/doc/markdown/commands.md)). LinuxCNC has `jog(linuxcnc.JOG_STOP, …)` beside `JOG_CONTINUOUS` ([Python interface](https://linuxcnc.org/docs/html/config/python-interface.html)) |
| The host can restart the robot | `restart` is accepted in Idle, Stopped and Aborted, where the driver is disabled and no run is under way: the states that take a firmware update, which ends in a restart too. A new image that still awaits its confirmation refuses it, because a restart would roll that image back. The acknowledgement leaves first, and the chip restarts 0.1 s later. A setting that is read at start, such as `angle_src`, then needs one action on the dashboard and no hand on the board | Machines of this kind have the command: Klipper's `FIRMWARE_RESTART` "also clears any error state from the micro-controller" ([G-Codes](https://www.klipper3d.org/G-Codes.html)); RepRapFirmware's M999 "Restarts the firmware using a software reset" ([Duet G-code reference](https://docs.duet3d.com/User_manual/Reference/Gcodes)); ESPHome's restart button lets you "restart your node remotely" ([ESPHome](https://esphome.io/components/button/restart/)). They differ on when. Grbl's soft reset "Accepts and executes this command at any time", and "If reset while in motion, Grbl will throw an alarm to indicate position may be lost" ([commands.md](https://github.com/gnea/grbl/blob/master/doc/markdown/commands.md)). ArduPilot does the opposite: "refuse reboot or shutdown when armed", and "send ack before we reboot" ([GCS\_Common.cpp](https://github.com/ArduPilot/ardupilot/blob/master/libraries/GCS_MAVLink/GCS_Common.cpp), `handle_preflight_reboot`). Grbl's reset is also its way to halt a move. This robot has Stop and Abort for that, so it follows ArduPilot, and a run cannot be lost to the command (my reasoning). The 0.1 s is the Arduino core's own wait before the restart that ends an update: "let serial/network finish tasks", `delay(100)` ([ArduinoOTA.cpp](https://github.com/espressif/arduino-esp32/blob/master/libraries/ArduinoOTA/src/ArduinoOTA.cpp), read in core 3.3.13) |
| The host learns the dial position on connecting | The robot sends the event `dial_zero` after each `hello` and after each accepted `dial` command: the sensor angle at which the dial shows 0, or nothing set. The host turns sample angles into dial numbers with it | Grbl reports its work coordinate offset in the status report, "immediately in the next report, if an offset value has changed" and "in the first report after a reset", so that a host "can easily compute the other position vector" ([interface.md](https://github.com/gnea/grbl/blob/master/doc/markdown/interface.md)). LinuxCNC's status carries `g5x_offset`, the "offset of the currently active coordinate system" (Python interface). Klipper's status carries `homing_origin`, "the origin of the gcode coordinate system" ([Status reference](https://www.klipper3d.org/Status_Reference.html#gcode_move)) |
| Host-side discovery library | python-zeroconf | [python-zeroconf](https://github.com/python-zeroconf/python-zeroconf). Moonraker, Klipper's network server, uses the same library for its `[zeroconf]` option ([Moonraker configuration](https://github.com/Arksine/moonraker/blob/master/docs/configuration.md)) |

### Provisioning options considered

| Option | For | Against |
| --- | --- | --- |
| Improv Wi-Fi over USB serial (chosen) | Open standard. Uses the USB link that F11 already requires | Needs the cable once |
| Bluetooth LE provisioning | "The phone app can discover and connect to the device without requiring the user to go out of the phone app" ([ESP-IDF provisioning](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/provisioning/provisioning.html)) | "The Bluetooth LE transport consumes about 110 KB memory at runtime" (same page). Needs a phone app or a second radio stack in the dashboard |
| SoftAP (the robot as a temporary access point) | No cable | Excluded by F11 |

The firmware side uses the Improv C++ SDK ([Improv code](https://www.improv-wifi.com/code/)). Improv packets start with the header `IMPROV`, so they share the USB serial port with the JSON Lines protocol. ESPHome shares one port the same way: "By default Improv shares the logger's serial port" ([ESPHome improv\_serial](https://esphome.io/components/improv_serial/)).

### Details settled while writing the Wi-Fi code (28 Nov)

The table above left some details open. Writing the code needed an answer for each. The firmware README lists the checks to run on the first board, because none of this has run on a board yet.

| Detail | Choice | Source |
| --- | --- | --- |
| TCP port | 50505, on the robot and on the simulator. The dashboard reads the port from the DNS-SD record, so you type it only if discovery fails | Ports 49152 to 65535 "have been specifically set aside for local and dynamic use and cannot be assigned through IANA. Application software may simply use any dynamic port that is available on the local host, without any sort of assignment" ([RFC 6335](https://www.rfc-editor.org/rfc/rfc6335.txt), 8.1.2). RFC 6335 leaves the number inside the range to the application, and 50505 is in it. The simulator's first port, 8765, is assigned to another service, "Ultraseek HTTP" ([IANA registry](https://www.iana.org/assignments/service-names-port-numbers/service-names-port-numbers.xhtml?search=8765)), and using an assigned-range number without assignment "is never appropriate" ([RFC 7605](https://www.rfc-editor.org/rfc/rfc7605.txt), 7.8) |
| Lines from a link that is not in command | Ignored, unless the line is `hello`. At power-on the USB link is in command | Follows from the row "Which link commands". A `ping` from another link must not keep a jog alive (my reasoning) |
| TCP clients served at once | Two. A third connection replaces the one that is not in command | The Modbus TCP implementation guide lets the designer fix the number: "the designers can set the number of connections at design time if required", and when it is exceeded "the oldest unused connection is closed" ([Modbus Messaging on TCP/IP Implementation Guide V1.0b](https://millenia.cars.aps.anl.gov/software/epics/Modbus_Messaging_Implementation_Guide_V1_0b.pdf), 4.2.1; a mirror, because modbus.org refuses automated reading). RepRapFirmware, a motion controller with a command line over TCP, serves two: `NumTelnetResponders = 2`, "the number of concurrent Telnet sessions we support" ([Network.h](https://github.com/Duet3D/RepRapFirmware/blob/3.6-dev/src/Networking/Network.h)). ESPHome allows 5 on an ESP32, and names the cost of each: "each active API connection consumes approximately 500–1000 bytes of RAM while connected" ([ESPHome native API](https://esphome.io/components/api/), `max_connections`). The robot has one dashboard; the second place lets it reconnect before its old connection has closed |
| Small messages are sent at once (TCP\_NODELAY) | On | The standard allows it and bounds the other delay: "A TCP SHOULD implement the Nagle Algorithm ... However, there MUST be a way for an application to disable the Nagle algorithm on an individual connection", and an acknowledgment's delay "MUST be less than 0.5 seconds" ([RFC 1122](https://www.rfc-editor.org/rfc/rfc1122.txt), 4.2.3.4 and 4.2.3.2). 0.5 s is the hold-to-run timeout, so a held jog command must not wait for either. The dashboard sets the option on its end too. ESPHome's API server sets it for state messages and leaves it off only for log lines: "Log messages enable Nagle (NODELAY off) to coalesce small packets" ([api\_connection.cpp](https://github.com/esphome/esphome/blob/dev/esphome/components/api/api_connection.cpp)) |
| Improv commands answered | Send Wi-Fi settings, request current state, request device information, request scanned Wi-Fi networks, get network state. Any other command gets the error "unknown RPC command" | [Improv via Serial](https://www.improv-wifi.com/serial/). ESPHome's device code answers the same five ([improv\_serial\_component.cpp](https://github.com/esphome/esphome/blob/dev/esphome/components/improv_serial/improv_serial_component.cpp)), and the firmware copies its packet layout and order of replies |
| Time allowed to join a network | 30 s, then the error "unable to connect" | ESPHome: `WIFI_CONNECT_TIMEOUT_MS = 30000` ([improv\_serial\_component.h](https://github.com/esphome/esphome/blob/dev/esphome/components/improv_serial/improv_serial_component.h)) |
| A half-received Improv packet | Dropped after 100 ms without a byte | ESPHome: `IMPROV_SERIAL_TIMEOUT = 100` (same file) |
| After a failed attempt with new Wi-Fi settings | The robot rejoins the network it had | Matter, the smart-home standard, requires it of every device: `RevertConfiguration()` "Reverts the network configurations to the last committed one. This function is expected to be called when failsafe timeout reached" ([NetworkCommissioning.h](https://github.com/project-chip/connectedhomeip/blob/master/src/include/platform/NetworkCommissioning.h)). ESPHome's Improv code stores new settings only after the robot has joined with them (`save_wifi_sta` after the connection check), and drops them when the attempt times out (`clear_sta`) ([improv\_serial\_component.cpp](https://github.com/esphome/esphome/blob/dev/esphome/components/improv_serial/improv_serial_component.cpp)) |
| Wi-Fi settings while the motor driver is enabled | Refused. The robot reports the Improv state Stopped | Saving the passphrase writes flash (see No flash access while the motor turns). Improv defines Stopped as "Provisioning is unavailable" (Improv via Serial) |
| Network list (scan) and joining | A scan stops the robot's attempts to join its stored network, and the robot starts them again afterwards. No scan runs while new settings are being tried | The Wi-Fi driver refuses both while it is connecting: "ESP\_ERR\_WIFI\_STATE: WiFi still connecting when invoke esp\_wifi\_scan\_start", and the same for `esp_wifi_set_config` ([esp\_wifi.h](https://github.com/espressif/esp-idf/blob/v5.5/components/esp_wifi/include/esp_wifi.h)) |
| Reconnecting | Left to the Arduino core, which reconnects by itself after a lost connection | `_is_staReconnectableReason` in [STA.cpp](https://github.com/espressif/arduino-esp32/blob/master/libraries/WiFi/src/STA.cpp) lists the reasons it retries, among them `WIFI_REASON_BEACON_TIMEOUT` and `WIFI_REASON_NO_AP_FOUND` |
| The robot's address, told to the host | A `wifi` event in the JSON Lines protocol: online or not, IP address, host name, port. Sent on a change and after each `hello` | With it the dashboard can open the Wi-Fi link straight after USB setup, even where the network blocks mDNS. Three analogs pass the address to the host at the end of setup for the same purpose. ESPHome, as `{{ip_address}}` in its `next_url` ([ESPHome improv\_serial](https://esphome.io/components/improv_serial/)). WLED, in its Improv reply, "http://%d.%d.%d.%d" built from `localIP()` ([improv.cpp](https://github.com/wled/WLED/blob/main/wled00/improv.cpp)). Espressif's provisioning manager, whose connected-state reply carries `ip4_addr` ([wifi\_constants.proto](https://github.com/espressif/esp-idf/blob/v5.5/components/wifi_provisioning/proto/wifi_constants.proto)). Improv's own reply carries only a web page URL, and the robot has no web page, so the address goes in the robot's own event |
| Host name | A setting. `safecracker` for a robot that was never named, so the address is `safecracker.local`. It is set over USB with Improv's own command, Get/Set Hostname (`firmware/tools/wifi_setup.py hostname <name>`): letters, digits and hyphens, 1 to 32 characters, no hyphen at either end. The same text is the DNS-SD service instance name. A name that the mDNS component picks after a conflict, such as `safecracker-2`, is stored and reported in the `wifi` event. The name is saved only while the motor driver is disabled. Stuart chose this on 28 Nov | All the evidence, weighed together. **Standards.** The service name "SHOULD be configurable by the user setting up the service, so that he or she may give it an informative name. However, the device or service SHOULD NOT require the user to configure a name before it can be used", and the default "should be short and descriptive" ([RFC 6763](https://www.rfc-editor.org/rfc/rfc6763.txt), 4.1.1). After a name conflict the device picks a new name, for instance by "appending the digit "2" to the name", and should "record this newly chosen name in persistent storage so that the device will use the same name the next time it is power-cycled" ([RFC 6762](https://www.rfc-editor.org/rfc/rfc6762.txt), section 9). The setup protocol the robot already speaks has the command: "Sending the command with data will set the hostname", and "Hostnames must conform to RFC 1123 and can contain only letters, numbers and hyphens" ([Improv via Serial](https://www.improv-wifi.com/serial/), Get/Set Hostname). "The last character must not be a minus sign" ([RFC 952](https://www.rfc-editor.org/rfc/rfc952.txt)), and the first may be "either a letter or a digit" ([RFC 1123](https://www.rfc-editor.org/rfc/rfc1123.txt), 2.1). **Platform.** The Wi-Fi interface takes a host name of "Maximum length 32 bytes" ([esp\_netif.h](https://github.com/espressif/esp-idf/blob/v5.5/components/esp_netif/include/esp_netif.h), `esp_netif_set_hostname`). Espressif's mDNS component renames in memory only (`mangle_name` in [mdns\_receive.c](https://github.com/espressif/esp-protocols/blob/mdns-v1.15.1/components/mdns/mdns_receive.c)) and tells the firmware through a callback, "Register a callback notified when the hostname changes" ([mdns.h](https://github.com/espressif/esp-protocols/blob/mdns-v1.15.1/components/mdns/include/mdns.h)), so the firmware stores the name itself. **Analogs.** RepRapFirmware has one machine name, set with M550, which "shows at the top of the DWC page" and "is also used to allow local network discovery using mDNS" ([Duet G-code reference, M550](https://docs.duet3d.com/User_manual/Reference/Gcodes)). Its network name is that name in lower case with only letters, digits, `-` and `_` kept, 15 characters at most (`SetHostname` in [Network.cpp](https://github.com/Duet3D/RepRapFirmware/blob/3.6-dev/src/Networking/Network.cpp)). FluidNC's `Hostname` setting takes 1 to 32 characters, "only letters, digits and -" ([WifiConfig.cpp](https://github.com/bdring/FluidNC/blob/main/FluidNC/src/WebUI/WifiConfig.cpp), [NetSettings.cpp](https://github.com/bdring/FluidNC/blob/main/FluidNC/src/WebUI/NetSettings.cpp)). ESPHome's name "May only contain lowercase characters, digits and hyphens" ([ESPHome core](https://esphome.io/components/esphome/)), and ESPHome gives the same text to the host name and the instance name (`mdns_hostname_set(hostname); mdns_instance_name_set(hostname);` in [mdns\_esp32.cpp](https://github.com/esphome/esphome/blob/dev/esphome/components/mdns/mdns_esp32.cpp)). **Where they agree.** A short default, a name the user can change, and letters, digits and hyphens. **Where they differ.** The standard asks that a renamed name be stored. ESPHome's ESP32 code does not ask the component to report a changed name (no `mdns_register_hostname_changed_callback` in mdns\_esp32.cpp), and RepRapFirmware's `SetHostname` only copies the name it is given. FluidNC's mDNS code was not read: its file was not found at the paths tried. **Fit to this robot.** Every source's reason is telling several devices apart, and there is one robot today, so the gain shows with a second robot. **Known problem.** Users report a computer's network name that keeps changing (Apple Support Communities, [Shared name of Mac keeps changing](https://discussions.apple.com/thread/6626663) and [Computer Name changes when waking from sleep](https://discussions.apple.com/thread/3869058)). Only the titles could be read, because the pages did not load as text, so whether a stored renamed name is the cause is not established here. A stored `safecracker-2` is set back with the same command |
| Order of the TXT record | `txtvers=1` is added last in the code | Espressif's mDNS component puts each new pair in front of the earlier ones (`new_txt->next = srv->txt` in [mdns\_responder.c](https://github.com/espressif/esp-protocols/blob/master/components/mdns/mdns_responder.c)), and RFC 6763 wants `txtvers` first. An on-target check confirms the order |
| Improv SDK and memory | The SDK reads each packet and builds each reply. Its reply builder allocates nothing. Its packet reader builds two strings for a Wi-Fi settings packet | [Improv C++ SDK](https://github.com/improv-wifi/sdk-cpp) 1.2.7, copied into the repository with one local fix listed in its README. Libraries are outside the coding rules (see Coding rules) |

Two related options are not built. Stuart agreed on 28 Nov to leave both out. The downsides listed are what the user would notice, not the work of building them.

| Option | Sources | Gain | Downside |
| --- | --- | --- | --- |
| A separate display name that may hold spaces and any characters | Improv's Get/Set Device Name command (0x06), which "may alter the default "hostname" or not"; ESPHome's optional `friendly_name`; RepRapFirmware has one free-text name and derives the network name from it; FluidNC has a host name only. RFC 6763, 4.1.1 allows "arbitrary Net-Unicode text" in an instance name and does not require it | A name such as "Vault robot" in the dashboard's list | Two names for one robot that can disagree: the name in the list is then not the address you type. RFC 6763, Appendix C argues for "a tight bidirectional one-to-one mapping between what the user sees on the screen and what is really happening" |
| Setting the name over Wi-Fi, through the JSON protocol | RepRapFirmware: "the same commands can be sent from any of the GCode sources" ([Duet G-code reference](https://docs.duet3d.com/User_manual/Reference/Gcodes)). ESPHome renames over the network. Against: "functionality that allows security-relevant changes in configuration via a network interface shall only be accessible after authentication" ([ETSI EN 303 645](https://www.etsi.org/deliver/etsi_en/303600_303699/303645/03.01.03_60/en_303645v030103p.pdf), 5.5-5; its examples are keys and passwords, so a host name is a borderline fit). Improv puts the command on the setup path, the cable | No USB cable needed to rename | The Wi-Fi link has no sign-in, so any device on the home network could rename the robot, and the dashboard and the update command would not find it under the name they know. The address also changes in the middle of a session: after a rename ESPHome needs a temporary `use_address` setting, "otherwise it will try to upload to the old address" ([ESPHome core](https://esphome.io/components/esphome/), Changing ESPHome Node Name) |

If a display name is wanted later, the standard's place for it is the service instance name, set with Improv's Device Name command. Renaming over Wi-Fi gets a second look if the link ever gets a sign-in.


The simulator's TCP stream stands for the USB port, so it answers Improv packets too. The dashboard's Wi-Fi setup can be developed against it before a robot exists.

### Wi-Fi behaviour

- On a disconnect the firmware reconnects and reopens its server socket. "The most common event handle code for this event in application is to call esp\_wifi\_connect() to reconnect the Wi-Fi", and "the application callback can choose to close all sockets and re-create them" ([ESP-IDF Wi-Fi guide](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/api-guides/wifi.html)).
- Wi-Fi power saving is switched off with `WiFi.setSleep(false)` ([WiFiGeneric.h](https://github.com/espressif/arduino-esp32/blob/master/libraries/WiFi/src/WiFiGeneric.h)). "The default Modem-sleep mode is WIFI\_PS\_MIN\_MODEM", in which the "station wakes up every DTIM to receive beacon" ([ESP-IDF Wi-Fi guide](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/api-guides/wifi.html)). Commands to the robot can wait for that wake-up, against a hold-to-run timeout of 0.5 s, and the robot runs from a 12 V supply with no need to save power (my reasoning).
- A run does not depend on Wi-Fi (F8). Only host-commanded motion stops when the host heartbeat times out.
- mDNS works on the local network only. That matches the decision to keep the robot off the Internet.
- Any device on your home network can connect, because there is no sign-in (U22).

### What never waits for the network

- The Encoder, Load cell and Procedure tasks never call a network function. They put samples and events in queues.
- The Communication task, on core 0, empties those queues. If the host is slow or away, live samples are dropped from the queue to the host, never from the FRAM log.
- Built on 28 Nov for the Procedure and Communication tasks (see Procedure and Communication tasks as built).
- The host fills any gap afterwards with the `resend` message or a download (see Data logging).

## Firmware update

The firmware can be updated over Wi-Fi (OTA). A new firmware must confirm itself within 60 s of its first start, or the previous one returns. A USB upload takes the same path. The Nano ESP32 already has what this needs, so no hardware changes.

### What the board already provides

| Item | Fact | Source |
| --- | --- | --- |
| Two OTA app partitions | 3 MB each | [Partition table](https://github.com/espressif/arduino-esp32/blob/master/tools/partitions/app3M_fat9M_fact512k_16MB.csv). "OTA requires configuring the Partition Tables of the device with at least two OTA app slot partitions" ([ESP-IDF OTA](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/ota.html)) |
| Safe against power loss during an update | The running firmware is not overwritten | If "power is cut off during the update, the chip will remain operational and capable of booting the current application" (ESP-IDF OTA) |
| App rollback | Compiled into the Arduino build. It also needs the bootloader already on the board to support it, and a USB upload does not replace the bootloader. An on-target test checks this (see Module structure and testing) | Platform and build |
| OTA upload tool | `esp_ota`, defined for this board | Platform and build |
| USB upload and recovery | DFU upload, written by the running firmware through the same `Update` library and followed by a restart. The factory app partition is reached by a double tap on reset | Platform and build; [dfu\_callbacks.cpp](https://github.com/espressif/arduino-esp32/blob/master/variants/arduino_nano_nora/dfu_callbacks.cpp) |

### How an update is started (28 Nov)

One command builds the firmware and installs it: `firmware/tools/update.sh`. The dashboard's Update control runs the same command and shows its output. Stuart asked on 28 Nov whether the first design had copied a company's process. It had: a build in a terminal, then a dialog that took a file.

**Requirement.** Stuart writes the firmware and is its only user. An update is one action from where he already is, with nothing to choose and nothing to type.

**What tools do when the developer owns the device.**

| Tool | Why it is close | How an update is started |
| --- | --- | --- |
| ESPHome | ESP32 firmware, built on the owner's computer and sent over Wi-Fi, with a dashboard | "`esphome run` validates the configuration, reports any problems, then compiles and uploads the firmware." The dashboard's button: "Compiles the configuration and installs it onto the device." And: "The very first install has to happen over a USB cable; every update after that can happen wirelessly" ([ESPHome, getting started](https://esphome.io/guides/getting_started_command_line/)) |
| PlatformIO | A build tool for the same chip, with the same uploader | Wi-Fi is a setting of the build command: "set upload\_protocol to espota", with "upload\_port = IP\_ADDRESS\_HERE or mDNS\_NAME.local" ([PlatformIO](https://docs.platformio.org/en/latest/platforms/espressif32.html)) |
| Arduino CLI | This project's build tool | `compile` has "-u, --upload: Upload the binary after the compilation" (its help text, version 1.6.0). Its network upload sends the unsigned file (`{build.project_name}.bin` in the core's `platform.txt`), so it cannot be used as it is |
| Klipper | Motion-control firmware built by its user | `make flash FLASH_DEVICE=...` ([Klipper installation](https://www.klipper3d.org/Installation.html)) |
| FluidNC | ESP32 motion-control firmware that ships builds to users | "The program is precompiled and released in binary form, so you do not need to compile it yourself" ([FluidNC](http://wiki.fluidnc.com/en/installation)). Its users install a build they downloaded. The first design followed this pattern |

**Options.**

| Option | Result |
| --- | --- |
| A. Build, then a dialog takes the file (the first design) | Two tools and a file to choose. Fits a project that ships builds to users |
| B. One command builds and installs (ESPHome, PlatformIO, Klipper) | One action. Chosen |
| C. A dashboard control that runs B (ESPHome's dashboard) | The same code as B, so both behave alike. Chosen; the control is in the dashboard document |

**What the command does.**

1. Builds: `build.sh` writes the version, makes the update key if this computer has none, compiles and signs.
2. Finds the robot by its DNS-SD service. The TXT record carries the firmware version, the fingerprint of the robot's update key and the result of its last update.
3. Stops with the reason if the robot's firmware has no key or another key than this computer's. Says so and stops if the robot already runs this version.
4. Sends the signed image with the Arduino core's own uploader, `espota.py`.
5. Waits until the robot is back with the new version and has confirmed it. A rollback is reported with the version that runs.

- It never sends `hello`. The robot obeys the link that sent the latest `hello`, so a `hello` from the command would take the robot away from the dashboard.
- The robot listens for an update only in Idle, Stopped and Aborted. In any other state the uploader gets no answer, and the command says so after 10 s.
- USB: `update.sh --usb` installs over the cable with `arduino-cli upload`. The command also does this by itself when the robot is not on the network, or needs this computer's key, and a Nano ESP32 is on the cable. The first install goes this way.

| Exit code | Meaning |
| --- | --- |
| 0 | Installed and confirmed, or the robot already runs this version |
| 1 | The upload failed, or a tool is missing |
| 3 | This computer has no update key, so only `--usb` can install |
| 4 | The robot was not found on the network |
| 5 | The robot needs one install over USB: no key, or another key |
| 6 | The robot did not take the update: not in Idle, Stopped or Aborted, or still confirming the last one |
| 7 | The new firmware was not confirmed; the robot runs the previous one |

The program is `firmware/tools/update_robot.py`. Its decisions are tested on the laptop with the network replaced. The lookup, the upload and the USB install have not run against a board.

#### One key, not two

The update password is removed. Stuart chose this on 28 Nov. The signature stays as the one protection.

- Developer tools use one key that the build tool makes and holds. ESPHome: "there is one key per device and nothing else to manage" ([ESPHome OTA](https://esphome.io/components/ota/esphome/)), and "A password and encryption cannot be combined; the key already authenticates the uploader" ([ESPHome security guide](https://esphome.io/guides/security_best_practices/)).
- The ESP8266 Arduino core signs at build time with "a private key (held by the developer)". It says of the other scheme: "The MD5 verification and password protection schemes are already known to supply a very weak level of security" ([ESP8266 Arduino core, OTA updates](https://arduino-esp8266.readthedocs.io/en/latest/ota_updates/readme.html)).
- The password rules of the first design came from ETSI EN 303 645, a baseline for makers of consumer devices, and from NIST's guidelines for sign-in services (SP 800-63B).
- The signature covers the image. The password never did: its answer to the robot's challenge is computed from two random numbers and the key only, and the image's MD5 sum arrives in the first, unauthenticated message (ArduinoOTA.cpp).

What the robot gives up without the password, accepted with the decision:

- Another device on the home Wi-Fi can start an upload while the robot is in Idle, Stopped or Aborted. The robot receives it, the signature check fails and nothing is installed. The robot is busy for that time.
- Such a device could send again an older build of Stuart's, if it had captured one from the network. Builds are not published.
- Such a device can already command the robot, because the protocol link has no sign-in (U22). ESPHome states the same assumption: it "is designed for deployment on trusted networks such as home or business networks" (security guide).

### Update sequence

1. The host, `firmware/tools/update.sh`, starts the update with the ArduinoOTA library's protocol, which ships with the Arduino core ([ArduinoOTA](https://github.com/espressif/arduino-esp32/blob/master/libraries/ArduinoOTA/src/ArduinoOTA.h)). The host sends an invitation over UDP. The robot then opens a TCP connection back to the host and fetches the image (`client.connect(_ota_ip, _ota_port)` in [ArduinoOTA.cpp](https://github.com/espressif/arduino-esp32/blob/master/libraries/ArduinoOTA/src/ArduinoOTA.cpp)). The laptop's firewall must allow that incoming connection.
2. The firmware accepts an update only in Idle, Stopped and Aborted, where the motor driver is disabled. An update from Aborted ends the fault state as a power cycle does, because the robot restarts. An update writes flash, so it takes the flash mutex.
3. The image goes into the OTA app partition that is not running. Its MD5 checksum is checked before it is accepted ([Update library](https://github.com/espressif/arduino-esp32/blob/master/libraries/Update/src/Update.h)).
4. Before the restart, the firmware records in NVS that the image arrived over Wi-Fi.
5. The robot restarts into the new firmware, which starts as pending verification.
6. The new firmware has a confirmation window of 60 s. In that time it must show that all its tasks run, that its settings can be read and, if the image arrived over Wi-Fi, that it has rejoined Wi-Fi. If all pass it calls `esp_ota_mark_app_valid_cancel_rollback()`.
7. If a check fails or the window ends, it calls `esp_ota_mark_app_invalid_rollback_and_reboot()`, and the previous firmware starts.
8. If the new firmware restarts before either call, the bootloader "marks this application as ESP\_OTA\_IMG\_INVALID in the next booting attempt and rolls back" to the previous firmware (ESP-IDF OTA).

Steps 6 and 7 follow Espressif: "Upon the first boot, the application checks its state and performs diagnostics. If the diagnostics are successful, the application should call esp\_ota\_mark\_app\_valid\_cancel\_rollback() to confirm the operability of the application. If the diagnostics fail, the application should call esp\_ota\_mark\_app\_invalid\_rollback\_and\_reboot() to roll back to the previous working application." The Arduino core exposes this through its `verifyRollbackLater()` hook, which lets the application "delay verification and handle it manually later" ([esp32-hal-misc.c](https://github.com/espressif/arduino-esp32/blob/master/cores/esp32/esp32-hal-misc.c)).

The 60 s window is ESPHome's default for the same decision: `boot_is_good_after` is described as "The amount of time after which the boot is considered successful. Defaults to 1min" ([ESPHome safe mode](https://esphome.io/components/safe_mode/)). It is also twice the 30 s the firmware allows for joining Wi-Fi (Details settled while writing the Wi-Fi code), so a good firmware has time to rejoin and confirm (my arithmetic).

A USB upload is confirmed the same way, because it takes the same path. The Arduino core writes it with the `Update` library and restarts, and at start-up the core checks every image that is pending verification ([dfu\_callbacks.cpp](https://github.com/espressif/arduino-esp32/blob/master/variants/arduino_nano_nora/dfu_callbacks.cpp), [esp32-hal-misc.c](https://github.com/espressif/arduino-esp32/blob/master/cores/esp32/esp32-hal-misc.c)). Two rules follow:

- The checks cover only the firmware itself. A USB upload often happens on the bench with the motor supply off, a sensor unplugged or Wi-Fi down. None of those may send a good firmware back. A missing sensor is still reported by the self-test in Resetting. The analogs check no more than this. ESPHome confirms an image once it has run for `boot_is_good_after`, with no check of its sensors (`SafeModeComponent::loop` in [safe\_mode.cpp](https://github.com/esphome/esphome/blob/dev/esphome/components/safe_mode/safe_mode.cpp)). Mender's client "checks the checksum of the downloaded update, and if after rebooting the system we are in the right partition it will consider it successful", besides reaching its server ([Mender Hub](https://hub.mender.io/t/does-post-update-integrity-checks-include-a-connection-to-the-server/3958)).
- Wi-Fi is checked only when the image arrived over Wi-Fi, which the record from step 4 tells.

**Evidence for the Wi-Fi rejoin check (28 Nov).** A firmware that cannot reach Wi-Fi cannot be replaced over Wi-Fi.

| Source | Kind | What it says |
| --- | --- | --- |
| ESP-IDF | Chip maker | Leaves the content of the diagnostics to the application (quoted above) |
| Mender | Analog: an over-the-air updater, answered by its maintainers | "A connection failure to the Mender server is considered a rollback event. This is because we want to guarantee that we can always connect to the server in order to deliver another update to avoid bricking devices" ([Mender Hub](https://hub.mender.io/t/does-post-update-integrity-checks-include-a-connection-to-the-server/3958)) |
| ESPHome | Analog: firmware for ESP32 devices updated over Wi-Fi | Confirms on time alone (`SafeModeComponent::loop` in [safe\_mode.cpp](https://github.com/esphome/esphome/blob/dev/esphome/components/safe_mode/safe_mode.cpp)). After repeated boot failures its safe mode keeps only "serial logging, network (Wi-Fi or Ethernet) and the OTA component(s)" running ([ESPHome safe mode](https://esphome.io/components/safe_mode/)) |

- Where they agree: the network path that brings the next update is what a new firmware must keep. Mender checks it before it confirms. ESPHome keeps it as the last thing running.
- Where they differ: ESPHome confirms an image that cannot reach Wi-Fi once it has run for a minute. Either way the robot can still take a firmware over its USB cable. The check saves that trip to the cable.
- Known problem: good updates rolled back because Wi-Fi joined late. A Mender user reports that the "mender client failed to connect to the mender server initially because the wifi is not available ... and decided to roll back" ([Mender Hub](https://hub.mender.io/t/mender-2-0-update-failure-because-wifi-network-not-immediately-available/711)). The 60 s window, twice the 30 s join limit, leaves room for a late join.
- Decision: kept as designed. Its real-world cost: if the network is down for the whole window, a good firmware rolls back and you upload it again. Nothing else is lost.

### Details settled while writing the update code (28 Nov)

The update code is written and tested on the laptop. The robot's side compiles and has not run on a board. Sources: [ArduinoOTA.h](https://github.com/espressif/arduino-esp32/blob/master/libraries/ArduinoOTA/src/ArduinoOTA.h) and [ArduinoOTA.cpp](https://github.com/espressif/arduino-esp32/blob/master/libraries/ArduinoOTA/src/ArduinoOTA.cpp), read in version 3.3.13 of the Arduino core, and [esp\_ota\_ops.h](https://github.com/espressif/esp-idf/blob/v5.5/components/app_update/include/esp_ota_ops.h) of ESP-IDF.

| Detail | Choice | Source |
| --- | --- | --- |
| When the robot listens for an update | Only in Idle, Stopped and Aborted, with Wi-Fi online and an update key built into the firmware. In every other state the firmware closes the update service, so an invitation is not kept for later | `end()` stops the service's UDP socket (ArduinoOTA.cpp). Closing it in the other states follows the rule for a device that drives equipment: "decide how to put this equipment into a safe state before starting the update" ([ESP8266 Arduino core, OTA updates](https://arduino-esp8266.readthedocs.io/en/latest/ota_updates/readme.html)), and OctoPrint's firmware updater refuses while a job runs: "Cannot flash firmware, printer is busy" ([OctoPrint-FirmwareUpdater](https://github.com/OctoPrint/OctoPrint-FirmwareUpdater/blob/master/octoprint_firmwareupdater/__init__.py)). Aborted was added on 28 Nov so that a robot held there by a fault can take the firmware that repairs it. ESPHome's safe mode has the same purpose: after repeated failed starts "all components are disabled except serial logging, network (Wi-Fi or Ethernet) and the OTA component(s)", "allowing you a chance to correct it, perhaps by uploading a new binary" ([ESPHome safe mode](https://esphome.io/components/safe_mode/)). ESPHome fits because its devices are built and updated over Wi-Fi by their owner |
| Start during an update | Refused with `updating` while an image is written | Step 2 |
| Start before a new image is confirmed | Refused with `update_pending`. The motor driver stays disabled until the image is confirmed, usually a few seconds after start-up | Confirming writes flash (see No flash access while the motor turns), so it has to come before the motor runs. ESP-IDF asks for the same order: "A new application has started and should make a self-test", and "Perform the self-test procedure as quickly as possible" ([ESP-IDF OTA, app rollback](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/ota.html)) |
| A second update before the first is confirmed | Not offered | ESP-IDF refuses it: "If the running app has not confirmed state. Before performing an update, the application must be valid" (esp\_ota\_ops.h) |
| Where the flash mutex is taken | In the library's `onPrepare` callback, which runs "before the updater begins receiving data" and "after authentication" | ArduinoOTA.h |
| The record of step 4 | The key `upd_wifi` in NVS, written in the `onEnd` callback. The library calls it and then restarts the chip. The new firmware removes the key when it confirms itself | ArduinoOTA.cpp |
| How a rollback is reported | At every start the firmware asks the bootloader's record whether the other app partition holds an image that failed: `esp_ota_get_last_invalid_partition()`. If so it reports `rolled_back`. The report stays until the next update overwrites that record, and it also follows a failed USB upload. The `upd_wifi` key is still read and removed, as a second sign (changed 28 Nov; before, the key was the only sign and the report was lost at the next restart) | The function "Returns last partition with invalid state (ESP_OTA_IMG_INVALID or ESP_OTA_IMG_ABORTED)" ([ESP-IDF OTA](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/ota.html)). Espressif's own example reports a rollback from it: "The firmware has been rolled back to the previous version." ([native\_ota\_example.c](https://github.com/espressif/esp-idf/blob/master/examples/system/ota/native_ota_example/main/native_ota_example.c)) |
| Rollback is not possible | `esp_ota_mark_app_invalid_rollback_and_reboot()` returns when "flash does not have valid firmware in passive partition". The firmware then carries on unconfirmed and does not try again | esp\_ota\_ops.h |
| What the host is told | An `update` event. Phases: `start`, `receiving` with a percentage every 10%, `written`, `failed` with the reason. After each `hello`: `status`, with the last result (`none`, `pending`, `confirmed`, `rolled_back`), whether the firmware has an update key (`key`) and that key's fingerprint (`key_id`) | The phases follow the library's callbacks: `onPrepare`, `onProgress`, `onEnd` and `onError` (ArduinoOTA.h). The `status` result follows the standard device-management object for firmware update, which keeps a State and an Update Result that "Contains the result of downloading or updating the firmware", with values such as "1: Firmware updated successfully" and "8: Firmware update failed" ([OMA LwM2M object 5](https://github.com/OpenMobileAlliance/lwm2m-registry/blob/prod/5.xml)). `pending` and `rolled_back` are ESP-IDF's image states `ESP_OTA_IMG_PENDING_VERIFY` and `ESP_OTA_IMG_INVALID` ([ESP-IDF OTA](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/ota.html)). `key` and `key_id` have no counterpart in those sources; they let the dashboard check that it holds the matching signing key before it sends an image |
| The library's own mDNS announcement | Turned off with `setMdnsEnabled(false)`, so that only the firmware's own code sets the robot's host name and service | `ArduinoOTA.begin()` starts an announcement by default (ArduinoOTA.cpp) |
| The check "all its tasks run" | The Procedure, Encoder and Load cell tasks have each made at least one pass since start-up | Step 6 |
| An update the state machine refuses | The library's `onPrepare` callback cannot refuse an update, and the state can change between the invitation and that callback. If the state machine does not take the flash mutex there, the firmware calls `Update.abort()` in the next callback, `onStart`. Nothing is written, and the host is told `failed` | `onStart` runs after `Update.begin()` and before the first byte is received (ArduinoOTA.cpp, `_runUpdate()`); `abort()` sets the updater's progress and size to 0 ([Updater.cpp](https://github.com/espressif/arduino-esp32/blob/master/libraries/Update/src/Updater.cpp), `_reset()`), `isFinished()` is `_progress == _size` (Update.h), and the receive loop runs only `while (!_updater->isFinished() && client.connected())` |

While an image is received, the library does not return to its caller (`_runUpdate()` in ArduinoOTA.cpp). The caller is the Communication task, so no host command is read for that time. The Procedure task runs on and still reads the Stop button. The `update` lines are sent from the library's callbacks, which run inside that loop: on the first board (8 Dec) they otherwise waited in the queue until the transfer ended, so a successful update lost its `start`, `receiving` and `written` lines to the restart. The motor driver is disabled in Idle, Stopped and Aborted.

### Update signature (28 Nov)

The robot installs an image received over Wi-Fi only if it carries a signature made with a key on Stuart's laptop. Stuart agreed to this on 28 Nov, and later that day chose it as the only protection (see One key, not two). The code is written and tested on the laptop, and the robot's side compiles; none of it has run on a board.

#### Why a signature

"Signed updates are updates whose compiled binaries are signed with a private key (held by the developer) and verified with a public key (stored in the application and available for all to see)." "If the code is modified or replaced in any way by anyone except the holder of the developer's private key, the signature will not match" ([ESP8266 Arduino core, OTA updates](https://arduino-esp8266.readthedocs.io/en/latest/ota_updates/readme.html)). The ESP32 core has the same check ([Signed\_OTA\_Update example](https://github.com/espressif/arduino-esp32/tree/master/libraries/Update/examples/Signed_OTA_Update)), and this firmware uses it.

#### How it works

1. `firmware/tools/build.sh` signs the image. The signed file is the image followed by the signature, padded with zero bytes to 512 bytes. This is the format of the Arduino core's own tool, `bin_signing.py`, and the two tools verify each other's files (checked 28 Nov with core 3.3.13).
2. The robot's firmware holds the public half of the key. `ArduinoOTA.setSignature()` hands the core's `UpdaterECDSAVerifier` to the update library, which hashes the image while it is written.
3. After the last byte the library checks the signature. A failed check ends the update before the new image is made the one that starts: `_abort(UPDATE_ERROR_SIGN)` comes before `_verifyEnd()` in `UpdateClass::end()` (Updater.cpp, core 3.3.13).
4. The host then gets the `update` event with phase `failed` and reason `signature`. The running firmware carries on.
5. The `update` status event names the key the robot trusts: `key` is true or false, and `key_id` is the first 16 hex digits of the SHA-256 of the public key. With no key built in, the robot does not listen for updates.

Two things the signature does not cover, both by design:

- An install over the USB cable is not checked. It needs the robot in hand, which NIST SP 800-193 accepts in place of an authenticated update: "a process demonstrating unambiguous physical presence" ([SP 800-193](https://nvlpubs.nist.gov/nistpubs/SpecialPublications/NIST.SP.800-193.pdf), 3.5.3). It is also how a new key reaches the robot.
- The image is not checked again at each start-up. That is Secure Boot, which this board does not use. Espressif describes the lighter arrangement as fitting "where the threat model does not include physical access or attackers writing to the bootloader or app partitions in flash" ([ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/security/secure-boot-v2.html)).

#### Key handling

| Rule | Source | This design |
| --- | --- | --- |
| Strength | 128 bits of strength corresponds to an elliptic-curve key of 256 to 383 bits or an RSA key of 3,072 bits; RSA-2,048 gives 112 bits ([NIST SP 800-57 Part 1](https://nvlpubs.nist.gov/nistpubs/SpecialPublications/NIST.SP.800-57pt1r5.pdf), Table 2) | ECDSA P-256 with SHA-256. Espressif's example uses RSA-2,048 "for maximum compatibility" |
| Where it is made | The private key "is kept at a secret place and is never accessed by the device". A generated key "will use the best random number source available to the OS" (ESP-IDF, Secure Boot v2) | The first build on the laptop makes it (`update_key.py ensure`, called by `build.sh`), as ESPHome's set-up makes its key. Never in the repository and never in a cloud session: a computer with no credential store gets no key |
| Where it is kept | "Keys should never be stored in plaintext format." Keys "should never be committed to source code repositories" and "should be stored in a dedicated secrets-management solution or key vault" ([OWASP Key Management Cheat Sheet](https://cheatsheetseries.owasp.org/cheatsheets/Key_Management_Cheat_Sheet.html)) | The operating system's credential store, through the Python [keyring](https://keyring.readthedocs.io/en/latest/) package: Keychain on macOS, Credential Locker on Windows, Secret Service on Linux. Never a file. The core's `bin_signing.py` writes an unencrypted file, which is why the project has its own tool |
| One use | "a single key shall be used for only one purpose" (NIST SP 800-57 Part 1, 5.2) | It signs this robot's update images only |
| Backup | Private signature key: "No (in general)" (NIST SP 800-57 Part 1, Table 7) | None. A lost key is replaced: the next build makes another, then one install over USB puts it on the robot |
| Lifetime | "a maximum cryptoperiod of about one to three years is recommended", and "A private signature key shall be destroyed at the end of its cryptoperiod" (NIST SP 800-57 Part 1, 5.3.6) | The build warns when the key is three years old. `update_key.py new --replace` destroys it and makes another. The same at once if the laptop is lost or stolen |
| Test keys | "Consider using separate keys for development and production" (Espressif, [Signed\_OTA\_Update example](https://github.com/espressif/arduino-esp32/tree/master/libraries/Update/examples/Signed_OTA_Update)) | Tests use a throwaway key in a file named by `SAFECRACKER_TEST_KEY_FILE`. A firmware built with one is marked and the build prints a warning |
| The public half | "stored public security parameters only need adequate measures to prevent modification" ([ETSI EN 303 645](https://www.etsi.org/deliver/etsi_en/303600_303699/303645/03.01.03_60/en_303645v030103p.pdf), 5.4-1, note 1) | Written into the firmware at each build from the stored key. On the robot it changes only with the firmware |

Not adopted: a hardware key or a separate signing computer. Espressif names a signing server for "production builds", and OWASP names hardware modules for "higher-assurance deployments". Without one, software that runs under Stuart's account on the laptop can use the key.

#### How the check is switched on in the build

Espressif's documented switch is a file `build_opt.h` in the sketch folder holding `-DUPDATE_SIGN` (their SignedOTA example ships it). On the Arduino Nano ESP32 that does not build. The board's own files compile a private copy of the update library for updates over USB ([dfu\_callbacks.cpp](https://github.com/espressif/arduino-esp32/blob/master/variants/arduino_nano_nora/dfu_callbacks.cpp)), and with the switch on that copy fails: "SHA2Builder.h: No such file or directory" (core 3.3.13, 28 Nov). The file is the same in the core's current development version.

ESP-IDF's own signed-update option is not available either: the Arduino core's prebuilt libraries ship with "CONFIG\_SECURE\_SIGNED\_APPS\_NO\_SECURE\_BOOT is not set" (their `sdkconfig`), and Arduino CLI cannot change it.

The build therefore gives the switch to the libraries and the sketch only, through the header `safecracker/update_sign.h`. This is a workaround of my own. I searched Espressif's examples and the web for this error on this board and found no report and no published fix. What keeps it safe:

- It changes no library code. It only decides which source files get Espressif's switch.
- If the switch does not reach the libraries, the build stops, because the sketch calls `ArduinoOTA.setSignature()`, which exists only with the switch.
- After every build with a key, `build.sh` looks in the linker's map for the signature code and stops if it is missing.

The proper fix belongs in the Arduino core.

### What an update keeps

Settings (NVS partition) and run data (data partition) are in their own partitions, so an update does not touch them. The firmware version (F18) is shown before and after.

## Module structure and testing

The firmware's logic is plain C++ that reaches hardware only through a hardware abstraction layer (HAL). The same logic builds for the robot and for the host. On the host it runs unit tests and a software-in-the-loop (SiL) simulator that the dashboard connects to like a robot.

### Layers

| Layer | Contents | Built for |
| --- | --- | --- |
| Core | State machine, procedure, fit, fault logic, settings, protocol | Robot and host |
| HAL | Interfaces only: AngleSensor, LoadCellAdc, StepperDriver (F17), SampleLog, and interfaces for time, storage and the host link | Robot and host |
| Devices (added 28 Nov) | The device drivers' own logic: register maps, message framing, checksums and conversions. Each driver implements a HAL interface and reaches its chip through a small transport interface | Robot and host |
| Target | ESP32 implementations of the HAL (NVS, LittleFS, Wi-Fi, USB), the device drivers' transports on the Arduino core (I²C, SPI, UART, pins, FastAccelStepper) and the FreeRTOS tasks | Robot |
| Simulation | Host implementations of the HAL: a simulated lock and dial, the sample ring in memory, files, a TCP socket | Host |

Sources for the layering:

- The [controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf) sets it for the sensors: "Each sensor sits behind an abstract base class (an interface), so swapping hardware means writing one new class and changing one line where it is created."
- grblHAL ("HAL = Hardware Abstraction Layer") has drivers "for more than 15 different processors/processor families all of which share the same core codebase" ([grblHAL core](https://github.com/grblHAL/core)). Its simulator is one more driver, in which "the microcontroller peripherals are emulated using structs and functions" ([grblHAL Simulator](https://github.com/grblHAL/Simulator)).
- FluidNC lists "Hardware abstraction for machine features like spindles, motors, and stepper drivers" in its architecture ([FluidNC](https://github.com/bdring/FluidNC)) and builds its source for Windows, macOS and Linux hosts ([platformio.ini](https://github.com/bdring/FluidNC/blob/main/platformio.ini)).
- Espressif: "A large number of ESP-IDF components depend on chip-specific hardware. These hardware dependencies must be mocked or simulated when running on host" ([ESP-IDF host apps](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/host-apps.html)).

Core code includes no Arduino, ESP-IDF or FreeRTOS header, so that it compiles on the host unchanged (my reasoning from the sources above). The Devices layer follows the same rule, so that each driver is tested on the host against a simulated chip before a board exists. That is the Espressif advice quoted above applied to drivers: their hardware dependencies are "mocked or simulated when running on host". The tasks live in the Target layer and call the Core's event handlers (see Tasks and cores).

The drivers are written by separate work packages. Each package's design note records its decisions with their sources, what the tasks must do with the driver, and its on-target checks: [sensor drivers](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/sensors.md) (AS5600 and HX711, merged 28 Nov), [sample log](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/sample-log.md) (FRAM chip and the ring, merged 28 Nov), [motor driver](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/motor-driver.md) (TMC2209, the step pulses and the pulse counter, merged 28 Nov).

### Test levels

| Level | Runs on | Checks | Source |
| --- | --- | --- | --- |
| Host unit test | Host | One Core module at a time, with test doubles in place of the HAL | "Since unit tests will be run on the host machine, they won't have hardware" ([Memfault](https://interrupt.memfault.com/blog/unit-testing-basics)) |
| Software-in-the-loop (SiL) test | Host | The whole Core against a simulated lock, through the real protocol | "The source code for the embedded system is compiled for execution on the PC and then tested on the PC" ([Ansys](https://www.ansys.com/simulation-topics/what-is-software-in-the-loop-testing)) |
| On-target test | Robot | Timing, device drivers, FRAM, flash, Wi-Fi | "testing on the target device is still necessary" (ESP-IDF host apps) |
| Bench test | Robot on a lock | The bench tests in the [design document](https://claude.ai/artifact/9Q9X86SykJi6WSMuqWM3oy), such as T3, repeatability, and T4, contact slope | Design document |

### Test doubles

A test double stands in for a HAL implementation. The three kinds are Memfault's (same page).

| Kind | Definition | Used for |
| --- | --- | --- |
| Fake | "a working implementation, but will usually substitute their dependencies with something simpler" | The sample ring in memory in place of the ring on the FRAM chip. Settings kept in memory. The simulated lock |
| Stub | "a trivial implementation that returns canned values" | A dial angle sensor that returns a fixed angle |
| Mock | "an implementation that is controlled by the unit test. They can be pre-programmed with return values, check values of arguments, and help verify that functions are called" | Forcing each fault and checking that the driver is disabled |

### Host unit tests

The tests build with CMake and run with GoogleTest (see Platform and build). FluidNC runs its host tests with GoogleTest (`test_framework = googletest` in its platformio.ini), and the grblHAL Simulator builds with CMake.

| Module | Test | Source |
| --- | --- | --- |
| State machine | All transitions coverage: every valid transition, and every command in every state where it is not valid, one per test | "To achieve 100% all transitions coverage, test cases must exercise all the valid transitions and attempt to execute invalid transitions." It "should be a minimum requirement for mission and safety-critical software" ([ISTQB Foundation Level syllabus 4.0.1](https://www.istqb.org/wp-content/uploads/2024/11/ISTQB_CTFL_Syllabus_v4.0.1.pdf), section 4.2.4) |
| Fit | Recorded readings go through the robot's fit and the host's fit, and the results are compared | "Run recorded sweeps through both and compare before trusting the robot's choices" (controller document) |
| Fault logic | Each row of the Faults table is forced with a mock, and the response is checked | With mocks "you can force any function to return error codes" (Memfault) |
| Protocol | Every message the firmware writes is checked against the dashboard's JSON Schema. Done 28 Nov: the schema is `firmware/protocol/protocol.schema.json`, in the draft the dashboard's file will write, and the test `schema_protocol` checks every line of the simulator test and every line the firmware writes in a unit test against it ([schema note](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/protocol-schema.md)) | "The same file writes a JSON Schema, which the firmware's tests can check their output against" ([dashboard document](https://claude.ai/artifact/VrA8VVpLCVSadChkMRLEP4)) |

### Software-in-the-loop simulator

SiL testing is "testing embedded software, algorithms or entire control loops with or without environment model on a PC, thus without ECU hardware" (Ansys). An ECU is an automotive controller. Here it is the Nano ESP32.

- The simulator is the Core built for the host with the Simulation layer. It serves the JSON Lines protocol on a local TCP port.
- The dashboard connects to it over TCP, as to a robot. grblHAL's simulator is used the same way: "hook it to a fake serial port ... and use it to test your grblHAL interface software" (grblHAL Simulator).
- The simulated lock turns step pulses into a dial angle and a torque. The dashboard document already specifies that signal for its own simulator: "torque-versus-angle data with a contact rise and noise".
- Gate positions, contact points, noise and the random seed are simulator inputs. The dashboard records the seed with each run (dashboard document).
- One line is for the simulator alone and never reaches the firmware: `{"t":"sim","op":"stop_button","pressed":true}` stands for a hand on the Stop button. OctoPrint's virtual printer takes its test commands the same way, in the stream: "All commands start with !!DEBUG: and are followed by the command you want to execute" ([OctoPrint](https://docs.octoprint.org/en/master/development/virtual_printer.html)).

Two notes go to the dashboard work:

- The dashboard document has its own simulator, SimLink, "a fake robot" written in Python. The SiL simulator runs the firmware's real logic, so a run against it also tests the firmware. Which one the dashboard uses once both exist is a dashboard decision.
- The dashboard shows a "Simulated robot" tag "whenever the link is the simulator or a replay" (dashboard document). The SiL simulator arrives over the TCP link, so the protocol needs a way for it to say that it is simulated.

### On-target tests

| Check | Method | Source |
| --- | --- | --- |
| Step count | Commanded position against encoder position after each move. The encoder is the independent count | FastAccelStepper tests this way with a second pulse counter: "the library's view of the position should match the independently counted one" ([test strategy](https://github.com/gin66/FastAccelStepper/blob/master/extras/doc/testing.md)) |
| Step timing jitter (F2) while Wi-Fi and USB are busy | Logic analyzer on the step and direction pins | FastAccelStepper: "Captures the step and dir pins with a logic analyzer as the oracle" (same page) |
| No sample lost on power loss (F9) | Cut the power during a reading, restart, and check that no sequence number is missing | F9. ISO 13849-2 (below) |
| Fault reaction | Force each fault. Time the last step pulse and the enable line on the logic analyzer. Check that no move is accepted before Clear | Faults and stop. ISO 13849-2 (below) |
| Hardware Stop button | Press it during a jog, in Idle, in Stopped, and in Aborted after another fault followed by Clear. Each time the fault must be `stop_button`. Switch the 12 V supply off with the USB cable connected: the same fault. After the release, Clear must end in Stopped. Then jog and read the driver's actual current scale over UART while the motor turns: CS\_ACTUAL, bits 20 to 16 of DRV\_STATUS, must equal the configured run current scale, IRUN. The register that holds IRUN, IHOLD\_IRUN, is write-only and cannot be read back ([driver review](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/driver-review.md), Part 2, TMC2209, item 3, with the datasheet pages) | Hardware Stop button. ISO 13849-2 and ISO 13850 (below) |
| Rollback | Upload a firmware that never confirms, once over Wi-Fi and once over USB. The previous firmware must return. Then upload a good firmware over USB with the motor supply off and Wi-Fi down. It must stay | "If the diagnostics fail, the application should call esp\_ota\_mark\_app\_invalid\_rollback\_and\_reboot() to roll back to the previous working application" ([ESP-IDF OTA](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/ota.html)) |
| Flash access at standstill | Save a position with the driver enabled. No load cell data fault may follow, and the log must mark the gap | No flash access while the motor turns. ISO 13849-2 (below) |

The step timing and fault reaction checks need a logic analyzer.

**Evidence for the four tests marked ISO 13849-2 (28 Nov).** ISO 13849-2 is the standard for validating the safety functions of a machine's control system, and these four tests check the robot's stop functions. Its free preview is of the 2003 edition ([ISO 13849-2:2003 preview](https://cdn.standards.iteh.ai/samples/36180/619aa11b44cd4cd097aeea8cef3ccb5f/ISO-13849-2-2003.pdf)); the 2012 edition's preview ends before these clauses.

- Validation uses "tests on the actual circuit and fault simulation on actual components, particularly in areas of doubt", next to "a simulation of control system behaviour" (7.1). The host tests are the simulation. These four cover what the host cannot show: the FRAM chip's power-off, the timing of real pins, a real button and supply, and the flash stall on the chip.
- Safety functions are "validated in all operating modes", and "in response to foreseeable abnormal signal from any input source including power interruption and restoration" (6). ISO 13850 asks the same of the Stop button: "in all operating modes of the machine" (4.1.1, quoted in Hardware Stop button). Hence one press in each state, and a real power cut for F9.
- "The precise instant at which a fault is injected into a system can be critical", so "the fault should be injected at the appropriate critical time" (7.1). The F9 cut falls during a reading, while samples are written. One Stop press falls during a jog.
- Inputs are applied and "the corresponding outputs shall be compared to the appropriate specified outputs", against expected results written before the test (5.1). The Method column gives them.
- F9 also has host tests that cut the power after every byte the ring writes (`sample_ring_power_test.cpp`). That is the method of littlefs's test block device, which counts "write operations (erase/prog) before triggering a power-loss" ([lfs\_emubd.h](https://github.com/littlefs-project/littlefs/blob/master/bd/lfs_emubd.h)). The simulated chip cannot model a power-off that breaks the datasheet's sequence (FRAM datasheet p. 17). The real cut covers that ([sample log note](https://github.com/stuthedew/safeCracker/blob/main/docs/firmware/sample-log.md), on-target checks 5 and 6).

### Coding rules

The firmware's own code follows the Power of Ten rules ([Holzmann, NASA/JPL](https://spinroot.com/gerard/pdf/P10.pdf)). The set is kept to ten so that it "can easily be understood and remembered", and the rules are "specific enough that they can be checked mechanically".

Five of the rules shape this design:

| Rule | Effect here |
| --- | --- |
| 2. "All loops must have a fixed upper-bound" | Retries, waits and the fit's breakpoint search each have a set maximum |
| 3. "Do not use dynamic memory allocation after initialization" | Queues, buffers and the sample ring are sized at initialization |
| 5. Assertion density of "a minimum of two assertions per function" | A failed assertion is a panic ([ESP-IDF fatal errors](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/fatal-errors.html)), so the initial state after it is Aborted (see State machine). The number is a sanity check and is not enforced (see Assertions) |
| 7. "The return value of non-void functions must be checked by each calling function" | Every HAL call returns a status, and the caller checks it |
| 10. "all compiler warnings enabled", and "at least one" static source code analyzer | Both builds enable all warnings and the firmware's own code compiles without any. The host build runs a static analyzer |

One exception: rule 9 says "Function pointers are not permitted" unless "there is a strong justification for their use". The HAL interfaces are C++ virtual functions, which are function pointers. F17 is the justification. The paper says its rules "primarily target C".

The libraries (Arduino core, FastAccelStepper, Improv SDK) are outside these rules.

### Assertions

An assertion is a line of code that states something the programmer believes is always true at that point. If it is false, the program stops there.

The firmware asserts its own assumptions and nothing that arrives from outside. Assertions stay active in the firmware on the robot. A failed one disables the motor driver, records where it failed and restarts the robot in Aborted. The number of assertions per function is reported at every check and is not a pass mark. You asked for this research on 28 Nov.

The sources, and why each fits:

| Source | Why it fits |
| --- | --- |
| [The Power of Ten](https://spinroot.com/gerard/pdf/P10.pdf), rule 5 | The rule set this design already follows |
| [JPL Institutional Coding Standard for the C Programming Language](https://everyspec.com/NASA/NASA-JPL/JPL-D-60411_VER-1_32832/), rules 15 and 16 (you supplied the document) | JPL's own working form of the Power of Ten rules |
| [ESP-IDF error handling](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/error-handling.html) and [fatal errors](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/fatal-errors.html) | The software platform on the robot's own chip. It fixes what a failed assertion does |
| [Klipper](https://www.klipper3d.org/Code_Overview.html) | Firmware that drives stepper motors from a microcontroller, the same kind of machine |
| [F Prime](https://github.com/nasa/fprime) (NASA/JPL) | "A C++ framework" for "spaceflight and other embedded software applications". Embedded C++ in layers, like this firmware |
| [Memfault, Using Asserts in Embedded Systems](https://interrupt.memfault.com/blog/asserts-in-embedded-systems) | Written for "non-safety-critical embedded systems, such as consumer electronics", which is this robot's class |
| [Samek, Design by Contract for embedded software](https://www.state-machine.com/dbc) | The method behind assertions (preconditions, postconditions, invariants), applied to embedded C and C++ |
| Kudrjavets, Nagappan and Ball, [Assessing the Relationship between Software Assertions and Code Quality](https://www.microsoft.com/en-us/research/publication/assessing-the-relationship-between-software-assertions-and-code-qualityan-empirical-investigation/) (Microsoft, 2006; you supplied the report) | A measurement of assertions against faults in C and C++ code |
| Casalnuovo and others, [Assert Use in GitHub Projects](https://www.cs.ucdavis.edu/~filkov/papers/assert-main.pdf) and its [replication](https://caseycas.github.io/pub/papers/assert-rep.pdf) | The same measurement on "the 100 most popular C and C++ software projects on GitHub" |

| Rule | In this firmware | Source |
| --- | --- | --- |
| An assertion checks for a bug in the firmware. It does not check an event | Bad input and bad hardware are events. A host line, an Improv packet, a sensor value, a driver status, a stored setting and the Wi-Fi network get an error reply, a `Status` or a fault | Asserts verify "conditions that should be true unless there is a software or processor error" ([F Prime, asserts](https://fprime.jpl.nasa.gov/latest/docs/user-manual/framework/assert/)). A bug is "a persistent defect due to a design or implementation mistake"; an exceptional condition "can legitimately arise during the system lifetime" (Samek). ESP-IDF makes the same split: recoverable errors are "indicated by functions through return values", and "Failed assertions" are listed as unrecoverable (ESP-IDF error handling) |
| Never assert on hardware, on stored data or on a shortage that passes | No assertion on a value read from the load cell, the encoder, the driver, FRAM or NVS | "Don't assert on operations that depend on the hardware behaving appropriately." "Don't assert on the contents of data read from persistent storage, unless it's guaranteed to be valid." "If it is very likely the system will recover in a few moments, it might be best to not assert" (Memfault) |
| Keep assertions out of start-up where a fault outside the build could trip them | An assertion in the start-up path may depend only on how that build was put together, so it fails at the first power-on on the bench or never (my reading of the rule) | "Avoid asserting on boot up sequences. This is the most common way to introduce reboot loops" (Memfault) |
| Assert what a function assumes about its inputs, its result and the data it works on | Arguments of internal functions, array positions, the state a function requires, the result it promises, and the "cannot happen" branch of a choice | Assertions verify "pre- and postconditions of functions, parameter values, return values of functions, and loop-invariants" (Power of Ten). "Argument checking is one of the best (and easiest) places to assert" (Memfault). The Microsoft report lists two kinds: function interfaces ("consistency between arguments") and function bodies ("consistency of default branch in switch statement, consistency between related data") |
| No assertion for its own sake | A one-line function that only returns a value gets none. A fact the compiler can check goes in a `static_assert`, which costs nothing on the robot | "Any assertion for which a static checking tool can prove that it can never fail or never hold violates this rule" (Power of Ten). Memfault separates "runtime asserting" from "compile time asserting, such as static\_assert" |
| An assertion changes nothing | The condition only reads values | "Assertions must always be side-effect free" (Power of Ten). "Do not place code which performs operations within an ASSERT" (Memfault) |
| Assertions stay on in the firmware on the robot | `SAFECRACKER_ASSERT` has no off switch. ESP-IDF's own assertions are also on in the Arduino build (`CONFIG_COMPILER_OPTIMIZATION_ASSERTIONS_ENABLE=y` in the `sdkconfig` of the Arduino core's ESP32-S3 libraries, version 3.3.13) | Compiling them out "is a mistake. In the event of inconsistent behavior or memory corruption, crashing the device is often the safest thing you could do" (Memfault). Samek: "leaving assertions enabled, especially in the ship-version of the product, is a good idea" |
| A failed assertion puts the machine in its safe state, records the place and restarts | 1. The enable line is driven to disabled. 2. File and line are stored in memory that survives the restart. 3. `abort()` runs the panic handler: message, core dump, restart. 4. The firmware starts in Aborted and reports the reset reason, and sends the file and line in an event named assert | The handler "typically first monopolizes the CPU (by disabling interrupts), then possibly attempts to put the system in a fail-safe mode, and eventually triggers a system reset" (Samek). Klipper: "Invoking shutdown() causes all functions tagged with the DECL\_SHUTDOWN() macro to be run". Record "the file and line number the assert took place at" (Memfault). "When an assertion fails, an explicit recovery action must be taken" (Power of Ten). Panic handler: ESP-IDF fatal errors; the same `sdkconfig` sets `CONFIG_ESP_SYSTEM_PANIC_PRINT_REBOOT=y` and `CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y` |
| The count is reported and never enforced | `firmware/tools/assert_density.py` prints assertions per function and lists the functions that have none. It never fails a check. The working measure is JPL's: functions of more than 10 lines that have no assertion. Before the review of 28 Nov: 50 of 84, with 65 assertions in 207 functions. After it: 26 of 88, with 106 assertions in 210 functions | See below |

**JPL's form of the rule.** JPL's standard for C restates rule 5 without the average: "Assertions shall be used to perform basic sanity checks throughout the code. All functions of more than 10 lines should have at least one assertion" (rule 16). Its rule 15 covers inputs: "The validity of function parameters shall be checked at the start of each public function." Here a parameter that comes from the host is checked and refused with a reason, and a parameter that only the firmware's own code supplies is asserted. You added on 28 Nov that a shorter function gets an assertion where one is appropriate.

**What the review of 28 Nov changed.**

- 41 assertions were added, each for an assumption its function makes. 65 became 106.
- One defect was found and fixed. A `read` command, or a Start, with a stop rise below one load cell count reached an assertion and would have restarted the robot. It is now refused with `stop_too_small`.
- One safety check was added. The motor driver is enabled only in the states whose row in the state table allows it, and the transition tests now check this at every step.
- Functions of more than 10 lines without an assertion fell from 50 of 84 to 26 of 88. The 26 are left on purpose: 10 handle host input, 3 record and read back a failed assertion, 2 are start-up and stored settings, 2 check hardware, and 9 pass data on and assume nothing.

**What the count is worth.** The Power of Ten asks for "a minimum of two assertions per function" on average. Two studies measured whether more assertions go with fewer defects.

- Microsoft, two development tools written in C and C++, 27 to 39 assertions per 1,000 lines: "with an increase in the assertion density in a file there is a statistically significant decrease in fault density". The correlation was weak, from -0.21 to -0.38. The authors warn against a quota: "We believe enforcing the use of assertions would not work well. For example, mandating that developers should have an assertion density of 30 asserts/KLOC may not lead to an effective use of assertions." They also give another explanation of their result: developers able to "write useful assertions" very likely "understand the code base, which will lead to a lower fault density".
- GitHub, 100 C and C++ projects: a first analysis found that "adding asserts has a small (but significant) effect on reducing the density of bugs". The authors' own replication, with a corrected tool, found that "the very small mitigating effect of asserts on bugs reversed direction".

So the evidence supports writing useful assertions and does not support a number to reach. That matches your instruction of 28 Nov: the count is a rough sanity check, and no assertion is added to meet it.

## Unknown inputs, premortem and next steps

Some values are not known yet. Each stays a setting with no default, and the firmware refuses the move that needs it until it is set. None of them blocks writing the firmware.

### Unknown inputs

| Input | Kept as | Where the value comes from |
| --- | --- | --- |
| Pin map | Board header file | The pin table in the [circuit board document](https://claude.ai/artifact/TYr7gVWuGocac9M3DFAktv), which is parked. Circuit v2, the breadboard in [breadboard-wiring.md](breadboard-wiring.md), is wired to the pin map in `firmware/safecracker/board_nano_carrier.h` |
| Load cell capacity and calibration factor | Robot settings | Calculated from the load cell's label (capacity and rated output in mV/V), the amplifier gain and the arm length (my reasoning) |
| Reference tare value | Robot setting | Read at calibration, with no load on the arm |
| Load cell latency | Robot setting, default 0 | The reversal log, test T9 in the [design document](https://claude.ai/artifact/9Q9X86SykJi6WSMuqWM3oy) |
| Motor run current and hold current | Robot settings | The motor is rated 1.68 A (design document). The driver's maker advises a fan above 1.2 A (circuit board document). The first torque logs set the value, inside Trinamic's guideline (see SpreadCycle settings and motor current) |
| Chopper mode, SpreadCycle settings and tuning move | Robot settings | The first torque logs (see StealthChop automatic tuning and speed). SpreadCycle settings start at the driver's defaults and are tuned by application note AN001 |
| Torque limit | Robot setting | R11 in the design document: "start at 2× measured running torque". It stays below the torque the rig's parts survive and above the torque the lock needs to open; the lock sets no upper bound ([lock-torque.md](lock-torque.md)) |
| Following error limit | Robot setting | Above the floor in Following error: about 2.2° at the measurement feed rate and 2.6° to 3.4° at 1 rev/s. It grows with the rapid speed (see Following error). Test T9 measures the drive windup and gripper play |
| Maximum dial speed and maximum acceleration | Robot settings, 4 rev/s and 32 rev/s² until tested | The robot's skipped-step test, then a value below it. A fault-impact ceiling, if rig v2 design finds one is needed, comes from the rig parts' torque limit, the dial holder's calculated stiffness, the run current and the dial side's inertia (`firmware/tools/hard_stop_check.py`; [dial speeds document](https://claude.ai/artifact/PdmwYNfszf2C1TBCoD49bp), limit 4) |
| Reading rejection thresholds | Run defaults, sent with Start | Bench tests T3, repeatability, and T4, contact slope |
| Stop rise of a reading | Run default, sent with Start. Starting value 2 mN·m (see What ends a reading) | Bench tests T3, repeatability, and T5, drag ripple |
| Timeouts, sample age limits and repeat counts | Robot settings. The task watchdog timeout and the I²C timeout are firmware constants | Set at implementation, from measured task, read and move times |

### Premortem

Assume the firmware was built to this design and failed. These are the likeliest reasons (my reasoning), each with the guard already in the design.

| Failure | Guard | How it would show |
| --- | --- | --- |
| Wi-Fi or USB activity disturbs step timing or load cell reads | Time-critical tasks on core 1 above the network tasks. Interrupts off only for each clock pulse of a load cell read. The USB task outranks them, so the timing check runs with USB traffic | The logic analyzer check of F2. Bad samples in the log |
| A library touches flash while the motor turns | The flash mutex. Wi-Fi configuration kept in RAM | Bursts of bad or late load cell samples, recorded by the three bad-sample checks |
| The step generator loses an interrupt and keeps stepping | Stall detection, torque limit, motion timeout | An Abort with one of those faults |
| A fixed option in the Arduino build blocks a feature | The Core builds under all three build tools | A move to build option C |
| The robot's fit and the host's fit disagree | Recorded readings go through both before the robot's results are trusted | The comparison test fails |
| The following error limit is too tight or too loose | It is a setting, taken from test T9 | Aborts at reversals, or a late stop at a hard stop |
| An update installs firmware that cannot reach Wi-Fi | Wi-Fi rejoin before an OTA image is confirmed. App rollback. USB recovery | The robot restarts into the previous firmware |
| A good firmware is rolled back for an outside reason | The confirmation checks cover only the firmware itself. The rollback test on the board | The previous firmware returns after a USB upload |
| The board's bootloader does not roll back | The rollback test on the board. USB upload and the recovery firmware do not depend on it | A firmware that never confirms keeps running |
| The driver is enabled again after a fault | The fault latch in the motor driver's HAL module. The fault reaction test | A move accepted before Clear |
| The home network blocks mDNS | Typed host name or IP address. USB | The robot does not appear in the dashboard |

### Decision made

The one trade-off was the build tool (see Platform and build). The options were Arduino CLI, PlatformIO with pioarduino, and ESP-IDF with Arduino as a component. You chose Arduino CLI on 27 Nov. It was my recommendation, and the independent reviewer chose it without seeing that recommendation. The choice is reversible.

### Next steps

The order follows two bring-up procedures for motor controllers.

- Microchip's motor control framework: "Do not try to connect or start the motor after programming the code ... for the first time." Its procedure starts with "Firmware execution: is the board executing properly?" and tests the overcurrent fault before it closes the control loop ([Microchip MCAF](https://microchiptech.github.io/mcaf-doc/8.0.1/implementation/custom-board-support/verification.html)).
- Klipper's configuration checks run in the same order: sensors first ("Start by verifying that temperatures are being properly reported"), then the shutdown command, then the "stepper motor enable pin", then motion ([Klipper](https://www.klipper3d.org/Config_checks.html)).

1. Host build: the Core's state machine and protocol, with unit tests and the SiL simulator. It needs no hardware, and the dashboard can connect to it (my reasoning).
2. Bring-up firmware, motor unplugged: the board runs, reports its firmware version, and answers over USB and then over Wi-Fi. Then OTA update and the rollback test, which need only the bare board.
3. Sensors: load cell samples at 80 per second and dial angle at 1,000 per second, logged to the host.
4. Stops and faults: Abort, the hardware Stop button and each fault, with the driver's enable line checked.
5. Motion: jog, then moves at the rapid speed and at the measurement feed rate. Step count and step timing checks. SpreadCycle tuning by AN001, if the torque logs choose that mode.
6. Readings on the Sparrows practice vault. Tests T3, T4 and T9 supply the unknown inputs.
7. The procedure phases. OTA update moved from here to step 2 on 28 Nov: you asked why it waited until the end, and nothing in it needs the motor, the sensors or the circuit board.

The last open point from the independent review is closed. You supplied the TMC2209 datasheet, and the driver's reset values are now in Faults and stop. The circuit board changed in one place to match: MS1 and MS2 tie to 3.3 V, so a driver reset keeps 16 microsteps ([circuit board document](https://claude.ai/artifact/TYr7gVWuGocac9M3DFAktv), section 3). For the firmware, the driver's UART address becomes 3.

## Terms and their sources

Each term below is the standard term from the source listed. Lock terms follow the glossary approved in the [control-screen review](https://claude.ai/artifact/6HyeS3oPJsQHrruJ18SEAC).

### Lock and procedure

| Term | Meaning here | Source |
| --- | --- | --- |
| Dial position | The number at the opening index | [Blaze 2004](https://www.mattblaze.org/papers/safelocks.pdf) p. 6 |
| Contact point, contact region, low point | "the part of the dial between the left and right contact points the contact region". The low point is where it is narrowest | Blaze p. 24 |
| Position | One of the "40 positions, at intervals of 2.5 dial graduations" | Blaze p. 28 |
| Reading | One measurement of the two contact points | Blaze p. 26; Sparrows manual p. 11 |
| Mapping, Narrowing, Wheel identification | Phases 4 to 6 | Blaze p. 28 |
| Trial combination | A combination the robot dials to test it | Blaze p. 7 |
| Last number | The final number of the combination | Blaze p. 6 |
| Hard stop, reset | The dial "comes to a hard stop" when the lock opens. Reset parks all wheels | Sparrows manual p. 3 |
| Fault data | The newest 60 s of samples, kept after a fault. Earlier: black box | [Dashboard document](https://claude.ai/artifact/VrA8VVpLCVSadChkMRLEP4) |

### Motion and measurement

| Term | Meaning here | Source |
| --- | --- | --- |
| Measurement feed rate | The slow dial speed during a reading | CNC touch probing: Renishaw and LinuxCNC, in the control-screen review |
| Torque limit | The measured torque at which the firmware stops the motor | Same meaning: IEC 61800-5-2, the safety standard for drives, stops the motor "if a limit value is violated", and its torque function is Safely Limited Torque (sources in Requirements, the paragraph on terms). ISO 10218-1 power and force limiting: "If any parameter limit is exceeded, a robot stop happens" ([Universal Robots on clause 5.10.5](https://www.universal-robots.com/manuals/EN/HTML/SW5_24/Content/prod-usr-man/complianceUR3e/safetyFunctionsAndinterfaces/safety_functions_table2.htm)). Klipper's `force_safety_limit`, "The safe limit for probing force" ([Klipper configuration reference](https://www.klipper3d.org/Config_Reference.html)). Different meaning: CiA 402 object 60E0, "the configured maximum positive torque/force in the motor", a cap on what the drive produces ([Beckhoff](https://infosys.beckhoff.com/content/1031/ax8xxx_objects/18798591627.html)). On this robot the motor current sets that cap (SpreadCycle settings and motor current) |
| Reference tare value | The load cell's zero-force reading stored at calibration | Klipper's `reference_tare_counts`: "the baseline tare value that is set by LOAD\_CELL\_CALIBRATE" ([Klipper load cell](https://www.klipper3d.org/Load_Cell.html)). The weighing standard uses "tare value" for a stored zero: a tare-weighing device "stores the tare value" ([OIML R 76-1:2006](https://www.oiml.org/en/files/pdf_r/r076-1-e06.pdf), T.2.7.4.2) |
| Following error | "the difference between commanded and sensed position" | [LinuxCNC](https://linuxcnc.org/docs/html/config/ini-config.html), FERROR. The CiA 402 drive profile: "If the position actual value is out of the following error window, a following error occurs" (object 6065, [Beckhoff](https://infosys.beckhoff.com/content/1031/ax8xxx_objects/18798140683.html)) |
| Stall detection | Detecting that the motor no longer follows its step commands | The TMC2209 datasheet uses the term for the driver's own detection: "Sensorless Stall Detection StallGuard4" (p. 1) and section 11.4, "Detecting a motor stall" ([rev 1.09](https://www.analog.com/media/en/technical-documentation/data-sheets/TMC2209_datasheet_rev1.09.pdf)). [Klipper](https://www.klipper3d.org/TMC_Drivers.html) uses it the same way. Here the encoder does it, which CiA 402 counts as a following error: "A following error may occur when a drive is blocked" (object 6065, Beckhoff) |
| Backlash | "The amount of 'play' or lost motion that occurs when direction is reversed" | [LinuxCNC glossary](https://linuxcnc.org/docs/html/common/glossary.html). The machine-tool test standard names the measured quantity reversal value: "the difference between the mean unidirectional positional deviations obtained from the two directions of approach" ([ISO 230-2:1997 preview](https://cdn.standards.iteh.ai/samples/26966/fc63313d916441a6982e4dbbadf4bf51/ISO-230-2-1997.pdf), 2.12). Backlash is the play, the reversal value its measured result |
| Jog | "Manually moving an axis of a machine" | LinuxCNC glossary. Grbl: "jogging commands" ([Grbl jogging](https://github.com/gnea/grbl/blob/master/doc/markdown/jogging.md)). CNC mode switches: "manual or jog" ([Modern Machine Shop](https://mmsonline.com/articles/key-cnc-concept-8the-modes-of-machine-operation)) |
| Hold-to-run | A button that "triggers a movement or function as long as it is pressed or touched" | [Axelent safety book](https://www.axelent.com/safety-book/machine-safety/safe-enabling-solutions/). The UK safety regulator: "the machine should only start by hold-to-run devices" where dangerous parts are unprotected ([HSE](https://www.hse.gov.uk/printing/machine/control-definitions.htm)). ISO 12100 defines the term (3.28.3), but its text is sold and was not read |
| Stop category 0, 1, 2; controlled and uncontrolled stop | See Faults and stop | IEC 60204-1, quoted by [Machinery Safety 101](https://machinerysafety101.com/2010/09/27/emergency-stop-categories/) |
| Step response time | The time an indication takes to settle after an abrupt input change | [VIM 4.23](https://jcgm.bipm.org/vim/en/4.23.html) |
| Tare, counts | Tare sets the zero-force value. Counts are the amplifier's raw output units | [Klipper load cell](https://www.klipper3d.org/Load_Cell.html). Tare in the weighing standard: a "Device for setting the indication to zero when a load is on the load receptor" ([OIML R 76-1:2006](https://www.oiml.org/en/files/pdf_r/r076-1-e06.pdf), T.2.7.4). The same standard calls the converter's raw output counts: a test may use a "service mode where the “raw values” (counts) of the analog-to-digital converter are given" (C.2.5). The HX711 datasheet's sample code reads it with `ReadCount()` ([datasheet](https://cdn.sparkfun.com/datasheets/Sensors/ForceFlex/hx711_english.pdf)) |
| Segmented regression, breakpoint | Two fitted lines and the point where they meet | [Muggeo, segmented](https://search.r-project.org/CRAN/refmans/segmented/html/segmented.html) |

### State model

| Term | Meaning here | Source |
| --- | --- | --- |
| State, command, state value | The PackML state model | [OPC 30050, 6.3.6](https://reference.opcfoundation.org/specs/OPC-30050/6.3.6) and [Annex B](https://reference.opcfoundation.org/specs/OPC-30050/annex-b) |
| Unit mode, Production, Manual | A named subset of the states: "a manual mode may be used when the unit is being manually controlled for troubleshooting" | [OPC 30050, 4.2.4](https://reference.opcfoundation.org/specs/OPC-30050/4.2.4); [Beckhoff, PackML overview](https://beckhoff-usa-community.github.io/SPT-Libraries/Getting_Started/PackML%20Overview.html) |
| Hierarchical state machine | A state machine with nested states | [Barr Group](https://barrgroup.com/embedded-systems/how-to/introduction-hierarchical-state-machines) |
| Active object, run-to-completion | A task with its own event queue that "handles one event at a time" | [Quantum Leaps](https://www.state-machine.com/active-object) |

### Real-time software

| Term | Meaning here | Source |
| --- | --- | --- |
| Task, priority, pinned, core affinity | See Tasks and cores | [ESP-IDF FreeRTOS](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/freertos_idf.html) |
| Tick period | "The time between two tick interrupts" | [FreeRTOS kernel book, chapter 4](https://github.com/FreeRTOS/FreeRTOS-Kernel-Book/blob/main/ch04.md) |
| Interrupt service routine (ISR), deferred interrupt processing | The ISR records the event and a task does the work | [FreeRTOS kernel book, 7.3](https://github.com/FreeRTOS/FreeRTOS-Kernel-Book/blob/main/ch07.md) |
| Direct-to-task notification | The way an ISR unblocks its task | [FreeRTOS kernel book, chapter 10](https://github.com/FreeRTOS/FreeRTOS-Kernel-Book/blob/main/ch10.md) |
| Critical section, spinlock | Short protected access to shared data | ESP-IDF FreeRTOS |
| Mutex | A token that one task at a time holds to use a shared resource. Here: the flash mutex | [FreeRTOS kernel book, 8.3](https://github.com/FreeRTOS/FreeRTOS-Kernel-Book/blob/main/ch08.md) |
| Interrupt watchdog timer (IWDT), task watchdog timer (TWDT) | See Faults and stop | [ESP-IDF watchdogs](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/wdts.html) |
| Panic, core dump | The panic handler handles a fatal error. A core dump is the "software state information" it saves | [ESP-IDF fatal errors](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/fatal-errors.html); [core dump](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/core_dump.html) |
| Reset reason | Why the chip last restarted | [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/misc_system_api.html) |

### Storage and update

| Term | Meaning here | Source |
| --- | --- | --- |
| Non-volatile storage (NVS) | Key-value pairs in flash | [ESP-IDF NVS](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/storage/nvs_flash.html) |
| Partition table, OTA app partition, factory app partition | The flash memory's division into regions | [ESP-IDF partition tables](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/partition-tables.html) |
| Over-the-air (OTA) update, app rollback | Rollback returns "to the previous working application" | [ESP-IDF OTA](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/ota.html) |
| Write-ahead log | "write to the safe place first, then copy to the main store" | Controller document, from [SQLite](https://www.sqlite.org/wal.html) |

### Network

| Term | Meaning here | Source |
| --- | --- | --- |
| Station mode, SoftAP | Station mode: the robot "connects to an access point". SoftAP: the robot is the access point | [ESP-IDF Wi-Fi](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/network/esp_wifi.html) |
| Provisioning | Giving the robot its first Wi-Fi credentials | [ESP-IDF provisioning](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/provisioning/provisioning.html); [Improv](https://www.improv-wifi.com/) |
| Service discovery, mDNS, DNS-SD | How the dashboard finds the robot | [RFC 6762](https://www.rfc-editor.org/rfc/rfc6762.txt); [RFC 6763](https://www.rfc-editor.org/rfc/rfc6763.txt) |
| Heartbeat | "a cyclically transmitted message that informs all heartbeat consumers of the availability of the heartbeat producer" | CANopen ([CAN in Automation](https://can-cia.org/can-knowledge/error-control-protocols)) |
| JSON Lines | One JSON object per text line | [jsonlines.org](https://jsonlines.org/) |

### Testing

| Term | Meaning here | Source |
| --- | --- | --- |
| Hardware abstraction layer (HAL) | The interfaces between the Core and the hardware | [grblHAL](https://github.com/grblHAL/core) |
| Host, target | The laptop, and the robot's microcontroller | [ESP-IDF host apps](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/host-apps.html) |
| Software-in-the-loop (SiL) | See Module structure and testing | [Ansys](https://www.ansys.com/simulation-topics/what-is-software-in-the-loop-testing) |
| Test double: fake, stub, mock | See Module structure and testing | [Memfault](https://interrupt.memfault.com/blog/unit-testing-basics) |
| All transitions coverage | Every valid transition exercised and every invalid one attempted | [ISTQB syllabus 4.0.1](https://www.istqb.org/wp-content/uploads/2024/11/ISTQB_CTFL_Syllabus_v4.0.1.pdf), 4.2.4 |

### Terms with no standard found

- Load cell latency. The dashboard protocol already reports each sensor's "latency" in its `hello` message, so the setting uses that word. The HX711 datasheet gives no name or value for the delay between a load change and the output. The measured quantity is the step response time (VIM 4.23). Searched: the HX711 datasheet, Klipper's load cell documentation, the VIM.
- Wheel count, Remaining wheels, Go to number, Final turn. These are plain words. Blaze writes "the number of wheels" (p. 29), and the control-screen review kept wheel count as plain words. Blaze's paper has no term for the other three. Searched it for: final turn, last turn, remaining wheels.
- Task names (Encoder, Load cell, Procedure, Communication, Storage) and layer names (Core, Target, Simulation) are descriptive names inside this firmware, not industry terms.

## Sources

Every link used in this document, by group. The Sparrows practice vault manual is quoted through the control-screen review.

### Project documents

- [Design document](https://claude.ai/artifact/9Q9X86SykJi6WSMuqWM3oy)
- [Controller document](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf)
- [Dashboard document](https://claude.ai/artifact/VrA8VVpLCVSadChkMRLEP4)
- [Control-screen review](https://claude.ai/artifact/6HyeS3oPJsQHrruJ18SEAC)
- [Circuit board document](https://claude.ai/artifact/TYr7gVWuGocac9M3DFAktv), parked (see "Circuit" at the top)
- [One-load-cell review](https://claude.ai/artifact/G86qf3kXFi3g3Z5kmbzMKD)

### Standards and specifications

- [OPC 30050 (PackML), 6.3.6](https://reference.opcfoundation.org/specs/OPC-30050/6.3.6)
- [OPC 30050, 6.3.7](https://reference.opcfoundation.org/specs/OPC-30050/6.3.7)
- [OPC 30050, 6.3.8](https://reference.opcfoundation.org/specs/OPC-30050/6.3.8)
- [OPC 30050, Annex B](https://reference.opcfoundation.org/specs/OPC-30050/annex-b)
- [IEC 60204-1 stop categories, quoted by Machinery Safety 101](https://machinerysafety101.com/2010/09/27/emergency-stop-categories/)
- [CiA 402 object 60E0, in Beckhoff AX8000 documentation](https://infosys.beckhoff.com/content/1031/ax8xxx_objects/18798591627.html)
- [CAN in Automation, CANopen error control protocols](https://can-cia.org/can-knowledge/error-control-protocols)
- [International vocabulary of metrology (VIM), 4.23](https://jcgm.bipm.org/vim/en/4.23.html)
- [RFC 6762, Multicast DNS](https://www.rfc-editor.org/rfc/rfc6762.txt)
- [RFC 6763, DNS-Based Service Discovery](https://www.rfc-editor.org/rfc/rfc6763.txt)
- [Improv Wi-Fi](https://www.improv-wifi.com/)
- [Improv Wi-Fi via Serial](https://www.improv-wifi.com/serial/)
- [Improv Wi-Fi code](https://www.improv-wifi.com/code/)
- [JSON Lines](https://jsonlines.org/)
- [ISTQB Foundation Level syllabus 4.0.1](https://www.istqb.org/wp-content/uploads/2024/11/ISTQB_CTFL_Syllabus_v4.0.1.pdf)
- [Klipper, Load Cell](https://www.klipper3d.org/Load_Cell.html)
- [Atlas Copco Power Focus 8, Torque Compensation](https://picontent.atlascopco.com/cont/external/short/html/Power_Focus_8/en-US/61335179.html)
- [Bruker NanoScope help, force curve triggers](https://www.nanophys.kth.se/nanolab/afm/icon/bruker-help/Content/Force%20Imaging/Mode%20Parameter%20List.htm)
- [LinuxCNC G-code reference, G38.n](https://linuxcnc.org/docs/html/gcode/g-code.html#gcode:g38)
- [US 2005/0261804 A1, Kaba-Mas](https://patents.google.com/patent/US20050261804A1/en)

### Datasheets

- [TMC2209 datasheet, rev 1.09](https://www.analog.com/media/en/technical-documentation/data-sheets/TMC2209_datasheet_rev1.09.pdf)
- [HX711 datasheet](https://cdn.sparkfun.com/datasheets/Sensors/ForceFlex/hx711_english.pdf)
- [AS5600 datasheet](https://www.infineon.com/assets/row/public/documents/24/49/infineon-as5600-datasheet-en.pdf)

### Espressif: ESP-IDF

- [FreeRTOS (IDF)](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/freertos_idf.html)
- [Speed optimization](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/performance/speed.html)
- [Speed optimization, v5.1](https://docs.espressif.com/projects/esp-idf/en/v5.1/esp32s3/api-guides/performance/speed.html)
- [ESP Timer (high resolution timer)](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/esp_timer.html)
- [Interrupt allocation](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/intr_alloc.html)
- [Concurrency constraints for flash on SPI0/1](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/peripherals/spi_flash/spi_flash_concurrency.html)
- [Watchdogs](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/wdts.html)
- [Fatal errors](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/fatal-errors.html)
- [Core dump](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/core_dump.html)
- [Miscellaneous system APIs (reset reason)](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/misc_system_api.html)
- [Non-volatile storage library](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/storage/nvs_flash.html)
- [Partition tables](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/partition-tables.html)
- [Over-the-air updates](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/ota.html)
- [Wi-Fi API](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/network/esp_wifi.html)
- [Wi-Fi driver, v5.5](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/api-guides/wifi.html)
- [Unified provisioning](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/provisioning/provisioning.html)
- [Running applications on host](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/host-apps.html)

### Espressif: Arduino core for ESP32

- [boards.txt](https://github.com/espressif/arduino-esp32/blob/master/boards.txt)
- [main.cpp](https://github.com/espressif/arduino-esp32/blob/master/cores/esp32/main.cpp)
- [esp32-hal-misc.c](https://github.com/espressif/arduino-esp32/blob/master/cores/esp32/esp32-hal-misc.c)
- [Nano ESP32 variant.cpp](https://github.com/espressif/arduino-esp32/blob/master/variants/arduino_nano_nora/variant.cpp)
- [Nano ESP32 partition table](https://github.com/espressif/arduino-esp32/blob/master/tools/partitions/app3M_spiffs9M_fact512k_16MB.csv), SPIFFS menu option (not the default)
- [ArduinoOTA.h](https://github.com/espressif/arduino-esp32/blob/master/libraries/ArduinoOTA/src/ArduinoOTA.h)
- [Update.h](https://github.com/espressif/arduino-esp32/blob/master/libraries/Update/src/Update.h)
- [Library builder defconfig.common](https://github.com/espressif/esp32-arduino-lib-builder/blob/master/configs/defconfig.common)
- [Preferences tutorial](https://docs.espressif.com/projects/arduino-esp32/en/latest/tutorials/preferences.html)
- [Arduino as an ESP-IDF component](https://docs.espressif.com/projects/arduino-esp32/en/latest/esp-idf_component.html)

### Build tools

- [Arduino CLI, sketch project file](https://docs.arduino.cc/arduino-cli/sketch-project-file/)
- [PlatformIO unit testing](https://github.com/platformio/platformio-docs/blob/develop/advanced/unit-testing/index.rst)
- [pioarduino platform-espressif32](https://github.com/pioarduino/platform-espressif32)

### Analog firmware and software

Devices whose firmware or software solves a problem close to one of the robot's. Each is one kind of evidence, weighed with the standards, datasheets and physics in the section that cites it.

- [Klipper, code overview](https://www.klipper3d.org/Code_Overview.html)
- [Klipper, TMC drivers](https://www.klipper3d.org/TMC_Drivers.html)
- [Klipper, FAQ](https://www.klipper3d.org/FAQ.html)
- [Klipper, load cells](https://www.klipper3d.org/Load_Cell.html)
- [Klipper, configuration checks](https://www.klipper3d.org/Config_checks.html)
- [Klipper, sensor\_hx71x.c](https://github.com/Klipper3d/klipper/blob/master/src/sensor_hx71x.c)
- [Klipper, tmc.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/tmc.py)
- [Klipper, tmc\_uart.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/tmc_uart.py)
- [Moonraker, configuration](https://github.com/Arksine/moonraker/blob/master/docs/configuration.md)
- [FluidNC](https://github.com/bdring/FluidNC)
- [FluidNC, platformio.ini](https://github.com/bdring/FluidNC/blob/main/platformio.ini)
- [grblHAL core](https://github.com/grblHAL/core)
- [grblHAL ESP32 driver](https://github.com/grblHAL/ESP32)
- [grblHAL Simulator](https://github.com/grblHAL/Simulator)
- [Grbl, interface](https://github.com/gnea/grbl/blob/master/doc/markdown/interface.md)
- [Grbl, settings](https://github.com/gnea/grbl/blob/master/doc/markdown/settings.md)
- [Marlin, M500](https://marlinfw.org/docs/gcode/M500.html)
- [LinuxCNC, INI configuration](https://linuxcnc.org/docs/html/config/ini-config.html)
- [LinuxCNC, glossary](https://linuxcnc.org/docs/html/common/glossary.html)
- [FastAccelStepper](https://github.com/gin66/FastAccelStepper)
- [FastAccelStepper.h](https://github.com/gin66/FastAccelStepper/blob/master/src/FastAccelStepper.h)
- [FastAccelStepperEngine.h](https://github.com/gin66/FastAccelStepper/blob/master/src/FastAccelStepperEngine.h)
- [FastAccelStepper, ESP32 notes](https://github.com/gin66/FastAccelStepper/blob/master/extras/doc/platforms/esp32.md)
- [FastAccelStepper, test strategy](https://github.com/gin66/FastAccelStepper/blob/master/extras/doc/testing.md)
- [bogde/HX711, HX711.cpp](https://github.com/bogde/HX711/blob/master/src/HX711.cpp)
- [ESPHome, native API](https://esphome.io/components/api/)
- [ESPHome, mDNS](https://esphome.io/components/mdns/)
- [ESPHome, Improv via Serial](https://esphome.io/components/improv_serial/)
- [ESPHome, OTA updates](https://esphome.io/components/ota/esphome/)
- [ESPHome, safe mode](https://esphome.io/components/safe_mode/)
- [python-zeroconf](https://github.com/python-zeroconf/python-zeroconf)
- [Beckhoff, PackML overview](https://beckhoff-usa-community.github.io/SPT-Libraries/Getting_Started/PackML%20Overview.html)
- [Microchip MCAF, verification and board bring-up](https://microchiptech.github.io/mcaf-doc/8.0.1/implementation/custom-board-support/verification.html)

### Embedded software practice

- [FreeRTOS kernel book, chapter 4, task management](https://github.com/FreeRTOS/FreeRTOS-Kernel-Book/blob/main/ch04.md)
- [FreeRTOS kernel book, chapter 7, interrupt management](https://github.com/FreeRTOS/FreeRTOS-Kernel-Book/blob/main/ch07.md)
- [FreeRTOS kernel book, chapter 10, task notifications](https://github.com/FreeRTOS/FreeRTOS-Kernel-Book/blob/main/ch10.md)
- [Barr Group, rate monotonic scheduling](https://barrgroup.com/blog/introduction-rate-monotonic-scheduling)
- [Barr Group, hierarchical state machines](https://barrgroup.com/embedded-systems/how-to/introduction-hierarchical-state-machines)
- [Quantum Leaps, active objects](https://www.state-machine.com/active-object)
- [Holzmann, The Power of Ten](https://spinroot.com/gerard/pdf/P10.pdf)
- [Memfault, embedded C/C++ unit testing basics](https://interrupt.memfault.com/blog/unit-testing-basics)
- [Ansys, software-in-the-loop testing](https://www.ansys.com/simulation-topics/what-is-software-in-the-loop-testing)
- [Axelent safety book, chapter 3.8, safe enabling functions](https://www.axelent.com/safety-book/machine-safety/safe-enabling-solutions/)
- [SQLite, write-ahead logging](https://www.sqlite.org/wal.html)

### Lock manipulation and statistics

- [Blaze 2004, Safecracking for the computer scientist](https://www.mattblaze.org/papers/safelocks.pdf)
- [Muggeo, segmented (R package)](https://search.r-project.org/CRAN/refmans/segmented/html/segmented.html)

### Added with the review fixes of 28 Nov

- [OPC 30050, 4.2.4, unit modes](https://reference.opcfoundation.org/specs/OPC-30050/4.2.4)
- [Nano ESP32 default partition table](https://github.com/espressif/arduino-esp32/blob/master/tools/partitions/app3M_fat9M_fact512k_16MB.csv)
- [Nano ESP32 dfu\_callbacks.cpp](https://github.com/espressif/arduino-esp32/blob/master/variants/arduino_nano_nora/dfu_callbacks.cpp)
- [esp32-hal-tinyusb.c](https://github.com/espressif/arduino-esp32/blob/master/cores/esp32/esp32-hal-tinyusb.c)
- [NetworkEvents.cpp](https://github.com/espressif/arduino-esp32/blob/master/libraries/Network/src/NetworkEvents.cpp)
- [LittleFS.h](https://github.com/espressif/arduino-esp32/blob/master/libraries/LittleFS/src/LittleFS.h)
- [esp\_littlefs.c](https://github.com/joltwallet/esp_littlefs/blob/master/src/esp_littlefs.c)
- [Wire.h](https://github.com/espressif/arduino-esp32/blob/master/libraries/Wire/src/Wire.h)
- [WiFiGeneric.h](https://github.com/espressif/arduino-esp32/blob/master/libraries/WiFi/src/WiFiGeneric.h)
- [ArduinoOTA.cpp](https://github.com/espressif/arduino-esp32/blob/master/libraries/ArduinoOTA/src/ArduinoOTA.cpp)
- [ESP-IDF GPIO](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/peripherals/gpio.html)
- [ESP-IDF esp\_system Kconfig, v5.5](https://github.com/espressif/esp-idf/blob/v5.5/components/esp_system/Kconfig)
- [Klipper, configuration reference](https://www.klipper3d.org/Config_Reference.html)
- [FastAccelStepper, esp32\_queue.cpp](https://github.com/gin66/FastAccelStepper/blob/master/src/pd_esp32/esp32_queue.cpp)
- [FreeRTOS kernel book, chapter 8, resource management](https://github.com/FreeRTOS/FreeRTOS-Kernel-Book/blob/main/ch08.md)

### Added with the Wi-Fi code of 28 Nov

- [RFC 6335, Service Name and Transport Protocol Port Number Registry procedures](https://www.rfc-editor.org/rfc/rfc6335.txt)
- [RFC 7605, Recommendations on Using Assigned Transport Port Numbers](https://www.rfc-editor.org/rfc/rfc7605.txt)
- [IANA Service Name and Transport Protocol Port Number Registry](https://www.iana.org/assignments/service-names-port-numbers/service-names-port-numbers.xhtml)
- [Improv C++ SDK](https://github.com/improv-wifi/sdk-cpp)
- [Improv serial client SDK (the reference client)](https://github.com/improv-wifi/sdk-serial-js)
- [ESPHome, improv\_serial\_component.cpp](https://github.com/esphome/esphome/blob/dev/esphome/components/improv_serial/improv_serial_component.cpp)
- [ESPHome, api\_connection.cpp](https://github.com/esphome/esphome/blob/dev/esphome/components/api/api_connection.cpp)
- [ESP-IDF, esp\_wifi.h](https://github.com/espressif/esp-idf/blob/v5.5/components/esp_wifi/include/esp_wifi.h)
- [Arduino core for ESP32, STA.cpp](https://github.com/espressif/arduino-esp32/blob/master/libraries/WiFi/src/STA.cpp)
- [Espressif mDNS component, mdns\_responder.c](https://github.com/espressif/esp-protocols/blob/master/components/mdns/mdns_responder.c)

### Added with application note AN001

- [Trinamic application note AN001, Parameterization of spreadCycle, V1.03](https://www.analog.com/media/en/technical-documentation/app-notes/an-001.pdf)

### Added with the assertion review and the saved-data research of 28 Nov

- [JPL Institutional Coding Standard for the C Programming Language, D-60411](https://everyspec.com/NASA/NASA-JPL/JPL-D-60411_VER-1_32832/)
- [F Prime, asserts](https://fprime.jpl.nasa.gov/latest/docs/user-manual/framework/assert/)
- [F Prime, commands, events, channels and parameters](https://fprime.jpl.nasa.gov/latest/docs/user-manual/overview/04-cmd-evt-chn-prm)
- [Memfault, Using Asserts in Embedded Systems](https://interrupt.memfault.com/blog/asserts-in-embedded-systems)
- [Memfault firmware SDK](https://docs.memfault.com/docs/mcu/introduction)
- [Samek, Design by Contract for embedded software](https://www.state-machine.com/dbc)
- [Kudrjavets, Nagappan and Ball, Assessing the Relationship between Software Assertions and Code Quality](https://www.microsoft.com/en-us/research/publication/assessing-the-relationship-between-software-assertions-and-code-qualityan-empirical-investigation/)
- [Casalnuovo and others, Assert Use in GitHub Projects](https://www.cs.ucdavis.edu/~filkov/papers/assert-main.pdf) and its [replication](https://caseycas.github.io/pub/papers/assert-rep.pdf)
- [ArduPilot onboard log messages](https://ardupilot.org/copter/docs/logmessages.html)
- [PX4 ULog file format](https://docs.px4.io/main/en/dev_log/ulog_file_format.html)
- [Klipper, contact page](https://www.klipper3d.org/Contact.html) and [debugging page](https://www.klipper3d.org/Debugging.html)
- [OPC 30050, PackML Admin object type](https://reference.opcfoundation.org/specs/OPC-30050/6.3.4)
- [49 CFR Part 563, Event Data Recorders](https://www.ecfr.gov/current/title-49/part-563)

### Added with the Stop button change of 28 Nov

- [TMC2209 datasheet, rev 1.03](https://pcbparts.dev/mcp/datasheet/C2150710)
- [Klipper, TMC drivers](https://www.klipper3d.org/TMC_Drivers.html)
- [RepRapFirmware, Platform.cpp](https://github.com/Duet3D/RepRapFirmware/blob/3.5-dev/src/Platform/Platform.cpp)
- [OctoPrint, virtual printer](https://docs.octoprint.org/en/master/development/virtual_printer.html)
- [grblHAL core, system.c](https://github.com/grblHAL/core/blob/master/system.c), [alarms.c](https://github.com/grblHAL/core/blob/master/alarms.c), [errors.c](https://github.com/grblHAL/core/blob/master/errors.c)
- [Grbl, system.c](https://github.com/gnea/grbl/blob/master/grbl/system.c)
- [Dial speeds by stage](https://claude.ai/artifact/PdmwYNfszf2C1TBCoD49bp)
- [LinuxCNC, G-codes](https://linuxcnc.org/docs/html/gcode/g-code.html)
- [Atlas Copco, Prevailing torque compensation strategies](https://www.atlascopco.com/en-us/itba/expert-hub/articles/prevailing-torque-compensation-strategies)
- [Atlas Copco ToolsTalk 2, PrT - Prevailing Torque](https://picontent.atlascopco.com/cont/external/short/html/ToolsTalk_2/en-US/21901847051.html)
- [Oriental Motor, Motor sizing calculations](https://www.orientalmotor.com/technology/motor-sizing-calculations.html)

### Added with the analog audit and the fold-ins of 28 Nov

- [Audit of decisions that rest on an analog](https://claude.ai/artifact/NrZULgK8qwNxkXkipfkZbF)
- [NISTIR 6556, The NIST RS274/NGC Interpreter, Version 3](https://tsapps.nist.gov/publication/get_pdf.cfm?pub_id=823374)
- [ISO 13850:2006, Emergency stop, preview](https://cdn.standards.iteh.ai/samples/13178/13a8daf1760e484b87e07e3a408f3bf6/ISO-13850-2006.pdf)
- [IEC 62745:2017, Requirements for cableless control systems of machinery, preview](https://cdn.standards.iteh.ai/samples/19183/285e012d625845c99e51c4d6a72e0c20/IEC-62745-2017.pdf)
- [RFC 1122, Requirements for Internet Hosts](https://www.rfc-editor.org/rfc/rfc1122.txt)
- [Pilz, International standard EN / IEC 61800-5-2](https://www.pilz.com/en-AU/support/lexicon/articles/200448)
- [Marlin, tmc\_util.h](https://github.com/MarlinFirmware/Marlin/blob/bugfix-2.1.x/Marlin/src/feature/tmc_util.h)
- [MITRE CWE-20, Improper Input Validation](https://cwe.mitre.org/data/definitions/20.html)
- [Klipper, tmc2130.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/tmc2130.py)
- [grblHAL core, settings.c](https://github.com/grblHAL/core/blob/master/settings.c)
- [CCSDS 121.0-B-3, Lossless Data Compression](https://public.ccsds.org/Pubs/121x0b3.pdf)
- [Cleanflight, Blackbox internals](https://github.com/cleanflight/cleanflight/blob/master/docs/development/Blackbox%20Internals.md)
- [PX4, ULog file format](https://github.com/PX4/PX4-Autopilot/blob/main/docs/en/dev_log/ulog_file_format.md)
- [ArduPilot, LogStructure.h](https://github.com/ArduPilot/ardupilot/blob/master/libraries/AP_Logger/LogStructure.h)

### Added with the FreeRTOS tasks of 28 Nov

- [lwIP, tcpip.c](https://github.com/lwip-tcpip/lwip/blob/master/src/api/tcpip.c)
- [FreeRTOS kernel, message\_buffer.h](https://github.com/FreeRTOS/FreeRTOS-Kernel/blob/main/include/message_buffer.h)
- [FreeRTOS kernel, semphr.h](https://github.com/FreeRTOS/FreeRTOS-Kernel/blob/main/include/semphr.h)
- [ArduPilot, GCS.h](https://github.com/ArduPilot/ardupilot/blob/master/libraries/GCS_MAVLink/GCS.h)
- [ArduPilot, GCS\_Param.cpp](https://github.com/ArduPilot/ardupilot/blob/master/libraries/GCS_MAVLink/GCS_Param.cpp)
- [Arduino core for ESP32, NetworkClient.cpp](https://github.com/espressif/arduino-esp32/blob/master/libraries/Network/src/NetworkClient.cpp)
- [Arduino core for ESP32, Updater.cpp](https://github.com/espressif/arduino-esp32/blob/master/libraries/Update/src/Updater.cpp)

### Added with the Storage task of 29 Nov

- [MAVLink, common.xml (log messages 117 to 122)](https://github.com/mavlink/mavlink/blob/master/message_definitions/v1.0/common.xml)
- [ArduPilot, AP\_Logger\_MAVLinkLogTransfer.cpp](https://github.com/ArduPilot/ardupilot/blob/master/libraries/AP_Logger/AP_Logger_MAVLinkLogTransfer.cpp)
- [ArduPilot, AP\_Logger.cpp](https://github.com/ArduPilot/ardupilot/blob/master/libraries/AP_Logger/AP_Logger.cpp)
- [PX4, mavlink\_log\_handler.cpp](https://github.com/PX4/PX4-Autopilot/blob/main/src/modules/mavlink/mavlink_log_handler.cpp)
- [Marlin, M20 List SD Card](https://marlinfw.org/docs/gcode/M020.html)
- [ESP-IDF 5.5, esp\_flash\_api.c](https://github.com/espressif/esp-idf/blob/v5.5/components/spi_flash/esp_flash_api.c)
- [littlefs, README](https://github.com/littlefs-project/littlefs/blob/master/README.md), [SPEC.md](https://github.com/littlefs-project/littlefs/blob/master/SPEC.md) and [lfs.c](https://github.com/littlefs-project/littlefs/blob/master/lfs.c)
- [Zephyr, littlefs\_fs.c](https://github.com/zephyrproject-rtos/zephyr/blob/main/subsys/fs/littlefs_fs.c) and [fs.h](https://github.com/zephyrproject-rtos/zephyr/blob/main/include/zephyr/fs/fs.h)
- [PX4, rcS](https://github.com/PX4/PX4-Autopilot/blob/main/ROMFS/px4fmu_common/init.d/rcS)
- [ArduPilot, AP\_Filesystem\_FlashMemory\_LittleFS.cpp](https://github.com/ArduPilot/ardupilot/blob/master/libraries/AP_Filesystem/AP_Filesystem_FlashMemory_LittleFS.cpp)
- [NuttX, lfs\_vfs.c](https://github.com/apache/nuttx/blob/master/fs/littlefs/lfs_vfs.c)
- [Arduino core for ESP32, LittleFS.cpp](https://github.com/espressif/arduino-esp32/blob/master/libraries/LittleFS/src/LittleFS.cpp)

### Added with saving a run of 29 Nov

- [ArduPilot, AP\_Arming.cpp](https://github.com/ArduPilot/ardupilot/blob/master/libraries/AP_Arming/AP_Arming.cpp)
- [PX4, sdcardCheck.cpp](https://github.com/PX4/PX4-Autopilot/blob/main/src/modules/commander/HealthAndArmingChecks/checks/sdcardCheck.cpp)
- [PX4, Logging](https://docs.px4.io/main/en/dev_log/logging.html)
- [RFC 3339, Date and Time on the Internet: Timestamps](https://www.rfc-editor.org/rfc/rfc3339.txt)

### Added with the source research of 28 Nov

Sources cited in the text above that this list did not have yet.

- [Klipper features](https://www.klipper3d.org/Features.html)
- [US patent 11,387,767, Safe limitation of motor torque in a three-phase drive](https://image-ppubs.uspto.gov/dirsearch-public/print/downloadPdf/11387767)
- [RFC 7950, The YANG 1.1 Data Modeling Language](https://www.rfc-editor.org/rfc/rfc7950.txt)
- [Klipper, tmc2209.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/tmc2209.py)
- [RepRapFirmware, PrintPausedReason.h](https://github.com/Duet3D/RepRapFirmware/blob/3.6-dev/src/Platform/PrintPausedReason.h)
- [Klipper configuration reference, load\_cell\_probe](https://www.klipper3d.org/Config_Reference.html#load_cell_probe)
- [Grbl alarm codes](https://github.com/gnea/grbl/blob/master/doc/csv/alarm_codes_en_US.csv)
- [Klipper, homing.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/homing.py)
- [Marlin, Configuration\_adv.h](https://github.com/MarlinFirmware/Marlin/blob/bugfix-2.1.x/Marlin/Configuration_adv.h)
- [Voron 2.4 Octopus configuration](https://github.com/VoronDesign/Voron-2/blob/Voron2.4/firmware/klipper_configurations/Octopus/Voron2_Octopus_Config.cfg)
- [Klipper configuration reference, probe](https://www.klipper3d.org/Config_Reference.html#probe)
- [ros2\_controllers, diff\_drive\_controller](https://control.ros.org/jazzy/doc/ros2_controllers/diff_drive_controller/doc/userdoc.html)
- [PX4 parameter reference](https://docs.px4.io/main/en/advanced_config/parameter_reference.html)
- [MAVLink heartbeat](https://mavlink.io/en/services/heartbeat.html)
- [TMC2209 datasheet rev 1.03](https://www.trinamic.com/fileadmin/assets/Products/ICs_Documents/TMC2209_Datasheet_V103.pdf)
- [PostgreSQL manual, WAL configuration](https://www.postgresql.org/docs/current/wal-configuration.html)
- [PX4, LoggerStatus.msg](https://github.com/PX4/PX4-Autopilot/blob/main/msg/LoggerStatus.msg)
- [ESP-IDF heap memory](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/mem_alloc.html)
- [IANA service name and port number registry, port 8765](https://www.iana.org/assignments/service-names-port-numbers/service-names-port-numbers.xhtml?search=8765)
- [Modbus Messaging on TCP/IP Implementation Guide V1.0b](https://millenia.cars.aps.anl.gov/software/epics/Modbus_Messaging_Implementation_Guide_V1_0b.pdf)
- [RepRapFirmware, Network.h](https://github.com/Duet3D/RepRapFirmware/blob/3.6-dev/src/Networking/Network.h)
- [ESPHome, improv\_serial\_component.h](https://github.com/esphome/esphome/blob/dev/esphome/components/improv_serial/improv_serial_component.h)
- [Matter (connectedhomeip), NetworkCommissioning.h](https://github.com/project-chip/connectedhomeip/blob/master/src/include/platform/NetworkCommissioning.h)
- [RepRapFirmware, Configuration.h](https://github.com/Duet3D/RepRapFirmware/blob/3.6-dev/src/Config/Configuration.h)
- [FluidNC, NetSettings.cpp](https://github.com/bdring/FluidNC/blob/main/FluidNC/src/WebUI/NetSettings.cpp)
- [ESPHome core configuration](https://esphome.io/components/esphome/)
- [ESPHome, getting started](https://esphome.io/guides/getting_started_command_line/)
- [PlatformIO, Espressif 32 platform](https://docs.platformio.org/en/latest/platforms/espressif32.html)
- [Klipper installation](https://www.klipper3d.org/Installation.html)
- [FluidNC wiki, installation](http://wiki.fluidnc.com/en/installation)
- [ESPHome security guide](https://esphome.io/guides/security_best_practices/)
- [ESP8266 Arduino core, OTA updates](https://arduino-esp8266.readthedocs.io/en/latest/ota_updates/readme.html)
- [ESP-IDF 5.5, esp\_ota\_ops.h](https://github.com/espressif/esp-idf/blob/v5.5/components/app_update/include/esp_ota_ops.h)
- [OctoPrint-FirmwareUpdater](https://github.com/OctoPrint/OctoPrint-FirmwareUpdater/blob/master/octoprint_firmwareupdater/__init__.py)
- [ESP-IDF, native\_ota\_example.c](https://github.com/espressif/esp-idf/blob/master/examples/system/ota/native_ota_example/main/native_ota_example.c)
- [OMA LwM2M object 5, Firmware Update](https://github.com/OpenMobileAlliance/lwm2m-registry/blob/prod/5.xml)
- [Arduino core for ESP32, Signed\_OTA\_Update example](https://github.com/espressif/arduino-esp32/tree/master/libraries/Update/examples/Signed_OTA_Update)
- [NIST SP 800-193, Platform Firmware Resiliency Guidelines](https://nvlpubs.nist.gov/nistpubs/SpecialPublications/NIST.SP.800-193.pdf)
- [ESP-IDF, Secure Boot v2](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/security/secure-boot-v2.html)
- [NIST SP 800-57 Part 1](https://nvlpubs.nist.gov/nistpubs/SpecialPublications/NIST.SP.800-57pt1r5.pdf)
- [OWASP Key Management Cheat Sheet](https://cheatsheetseries.owasp.org/cheatsheets/Key_Management_Cheat_Sheet.html)
- [keyring (Python package)](https://keyring.readthedocs.io/en/latest/)
- [ETSI EN 303 645](https://www.etsi.org/deliver/etsi_en/303600_303699/303645/03.01.03_60/en_303645v030103p.pdf)
- [ESP-IDF error handling](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/error-handling.html)
- [NASA F Prime](https://github.com/nasa/fprime)

### Added with the host name setting of 28 Nov

- [RFC 6763, DNS-Based Service Discovery](https://www.rfc-editor.org/rfc/rfc6763.txt)
- [RFC 952, DoD Internet Host Table Specification](https://www.rfc-editor.org/rfc/rfc952.txt)
- [RFC 1123, Requirements for Internet Hosts, Application and Support](https://www.rfc-editor.org/rfc/rfc1123.txt)
- [RFC 2119, Key words for use in RFCs to Indicate Requirement Levels](https://www.rfc-editor.org/rfc/rfc2119.txt)
- [ESP-IDF 5.5, esp\_netif.h](https://github.com/espressif/esp-idf/blob/v5.5/components/esp_netif/include/esp_netif.h)
- [Espressif mDNS component 1.15.1, mdns\_receive.c](https://github.com/espressif/esp-protocols/blob/mdns-v1.15.1/components/mdns/mdns_receive.c) and [mdns.h](https://github.com/espressif/esp-protocols/blob/mdns-v1.15.1/components/mdns/include/mdns.h)
- [Duet G-code reference](https://docs.duet3d.com/User_manual/Reference/Gcodes)
- [RepRapFirmware, Network.cpp](https://github.com/Duet3D/RepRapFirmware/blob/3.6-dev/src/Networking/Network.cpp)
- [ESPHome, mdns\_esp32.cpp](https://github.com/esphome/esphome/blob/dev/esphome/components/mdns/mdns_esp32.cpp)
- [FluidNC, WifiConfig.cpp](https://github.com/bdring/FluidNC/blob/main/FluidNC/src/WebUI/WifiConfig.cpp)
- [Apple Support Communities, Shared name of Mac keeps changing](https://discussions.apple.com/thread/6626663)
- [Apple Support Communities, Computer Name changes when waking from sleep](https://discussions.apple.com/thread/3869058)

### Added with the evidence refresh of 28 Nov

- [OPC 30050 PackML, 6.7 Methods](https://reference.opcfoundation.org/specs/OPC-30050/6.7)
- [NFPA 79 9.2.3.2, quoted by Industrial Monitor Direct](https://industrialmonitordirect.com/blogs/knowledgebase/nfpa-79-9232-and-bs-en-60204-12006-requirements-for-machine-mode-selection-and-start-initiation)
- [HSE, control definitions for limited powered movement](https://www.hse.gov.uk/printing/machine/control-definitions.htm)
- [Modern Machine Shop, the modes of machine operation](https://mmsonline.com/articles/key-cnc-concept-8the-modes-of-machine-operation)
- [Grbl, jogging](https://github.com/gnea/grbl/blob/master/doc/markdown/jogging.md)
- [LinuxCNC, Python interface](https://linuxcnc.org/docs/html/config/python-interface.html)
- [LinuxCNC, emctaskmain.cc](https://github.com/LinuxCNC/linuxcnc/blob/master/src/emc/task/emctaskmain.cc)
- [Klipper, contact page](https://www.klipper3d.org/Contact.html)
- [Universal Robots, safety functions and ISO 10218-1 5.10.5](https://www.universal-robots.com/manuals/EN/HTML/SW5_24/Content/prod-usr-man/complianceUR3e/safetyFunctionsAndinterfaces/safety_functions_table2.htm)
- [Beckhoff AX8000, object 6065 following error window](https://infosys.beckhoff.com/content/1031/ax8xxx_objects/18798140683.html)
- [OIML R 76-1:2006, non-automatic weighing instruments](https://www.oiml.org/en/files/pdf_r/r076-1-e06.pdf)
- [ISO 230-2:1997 preview](https://cdn.standards.iteh.ai/samples/26966/fc63313d916441a6982e4dbbadf4bf51/ISO-230-2-1997.pdf)
- [Marlin, ini/esp32.ini](https://github.com/MarlinFirmware/Marlin/blob/bugfix-2.1.x/ini/esp32.ini)
- [WLED, improv.cpp](https://github.com/wled/WLED/blob/main/wled00/improv.cpp)
- [ESP-IDF 5.5, wifi\_constants.proto](https://github.com/espressif/esp-idf/blob/v5.5/components/wifi_provisioning/proto/wifi_constants.proto)
- [ESP-IDF, ESP32-S3 reset\_reason.c](https://github.com/espressif/esp-idf/blob/master/components/esp_system/port/soc/esp32s3/reset_reason.c)
- [ABB, emergency stop function block (IEC 60204-1 9.2.3.4, ISO 12100 6.2.11.4)](https://help.plc.abb.com/sf_emergencystop.html)
- [Memfault, reboot reason IDs](https://docs.memfault.com/docs/platform/reference-reboot-reason-ids)
- [Klipper, mcu.py](https://github.com/Klipper3d/klipper/blob/master/klippy/mcu.py)
- [LinuxCNC, AXIS GUI (axis.adoc)](https://github.com/LinuxCNC/linuxcnc/blob/master/docs/src/gui/axis.adoc)
- [ESPHome, safe\_mode.cpp](https://github.com/esphome/esphome/blob/dev/esphome/components/safe_mode/safe_mode.cpp)
- [Mender Hub, post-update checks and the server connection](https://hub.mender.io/t/does-post-update-integrity-checks-include-a-connection-to-the-server/3958)
- [Mender Hub, rollback because Wi-Fi was not yet available](https://hub.mender.io/t/mender-2-0-update-failure-because-wifi-network-not-immediately-available/711)
- [ISO 13849-2:2003 preview, validation](https://cdn.standards.iteh.ai/samples/36180/619aa11b44cd4cd097aeea8cef3ccb5f/ISO-13849-2-2003.pdf)
- [littlefs, lfs\_emubd.h](https://github.com/littlefs-project/littlefs/blob/master/bd/lfs_emubd.h)
- [IS/IEC 61508-2:2000, Table A.14 Sensors](https://law.resource.org/pub/in/bis/S05/is.iec.61508.2.2000.pdf)
- [Microchip, ISO 26262-5:2018 safety mechanisms, Table D.9 Sensors](https://onlinedocs.microchip.com/oxy/GUID-19E56E84-992B-48CE-9AA5-0B6DAB59D2D6-en-US-1/GUID-90F02565-0E6C-4997-ADA4-ADE0CDE34715.html)
- [VPG Transducers, Technical Note VPGT-08, Load Cell Troubleshooting](https://docs.ampnuts.ru/eevblog.docs/VPG/vpgt-docs/11867.pdf)
- [Interface, Troubleshooting Guide](https://www.interfaceforce.com/wp-content/uploads/Trouble-Shooting-Guide.pdf)
- [PCB Piezotronics, TN-9 Shunt Calibration of a Strain Gage Sensor](https://www.pcb.com/techsupport/docs/ftq/TN-9-0202_Shunt_Calibration.pdf)
- [TAL221 datasheet](https://cdn.components.ru/media/PDF/2459570.pdf)
- [JCGM 100:2008 (GUM), Evaluation of measurement data](https://www.bipm.org/documents/20126/2071204/JCGM_100_2008_E.pdf)
- [JCGM 106:2012, measurement uncertainty in conformity assessment](https://www.bipm.org/documents/20126/2071204/JCGM_106_2012_E.pdf)
- [Klipper, load\_cell.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/load_cell.py) and [load\_cell\_probe.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/load_cell_probe.py)
