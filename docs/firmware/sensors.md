# Sensor drivers: AS5600 dial angle sensor and HX711 load cell amplifier

This note belongs to the Sensors work package (`firmware/README.md`, "Working in parallel"). It records what the package decided, the source of each decision, what the FreeRTOS tasks must do with the drivers, and the checks to run on the first board. The design is `../firmware-architecture.md`; this note adds detail and changes nothing in it.

**None of this code has run on a board.** The drivers are tested on the host against simulated chips, and their Arduino code compiles with `firmware/tools/build.sh`.

## Sources

| Short name | Document |
| --- | --- |
| AS5600 datasheet | ams, AS5600 datasheet v1-02, 2015-11-13 ([PDF](https://pcbparts.dev/mcp/datasheet/C79815), the copy linked from the JLCPCB part C79815). The design links the same document on [infineon.com](https://www.infineon.com/assets/row/public/documents/24/49/infineon-as5600-datasheet-en.pdf) |
| Wire.cpp | Espressif Arduino core 3.3.13, the version `sketch.yaml` pins: `libraries/Wire/src/Wire.cpp` ([GitHub](https://github.com/espressif/arduino-esp32/blob/3.3.13/libraries/Wire/src/Wire.cpp)) |
| Tillaart AS5600 | Rob Tillaart's Arduino AS5600 library, the most used AS5600 driver for Arduino ([AS5600.cpp](https://github.com/RobTillaart/AS5600/blob/master/AS5600.cpp)) |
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
- **Encoder task, every 1 ms:** `read(counts)`, then `Sampler::onEncoder(t, status, counts)` with the status unchanged. Each read takes about 141 µs at 400 kHz (estimate; on-target check 3 measures it).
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
