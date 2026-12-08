# Sensor drivers: AS5600 dial angle sensor and HX711 load cell amplifier

This note belongs to the Sensors work package (`firmware/README.md`, "Working in parallel"). It records what the package decided, the source of each decision, what the FreeRTOS tasks must do with the drivers, and the checks to run on the first board. The design is `../firmware-architecture.md`; this note adds detail and changes nothing in it.

**None of this code has run on a board.** The drivers are tested on the host against simulated chips, and their Arduino code compiles with `firmware/tools/build.sh`.

## Sources

| Short name | Document |
| --- | --- |
| AS5600 datasheet | ams, AS5600 datasheet v1-02, 2015-11-13 ([PDF](https://pcbparts.dev/mcp/datasheet/C79815), the copy linked from the JLCPCB part C79815). The design links the same document on [infineon.com](https://www.infineon.com/assets/row/public/documents/24/49/infineon-as5600-datasheet-en.pdf) |
| Wire.cpp | Espressif Arduino core 3.3.13, the version `sketch.yaml` pins: `libraries/Wire/src/Wire.cpp` ([GitHub](https://github.com/espressif/arduino-esp32/blob/3.3.13/libraries/Wire/src/Wire.cpp)) |
| Tillaart AS5600 | Rob Tillaart's Arduino AS5600 library, the most used AS5600 driver for Arduino ([AS5600.cpp](https://github.com/RobTillaart/AS5600/blob/master/AS5600.cpp)) |
| HX711 datasheet | Avia Semiconductor, HX711 datasheet V2.0 ([PDF](https://pcbparts.dev/mcp/datasheet/C43656), the copy linked from the JLCPCB part C43656 that the board uses). The design links a SparkFun copy of the same chip's datasheet ([PDF](https://cdn.sparkfun.com/datasheets/Sensors/ForceFlex/hx711_english.pdf)). The PDF prints µs as "s" in its timing tables; the units below are µs |
| Klipper HX71x | Klipper's HX711 and HX717 driver, the design's model for this one ([sensor\_hx71x.c](https://github.com/Klipper3d/klipper/blob/master/src/sensor_hx71x.c)) |
| Board drawings | Controller circuit board drawings v6, 28 Nov 2026 ([drawings](https://claude.ai/artifact/3LPdN7GAFh5cxTuj32mKk3), source `/mnt/project-files/pcb/drawings/gen.py`) |

## AS5600 dial angle sensor

Files: `firmware/libraries/SafecrackerDevices/src/safecracker/devices/as5600.h` and `.cpp`, `firmware/safecracker/target_as5600.h` and `.cpp`, tests in `firmware/host/tests/devices/as5600_test.cpp` with the simulated chip `sim_as5600.h`.

### Decisions

| Decision | Reason and source |
| --- | --- |
| One 3-byte read from register 0x0B returns STATUS and RAW ANGLE together | The Faults table of the design checks the STATUS register in the Encoder task, which reads every 1 ms. STATUS (0x0B) sits directly before RAW ANGLE (0x0C, 0x0D) in the register map (AS5600 datasheet p. 18), and "the address pointer is incremented after each byte. Sequential reads over the whole address range are possible" (p. 13). One extra byte costs 9 clock periods, 22.5 µs at 400 kHz; a separate STATUS read would cost 4 bytes, 90 µs (my arithmetic). The read then takes about 141 µs instead of the design's 118 µs, 14% of core 1 instead of 12% |
| RAW ANGLE, not ANGLE | RAW ANGLE is "the unscaled and unmodified angle"; ANGLE is scaled to the start and stop positions (p. 19). The firmware does its own unwrapping and zero (Core, `sampler.cpp`) |
| `configure()` reads, changes and writes back CONF, then reads it again | "To change a configuration, read out the register, modify only the desired bits and write the new configuration. Blank fields may contain factory settings" (p. 18, note 1). The second read checks that the write took, as the design checks driver register writes through IFCNT (design, Faults) |
| `configure()` always sets power mode NOM and the watchdog off | The low power modes poll the magnet every 5, 20 or 100 ms (p. 5), and the watchdog switches the chip to the slowest of them after the angle stays within 4 counts for one minute (p. 31). The design reads every 1 ms and needs the 150 µs sampling period of normal mode (p. 7). An unprogrammed chip already has both off ("Not programmed bits are zero", p. 18, note 2); the write covers a chip whose settings were burnt |
| Filter setting = CONF bits 12 to 8 as one number, 0 to 31 | Bits 1:0 are the slow filter SF (00 = 16x, slowest), bits 4:2 the fast filter threshold FTH (000 = slow filter only) (p. 19, Figure 22). -1 keeps the chip's own value, as the design's setting `enc_filter` asks. Values outside -1 to 31 get `Status::Invalid` without touching the bus. Settling times: 2.2 ms at SF = 00, 1.1 ms, 0.55 ms, 0.286 ms at SF = 11 (p. 7). When you change the filter, set `enc_latency_us` to the new settling time (design, "Pairing each load cell sample with a dial angle") |
| The driver never writes register 0xFF, and asserts so | A write there burns the one-time-programmable memory: Burn_Angle "can be executed up to 3 times", Burn_Setting "only one time" (pp. 20, 21). Nothing in this design needs it |
| STATUS judged in this order: MD clear = magnet missing, then ML = too weak, then MH = too strong | MD is "Magnet was detected", ML "magnet too weak", MH "magnet too strong" (p. 20). Below the minimum field the chip clears MD (p. 31, "Magnet Detection"). Bit positions MD 0x20, ML 0x10, MH 0x08 (register map p. 18; the same values in Tillaart AS5600) |
| Status values | No acknowledge: `IoError`. Bus timeout: `Timeout`. Fewer bytes than asked: `IoError`. Magnet missing or out of range: `Invalid`, with the angle still returned. The Core raises the encoder fault for any of them (`Sampler::onEncoder`), as the design's Faults table asks |
| `magnet()` and `readAgc()` besides the HAL | `magnet()` says which of the three STATUS conditions failed, for a later fault message. `readAgc()` reads the automatic gain control value, which helps set the magnet's distance: "the gain value should be in the center of its range", 0 to 128 at 3.3 V (p. 20) |
| I2C at 400 kHz on A4 and A5 | 400 kHz is the clock the design's read time assumes (design, Numbers); the chip takes up to 1 MHz (p. 12). A4 and A5 carry I2C_SDA and I2C_SCL to the Qwiic connector J8 (board drawings, frames 4 and 9) and are the core's default SDA and SCL (`variants/arduino_nano_nora/pins_arduino.h`) |
| The write goes out with the read, after a repeated START | `endTransmission(false)` holds the write and `requestFrom()` sends both in one transaction (Wire.cpp, `i2cWriteReadNonStop`). The datasheet shows this form as "Data Read with Address Pointer Reload" (p. 17) |
| A failed combined read shows as a short count | `requestFrom()` returns only the number of bytes read (Wire.cpp), so a NACK or a timeout during a read gives `IoError`. `Timeout` comes back only from a write alone, in `configure()` |

### What the tasks must do

- **Start-up:** call `WireAs5600Bus::begin()` once and wait at least 10 ms after power-up before the first read (power-up time, p. 7).
- **Encoder task, every 1 ms:** `read(counts)`, then `Sampler::onEncoder(t, status, counts)` with the status unchanged. After a read that fails, the task waits 100 ms before the next one (`kFailedReadPauseMs` in `target_sensors.h`): the fault is already raised if the motor was enabled, and at one failed read a millisecond a build with the core's log on printed so much that the task watchdog restarted the board. Each read takes about 141 µs at 400 kHz (estimate; on-target check 3 measures it).
- **Procedure task:** `configure(enc_filter)` before every enable (already in `Machine::enableDriver`), `selfTest()` in Resetting, Unholding and Clearing (already in the Core).
- **Sharing:** the Procedure task's calls and the Encoder task's reads use the same bus. The core's Wire library takes a lock around each transaction (Wire.cpp, `xSemaphoreTake(lock, ...)` unless `CONFIG_DISABLE_HAL_LOCKS`), so they cannot interleave inside one. The driver's only shared state is `magnet_`, an atomic.
- **I2C timeout:** the core's default is 50 ms (Wire.cpp, `_timeOutMillis(50)`). The design lowers it with `Wire.setTimeOut()` to a value set from the measured read time (design, Watchdogs and timeouts). That value waits for on-target check 3.

### On-target checks

Each needs the carrier board, or a bare Nano ESP32 with an AS5600 breakout on A4 and A5, and a diametric magnet over the chip.

1. **Presence and magnet.** `selfTest()` returns Ok with the magnet in place. Remove the magnet: `Invalid` and `magnet()` Missing. Bring a strong magnet very close: TooStrong.
2. **The 3-byte read.** With the dial still, compare the angle from `read()` with a plain 2-byte read of 0x0C. They must agree within the noise (a few counts). The datasheet treats the angle registers specially when the address pointer is set to their high byte (p. 13, "Automatic Increment of the Address Pointer"). This driver sets it to 0x0B, where ordinary increment applies, but no analog driver reads this way, so it needs this check. If the two disagree, read STATUS and RAW ANGLE in two transfers.
3. **Read time.** Time 1,000 calls of `read()` with `esp_timer_get_time()`. Expect about 141 µs each. Then set `Wire.setTimeOut()` from the result.
4. **Configuration.** `configure(3)`, then read 0x07 and 0x08: 0x03 in the low 5 bits of 0x07, bit 5 clear, and the low 2 bits of 0x08 clear. Leave the dial still for 2 minutes and check that the angle still updates every read (watchdog off).
5. **Magnet distance.** `readAgc()` near the middle of 0 to 128 at the chosen magnet gap (p. 20).
6. **Cable pulled during a jog.** Unplug the Qwiic cable: expect the encoder fault, state Aborted.

## HX711 load cell amplifier

Files: `firmware/libraries/SafecrackerDevices/src/safecracker/devices/hx711.h` and `.cpp`, `firmware/safecracker/target_hx711.h` and `.cpp`, tests in `firmware/host/tests/devices/hx711_test.cpp` with the simulated chip `sim_hx711.h`.

### Decisions

| Decision | Reason and source |
| --- | --- |
| `read()` checks DOUT first and sends no pulse while it is high | "When output data is not ready for retrieval, digital output pin DOUT is high ... When DOUT goes to low, it indicates data is ready for retrieval" (HX711 datasheet p. 4). This is the design's step 3, "checks that DOUT is still low". It returns `NotReady` |
| 24 data pulses plus 1 | 25 pulses select channel A at gain 128 for the next conversion (p. 4, Table 3). Bits come MSB first (p. 4) |
| Bad sample, check 1: DOUT not high after pulse 25 | "The 25th pulse at PD\_SCK input will pull DOUT pin back to high" (p. 4). Klipper reads DOUT after the extra pulse and calls anything but high a desync (Klipper HX71x, `SAMPLE_ERROR_DESYNC`). Returns `Invalid` |
| Bad sample, check 3: 800000h or 7FFFFFh | "When input differential signal goes out of the 24 bit range, the output data will be saturated at 800000h (MIN) or 7FFFFFh (MAX)" (p. 4). Returns `Invalid`. The value is still returned, sign-extended |
| Bad sample, check 2 is the Load cell task's | "The next sample became ready before this read finished" needs the data-ready timestamp and the interrupt, which the task owns. The driver offers `dataReady()` for the task's look at DOUT after it turns the interrupt back on (design, step 5) |
| Sign extension in the driver | "The output 24 bits of data is in 2's complement format" (p. 4). The design asks for 32-bit sign-extended counts (step 7) |
| Samples that arrive less than 50 ms after `restart()` return `NotReady` | Output settling time is 50 ms at 80 samples/s, counted "from power up, reset, input channel change and gain change" (p. 3, Table 2). It is counted as time, through `Hx711Pins::nowUs()`, because the datasheet does not say when the first sample after a reset comes (changed 28 Nov from 4 samples; `driver-review.md`, Part 2). Until the first `restart()`, the first read counts as the restart. The samples are still clocked out, so the chip's handshake stays normal, and none of them counts for or against the self-test |
| Self-test: Ok only with at least one good sample and no bad one since the last self-test | It does not touch the pins, so it cannot collide with the Load cell task's read. It reads two counters that the task's reads keep (atomics). One bad sample fails it, as strict as Klipper, which "forever send[s] errors until reset" after one (Klipper HX71x, `hx71x_read_adc`). No sample gives `Timeout`, which is what a missing chip with DOUT held high produces |
| Each clock pulse's high phase runs with interrupts off | "When PD\_SCK pin changes from low to high and stays at high for longer than 60 µs, HX711 enters power down mode" (p. 5). Klipper disables interrupts around each pulse (`hx71x_raw_read`), and the design does the same (step 3). On the ESP32-S3 a spinlock critical section (`portENTER_CRITICAL`) also masks interrupts on that core (design, Tasks and cores, rules) |
| 1 µs high, 1 µs low | The datasheet's typical values, 0.2 µs minimum each and 50 µs maximum high (p. 5, T3 and T4). 25 pulses take about 50 µs plus the time of `digitalWrite()` and `digitalRead()` (on-target check 2 measures it) |
| DOUT read after the falling edge | Klipper does the same. DOUT is valid within 0.1 µs of the rising edge (p. 5, T2) and keeps its bit until the next rising edge (p. 5, Fig. 2) |
| `begin()` drives RATE high, then holds PD\_SCK high for 1 ms and low again | RATE high selects 80 samples/s with the internal oscillator, which XI tied to ground selects (p. 2, pins 14 and 15; board drawings, frame 7). The board also pulls RATE up through R4. PD\_SCK high for more than 60 µs powers the chip down and low again returns it to normal operation (p. 5). This resets the chip into a known state whatever the firmware did before a restart, and starts the settling time. 1 ms is the shortest `delay()` step and is well over 60 µs. Klipper holds PD\_SCK high until it starts measuring (`command_config_hx71x`) |
| Pins D6 (DOUT), D7 (PD\_SCK), D9 (RATE) | Board drawings, frames 4 and 7 |

### Known limits of the bad-sample checks

These follow from the datasheet's interface and are pinned by tests, so a change in behaviour shows.

- **A missed clock edge is caught half the time.** If the chip misses one of the 25 edges, it has seen only 24, and DOUT shows the last data bit instead of high. That bit is 1 for about half of all values, and then the sample passes with a value shifted by one bit (test `AMissedEdgeWithLsbOneIsNotCaught`).
- **An extra clock edge is not caught.** A glitch that the chip sees as two edges shifts the value by one bit, and DOUT is high after pulse 25 as usual (test `AnExtraClockEdgeIsNotCaught`). The chip has then seen 26 pulses, which selects channel B at gain 32 for the next conversion (p. 4, Table 3). Channel B is not connected on this board (board drawings, frame 7), so that next sample reads an open input. The read after it, with 25 pulses, selects channel A again.
- Both shift the value by a factor of 2, which the torque limit check or the fit would see as a step. The design's checks are Klipper's, and no other check was found in the datasheet or in Klipper. Short PD\_SCK and DOUT traces at layout make both less likely.

### What the tasks must do

- **Start-up:** `GpioHx711Pins::begin()`, then `Hx711::restart()`. Then attach the data-ready interrupt on DOUT's falling edge (design, step 2). `begin()` turns on the processor's pull-up on DOUT, so that the pin reads "not ready" when no HX711 is connected (a bare board, or a breadboard wire that came loose) and does not pick up noise that looks like samples. Klipper sets the pull-up ([sensor\_hx71x.c](https://github.com/Klipper3d/klipper/blob/master/src/sensor_hx71x.c), `gpio_in_setup(args[2], 1)`), and so does Rob Tillaart's library ([HX711.cpp](https://github.com/RobTillaart/HX711/blob/master/HX711.cpp), `INPUT_PULLUP`). bogde's library sets it on every chip but Espressif's, with the comment "ESP8266 doesn't read values between 0x20000 and 0x30000 when DOUT is pulled up" ([HX711.cpp](https://github.com/bogde/HX711/blob/master/src/HX711.cpp)). The robot's chip is an ESP32-S3, not an ESP8266, and check 7 below covers that range.
- **Load cell task, on each notification:** call `read(counts)`. `Hx711Reader` (`hx711_reader.h`) does the steps below in this order, and the host tests in `hx711_reader_test.cpp` run them against the simulated chip; the Target layer supplies the interrupt and the wait.
  - `Ok`: pass the sample on with `Sampler::onLoadCell(t, Status::Ok, counts, late)`.
  - `Invalid`: pass it on with its status; the Core counts bad samples (`lc_bad_max`).
  - `NotReady`: there is no sample. Do not call `onLoadCell`. It comes from a notification while DOUT is already high again, or from a sample inside the 50 ms settling time after `restart()`.
  - After the read: clear the notification, turn the interrupt back on, then `dataReady()`. True means the next sample became ready during the read: mark the sample just read as bad (check 2) and read the next one at once with a late timestamp (design, step 5).
- **Procedure task:** `selfTest()` in Resetting and Unholding (already in the Core). Its result covers the samples since the previous self-test, so the two calls must be at least one conversion period apart, 12.5 ms at 80 samples/s. The Core's 250 ms in Resetting meets that.
- **Do not call `read()` from two tasks.** The settling counter is the Load cell task's alone.

### On-target checks

Each needs the carrier board with the HX711 and a load cell connected.

1. **Sample rate.** Count data-ready interrupts for 10 s. Expect about 800, 80 samples/s with the internal oscillator (p. 4, "typically ... 80SPS"). Record the measured rate: the design's timing numbers use 80.
2. **Read time.** Time 1,000 reads with `esp_timer_get_time()`. Expect about 50 to 70 µs. Check on a logic analyser that PD\_SCK is never high for more than 50 µs, with Wi-Fi and USB traffic running.
3. **Sign.** Push the load cell arm one way, then the other. The counts change in opposite directions around the tare value.
4. **Saturation.** Disconnect one signal wire of the load cell (J3). Expect samples at 800000h or 7FFFFFh reported as bad, and the load cell fault after `lc_bad_max` of them in a row. This needs the two 10 MΩ pull resistors (A+ to E+, A− to E−): on the breadboard on 8 Dec 2026, without them, an open A+ held a steady plausible value near −4,700 counts and never saturated, because an open input with nothing pulling it "is undefined and depends on leakage currents" ([TechOverflow](https://techoverflow.net/2015/09/04/using-burnout-current-sources-for-wheatstone-bridge-detection)). Weigh-scale ADCs that detect an open sensor pull the inputs to the supplies the same way, with burnout currents (AD7190: 500 nA from AVDD into AIN+ and from AIN− to ground).
8. **Excitation.** Pull the load cell's red (E+) wire, then its black (E−) wire. Expect bad samples with `no_excitation`, and while the motor is enabled the fault `load_cell_data` with that `why`. The excitation sense on A1 reads the drop across the 22 Ω resistor in E− (`board_nano_carrier.h`, `kPinLcExcitationSense`): 58 to 69 mV with the bridge powered, 0 mV with either wire off. The pull resistors cannot find these two breaks: with no excitation both inputs sit at one supply and the difference stays near the tare.
5. **No chip.** With the HX711's DOUT held high (or the chip unpowered), expect no samples and a self-test failure with `Timeout`.
6. **Reset.** After `begin()`, the samples of the first 50 ms are discarded and the first one kept is within the noise of the values 1 s later.
7. **Pull-up.** Load the cell until the counts pass through 0x20000 to 0x30000 (131,072 to 196,608), or shift the range there with a resistor across one arm of the bridge. The counts must change smoothly through the range, with no bad samples. If they do not, set DOUT to `INPUT` in `GpioHx711Pins::begin()` and repeat.
