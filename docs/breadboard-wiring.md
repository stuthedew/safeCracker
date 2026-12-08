# Breadboard wiring for the first vault trial

This note wires a breadboard so that the robot firmware runs on it unchanged. The breadboard follows the carrier board's pin map (`firmware/safecracker/board_nano_carrier.h`) and copies the few board circuits the firmware relies on. It is for the known-combination test on the Sparrows vault: Manual mode, `goto` and `read` at about 13 dial positions near a known gate, then a trial of the known combination.

Parts: Arduino Nano ESP32, BTT TMC2209 V1.3, the XFW-HX711 load cell amplifier board, an AS5600 board with its magnet, an SPI FRAM board if you have one, the STEPPERONLINE 17HS19-1684D motor, the load cell, and a regulated 12 V adapter. No Stop button yet: see "Stopping the motor".

## Layout and build stages

Stuart builds on an Elenco 9438 breadboard with an Adafruit 184 breadboard power supply module, and checks each stage before the next. The layout plan places every part of the whole build first, so later stages add parts without moving earlier ones.

![Layout plan](breadboard/layout.png)

**Board names.** The Elenco 9438 has three terminal strips of 63 rows, ten columns each (a to e and f to j), and ten bus lines of 50 holes: a pair of rails across the top and four vertical pairs ([j-tron listing](https://www.j-tron.com/product/breadboard-2390-points-9438/): 378 five-hole terminals and 10 bus lines of 50 points). This note calls the strips 1 to 3 from the left and the vertical rail pairs A to D from the left. "S2-9a" means strip 2, row 9, column a. On every rail pair of this board the red (+) line is on the left (photo of 8 Dec 2026).

**Why the parts go where they go.**

- **Load cell on the left edge, motor on the right edge.** The TMC2209's motor outputs have a "high dV/dt" that couples into nearby high-resistance signals ([TMC2209 datasheet rev 1.03](https://pcbparts.dev/mcp/datasheet/C2150710), section 21.3). The load cell's millivolt bridge signal is the most sensitive line in the robot, so its cable and the HX711 sit at the opposite edge from the driver and the motor cable.
- **Power supply module across strip 3.** Its two 2-pin headers plug into "the two power rails on the side of the breadboard" ([Adafruit guide](https://learn.adafruit.com/adjustable-breadboard-power-supply-kit.md?view=all)): the regulated output (Vo) into rail C and the raw input (Vi) into rail D. Rail D then carries 12 V beside the driver.
- **Nano in strip 2 with its USB connector at the top.** The Nano's digital pins (D0 to D12) are then on its right, facing the driver, which uses six of them; the HX711 uses only two (D6, D7), whose wires cross over the Nano. The other way round, six wires would cross. The antenna end is at the bottom; nothing is placed within 10 mm of it: "High / large parts including metal shall not be placed closer than 10 mm to the module's antenna" ([u-blox NORA-W10 system integration manual](https://content.u-blox.com/sites/default/files/documents/NORA-W1_SIM_UBX-22005601.pdf), R08, 3.2.4.1; the Nano ESP32 carries a NORA-W106).
- **Driver in strip 3, rows 12 to 19.** Its logic pins (EN to DIR) face the Nano and its power pins (VM to GND) face the 12 V rail and the right edge. Its STEP pin shares row 18 with the Nano's D2, and EN shares row 12 with D8.

**Power: which source feeds what.**

| Load | Source | Why |
| --- | --- | --- |
| Nano ESP32 | Laptop USB | The USB link is needed anyway, and the Nano stays on when the 12 V is pulled, which is how the robot is stopped until the Stop button arrives ("Stopping the motor"). The Nano's VIN pin stays empty: its datasheet gives no behaviour for USB and VIN connected together ([Nano ESP32 datasheet](https://docs.arduino.cc/resources/datasheets/ABX00083-datasheet.pdf), section 11) |
| HX711, AS5600, driver logic (VCC_IO), FRAM | Nano 3V3 pin, on rail B | The HX711 datasheet: "Digital power supply (DVDD) should be the same power supply as the MCU power supply" ([HX711 datasheet](https://cdn.sparkfun.com/datasheets/Sensors/ForceFlex/hx711_english.pdf), p. 4). The XFW-HX711 has one VCC pin for both. A second 3.3 V source would also go dead whenever the 12 V is pulled while the Nano still drives the sensor lines. 5 V is ruled out: the Nano's pins take 3.3 V only (datasheet 11.2). The Nano's 3.3 V regulator (MP2322) gives 1 A ([MPS](https://www.monolithicpower.com/en/mp2322.html)); stage 1 adds about 11 mA (HX711 under 1.5 mA, datasheet p. 1, plus at most 9.4 mA for a 350 Ω bridge at 3.3 V) |
| Driver motor supply (VM) | 12 V adapter through the module's input side, rail D | Stage 2 |
| Nothing | The module's regulated output, rail C + | Set its switch to 3.3 V, the one value no part here is harmed by, and tape over rail C + so nothing goes in it. Rail C − is the module's ground |

### Stage 1: power supply module, Nano ESP32, HX711

![Stage 1 wiring](breadboard/stage1.png)

Place the parts with the USB cable and the 12 V adapter unplugged.

| Part | Where |
| --- | --- |
| Power supply module | Across strip 3 at the top: Vo pins in rail C, Vi pins in rail D. Output switch at 3.3 V. Its body covers strip 3 rows 1 to about 7 |
| Nano ESP32 | Strip 2, parts up, USB connector at the top: left pins (D13 to VIN) in column d, right pins (D12 to D1/TX) in column h, rows 8 to 22. Row 8 holds D13 and D12; row 22 holds VIN and D1/TX |
| XFW-HX711 | Header pins in S1 column f, rows 14 to 17: GND in row 14, then DT, SCK, VCC. The board lies to the left over rail A, screw terminals at the left edge |
| Load cell | Red to E+, black to E−, white to A−, green to A+ (check the load cell's label) |

| # | From | To | What |
| --- | --- | --- | --- |
| 1 | S2-9a (Nano 3V3) | Rail B + | 3.3 V |
| 2 | S2-21a (Nano GND) | Rail B − | Ground |
| 3 | S1-17j (HX711 VCC) | Rail B + | 3.3 V |
| 4 | S1-14j (HX711 GND) | Rail B − | Ground |
| 5 | S1-15h (HX711 DT) | S2-14j (Nano D6) | Data, over the Nano |
| 6 | S1-16h (HX711 SCK) | S2-13j (Nano D7) | Clock, over the Nano |
| 7 | 10 kΩ resistor: S2-11a (Nano A0) | Rail B − | Lower half of the motor-supply divider |
| 8 | 100 nF capacitor: S2-11b (Nano A0) | Rail B − | Filter at A0 |

Parts 7 and 8 are the lower half of the motor-supply sense ("Motor-supply sense"). With them in place A0 reads 0 V, and the firmware reports the Stop button pressed (`stop_button`) instead of the misleading `self_test` a floating A0 gives (firmware README, motor driver on-target check 1).

Checks, in order:

1. **Module, no load.** Plug the 12 V adapter into the module and switch it on. With a meter: rail D + to rail D − reads about +12 V, and rail C + to rail C − about +3.3 V. A negative reading means that header is reversed relative to the rail colours: switch off and report it before stage 2, which grounds the driver to these rails. Then switch the module off and check that rail D reads 0 V: this shows whether the module's switch can serve as the motor's off switch in stage 2. Unplug the adapter; stage 1 does not use it.
2. **No short.** USB still unplugged: rail B + to rail B − must not beep on the meter's continuity setting.
3. **Nano supply.** Plug in the USB cable. Rail B + to rail B − reads about 3.3 V.
4. **Load cell samples.** Run the firmware README's sensor on-target check 4 (section "On-target checks", build with the task report): `d` lines arrive at about 80 a second and their `raw` value follows a push on the load cell. Count them for 10 s: about 800 is the HX711's on-target check 1 (`docs/firmware/sensors.md`), which also confirms the 80 Hz jumper. The robot stays in Aborted with `stop_button` (no 12 V on A0) and, with no AS5600, logs `i2cWriteReadNonStop returned Error 259` ten times a second; both are expected at this stage.

### Stage 2: motor driver, 12 V, motor-supply sense

Build this after the stage 1 checks pass. Check 1 of stage 1 must have shown rail D + positive.

![Stage 2 wiring](breadboard/stage2.png)

Place everything with the USB cable and the 12 V adapter unplugged, and connect the motor last. Never plug or unplug the motor while the 12 V is on ("Power").

| Part | Where |
| --- | --- |
| Driver (BTT TMC2209) | Strip 3, potentiometer end at the top: J1 (EN to DIR) in column d, J2 (VM to GND) in column g, rows 12 to 19. Row 12 holds EN and VM |
| 100 µF electrolytic, 25 V or more | Long lead (+) in S3-12h (VM row), short lead in S3-13h (GND row) |
| 1 kΩ, EN pull-up | S3-10b to S3-12b |
| 1 kΩ, UART | S2-21i (D0 row) to S2-22i (D1 row) |
| 100 kΩ, upper half of the motor-supply divider | S3-12i (VM row) to S3-11i |
| Motor cable | S3-14j black, 15j green, 16j red, 17j blue ("Motor driver" table). Tie it down so it cannot pull out |

| # | From | To | What |
| --- | --- | --- | --- |
| 9 | Rail D + | S3-12j (VM) | 12 V to the driver |
| 10 | S3-13j (GND) | Rail D − | Driver power ground |
| 11 | S3-19j (GND) | Rail D − | Driver logic ground |
| 12 | Rail C − | Rail D − | Joins the two module ground rails, whether or not the module joins them inside |
| 13 | S2-19j (Nano GND) | Rail C − | Nano ground to the 12 V ground |
| 14 | 100 µF | See placement | "A minimum capacity of 100µF near the driver is recommended" (TMC2209 datasheet p. 11) |
| 15 | S2-9b (Nano 3V3) | S3-10a | 3.3 V to the driver's side, over the Nano |
| 16 | S3-10e | S3-10f | 3.3 V across the centre channel |
| 17 | S3-10j | S3-18j (VCC_IO) | Driver logic supply. Bow it just right of column j |
| 18 | S3-10c | S3-13c (MS1) | UART address 3 |
| 19 | S3-13b | S3-14b (MS2) | UART address 3 (short jumper) |
| 20 | 1 kΩ | See placement | EN pull-up: driver disabled while the Nano starts |
| 21 | S3-17a (CLK) | Rail C − | Internal clock |
| 22 | S2-12j (D8) | S3-12a (EN) | Enable line and its read-back |
| 23 | S2-16i (D4) | S2-12i (D8 row) | D4 drives the enable line. The Stop button's EN contact replaces this wire later |
| 24 | S2-18j (D2) | S3-18a (STEP) | Step pulses |
| 25 | S2-17j (D3) | S3-19a (DIR) | Direction |
| 26 | S2-21j (D0/RX) | S3-15a (PDN_UART) | Single-wire UART |
| 27 | 1 kΩ | See placement | D1 (TX) into the UART line |
| 28 | 100 kΩ | See placement | VM to the sense row |
| 29 | S3-11f | S2-11c (Nano A0) | Sense wire, over the Nano. S2-11c sits at the Nano's edge: use a stiff pre-cut jumper |
| 30 | Motor | S3-14j to 17j | Coils A and B |

The Stop button's other contact replaces wire 9 later ("Stopping the motor").

Checks, in order:

1. **No short.** Both supplies unplugged, motor connected. On the meter's continuity setting, rail B + to rail B − is silent. S3-12j (VM) to rail D − may click once while the 100 µF charges, but must not beep steadily.
2. **Power up.** Plug in the USB cable first, then the 12 V adapter, then switch the module on. The Nano then holds the driver disabled before the motor supply arrives, as in use.
3. **Voltages.** With the meter to rail D −: S3-12j (VM) reads what rail D read in stage 1 check 1, about 12 V. S2-11a (A0) reads one eleventh of VM, about 1.09 V at 12 V (100 kΩ over 10 kΩ, "Motor-supply sense"). S3-18j (VCC_IO) reads about 3.3 V.
4. **Dial angle from the step count.** There is no AS5600 yet, so follow "Without the AS5600" under "Dial angle sensor": `angle_src` 1, then `restart`. `hello` names the angle sensor `steps`.
5. **Driver answers.** Firmware README, motor driver on-target check 2: the task report's `motor supply` is close to the VM reading of check 3 (the README expects 11,500 to 12,000 mV). Clear, then Reset: `evt` `self_test` shows `"driver":true`, and the state goes to Idle.
6. **Motor turns.** README motor driver checks 3 and 9: Manual mode, Start, then a jog. `st` changes by 3,200 for one turn of the motor, and `am` by 360,000 with the same sign. If Start is refused with `not_set:<key>`, set that key first ("Host protocol" in the README).
7. **Stop.** During a jog, pull the 12 V plug out of the module, or switch the module off if stage 1 check 1 showed that the switch cuts rail D. Expect the motor to drop out at once, `evt` `fault` with `"fault":"stop_button"`, and state Aborted (README, Stop button checks 1 and 5). Plug back in, then Clear and Reset.

### Stage 3: AS5600 dial angle sensor

![Stage 3 wiring](breadboard/stage3.png)

The AS5600 board sits on the motor's rear shaft, so its five wires come in as a cable from the left edge, the side away from the motor cable. Unplug the USB cable and the 12 V before wiring.

| # | From | To | What |
| --- | --- | --- | --- |
| 31 | AS5600 VCC | Rail B + | 3.3 V. The board must tie VDD5V to VDD3V3 ("Dial angle sensor" table) |
| 32 | AS5600 GND | Rail B − | Ground |
| 33 | AS5600 DIR | Rail B − | DIR must not float |
| 34 | AS5600 SDA | S1-28f | Data |
| 35 | AS5600 SCL | S1-30f | Clock |
| 36 | Pull-up | S1-28h to rail B + | 2.2 kΩ if the AS5600 board has none; otherwise the value from the pull-up table |
| 37 | Pull-up | S1-30h to rail B + | Same value as 36 |
| 38 | S1-28j | S2-15a (Nano A4) | SDA |
| 39 | S1-30j | S2-16a (Nano A5) | SCL |

Checks, in order:

1. **No short.** USB unplugged: rail B + to rail B − is silent on the continuity setting.
2. **Angle sensor back on.** Plug in USB. Set `angle_src` to 0 and send `restart`. `hello` no longer names `steps`, and shows `"ferr_check":true`.
3. **Angle follows the dial.** Firmware README, sensor on-target check 5: with the motor unpowered, turn the dial by hand. `am` in the `d` lines follows it, changes by 360,000 for one turn, and does not jump at the sensor's zero.
4. **Step sign.** Start refuses until `step_sign` is set; it is the sign that makes the step count agree with the AS5600 angle. Switch the 12 V on, Clear, Reset, set `step_sign` to 1, Start in Manual mode and jog slowly. If `am` moves opposite to `st`, or the jog ends at once in `following_error`, Stop, set `step_sign` to −1 and jog again. Then `am` changes by 360,000 for each 3,200 of `st`.

## Power

| From | To | Notes |
| --- | --- | --- |
| Laptop USB | Nano USB-C | Powers the Nano and is the USB link. The Nano then stays on when the 12 V is pulled |
| 12 V adapter + | Driver VM (J2 pin 1) | Through the power supply module's input side, rail D ("Layout and build stages"). Check polarity first: the driver's motor supply must not go below −0.5 V ([TMC2209 datasheet rev 1.03](https://pcbparts.dev/mcp/datasheet/C2150710), p. 72), and the breadboard has none of the board's reverse-polarity protection |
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

The AS5600 is the only I²C device. Its magnet sits on the motor's rear shaft (Stuart's decision, 8 Dec 2026), where SparkFun's safe-cracking robot also reads its angle: its encoder is on the motor ([SparkFun, "Dial and Coupler"](https://learn.sparkfun.com/tutorials/building-a-safe-cracking-robot/dial-and-coupler)). A sensor on the motor cannot see the gripper slip on the dial, so the final Dial Mount takes a clamping hub in place of the press fit. SparkFun: "hubs with set screws would loosen quickly and wreak havoc with our control algorithms. Use a clamping hub!"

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
