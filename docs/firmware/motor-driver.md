# Motor driver: TMC2209 driver module and step pulse generation

This note belongs to the Motor driver work package (`firmware/README.md`, "Working in parallel"). It records what the package decided, the source of each decision, what the FreeRTOS tasks must do with the driver, and the checks to run on the first board. The design is `../firmware-architecture.md`. One finding below needs a change to it; it is marked **Design change** and was sent to the Integration thread.

**None of this code has run on a board.** The driver logic is tested on the host against a simulated TMC2209, and its Arduino code compiles with `firmware/tools/build.sh`.

## Sources

| Short name | Document |
| --- | --- |
| DS | Trinamic (Analog Devices), TMC2209 datasheet rev 1.09, 2023-02-16 ([PDF](https://www.analog.com/media/en/technical-documentation/data-sheets/TMC2209_datasheet_rev1.09.pdf); the copy Stuart uploaded on 27 Nov). Pages are the printed page numbers |
| BTT wiki | BIGTREETECH TMC2209 page ([global.bttwiki.com](https://global.bttwiki.com/TMC2209.html)) |
| Klipper | Klipper's TMC code: [tmc\_uart.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/tmc_uart.py), [tmc.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/tmc.py), [tmc2208.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/tmc2208.py), [tmc2130.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/tmc2130.py), and its guide [TMC drivers](https://www.klipper3d.org/TMC_Drivers.html). The design follows Klipper for this driver |
| TMCStepper | The most used Arduino TMC library ([TMCStepper.h](https://github.com/teemuatlut/TMCStepper/blob/master/src/TMCStepper.h), [TMC2208Stepper.cpp](https://github.com/teemuatlut/TMCStepper/blob/master/src/source/TMC2208Stepper.cpp)) |
| Marlin | Marlin firmware, TMC set-up ([trinamic.cpp](https://github.com/MarlinFirmware/Marlin/blob/bugfix-2.1.x/Marlin/src/module/stepper/trinamic.cpp)) |
| RRF | RepRapFirmware, driver supply monitor ([Platform.cpp](https://github.com/Duet3D/RepRapFirmware/blob/3.5-dev/src/Platform/Platform.cpp)) |
| FAS | FastAccelStepper 2.0.1, the version `sketch.yaml` pins: `src/FastAccelStepper.h`, `src/pd_esp32/pd_config_idf5.h`, `src/fas_ramp/RampGenerator.cpp` ([GitHub](https://github.com/gin66/FastAccelStepper)) |
| ESP32-S3 DS | Espressif, ESP32-S3 Series Datasheet v2.2 ([PDF](https://www.espressif.com/sites/default/files/documentation/esp32-s3_datasheet_en.pdf)) |
| ESP-IDF PCNT | ESP-IDF v5.5 pulse counter guide ([pcnt.html](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/api-reference/peripherals/pcnt.html)) and driver ([pulse\_cnt.c](https://github.com/espressif/esp-idf/blob/release/v5.5/components/esp_driver_pcnt/src/pulse_cnt.c)) |
| Board drawings | Controller circuit board drawings v6, 28 Nov 2026 ([drawings](https://claude.ai/artifact/3LPdN7GAFh5cxTuj32mKk3), source `/mnt/project-files/pcb/drawings/gen.py`). Parked: where they differ, circuit v2 in [breadboard-wiring.md](../breadboard-wiring.md) is the circuit ([versions.md](../design-process/versions.md), "Circuit versions") |

## Files

- `firmware/libraries/SafecrackerDevices/src/safecracker/devices/tmc2209.h` and `.cpp`: the driver logic, plain C++. Class `Tmc2209` implements `StepperDriver` from `hal.h`. It reaches the chip through `Tmc2209Port` and the pulses through `StepGenerator`.
- `firmware/safecracker/target_tmc2209.h` and `.cpp`: the robot's side. `Tmc2209Uart` (UART, enable line, A0, A2), `FasStepGenerator` (FastAccelStepper and the pulse counter), and `MotorDriver`, which builds the three together.
- `firmware/host/tests/devices/tmc2209_test.cpp` with the simulated chip `tmc2209_sim.h`: 28 tests, suites `Tmc2209*`.
- `firmware/safecracker/board_nano_carrier.h`: the block "Motor driver work package" (pins D0 to D3 and A2, sense resistor).
- `firmware/safecracker/sketch.yaml`: `FastAccelStepper (2.0.1)`.

## UART register access

| Decision | Reason and source |
| --- | --- |
| Datagrams: sync byte 0x05, node address 3, register with bit 7 set for a write, 32-bit data high byte first, CRC8-ATM | DS pp. 18-20. The CRC routine follows the datasheet's C example. The tests check the bytes against values from Klipper's own CRC routine (`_calc_crc8`) |
| A reply counts only if sync, master address 0xFF, register and CRC all match | Klipper's `_decode_read` accepts a reply only if it equals the datagram it would build from the value |
| Every datagram's echo is read back and compared | On the board TX reaches the line through R5 (1 kΩ) and RX sits on the line (board drawings; DS Figure 4.1, p. 20), so every byte sent is also received. "Take into account, that all transmitted data also is received by the RXD input" (DS p. 21). A missing or different echo means a broken line: `Status::IoError` |
| Every write confirmed through IFCNT, up to 5 tries | "Each accepted write datagram becomes acknowledged by the receiver by incrementing an internal cyclic datagram counter (8 bit)" (DS p. 18). Klipper's `set_register` writes, reads IFCNT and accepts a count one higher, up to 5 times. The count read last is kept, so IFCNT going back to 0 after a driver reset costs one retry |
| Every read tried up to 5 times | Klipper's `_do_get_register` |
| 5 ms per reply | TMCStepper's reply timeout, `abort_window = 5` (ms). A read takes about 1.1 ms at 115,200 baud: 12 bytes × 10 bits, plus the chip's default reply delay of 8 bit times (DS p. 19; my arithmetic) |
| Every datagram starts after 12 bit times of idle line, through `Tmc2209Port::waitIdle()` (105 µs at 115,200 baud) | After an error "the transmission needs to be restarted after a failure recovery time of minimum 12 bit times of bus idle time", and a wrong CRC is "treated the same way" (DS p. 18). The driver cannot tell when the chip rejected a write until it reads IFCNT, so it waits before every datagram. Added 28 Nov |
| `Status::Timeout` only when the chip never answered; `IoError` for a wrong CRC, a short reply, a broken echo or a write that IFCNT never confirmed | The brief asks for a timeout as `Timeout`. A silent driver is what a pressed Stop button or an unpowered 12 V supply looks like (design, "Hardware Stop button") |
| Hardware UART1 at 115,200 baud on D0 (RX) and D1 (TX) | Marlin uses 115,200 baud on hardware serial ports (`TMC_BAUD_RATE`). The datasheet allows 9,000 baud to f_CLK/16 (DS p. 18). UART1, not UART0: the Arduino core's ESP-IDF build sends its console to UART0 (`CONFIG_ESP_CONSOLE_UART_NUM=0` and log level 1, errors, in `tools/esp32s3-libs/3.3.13/sdkconfig`). Once D0 and D1 belong to UART1, console text cannot reach the driver's line |

## Configuration

`configure()` checks every value first, then reads IOIN, OTP_READ and GSTAT, clears GSTAT, and writes five registers, each confirmed through IFCNT. 14 UART accesses in all, about 17 ms (my arithmetic: the 13 accesses before 28 Nov took about 14 ms by the times above; the IOIN read adds about 1.1 ms, and the idle before each datagram 14 × 105 µs).

| Register | Value | Reason and source |
| --- | --- | --- |
| GSTAT | 1 written to each of reset and drv_err that is set | "Re-Write with '1' bit to clear respective flags"; uv_cp "is not latched" (DS p. 24). Klipper clears the set flags when it enables a driver (`tmc.py`, `start_checks`). Cleared before the other writes, so a driver reset during the writes stays visible to `readStatus()` (my reasoning) |
| GCONF | pdn_disable = 1, multistep_filt = 1, en_SpreadCycle from the `chopper` setting, all other bits 0 | pdn_disable: "Set this bit, when using the UART interface!" (DS p. 23). I_scale_analog = 0 takes the current reference from 5VOUT instead of VREF, so the module's trimmer no longer sets the current (DS p. 23); the board drawings ask for exactly this, and Klipper leaves the bit at 0. internal_Rsense = 0: the module has external 110 mΩ resistors (BTT wiki). mstep_reg_select = 0 keeps the microsteps on the MS1 and MS2 pins, 16, so a driver reset cannot change the step size (design, Faults). multistep_filt keeps its reset value 1 (DS p. 23), as Klipper does |
| IHOLD\_IRUN | IRUN and IHOLD from the current settings; IHOLDDELAY = the chip's own value | The register is write-only (DS p. 28), so IHOLDDELAY must be written too. Its power-up value comes from OTP and is decoded from OTP_READ (DS p. 26) |
| CHOPCONF | TOFF, TBL, HSTRT, HEND from the settings or the chip's defaults; vsense from the current; intpol = 1; MRES 0 | Field layout DS pp. 33-34. intpol keeps its reset value 1 (DS p. 32, reset default 0x10000053). MRES is not used while mstep_reg_select = 0 (DS p. 33) |
| TCOOLTHRS, SGTHRS | 0, 0 | Keeps StallGuard's output off DIAG: it is enabled only while "TCOOLTHRS ≥ TSTEP > TPWMTHRS" (DS p. 29). Both are already 0 after a reset ("All registers become reset to 0 upon power up, unless otherwise noted", DS p. 22); writing them undoes the DIAG test below |
| IOIN (read only) | Read first; any version but 0x21 gets `IoError` before any write | "VERSION: 0x21=first version of the IC" (DS p. 25). Another chip in the socket, such as a TMC2208 module, would otherwise take this chip's settings. janelia-arduino's TMC2209 library checks the same field (`isCommunicating()`). Added 28 Nov (`driver-review.md`, Part 2) |
| GCONF, with the SPREAD pin high | en\_SpreadCycle written inverted; `spreadPinHigh()` reports the pin (IOIN bit 8) | "A high level on the pin SPREAD inverts this flag" (DS p. 23), so the chopper is still the one the `chopper` setting asks for. Added 28 Nov |

Values and ranges:

- **Settings are register field values**, as in AN001 and Klipper's `driver_TOFF` and friends: `sc_toff` 1 to 15, `sc_tbl` 0 to 3, `sc_hstrt` 0 to 7 (meaning 1 to 8), `sc_hend` 0 to 15 (meaning −3 to 12) (DS pp. 33-34). -1 keeps the chip's own value. Anything else gives `Status::Invalid` before any write.
- **TOFF = 0 is refused.** It means "Driver disable, all bridges off" (DS p. 34), so a robot with that setting would never turn the motor.
- **Two rules between fields** (DS pp. 33-34): TOFF = 1 only with TBL ≥ 2, and effective HEND + HSTRT ≤ 16, where the effective values are HEND − 3 and HSTRT + 1. Checked after the -1 values are filled in.
- **"The chip's own value" comes from OTP_READ** (DS pp. 26-27). With otp_en_SpreadCycle clear (the factory state) the chip starts with "HEND=0; HSTART=5; TOFF=3"; with it set, OTP bits 1.0 to 2.0 are CHOPCONF bits 0 to 8. TBL is %10 when otp0.7 is 0. These are also Klipper's defaults (`tmc2208.py`: toff 3, hstrt 5, hend 0, tbl 2). The datasheet disagrees with itself here: the register table gives CHOPCONF's reset value as 0x10000053, which has TBL = %00 (DS p. 32). On-target check 2 settles it.
- **Current.** RMS current = (CS + 1)/32 × V_FS / (R_SENSE + 20 mΩ) / √2 (DS p. 53), with V_FS = 325 mV at vsense = 0 and 180 mV at vsense = 1 (DS p. 78) and R_SENSE = 110 mΩ ("Our 2209 drivers utilise 110 mΩ RSENSE resistors", BTT wiki). The firmware picks vsense as Klipper does (`TMCCurrentHelper._calc_current`): the 180 mV range unless its top setting falls short and the 325 mV range comes closer. Examples: 800 mA gives vsense 1, IRUN 25; 1,500 mA gives vsense 0, IRUN 26. The largest current is about 1.79 A; a setting above it gives `Invalid`. A hold current above the run current is lowered to the run current, as Klipper does. Integer arithmetic only.

## Driver status

`readStatus()` reads DRV_STATUS, then GSTAT, as Klipper's periodic check does. The flags map one to one onto `DriverStatus` (DS pp. 24, 37). A silent driver gives `Timeout`, so `Machine::silentDriverFault()` can name the Stop button.

## Stop button

`stopButtonPressed()` follows the design's "How the firmware sees the button".

| Decision | Reason and source |
| --- | --- |
| No supply below 9.5 V, supply again from 10.0 V; in between the last state holds | RRF: "minimum voltage at which we initialise the drivers" 10.0 V, "voltages below this flag the drivers as unusable" 9.5 V (Platform.cpp, lines 141-142). The gap between them is the hysteresis |
| No supply until the first reading of 10.0 V or more | RRF starts with `driversPowered = false` (Platform.cpp, line 793) |
| A failed reading counts as no supply | The Arduino core's `analogReadMilliVolts()` returns 0 on a failed read, which already reads as no supply. Treating a failure as "pressed" stops the robot rather than letting it move blind (my reasoning) |
| While the firmware drives EN low, EN read back high on D8 also means pressed | Design, "Hardware Stop button" |
| Supply = A0 millivolts × 11 | R9 100 kΩ over R10 10 kΩ (board drawings) |

**Analog input range.** A0 uses attenuation ATTEN2, 0 to 1,600 mV, total error ±10 mV after calibration (ESP32-S3 DS, Table 5-6, p. 66). The Arduino core names it `ADC_6db`. The firmware sets it for all analog pins with `analogSetAttenuation()` and takes one reading at initialization. Arduino core 3.3.13 changes a single pin's attenuation only after that pin's first read, and `analogReadMilliVolts()` converts with the attenuation set for all pins ([esp32-hal-adc.c](https://github.com/espressif/arduino-esp32/blob/3.3.13/cores/esp32/esp32-hal-adc.c), `__analogChannelConfig` and `__analogReadMilliVolts`). With `analogSetPinAttenuation()` before the first read, as first written, the pin would have stayed at ATTEN3. The motor supply is the firmware's only analog input.

| Supply | At A0 |
| --- | --- |
| 9.5 V, the "pressed" level | 864 mV |
| 10.0 V, the "released" level | 909 mV |
| 12.0 V, the supply | 1,091 mV |
| 17.6 V, top of the range | 1,600 mV |

The ±10 mV error is ±0.11 V of supply, a fifth of the 0.5 V gap between the levels (my arithmetic). ATTEN3 (0 to 2,900 mV) would read up to the TMC2209's 29 V but with ±50 mV, ±0.55 V of supply, wider than the gap. ATTEN1 (0 to 1,100 mV) ends at 12.1 V, too close to the supply. A supply above 17.6 V reads as full scale, which is still "supply present". The table's readings are with "an external 100 nF capacitor connected to the ADC" (ESP32-S3 DS p. 66), which the board has (C9).

## Step pulses

| Decision | Reason and source |
| --- | --- |
| FastAccelStepper 2.0.1, `stepperConnectToPin(step, DRIVER_RMT)`, `driverType()` checked, `engine.init(1)` | Design, "Step pulse generation" and "Tasks". 2.0.1 is the newest release (Arduino CLI library index, 28 Nov 2026), and `sketch.yaml` already noted that it compiles with core 3.3.13. If the check fails, `ready()` is false and `enable()` returns `IoError` |
| Pins are given to FastAccelStepper as GPIO numbers | The Nano ESP32 build remaps Arduino pin numbers (`-DBOARD_HAS_PIN_REMAP`, boards.txt); FastAccelStepper drives the pins through ESP-IDF, so `digitalPinToGPIONumber()` converts them first |
| **Design change:** the pulse counter is an ESP-IDF PCNT unit set up by the firmware, not FastAccelStepper's `attachToPulseCounter()` | FAS 2.0.1 removes that function on ESP-IDF 5.5 and later: `#if (ESP_IDF_VERSION_MINOR >= 5) && defined(SUPPORT_ESP32_PULSE_COUNTER)` / `#undef SUPPORT_ESP32_PULSE_COUNTER` (pd_config_idf5.h). Arduino core 3.3.13 is built on ESP-IDF 5.5.6 (`esp_idf_version.h`), and the first robot build failed on the missing function. The PCNT unit counts rising edges of the step pin, up while DIR is high and down while it is low, as FastAccelStepper's counter does |
| The PCNT channel is created after the pins are outputs | On ESP-IDF 5.5, `pcnt_new_channel()` turns on the pull-up, selects the GPIO function, enables the input and connects the input signal; it does not change the output routing (pulse\_cnt.c, lines 827-863). FAS's own code worked around older versions that called `gpio_config()` and dropped the output: "that drop of output routing stops the pulse driver" (`FastAccelStepper_idf5_esp32_pcnt.cpp`) |
| 32-bit count with `accum_count` and watch points at both limits | "The internal hardware counter will be cleared to zero automatically when it reaches high or low limit. If you want to compensate for that count loss ... Enable `accum_count` ... Add the high/low limit as the Watch Points" (ESP-IDF PCNT). `pcnt_unit_get_count()` "is allowed to run within ISR context" (pulse\_cnt.h), so the Encoder and Procedure tasks can both read it |
| A new speed or acceleration applies to a move under way | FAS: "The new value will be used only after call of these functions: move(), moveTo(), runForward(), runBackward(), applySpeedAcceleration(), moveByAcceleration()" and "Note: no update on stopMove()" (FastAccelStepper.h). So `setSpeedInMilliHz()` and `setAcceleration()` call `applySpeedAcceleration()` when a move is running and not stopping. That function only applies the new parameters; it does not touch the target (`RampGenerator::applySpeedAcceleration`). The host tests cannot run FastAccelStepper, so on-target check 9 covers it |
| `forceStop()` calls `forceStopAndNewPosition(0)` | "No further step will be issued" (FastAccelStepper.h); the design asks for it over `forceStop()`. The library's position is not used anywhere |
| The enable line is driven with `gpio_set_level()` | Design, "Fault reaction", step 2. `begin()` sets it high straight after `pinMode()`, as `target_bringup.h` does |

## DIAG on A2

**Decision: the firmware does not use DIAG as a fault input.** It reads A2 only in on-target check 10.

- DIAG goes high for a stall, a power-on reset, charge-pump undervoltage or a latched driver error (DS Figure 15.1, p. 69). It does not say which, so the firmware would read DRV_STATUS and GSTAT anyway.
- The chip already acts on its own errors: on a short "the driver becomes disabled", and on overtemperature "drivers become disabled" (DS p. 37). The motor stops without the firmware, and the following error check sees the stall within 1 ms during a move (design, Faults).
- Klipper, the design's model, polls DRV_STATUS and GSTAT every second (`tmc.py`, `_do_periodic_check`) and uses DIAG only as the virtual endstop for sensorless homing (Klipper TMC drivers guide, "Sensorless Homing").
- StallGuard stays off, as Stuart decided on 28 Nov (dial speeds document, Open items).

The on-target check that the circuit board thread asked for: `setStallOutputTest(true)` writes SGTHRS = 255 and TCOOLTHRS = 0xFFFFF. "A stall is signaled with SG_RESULT ≤ SGTHRS*2", and SG_RESULT is at most 510 because "Bits 9 and 0 will always show 0" (DS p. 29), so every full step in StealthChop reports a stall. Klipper's guide calls SGTHRS 255 the "most sensitive value". `configure()` turns it off.

## What the tasks must do

1. **Setup.** Make one `target::MotorDriver` and call `begin()` before the tasks start. `begin()` false means no RMT driver or no pulse counter; `enable()` then returns `IoError`. Report it at start-up as its own event if you can, because `Machine::enableDriver()` would show it as `driver_comm`.
2. **Procedure task only:** `configure()`, `readStatus()`, `readRegister()`, `writeRegister()`, `setStallOutputTest()` and `stopButtonPressed()`. They use the UART or the ADC and are not safe from two tasks at once. Times: `readStatus()` about 2.2 ms, `configure()` about 14 ms, `stopButtonPressed()` one ADC read. A silent driver blocks each register access for 5 × 5 ms = 25 ms before `Timeout`.
3. **Encoder task:** `pulsePosition()` every 1 ms. It reads the PCNT unit and is safe from any task.
4. **Any task:** `faultReaction()`. `forceStopAndNewPosition()` "can be called from an interrupt" (FastAccelStepper.h), and `gpio_set_level()` writes one register.
5. **`Status::Invalid` from `configure()`** means a setting outside the chip's range (listed above), not a silent driver. `Machine::enableDriver()` and `rewriteDriver()` now report every failure as `stop_button` or `driver_comm`. Suggested: report `Invalid` as a settings problem at Start, or range-check the five driver settings when they are written.
6. **Robot settings.** `run_cur_ma` above the motor's rated 1,680 mA is refused (the driver's own limit is about 1,790 mA; `runCurrentLimitMa` in `machine.h` takes the lower). `sc_toff` 0 is refused. The SpreadCycle settings are register field values.

## On-target checks

Run in this order on the first board. Each says what passes.

Where a check reads a register, send the host command `{"t":"cmd","id":1,"op":"driver_reg","reg":6}` with the register's address; the robot answers with the event `driver_reg` and the 32 bits (`firmware/README.md`, "Host protocol"). The command reads only, and only the 15 registers the datasheet marks R or RW (section 5, "Register Map"). The sources weighed for it:

| Source | What it does | What was taken |
| --- | --- | --- |
| Klipper, [`DUMP_TMC`](https://www.klipper3d.org/G-Codes.html#dump_tmc) | "will read all TMC driver registers and report their values. If a REGISTER is provided, only the specified register will be dumped." It queries only its `ReadRegisters` list ([tmc2208.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/tmc2208.py), [tmc2209.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/tmc2209.py)) | One register per command, and the same list of 15, which matches the datasheet's R and RW marks |
| RepRapFirmware, [`M569.2`](https://docs.duet3d.com/User_manual/Reference/Gcodes#m5692-read-or-write-stepper-driver-register) | Reads a register by number, 0 to 127, and writes one when a value is given. "WARNING! Use of M569.2 to write stepper driver registers may result in damage to the stepper drivers, for example from excessive motor current or insufficient blanking time." | The register is named by its address. No write: the settings write the registers within their limits, and `configure()` writes every register again before each enable |
| Marlin, [`M122`](https://marlinfw.org/docs/gcode/M122.html) | Reports the drivers' state; one option gives "raw register data. Refer to the datasheet to decipher the report" | The value is sent raw, 32 bits, and the laptop decodes the fields |

None of the three pages names a state that refuses the command, and this one is accepted in every state. One read takes about 1.1 ms on the Procedure task (my arithmetic: `readStatus()` is two reads and about 2.2 ms), half of the driver status poll that already runs once a second while the driver is enabled. A driver that does not answer holds that task for 5 tries of 5 ms, as the status poll does.

Check 2 needs the registers as they are after power-up. `configure()` runs first at the first Start and in Clearing, so read OTP_READ and CHOPCONF before either. Check 10 has no host command yet: it needs `setStallOutputTest()` and a reading of pin A2.

1. **The chip answers.** With 12 V on, `readRegister(0x06)` (IOIN): bits 31 to 24 read 0x21, "first version of the IC" (DS p. 25). Then 1,000 reads of GSTAT while Wi-Fi is connected: none fails. A failure points to the echo or to stray bytes on the line.
2. **The datasheet's TBL disagreement.** Straight after power-up, before `configure()`, read OTP_READ and CHOPCONF. Pass: CHOPCONF's TOFF, TBL, HSTRT and HEND equal `defaultsFromOtp()` of OTP_READ. If TBL differs, the register table (0x10000053) is right and `defaultsFromOtp()` must follow the chip.
3. **Configuration.** After `configure()`, read GCONF and CHOPCONF back: they equal the values written. IFCNT went up by one for each write.
4. **Run current from UART, not the trimmer.** Turn the module's trimmer to either end, then run a jog. DRV_STATUS CS_ACTUAL equals IRUN while the motor turns (DS p. 37), whatever the trimmer.
5. **Stop button in Idle.** Press: `stop_button` on the next pass, `supplyMv()` below 9,500 within about 30 ms (design). Release: `supplyMv()` 10,000 or more, `readStatus()` shows `reset` (the supply loss reset the chip), Clear passes and the reset flag is gone.
6. **Stop button while enabled.** In Manual with the driver enabled, press: the fault appears at once, from D8, before the supply has fallen.
7. **Supply reading.** Log `supplyMv()` with the 12 V supply on. It should be about 11,500 to 12,000. A value off by more than 300 mV points to the divider or the ADC set-up, not to the supply (my arithmetic: ±10 mV ADC error and 1% resistors give about ±0.35 V).
8. **Pulse counter.** `move(3200)`, then `move(-3200)`: `pulsePosition()` changes by exactly +3,200 and −3,200 and ends where it started. Then run more than 32,768 steps one way (about 10.3 dial turns): the count passes 32,767 without a jump.
9. **Speed change during a move.** `move(32000)` at 32,000 mHz (32 steps/s), then `setSpeedInMilliHz(3200000)` mid-move: the dial speeds up without stopping, and the move ends exactly 32,000 steps from its start.
10. **DIAG wire.** Chopper StealthChop (`chopper` 0), `setStallOutputTest(true)` (host command `diag_test`), slow jog: A2 reads high (host command `diag`, `seen` true). After `configure()`, A2 stays low in a normal jog. If A2 never goes high, the V1.3 module's DIAG hole is not the one the board uses (board drawings, note on R11).
11. **Fault reaction.** Call `faultReaction()` during a jog at 1 rev/s: the pulse counter stops changing within 1 ms, and D8 reads high.

## Values that are judgment, not sourced

- GSTAT is cleared before the other writes (reasoning above).
- A failed ADC reading counts as "pressed" (reasoning above).
- The reply wait of 5 ms is TMCStepper's; it fits 115,200 baud with a margin of about 4× (my arithmetic), but no source ties it to this baud rate.
