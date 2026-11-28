# Review of the chip drivers

This note reviews the firmware's drivers for four chips: the TMC2209 motor driver, the HX711 load cell amplifier, the AS5600 dial angle sensor and the MB85RS2MTA FRAM chip. Both reviews were made on 28 Nov 2026, after the drivers had been written, because Stuart asked two questions:

1. "Did we write custom drivers when tried and tested ones that fit our needs were available?" Part 1 compares each driver with the established Arduino libraries. Result: keep all four, and Stuart agreed.
2. "And all our drivers use best practice verification etc. confirmed against data sheet?" Part 2 checks each driver against its datasheet, and the way the drivers are checked against best practice.

The flash chip that holds the file system is not in this note. Its driver is ESP-IDF's own, reached through LittleFS, and the firmware has no code of its own for it (`target_run_store.cpp`).

## Part 1: the established libraries

### Why the drivers were written

Nobody compared the libraries before the drivers were written. The brief for the parallel work packages asked for each driver as plain C++ behind a small transport interface, so that the host tests can run it against a simulated chip (`firmware/README.md`, Layout, the Devices row). The package notes (`sensors.md`, `motor-driver.md`, `sample-log.md`) cite the leading library for details only. This note is the comparison they lacked.

Libraries already do the jobs that have a library fit for them: FastAccelStepper makes the step pulses, and the Arduino core's LittleFS, Wire, SPI and ArduinoOTA, plus the Improv SDK, are used as they are.

### What each library was checked against

- Fault detection, as the design's Faults table asks: a failed transfer must show as a failure and never as a valid value.
- Timing inside the FreeRTOS tasks: the AS5600 is read every 1 ms, the HX711 every 12.5 ms.
- Safe use from more than one task.
- Licence. Every library below is MIT or BSD, so licence decided nothing.

Versions and dates come from the PlatformIO registry, and star and issue counts from GitHub, on 28 Nov 2026.

### Results

| Chip | Library checked | Verdict |
| --- | --- | --- |
| TMC2209 motor driver | TMCStepper 0.7.3; janelia-arduino TMC2209 10.1.1 | Keep ours |
| HX711 load cell amplifier | bogde HX711 0.7.5; RobTillaart HX711 0.6.6 | Keep ours. Wrapping RobTillaart would also work, with no real downside either way |
| AS5600 dial angle sensor | RobTillaart AS5600 0.6.7 | Keep ours |
| MB85RS2MTA FRAM | Adafruit FRAM SPI 2.6.3 | Keep ours. No real difference |

#### TMC2209

- **What the design needs.** Every register write is confirmed through the chip's write counter, IFCNT, with up to 5 attempts (design, Faults). Klipper does this ([tmc\_uart.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/tmc_uart.py), `for retry in range(5)`, IFCNT compared after each write), and so does RepRapFirmware: "To write a register, we send one 8-byte packet to write it, then a 4-byte packet to ask for the IFCOUNT register" ([TMC22xx.cpp](https://github.com/Duet3D/RepRapFirmware/blob/3.6-dev/src/Movement/StepperDrivers/TMC22xx.cpp)). Both firmwares wrote their own drivers.
- **TMCStepper** ([TMC2208Stepper.cpp](https://github.com/teemuatlut/TMCStepper/blob/master/src/source/TMC2208Stepper.cpp)). `write()` sends the datagram and waits 2 ms (`replyDelay`), but never checks that the write arrived. A read gets 2 attempts (`max_retries = 2`, [TMCStepper.h](https://github.com/teemuatlut/TMCStepper/blob/master/src/TMCStepper.h)), and a failed read sets `CRCerror`. The last release was 0.7.3 in Aug 2021, and the repository has 179 open issues. Marlin ships its own fork, v0.8.10 ([features.ini](https://github.com/MarlinFirmware/Marlin/blob/bugfix-2.1.x/ini/features.ini)). FluidNC uses the original ([platformio.ini](https://github.com/bdring/FluidNC/blob/main/platformio.ini)). A wrapper would have to add back the write check and the extra attempts, which are most of our driver.
- **janelia-arduino TMC2209** ([TMC2209.cpp](https://github.com/janelia-arduino/TMC2209/blob/main/src/TMC2209/TMC2209.cpp)). A read with no reply, or one that fails its CRC on every attempt, returns 0 and sets no error flag. The issue is still open: "CRITICAL: If a register READ takes too long, it returns 0. However, 0 is a valid value" ([issue #74](https://github.com/janelia-arduino/TMC2209/issues/74)). In DRV\_STATUS, 0 means no fault flags, so a dead link would read as a healthy driver. Writes are not checked either.
- **The wait for a reply is no reason to choose.** Our `receive()` also waits in a loop that calls `taskYIELD()` (`target_tmc2209.cpp`).

#### HX711

- **The same method everywhere.** bogde ([HX711.cpp](https://github.com/bogde/HX711/blob/master/src/HX711.cpp)), RobTillaart ([HX711.cpp](https://github.com/RobTillaart/HX711/blob/master/HX711.cpp)), Klipper ([sensor\_hx71x.c](https://github.com/Klipper3d/klipper/blob/master/src/sensor_hx71x.c)) and our driver all clock the bits out by software, with pulses of about 1 µs and interrupts held off.
- **Checks the libraries leave out.** Neither library checks that DOUT is high after pulse 25, catches a saturated reading or drops the settling samples after a restart (`sensors.md`). bogde's `read()` waits for the chip in a loop with no time limit (`wait_ready()`), so a missing chip stops the task. RobTillaart's `read()` has a time limit.
- **How long interrupts are off.** The libraries hold interrupts off for the whole read, which is 25 pulses of about 2 µs each, so roughly 55 µs (my arithmetic). Our driver holds them off only for each 1 µs high phase. No source found shows that either length harms the step pulses or the encoder task.
- **Upkeep.** bogde's last release was 0.7.5 in Nov 2021, and the repository has 115 open issues. RobTillaart's last release was 0.6.6 in Oct 2026.
- **The alternative.** A wrapper around RobTillaart would call `is_ready()` before each read, check DOUT afterwards, and test for saturation and settling itself. It would gain clock code that many ESP32 users have run. Neither option has a real downside, so the code already written stays.

#### AS5600

- **RobTillaart AS5600** ([AS5600.cpp](https://github.com/RobTillaart/AS5600/blob/master/AS5600.cpp)): 198 GitHub stars, no open issues, last release Mar 2026.
- **Status and angle.** It reads STATUS and RAW ANGLE in two transactions. `sensors.md` puts that at about 208 µs every 1 ms, against our one 3-byte read of 141 µs, which uses about 7% more of core 1.
- **Errors.** The library keeps the last error in one member, `_error`, read with `lastError()`. Two tasks use the sensor here (the Encoder task and the Procedure task, `sensors.md`), so one task can read the other's error.
- **Settings.** `setWatchDog()` and `setPowerMode()` read the register, change the bits and write it back. They write even when the read failed, which returns 0, and they return true without reading back. Our `configure()` checks every step and reads back, as the datasheet's read-modify-write rule asks (AS5600 datasheet p. 18).

#### FRAM

- **Adafruit FRAM SPI** ([Adafruit\_FRAM\_SPI.cpp](https://github.com/adafruit/Adafruit_FRAM_SPI/blob/master/Adafruit_FRAM_SPI.cpp)) knows our chip by its ID: `{0x04, 0x4803, 256 * 1024UL, true}, // MB85RS2MTA`. It does the same operations as `FramChip`: read the ID, enable writes, read and write.
- **What ours adds.** It clears block protection at start-up, and it refuses a transfer that would run past the end of the chip, where the address counter wraps to 0 (FRAM datasheet p. 8). A wrapper around Adafruit could do both.
- **Upkeep.** Last release 2.6.3, Jun 2026; 36 GitHub stars.
- **Not covered.** The power-safe sample ring built on the chip (`sample_ring.cpp`) is not a chip driver. It was not part of this comparison, and none of the libraries above does its job.

### Limits of this comparison

- Whether these libraries compile with Arduino core 3.3.13 was not checked. A switch would check that first. janelia-arduino TMC2209 has an open report that its hardware UART stopped working with core 3.0 ([issue #70](https://github.com/janelia-arduino/TMC2209/issues/70)).
- None of our four drivers has run on a board. That stays true whichever code is kept; the on-target checks in each package note still apply.

## Part 2: the drivers against their datasheets

Each driver was read line by line against its datasheet: register addresses and bit fields, timing, start-up, the checks on every transfer, and the fault paths. The datasheets are the ones the package notes use: TMC2209 rev 1.09 (the copy Stuart uploaded), AS5600 v1-02, HX711 V2.0 and MB85RS2MTA DS501-00032-6v1-E. Page numbers are the printed ones.

### Summary

| Chip | Matches the datasheet | Gaps |
| --- | --- | --- |
| TMC2209 | Every register address and bit used, the CRC, the reply format, the IFCNT write check, the OTP defaults, the current formula, the reset after the supply comes back | 3: no chip version check at start-up, no 12-bit-time pause before a retry, one bench check reads a register that cannot be read |
| AS5600 | Address, register map, CONF and STATUS bits, read-modify-write with read-back, no OTP burn | 1: the 10 ms power-up time is not enforced yet |
| HX711 | Pulse timing, 25 pulses for channel A at gain 128, the 25th-pulse check, saturation, power-down reset at start | 2 small ones: settling counted in samples, not time; DOUT has no pull-up |
| MB85RS2MTA FRAM | Op-codes, status bits, device ID, address rollover, the power-on and power-off timing (bench checks) | None that changes behaviour |

### TMC2209

What matches:

- Register addresses GCONF 0x00, GSTAT 0x01, IFCNT 0x02, OTP\_READ 0x05, IHOLD\_IRUN 0x10, TCOOLTHRS 0x14, SGTHRS 0x40, CHOPCONF 0x6C, DRV\_STATUS 0x6F (pp. 23-37).
- GCONF bits: I\_scale\_analog bit 0, internal\_Rsense bit 1, en\_SpreadCycle bit 2, pdn\_disable bit 6 ("Set this bit, when using the UART interface!"), mstep\_reg\_select bit 7, multistep\_filt bit 8 (p. 23).
- GSTAT: reset bit 0, drv\_err bit 1, uv\_cp bit 2, cleared by writing 1, and uv\_cp "is not latched" (p. 24).
- IHOLD\_IRUN: IHOLD bits 4..0, IRUN 12..8, IHOLDDELAY 19..16 (p. 28). The OTP codes for IHOLDDELAY, %00 to %11 for 1, 2, 4 and 8 (p. 26), are decoded to those register values.
- CHOPCONF: intpol bit 28, vsense 17, TBL 16..15, HEND 10..7, HSTRT 6..4, TOFF 3..0; diss2vs and diss2g left at 0, so short protection stays on (pp. 33-34). TOFF = 0 ("Driver disable, all bridges off") is refused, as are TOFF = 1 with TBL < 2 and HEND + HSTRT above 16 (pp. 33-34).
- DRV\_STATUS: otpw bit 0, ot 1, s2ga and s2gb 2 and 3, s2vsa and s2vsb 4 and 5 (p. 37).
- Datagrams: sync nibble, node address 0 to 3, bit 7 of the register address set for a write, data highest byte first, CRC-8 with polynomial x^8 + x^2 + x + 1 (pp. 18-20). The reply is accepted only with sync, master address 0xFF, the register asked for and a correct CRC.
- Writes: "Each accepted write datagram becomes acknowledged by the receiver by incrementing an internal cyclic datagram counter" (p. 18). Every write is confirmed through IFCNT, with up to 5 attempts.
- Supply loss: "All registers have been cleared to reset values" when GSTAT.reset is set (p. 24), and cycling VS resets the chip (p. 74). The Stop button cuts VS, so the Clearing state rewrites the whole configuration (design, Clearing a fault).

Gaps:

1. **No chip version check at start-up.** IOIN (0x06) bits 31..24 hold "VERSION: 0x21=first version of the IC" (p. 25). The driver reads it only in bench check 1 (`motor-driver.md`), not each time it starts. The driver already sees a dead link at start-up, because every read must pass its CRC. A version check would also catch a different chip in the socket, such as a TMC2208 module. Of the analogs, janelia-arduino checks the version (`isCommunicating()` returns "`getVersion() == VERSION`", [TMC2209.cpp](https://github.com/janelia-arduino/TMC2209/blob/main/src/TMC2209/TMC2209.cpp)). TMCStepper's `test_connection()`, which Marlin calls at start-up ([tmc\_util.cpp](https://github.com/MarlinFirmware/Marlin/blob/bugfix-2.1.x/Marlin/src/feature/tmc_util.cpp)), checks only that DRV\_STATUS is not 0 or 0xFFFFFFFF ([TMCStepper.cpp](https://github.com/teemuatlut/TMCStepper/blob/master/src/source/TMCStepper.cpp)). The same IOIN read gives the SPREAD pin (bit 8). "A high level on the pin SPREAD inverts" en\_SpreadCycle (p. 23), so the read would also confirm that the chopper mode is the one the setting asked for. **Fix:** read IOIN in `doConfigure()`, refuse any version but 0x21, and report the SPREAD level.
2. **No pause before a retry.** After an error the chip ignores the line: "the transmission needs to be restarted after a failure recovery time of minimum 12 bit times of bus idle time", and a wrong CRC is "treated the same way" (p. 18). The driver retries at once after a bad reply or a wrong echo. That retry is likely ignored, and the next one is accepted after the 5 ms timeout, so one of the 5 attempts is lost. **Fix:** wait 12 bit times (104 µs at 115,200 baud, my arithmetic) before each retry.
3. **A bench check reads a register that cannot be read.** The design's Stop button check says "the driver's run current read back over UART must be the configured one" (`firmware-architecture.md`, Module structure and testing). IHOLD\_IRUN is write-only (W, p. 28). **Fix:** read CS\_ACTUAL, DRV\_STATUS bits 20..16, "Actual current control scaling" (p. 37), while the motor turns. "CS\_ACTUAL takes into account the actual current scaling as defined by IHOLD and IRUN" (p. 43), so with CoolStep off it should equal IRUN in motion.

### AS5600

What matches:

- Address 0x36 (p. 10); CONF at 0x07 and 0x08, STATUS 0x0B, RAW ANGLE 0x0C and 0x0D, AGC 0x1A, BURN 0xFF (p. 18).
- STATUS bits MD (bit 5), ML (bit 4), MH (bit 3) (p. 18), read as missing, too weak and too strong (p. 20).
- CONF: WD bit 13, FTH 12..10, SF 9..8, PM 1..0 (p. 19). Changed by read-modify-write, as the datasheet asks: "read out the register, modify only the desired bits" (p. 18, note 1). Every write is read back.
- BURN is never written: an assertion guards it.
- The chip has no ID register (p. 18), so a chip that acknowledges at 0x36 and sees the magnet is the only presence check possible.

Gaps:

1. **The 10 ms power-up time is not enforced yet.** "Power-up time ... 10 ms" (p. 7). The real drivers are not wired into the sketch yet (`target_bringup.h` holds stand-ins), so nothing waits. **Fix, for the FreeRTOS tasks step:** start the Encoder task at least 10 ms after the 3.3 V supply is up.
2. Known and already a bench check: the one 3-byte read from STATUS into RAW ANGLE relies on the pointer rules of p. 13 (`sensors.md`, bench check 2).

### HX711

What matches:

- T1 to T4: 1 µs high and 1 µs low, against 0.2 µs minimum and 50 µs maximum high time (p. 5). The high phase runs with interrupts off, so an interrupt cannot stretch it past the 60 µs that powers the chip down (p. 5).
- 24 data bits, most significant first, then a 25th pulse, which selects channel A at gain 128 (p. 4, Table 3).
- "The 25th pulse at PD\_SCK input will pull DOUT pin back to high" (p. 4): checked after every read.
- Saturation at 800000h and 7FFFFFh (p. 4): reported as a bad sample.
- Start-up: PD\_SCK high for 1 ms, then low, which resets the chip (p. 5). RATE high selects 80 samples/s (p. 2).

Gaps:

1. **Settling is counted in samples, not time.** The datasheet gives 50 ms at 80 samples/s, "from power up, reset, input channel change and gain change" (p. 3, Table 2). The driver drops 4 samples, which takes 50 ms only if the first sample comes 12.5 ms after the reset. The datasheet does not say when the first one comes. **Fix:** drop every sample that arrives less than 50 ms after `restart()`.
2. **DOUT has no pull-up on the board.** The board drawings put a pull-up only on RATE (R4; frame 7), and the firmware sets DOUT as a plain input (`target_hx711.cpp`). If the HX711 lost its supply, nothing would hold DOUT at a defined level, and the driver could read noise as samples. The 25th-pulse and saturation checks catch only part of that. The datasheet says nothing about the DOUT output stage, so whether a pull-up is safe in normal reads needs a check. **Fix, at the next board revision:** consider a pull-up on HX\_DOUT, so that a dead chip reads "not ready". On this board it is a low-weight point: the HX711 sits on the board itself, so a lost supply would also take out the rest of the 3.3 V logic it shares.
3. Known limits, already in `sensors.md`: an extra clock edge is not caught, and a missed edge is caught half the time.

### MB85RS2MTA FRAM

What matches:

- Op-codes WREN 06h, WRDI 04h, RDSR 05h, WRSR 01h, READ 03h, WRITE 02h, RDID 9Fh (p. 5).
- Status bits WPEN 7, BP1 3, BP0 2, WEL 1 (p. 5). Block protection is cleared at start-up and checked again.
- Device ID: manufacturer 04h, continuation 7Fh, density 01000b = 2 Mbit (p. 9). The size comes from the density field.
- "When it reaches the most significant address, it rolls over to the starting address" (p. 8): transfers past the end are refused.
- Writes take effect at once, and the sample ring reads every append back (`sample-log.md`).
- Power-on and power-off timing, tpu, tpd and tf (p. 17), are bench checks in `sample-log.md`.

No gap changes behaviour. Two small points: the driver does not check the second product ID byte (03h, p. 9), and it does not read WEL back after WREN (p. 5). The size check and the ring's read-back already catch what either would.

## Part 3: how the drivers are checked, against best practice

| Practice | Source | Here |
| --- | --- | --- |
| Every register fact cited to the datasheet page | The datasheet is the specification. The code comments and package notes cite pages | Done |
| Tests of each driver against a simulated chip, covering every failure | Zephyr: "Write individual tests for each driver ... covering all failure modes, error conditions, etc." ([Zephyr bus emulators](https://docs.zephyrproject.org/latest/hardware/emulator/bus_emulators.html)). Memfault: mocks "are especially useful when testing failure paths that would likely never happen" ([Interrupt, unit test mocking](https://interrupt.memfault.com/blog/unit-test-mocking)) | Done: host tests with simulated chips force each fault (`host/tests/devices/`) |
| Measured test coverage | Zephyr: "Ensure 100% test coverage for drivers" (same page) | **Gap.** `check.sh` does not measure coverage, so untested branches are unknown. **Fix:** a coverage report (gcov) for `devices/` in `check.sh`, reported, not a gate, as with the assertion count. Done: see Part 4 |
| Static analysis and warnings as errors | Part of the firmware's coding rules (`firmware/README.md`, Coding rules) | Done: clang-tidy and warnings as errors in `check.sh` |
| Tests on the real chip, with a logic analyzer as the reference | Beningo: hardware-in-the-loop testing "runs the test case code on the target microcontroller rather than using a mocked software layer", and a logic analyzer "is very useful for verifying the HAL" ([Beningo](https://www.beningo.com/hardware-in-loop-testing/)). Memfault draws the same line: unit tests for everything "Except for the firmware code that directly pokes in register values into hardware" | Planned: bench checks in each package note. The `target_*` files are not covered by the host tests and rely on them |
| Review by someone else | Reviews and inspections are among the verification techniques of IEC 61508-3 (lecture summary, [Edinburgh SCSD 2024](https://opencourse.inf.ed.ac.uk/sites/default/files/https/opencourse.inf.ed.ac.uk/scsd/2024/iec-61508-techniques.pdf)) | This note is a second read, made by the same kind of AI model that wrote the code. It is not an independent human review. The bench checks are the strongest independent check |

IEC 61508-3 itself is sold, not published, and was not read. Its tables of recommended techniques by safety level are therefore not quoted here.

## Part 4: what was done about the gaps

Stuart agreed to all six fixes on 28 Nov 2026 ("Agree with best practice").

| Gap | Done |
| --- | --- |
| TMC2209: no chip version check at start-up | PR #84. `configure()` reads IOIN first and refuses with `IoError`, before any write, unless VERSION is 0x21. A high SPREAD pin is allowed for, so the chopper mode written is the one set |
| TMC2209: no pause before a retry | PR #84. The driver idles the line for 12 bit times, 105 µs rounded up, before every datagram and not only before a retry, because the driver cannot always tell that the chip saw an error |
| Bench check reads write-only IHOLD\_IRUN | Integration thread: the Stop button bench check in `firmware-architecture.md` reads CS\_ACTUAL while the motor turns |
| AS5600: 10 ms power-up not enforced | Integration thread: queued for the FreeRTOS tasks step that connects the real drivers |
| HX711: settling counted in samples | PR #82. Samples are discarded for 50 ms after `restart()`, counted by time (`esp_timer_get_time()` on the robot) |
| HX711: no DOUT pull-up | Left for the next board revision, as Part 2 says |
| No measured coverage | `check.sh` step 5 prints each driver's line and branch coverage from gcov. The figures are a report and never fail the check |

Each new test was checked by breaking the code it guards: with the idle, the version check, the SPREAD inversion or the 50 ms limit removed, at least one new test fails.

Coverage of the device drivers on 28 Nov 2026, after PRs #82 and #84, from `check.sh`:

| File | Lines | Branches |
| --- | --- | --- |
| `as5600.cpp` | 96.5% of 58 | 85.7% of 42 |
| `fram.cpp` | 95.2% of 62 | 71.4% of 42 |
| `hx711.cpp` | 100.0% of 26 | 95.8% of 24 |
| `sample_ring.cpp` | 95.1% of 487 | 80.5% of 384 |
| `tmc2209.cpp` | 95.1% of 266 | 80.7% of 186 |
| All | 95.3% of 899 | 80.8% of 678 |

The coverage build turns C++ exceptions off for the driver files only, so the branches counted are the code's own and not the compiler's exception paths. Headers are left out: their inline code is compiled into the test files, which are not instrumented. The branches no test reaches are listed by `gcov -b` in `host/build-cov`; tests for them are not written yet.
