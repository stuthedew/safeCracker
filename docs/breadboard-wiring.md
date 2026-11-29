# Breadboard wiring for the first vault trial

This note wires a breadboard so that the robot firmware runs on it unchanged. The breadboard follows the carrier board's pin map (`firmware/safecracker/board_nano_carrier.h`) and copies the few board circuits the firmware relies on. It is for the known-combination test on the Sparrows vault: Manual mode, `goto` and `read` at about 13 dial positions near a known gate, then a trial of the known combination.

Parts: Arduino Nano ESP32, BTT TMC2209 V1.3, the XFW-HX711 load cell amplifier board, an AS5600 board with its magnet, an SPI FRAM board if you have one, the STEPPERONLINE 17HS19-1684D motor, the load cell, and a regulated 12 V adapter. No Stop button yet: see "Stopping the motor".

## Power

| From | To | Notes |
| --- | --- | --- |
| Laptop USB | Nano USB-C | Powers the Nano and is the USB link. The Nano then stays on when the 12 V is pulled |
| 12 V adapter + | Driver VM (J2 pin 1) | Through a barrel-jack-to-screw-terminal adapter. Check polarity first: the driver's motor supply must not go below −0.5 V ([TMC2209 datasheet rev 1.03](https://pcbparts.dev/mcp/datasheet/C2150710), p. 72), and the breadboard has none of the board's reverse-polarity protection |
| 12 V adapter − | Driver GND (J2 pin 2) and breadboard ground rail | One ground for everything |
| 100 µF electrolytic, 25 V or more | Across VM and GND, at the driver's pins | "A minimum capacity of 100µF near the driver is recommended" (datasheet p. 11). Long lead goes to VM |
| Nano 3V3 | 3.3 V rail | Driver VCC_IO, HX711, AS5600, FRAM. The Nano has no 5 V output when it runs from VIN, and its pins take 3.3 V only ([Nano ESP32 datasheet](https://docs.arduino.cc/resources/datasheets/ABX00083-datasheet.pdf), 11.2 and 11.4) |

Never connect or disconnect the motor while the 12 V is on: "Connecting or disconnecting a stepper motor while the driver is powered can destroy the driver" ([Pololu](https://www.pololu.com/product-info-merged/2973)). Tie the motor cable down so it cannot pull out of its row. Breadboard contacts are rated 2 A ([BusBoard datasheet](https://components101.com/sites/default/files/component_datasheet/Breadboard%20Datasheet.pdf)); the driver as shipped runs the motor at about 0.9 A.

## Motor driver (BTT TMC2209 V1.3)

Pin numbers follow the [BTT wiki](https://global.bttwiki.com/TMC2209.html) pinout: J1 is the logic row, J2 the power row.

| Driver pin | Connect to | Why |
| --- | --- | --- |
| J1-1 EN | Nano D4, D8, and 1 kΩ to 3.3 V | D4 enables the driver. The pull-up keeps it disabled while the Nano starts. D8 reads the line back; if D8 reads high while D4 drives low, the firmware takes it as a Stop |
| J1-2 MS1, J1-3 MS2 | 3.3 V | UART address 3 and 16 microsteps after a driver reset, as the firmware expects (`kDriverUartAddress`) |
| J1-4 PDN_UART | Nano D0 (RX), and D1 (TX) through 1 kΩ | Single-wire UART, as on the board |
| J1-5 | Not connected | |
| J1-6 CLK | GND | Internal clock |
| J1-7 STEP | Nano D2 | |
| J1-8 DIR | Nano D3 | |
| DIAG | Not needed | The firmware reads it only in one bench check (`docs/firmware/motor-driver.md`, "DIAG on A2"). On the board it goes to A2 through 1 kΩ |
| J2-3, J2-4 (A2, A1) | Motor black and green | One coil (STEPPERONLINE drawing: A+ black, A− green) |
| J2-5, J2-6 (B1, B2) | Motor red and blue | Other coil (B+ red, B− blue). Swapping the two wires of one coil reverses the direction only |
| J2-7 VCC_IO | 3.3 V | |
| J2-8 GND | Ground rail | |

## Motor-supply sense (required)

| Part | Between | Why |
| --- | --- | --- |
| 100 kΩ | Driver VM and Nano A0 | A0 sees VM ÷ 11 |
| 10 kΩ | Nano A0 and GND | |
| 100 nF | Nano A0 and GND | Filter at the pin |

Without this divider A0 reads under 9.5 V. The firmware then reads the motor supply as off, which it treats as the Stop button pressed, and the robot stays in Aborted (`Tmc2209::doStopButtonPressed`).

## Stopping the motor

Until the Stop button arrives, **pulling the 12 V plug is the stop.** The motor loses power at once, A0 falls below 9.5 V within about 30 ms, and the firmware raises `stop_button` and disables the driver, exactly as for a press of the button. Keep the plug within reach during the trial. The Nano stays on because it runs from USB.

When the button arrives, wire it as on the board: one normally closed contact in the 12 V line to VM, ahead of the 100 kΩ, and the other in the EN line between D4 and the driver, with the 1 kΩ pull-up and D8 on the driver side.

## Load cell amplifier (XFW-HX711)

| HX711 board pin | Connect to | Notes |
| --- | --- | --- |
| VCC | 3.3 V | |
| GND | Ground rail | |
| DT (DOUT) | Nano D6 | |
| SCK (PD_SCK) | Nano D7 | |
| E+, E−, A−, A+ | Load cell red, black, white, green | Usual colors ([SparkFun hookup guide](https://learn.sparkfun.com/tutorials/load-cell-amplifier-hx711-breakout-hookup-guide/all)); check your load cell's label |

- **80 samples/s:** move the board's 0 Ω jumper from the 10 Hz pads to the 80 Hz pads. The firmware's tare, fit and sample-age check assume 80 samples/s. Nano D9 (RATE on the carrier board) stays unconnected.
- **3.3 V is enough.** The HX711 is ratiometric: its input range is ±0.5 × AVDD ÷ gain ([HX711 datasheet](https://pcbparts.dev/mcp/datasheet/C43656)), and the bridge is excited from the same AVDD, so counts per mN·m do not change. Its 90 nV RMS noise at 80 samples/s is about 0.020 mN·m at the 2.6 V minimum AVDD, against the 0.11 mN·m the readings allow (TAL221 0.7 mV/V, 0.40 N·m full scale; my arithmetic).
- **Load cell wires:** run them straight from the load cell to the board, twisted together, away from the motor wires. The datasheet warns that the motor outputs' "high dV/dt" couples into nearby high-resistance signals (TMC2209 datasheet, 21.3). The noise check at every Start measures the result (`lc_noise`).

## Dial angle sensor (AS5600 board)

| AS5600 board pin | Connect to | Notes |
| --- | --- | --- |
| VCC | 3.3 V | For 3.3 V use, "the VDD5V and VDD3V3 pins must be tied together" ([AS5600 datasheet](https://pcbparts.dev/mcp/datasheet/C79815), p. 9). Many boards do this; check yours |
| GND | Ground rail | |
| SDA | Nano A4 | |
| SCL | Nano A5 | |
| DIR | GND | Must not float: the datasheet defines GND and VDD only (p. 3). The `step_sign` setting matches the direction |

**Pull-ups: about 2.2 kΩ in total on SDA and on SCL.** The firmware runs I²C at 400 kHz, where rise time may be at most 300 ns, so the largest pull-up is 300 ns ÷ (0.8473 × bus capacitance), and the smallest is (3.3 V − 0.4 V) ÷ 3 mA = 967 Ω ([TI SLVA689A](https://www.ti.com/lit/an/slva689/slva689.pdf)). Each breadboard contact adds 2 to 25 pF (BusBoard datasheet). The carrier board's 4.7 kΩ is fine only up to 75 pF; 2.2 kΩ is fine up to 160 pF.

| Resistors already on the AS5600 board | Add from SDA and from SCL to 3.3 V | Total |
| --- | --- | --- |
| None | 2.2 kΩ | 2.2 kΩ |
| 4.7 kΩ (marked 472) | 4.7 kΩ | 2.35 kΩ |
| 10 kΩ (marked 103) | 2.7 kΩ | 2.1 kΩ |

The AS5600 is the only I²C device. Mount the magnet so it turns with the gripper or the dial, not the motor's rear shaft: then a slip of the press-fit gripper shows up as following error.

**Without the AS5600**, the dial angle can come from the step count (PR #102; firmware README, "Dial angle from the step count"). A robot without the sensor starts in Aborted; robot settings are accepted there.

1. Send `{"t":"cmd","id":1,"op":"set","k":"angle_src","v":1}`.
2. Restart the robot: send `{"t":"cmd","id":2,"op":"restart"}` (PR #107). Pressing the Nano's reset button, or unplugging and replugging USB, does the same. The robot takes the command in Idle, Stopped or Aborted, and the connection drops while it restarts.
3. `hello` now names the angle sensor `steps` and shows `"ferr_check":false`.

Stall detection is then off: a missed step or a slipping gripper raises no fault, so set the dial position again after any doubt. `rev_play_mdeg` (1,200, that is 1.2°) is the windup and play the robot moves through after each reversal before it counts samples. Set `angle_src` back to 0 once the AS5600 is fitted.

## FRAM (optional)

The first run will have no FRAM (Stuart, 28 Nov 2026). Skip this section until the chip arrives.

The firmware reads the chip's ID at start-up and needs no setting. It uses an SPI part of 1, 2 or 4 Mbit with a RAMXEED (Fujitsu) ID (`docs/firmware/sample-log.md`). Anything else, or no chip, puts the sample ring in PSRAM at the same 5,038 slots (about 63 s at 80 samples/s), with the 60 s fault window beside it as on the chip. The only loss without FRAM: a reset or power cut loses unsaved samples and the fault data.

| FRAM board pin | Connect to |
| --- | --- |
| VCC (VIN on Adafruit boards) | 3.3 V |
| GND | Ground rail |
| CS | Nano D10 |
| MOSI (SI) | Nano D11 |
| MISO (SO) | Nano D12 |
| SCK | Nano D13 |
| WP, HOLD | 3.3 V, unless the board pulls them up. HOLD low pauses the chip, and WP low blocks the firmware from clearing write protection (MB85RS2MTA datasheet, pin table and p. 11) |

An I²C FRAM board is not used by the firmware; leave it off the AS5600's bus.

| Part | Ring at 80 samples/s | Fault window |
| --- | --- | --- |
| 2 Mbit SPI ([Adafruit 4718](https://www.adafruit.com/product/4718), same chip as the carrier board) | 63 s | 60 s |
| 4 Mbit SPI ([Adafruit 4719](https://www.adafruit.com/product/4719)) | 63 s; the firmware leaves the rest of the chip unused | 60 s |
| 1 Mbit SPI | 51 s | None: the chip ends before the window's area |
| 64 Kbit SPI, any I²C part, or none | PSRAM, 63 s, lost at power-off | 60 s, lost at power-off |

My arithmetic from `sample_window.h`: the ring takes the first 161,296 bytes of the chip, or the whole of a smaller chip, at 32 bytes a slot; the window the 100,848 bytes after it.

## What differs from the carrier board

| Board feature | Breadboard | Effect |
| --- | --- | --- |
| Stop button | 12 V plug | Same fault in the firmware; slower to reach |
| 220 µF on the 12 V input, reverse-polarity diode, surge diode | 100 µF at the driver only | Check polarity by hand |
| HX711 at 4.30 V excitation | About 3.2 V | Same counts per mN·m; noise up to about 1.6 times higher, still within the budget |
| Shunt calibration (TMUX1101 on A3) | None | No effect yet: the gain check is not coded. When it is, it needs a "not fitted" setting |
| DIAG on A2 | None | No effect |
| AS5600 pull-ups 4.7 kΩ | About 2.2 kΩ | Needed for breadboard capacitance |
