# Breadboard wiring for the first vault trial

This note wires a breadboard so that the robot firmware runs on it unchanged. The breadboard follows the carrier board's pin map (`firmware/safecracker/board_nano_carrier.h`) and copies the few board circuits the firmware relies on. It is for the known-combination test on the Sparrows vault: Manual mode, `goto` and `read` at about 13 dial positions near a known gate, then a trial of the known combination.

Parts: Arduino Nano ESP32, BTT TMC2209 V1.3, the XFW-HX711 load cell amplifier board, an AS5600 board with its magnet, an SPI FRAM board if you have one, the STEPPERONLINE 17HS19-1684D motor, the load cell, and a regulated 12 V adapter. No Stop button yet: see "Stopping the motor".

## Layout and build stages

Stuart builds on an Elenco 9438 breadboard with an Adafruit 184 breadboard power supply module, and checks each stage before the next. The layout plan places every part of the whole build first, so later stages add parts without moving earlier ones. It puts the Nano at the bottom of the board with its USB connector pointing off the bottom edge, and the 12 V input at the top. Only one wire crosses another: stage 2's wire 26 passes over the end of wire 5b at Nano A1 (S2-58j), because both A1 holes on that side lie under wire 26's path. Lay wire 26 on top.

![Layout plan](breadboard/layout.png)

**Board names.** The Elenco 9438 has three terminal strips of 63 rows, ten columns each (a to e and f to j), and ten bus lines of 50 holes: a pair of rails across the top and four vertical pairs ([j-tron listing](https://www.j-tron.com/product/breadboard-2390-points-9438/): 378 five-hole terminals and 10 bus lines of 50 points). This note calls the strips 1 to 3 from the left and the vertical rail pairs A to D from the left. "S2-9a" means strip 2, row 9, column a. Wherever a hole is in the same row as a pin of the Nano or another part, the note names the pin first, as in "Nano D6 (S2-56a)": the hole is only where to push the wire. On every rail pair of this board the red (+) line is on the left (photo of 8 Dec 2026). Rows 13 to 42 stay empty, and the drawings leave them out.

**Why the parts go where they go.**

- **Nano in strip 2, rows 48 to 62, USB connector at the bottom edge** (Stuart's choice, 8 Dec 2026: easier to plug in). Turned this way, the Nano's digital pins (D0 to D12) are on its left and its 3V3, A0 to A7 and a GND pin on its right ([Nano ESP32 datasheet](https://docs.arduino.cc/resources/datasheets/ABX00083-datasheet.pdf), section 12, pin 1 of each header at the USB end).
- **Load cell on the left edge, motor on the right edge.** The TMC2209's motor outputs have a "high dV/dt" that couples into nearby high-resistance signals ([TMC2209 datasheet rev 1.03](https://pcbparts.dev/mcp/datasheet/C2150710), section 21.3). The load cell's millivolt bridge signal is the most sensitive line in the robot, so its cable and the HX711 sit at the opposite edge from the driver and the motor cable. The HX711's two data pins, D6 and D7, are on the Nano's left, so its DT and SCK wires run straight across rail B in the same rows.
- **Driver in strip 3, rows 46 to 53, beside the Nano.** Its PDN_UART, STEP and DIR pins then share rows 49, 52 and 53 with the Nano's D0, D2 and D3, so those wires run straight across. They hop over the Nano, because its digital pins face away from the driver. Only the UART wire, at row 49, passes within 10 mm of the Nano's antenna end. u-blox's 10 mm keep-out is written for "High / large parts including metal" ([u-blox NORA-W10 system integration manual](https://content.u-blox.com/sites/default/files/documents/NORA-W1_SIM_UBX-22005601.pdf), R08, 3.2.4.1; the Nano ESP32 carries a NORA-W106), not for a thin wire, so it should not matter here; this has not been tested. The driver itself is about 27 mm from the antenna.
- **Power supply module across strip 1.** Its two 2-pin headers plug into "the two power rails on the side of the breadboard" ([Adafruit guide](https://learn.adafruit.com/adjustable-breadboard-power-supply-kit.md?view=all)): the regulated output (Vo) into rail A and the raw input (Vi) into rail B. Across strip 1, it leaves rail C free to carry the Nano's 3.3 V beside the driver. The Nano's 3V3 pin sits next to rail C, and the driver's MS1, MS2, EN pull-up and CLK pins each reach rail C with one short jumper. Two jumpers across the empty top of the board carry the 12 V and ground from rail B to rail D, beside the driver's power pins.

**Power: which source feeds what.**

| Load | Source | Why |
| --- | --- | --- |
| Nano ESP32 | Laptop USB | The USB link is needed anyway, and the Nano stays on when the 12 V is pulled, which is how the robot is stopped until the Stop button arrives ("Stopping the motor"). The Nano's VIN pin stays empty: its datasheet gives no behaviour for USB and VIN connected together ([Nano ESP32 datasheet](https://docs.arduino.cc/resources/datasheets/ABX00083-datasheet.pdf), section 11) |
| HX711, AS5600, driver logic (VCC_IO), FRAM | Nano 3V3 pin: rail C, and one wire to the HX711 | The HX711 datasheet: "Digital power supply (DVDD) should be the same power supply as the MCU power supply" ([HX711 datasheet](https://cdn.sparkfun.com/datasheets/Sensors/ForceFlex/hx711_english.pdf), p. 4). The XFW-HX711 has one VCC pin for both. A second 3.3 V source would also go dead whenever the 12 V is pulled while the Nano still drives the sensor lines. 5 V is ruled out: the Nano's pins take 3.3 V only (datasheet 11.2). The Nano's 3.3 V regulator (MP2322) gives 1 A ([MPS](https://www.monolithicpower.com/en/mp2322.html)); stage 1 adds about 11 mA (HX711 under 1.5 mA, datasheet p. 1, plus at most 9.4 mA for a 350 Ω bridge at 3.3 V) |
| Driver motor supply (VM) | 12 V adapter through the module's input side: rail B, then rail D by wire 6 | Stage 2. The module's input diode, a 1N5818, is rated 1.0 A ([onsemi 1N5817-D datasheet](https://www.onsemi.com/pdf/datasheet/1n5817-d.pdf)). At standstill the motor draws its coil loss from 12 V: 2 × I² × R with R = 2.8 V / 1.68 A = 1.67 Ω ([STEPPERONLINE 17HS19-1684D](https://www.omc-stepperonline.com/dual-shaft-nema-17-bipolar-1-8deg-44ncm-62-3oz-in-1-68a-2-8v-42x48mm-4-wires-17hs19-1684d)), so 2.7 W or 0.23 A at the driver's shipped 0.9 A, and 9.4 W or 0.78 A at the full 1.68 A (my arithmetic, driver losses left out). Moving adds the mechanical power on top, so near full run current the supply current comes close to the diode's 1.0 A |
| Nothing | The module's regulated output, rail A + | Set its switch to 3.3 V, the one value no part here is harmed by, and tape over rail A + so nothing goes in it |

**Tape.** Two rails carry a supply that nothing should plug into: rail A + (the module's output) along its whole length, and rail B + (12 V, beside the Nano's digital pins) from row 10 down. Wire 6 takes the 12 V from rail B + above the tape.

### Stage 1: power supply module, Nano ESP32, HX711

![Stage 1 wiring](breadboard/stage1.png)

The module's polarity and switch come from Adafruit's own files, so they need no test. Its silkscreen marks each header "Vo + −" and "Vi + −" from left to right ([Adafruit build guide photo](https://learn.adafruit.com/adjustable-breadboard-power-supply-kit.md?view=all)), and on this board the red (+) line is the left one of every rail pair, so + lands on the red line when Vo is on the left. The schematic ([Adafruit downloads, bbsupplyschem.png](https://learn.adafruit.com/adjustable-breadboard-power-supply-kit/downloads.md)) puts the input diode D1 (1N5818) and then the on/off switch S1 between the DC jack and the Vi header pins, so the switch cuts rail B, and rail B sits one diode drop below the adapter: 0.33 V at 0.1 A and 0.55 V at 1.0 A ([onsemi 1N5817-D datasheet](https://www.onsemi.com/pdf/datasheet/1n5817-d.pdf), 1N5818 column).

Each check below answers one question that only a measurement on this board can answer. The question is in the check.

| Part | Where |
| --- | --- |
| Power supply module | Across strip 1 at the top: Vo pins in rail A, Vi pins in rail B. Output switch at 3.3 V. Its body covers strip 1 rows 1 to about 7. Then tape over rail A + and over rail B + from row 10 down |
| Nano ESP32 | Strip 2, parts up, USB connector at the bottom, off the board's edge: left pins (D1/TX to D12) in column d, right pins (VIN to D13) in column h, rows 48 to 62. Row 48 holds D1/TX and VIN; row 62 holds D12 and D13 |
| XFW-HX711 | Header pins in S1 column f, rows 55 to 58: GND in row 55, then DT, SCK, VCC. The board lies to the left over rail A, screw terminals at the left edge |
| Load cell | Red to E+, white to A−, green to A+ (check the load cell's label). Black goes into S1-47a, not into E− (wire 5a) |
| 22 Ω, excitation sense | See wire 5a. Its size is set by the HX711's input range: the inputs must stay between AGND + 1.2 V and AVDD − 1.3 V (HX711 datasheet p. 3), and the resistor lifts the bridge. The XFW board feeds AVDD from 3.3 V through an S8550 transistor with up to 0.6 V saturation drop ([S8550 datasheet](https://mm.digikey.com/Volume0/opasdata/d220001/medias/docus/5015/S8550.PDF)), so AVDD can be as low as 2.7 V. With the TAL221's 1,000 Ω bridge, 22 Ω puts E− at 2.7 V × 22 / 1,022 = 58 mV and the bridge midpoint at 1.38 V, under the 1.40 V limit; 100 Ω would put it at 1.47 V, outside. A1 then reads 58 to 69 mV for AVDD 2.7 to 3.2 V (my arithmetic). Nano A1 is GPIO2 on ADC1 ([Nano ESP32 full pinout](https://docs.arduino.cc/resources/pinouts/ABX00083-full-pinout.pdf)), which Wi-Fi does not use. A 10 to 22 Ω resistor works |
| 2 × 10 MΩ, open-wire pull resistors | One from A+ to E+, one from A− to E−. Clamp each lead in the screw terminal beside the load cell wire. If a signal wire breaks, its input is pulled to a supply and the reading saturates, which the firmware rejects; without them an open input reads a plausible value (check 3). With the TAL221's 1,000 Ω output resistance ([TAL221 datasheet](https://cdn.components.ru/media/PDF/2459570.pdf)), each input sits about 500 Ω from its bridge side, so the pair shifts the zero by about 2 × 1.6 V × 500 Ω / 10 MΩ = 0.16 mV, against ±12.5 mV input range at gain 128 (±0.5 × AVDD / gain, HX711 datasheet p. 3), and the tare takes it out (my arithmetic, AVDD taken as 3.2 V) |

| # | From | To | What |
| --- | --- | --- | --- |
| 1 | Nano GND (S2-51a) | Rail B − | Ground |
| 2 | Nano 3V3 (S2-61i) | HX711 VCC (S1-58j) | 3.3 V, over the bottom of the Nano. Keep it clear of the Nano's reset button (beside row 59) |
| 3 | HX711 GND (S1-55j) | Rail B − | Ground |
| 4 | HX711 DT (S1-56j) | Nano D6 (S2-56a) | Data |
| 5 | HX711 SCK (S1-57j) | Nano D7 (S2-57a) | Clock |
| 5a | HX711 E− (screw terminal) | S1-47b, beside the load cell's black wire | A 22 Ω resistor, not a wire: the bridge current flows through it |
| 5b | S1-47e (load cell black wire row) | Nano A1 (S2-58j) | Excitation sense, over the Nano. A1 reads the drop across 5a; a broken E+ or E− wire stops the current and A1 falls to 0 V |

Checks, in order:

1. **No short.** Question: did a wire land in a wrong hole and join 3.3 V to ground? USB unplugged, meter on continuity: HX711 VCC (S1-58j) to rail B − gives no steady beep. Only a measurement shows a misplaced wire, and "every power rail should be checked for shorts to ground before power is applied" ([Applied EE bring-up checklist](https://applied-ee.github.io/ee-notebook/docs/design-development/prototyping-and-bring-up/bring-up-checklists)).
2. **Load cell samples.** Question: does the HX711 send samples to the Nano, and at what rate now that its jumper is on the 80 Hz pads? The datasheet gives only a typical 80 samples a second (HX711 datasheet p. 4), so the rate of this board's oscillator is known only by counting. First set the dial angle source to the motor step count: in the dashboard, Settings > Dial angle source > Motor step count, or follow "Without the AS5600" under "Dial angle sensor" (`angle_src` 1, then `restart`). Without it no `d` lines arrive, because the robot sends a load cell sample only with a dial angle to pair it with (`Sampler::service` in `firmware/libraries/SafecrackerCore/src/safecracker/sampler.cpp`). Count the `d` lines for 10 s and push the load cell once: `raw` follows the push. The robot stays in Aborted with `stop_button`, `"why":"supply_off"`, because A0 has no divider until stage 2 ("Motor-supply sense"). **Done 8 Dec 2026** (main at db5a745): 85.6 samples a second, none missing, about 90 counts RMS at rest.
3. **Load cell wire off.** Question: does a broken load cell wire give samples the firmware rejects? The datasheet says only that an input "out of the 24 bit range" saturates at 800000h or 7FFFFFh (HX711 datasheet p. 4) and says nothing about an open input. **Done 8 Dec 2026 without the pull resistors:** with A+ open, `raw` held steady near −4,700 counts and never reached 800000h or 7FFFFFh, so a broken wire would pass as a real reading. The two 10 MΩ pull resistors above are the fix. Run it once more with them fitted, because the datasheet gives no input current for the HX711, so only a measurement shows whether 10 MΩ holds an open input at the supply: loosen the A+ screw terminal, pull the green wire out and leave its resistor in. Expected: `raw` at 800000h or 7FFFFFh and the bad flag, 4 in `f`. Put the wire back and tighten.

Left out, because other evidence answers them: the module's polarity and switch (Adafruit's files, above); the 3.3 V at the HX711 (samples arriving in check 2 prove it is powered); the direction of `raw` for a push (it depends on how the load cell is mounted on the rig, so the breadboard cannot answer it); and pulling the data wire (the bare board on 8 Dec already showed that with nothing on D6 no `d` lines arrive and nothing else changes, firmware README "Bare board, sensor tasks").

### Stage 2: motor driver, 12 V, motor-supply sense

Build this after the stage 1 checks pass.

![Stage 2 wiring](breadboard/stage2.png)

Place everything with the USB cable and the 12 V adapter unplugged, and connect the motor last. Never plug or unplug the motor while the 12 V is on ("Power").

| Part | Where |
| --- | --- |
| Driver (BTT TMC2209) | Strip 3, potentiometer end at the top: J1 (EN to DIR) in column d, J2 (VM to GND) in column g, rows 46 to 53. Row 46 holds EN and VM; row 49 PDN_UART, row 52 STEP, row 53 DIR |
| 100 µF electrolytic, 25 V or more | Long lead (+) in S3-46i (VM row), short lead in S3-47i (GND row) |
| 1 kΩ, EN pull-up | S3-46a to rail C + |
| 1 kΩ, UART | Nano D1/TX (S2-48b) to Nano D0/RX (S2-49b) |
| 100 nF | Nano A0 (S2-59i) to rail C − |
| 10 kΩ | S3-59b to rail C − |
| 100 kΩ | S3-59e to S3-59f, across the centre channel |
| Motor cable | S3-48j black, 49j green, 50j red, 51j blue ("Motor driver" table). Tie it down so it cannot pull out |

| # | From | To | What |
| --- | --- | --- | --- |
| 6 | Rail B + (first hole below the module) | Rail D + | 12 V across the top. The Stop button's 12 V contact replaces this wire later |
| 7 | Rail B − | Rail C − | Ground across the top |
| 8 | Rail C − | Rail D − | Ground across the top, whether or not the module joins its two ground pins inside |
| 9 | Nano 3V3 (S2-61j) | Rail C + | 3.3 V rail |
| 10 | Driver VM (S3-46j) | Rail D + | 12 V to the driver |
| 11 | Driver GND (S3-47j) | Rail D − | Driver power ground |
| 12 | Driver GND (S3-53j) | Rail D − | Driver logic ground |
| 13 | 100 µF | See placement | "A minimum capacity of 100µF near the driver is recommended" (TMC2209 datasheet p. 11) |
| 14 | Rail C + | S3-45a | 3.3 V to the row above the driver |
| 15 | S3-45e | S3-45f | 3.3 V across the centre channel |
| 16 | S3-45h | Driver VCC_IO (S3-52h) | Driver logic supply |
| 17 | 1 kΩ | See placement | EN pull-up: driver disabled while the Nano starts |
| 18 | Driver MS1 (S3-47a) | Rail C + | UART address 3 |
| 19 | Driver MS2 (S3-48a) | Rail C + | UART address 3 |
| 20 | Driver CLK (S3-51a) | Rail C − | Internal clock |
| 21 | Nano D0/RX (S2-49c) | Driver PDN_UART (S3-49a) | Single-wire UART, over the Nano |
| 22 | 1 kΩ | See placement | D1 (TX) into the UART line |
| 23 | Nano D2 (S2-52c) | Driver STEP (S3-52a) | Step pulses, over the Nano |
| 24 | Nano D3 (S2-53c) | Driver DIR (S3-53a) | Direction, over the Nano |
| 25 | Nano D4 (S2-54b) | Nano D8 (S2-58b) | D4 drives the enable line. The Stop button's EN contact replaces this wire later |
| 26 | Nano D8 (S2-58c) | S3-58a, an empty row used as a joint | Enable line and its read-back, over the Nano. Keep it clear of the reset button |
| 27 | S3-58c (the joint row of wire 26) | Driver EN (S3-46c) | Enable line up to the driver |
| 28 | Nano A0 (S2-59j) | S3-59a, the divider row | Sense wire |
| 29 | 100 nF | See placement | Filter at A0 |
| 30 | 10 kΩ | See placement | Lower half of the motor-supply divider |
| 31 | 100 kΩ | See placement | Upper half of the motor-supply divider |
| 32 | Rail D + | S3-59j | 12 V to the divider |
| 33 | Motor | S3-48j to 51j | Coils A and B |

Checks, in order:

1. **No short.** Question: did a wire land in a wrong hole and join 12 V to the 3.3 V side, or either supply to ground? Both supplies unplugged, motor connected, meter on continuity. Rail D + to rail C + and rail C + to rail C − are silent. Driver VM (S3-46j) to rail D − may click once while the 100 µF charges, but must not beep steadily. Only a measurement shows a misplaced wire ([Applied EE bring-up checklist](https://applied-ee.github.io/ee-notebook/docs/design-development/prototyping-and-bring-up/bring-up-checklists)), and 12 V on rail C would reach the Nano's 3V3 pin.
2. **Power up** (a step, not a check). Plug in the USB cable first, then the 12 V adapter, then switch the module on. The EN pull-up and the driver's VCC_IO run from the Nano's 3.3 V, so with the Nano on first the driver is held disabled before the motor supply arrives: "The power stage becomes switched off (all motor outputs floating) when this pin becomes driven to a high level" ([TMC2209 datasheet rev 1.09](https://www.analog.com/media/en/technical-documentation/data-sheets/TMC2209_datasheet_rev1.09.pdf), p. 10, pin ENN).
3. **Driver answers and the supply is seen.** Questions: does the single-wire UART on D0 and D1 reach the driver at address 3, and does the A0 divider read the motor supply? Clear, then Reset: `evt` `self_test` shows `"driver":true` and the state goes to Idle (firmware README, motor driver on-target check 2). The task report's `motor supply` reads about 11.5 V from a 12.0 V adapter, the adapter less the module's diode drop (above); anything well above the 9.5 V stop level is right. A wrong divider or a dead UART shows here as `stop_button` or `driver_comm`.
4. **Motor turns.** Question: are the motor's coil pairs on the right driver pins, and do STEP and DIR reach the driver? Manual mode, Start, then a jog each way: the shaft turns smoothly in both directions. Wire it as in the "Motor driver" table if it does not. If Start is refused with `not_set:<key>`, set that key first ("Host protocol" in the README).

Left out, because other evidence answers them: meter readings of VM, A0 and VCC_IO (check 3's `motor supply` and `"driver":true` cover all three); the dial angle source (set in stage 1); and pulling the 12 V plug during a jog (the motor loses its supply whatever the firmware does, and stage 1 already showed the firmware raising `stop_button` when A0 reads low).

### Stage 3: AS5600 dial angle sensor

![Stage 3 wiring](breadboard/stage3.png)

The AS5600 board sits on the motor's rear shaft, so its cable comes in from the right edge beside the motor cable, as its wires run beside the motor on the rig. It plugs into strip 3 rows 54 to 57, below the driver, and short wires carry each line to the Nano or rail C. Unplug the USB cable and the 12 V before wiring.

| # | From | To | What |
| --- | --- | --- | --- |
| 34 | AS5600 SCL | S3-54e | Clock |
| 35 | AS5600 SDA | S3-55e | Data |
| 36 | AS5600 VCC | S3-56e | 3.3 V. The board must tie VDD5V to VDD3V3 ("Dial angle sensor" table) |
| 37 | AS5600 GND | Rail D − | Ground |
| 38 | AS5600 DIR | Rail D − | DIR must not float |
| 39 | AS5600 SCL row (S3-54a) | Nano A5 (S2-54j) | SCL |
| 40 | AS5600 SDA row (S3-55a) | Nano A4 (S2-55j) | SDA |
| 41 | AS5600 VCC row (S3-56a) | Rail C + | 3.3 V |
| 42 | Pull-up | S3-54b to S3-56b | 2.2 kΩ if the AS5600 board has none; otherwise the value from the pull-up table |
| 43 | Pull-up | S3-55d to S3-56d | Same value as 42 |

Checks, in order:

1. **No short.** Question: did a wire land in a wrong hole and join 3.3 V to ground? USB unplugged: rail C + to rail C − is silent on the continuity setting ([Applied EE bring-up checklist](https://applied-ee.github.io/ee-notebook/docs/design-development/prototyping-and-bring-up/bring-up-checklists)).
2. **Angle sensor on** (a step, not a check). Plug in USB. Set `angle_src` to 0 and send `restart`. `hello` no longer names `steps`.
3. **Angle follows the dial.** Question: are SDA and SCL on the right pins, and does the sensor see the magnet at this gap? Turn the dial by hand with the motor unpowered: `am` in the `d` lines follows it both ways, and Reset passes the self-test with no `encoder` fault (firmware README, sensor on-target check 5).
4. **Step sign.** Question: does a forward step turn the dial the way the AS5600 counts up? It depends on the motor wiring and on which face of the magnet the sensor sees, so only the rig answers it, and Start refuses until `step_sign` is set. Switch the 12 V on, Clear, Reset, set `step_sign` to 1, Start in Manual mode and jog slowly. If `am` moves opposite to `st`, or the jog ends at once in `following_error`, Stop, set `step_sign` to −1 and jog again.

## Power

| From | To | Notes |
| --- | --- | --- |
| Laptop USB | Nano USB-C | Powers the Nano and is the USB link. The Nano then stays on when the 12 V is pulled |
| 12 V adapter + | Driver VM (J2 pin 1) | Through the power supply module's input side, rail B, then rail D ("Layout and build stages"). Check polarity first: the driver's motor supply must not go below −0.5 V ([TMC2209 datasheet rev 1.03](https://pcbparts.dev/mcp/datasheet/C2150710), p. 72), and the breadboard has none of the board's reverse-polarity protection |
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

Until the Stop button arrives, **pulling the 12 V plug, or switching the module off, is the stop** (the module's switch cuts rail B, above). The motor loses power at once, A0 falls below 9.5 V within about 30 ms, and the firmware raises `stop_button` and disables the driver, exactly as for a press of the button. Keep the plug within reach during the trial. The Nano stays on because it runs from USB.

When the button arrives, wire it as on the board: one normally closed contact in the 12 V line to VM, ahead of the 100 kΩ, and the other in the EN line between D4 and the driver, with the 1 kΩ pull-up and D8 on the driver side. On the breadboard these contacts replace wire 6 (rail B + to rail D +) and wire 25 (D4 to the D8 row).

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

The first run will have no FRAM (Stuart, 28 Nov 2026). Skip this section until the chip arrives. The layout plan has no place for it yet: its pins D10 to D12 are at the Nano's bottom left and D13 at its bottom right, so the board needs its own plan when the chip arrives.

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
