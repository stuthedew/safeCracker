# Requirements: rig v2 dial holder (gripper)

Rig v2 · Status: Approved by Stuart 12 Dec 2026

Design process step 2 (requirements from first principles) for the dial holder. Stuart approved it on 12 Dec 2026 at 04:21Z ("Approve. This is good"). It is the part Stuart calls the gripper. It joins the motor's front shaft to the Sparrows vault's dial knob. The approved brief is `docs/design/rig-v2/dial-holder/brief.md`. `requirements_calcs.py` in this folder reproduces every number ("calc §n"). Repository files are cited at main, commit 0bb4858; "line" alone means a line of `docs/firmware-architecture.md`.

**Scope (Stuart, 12 Dec 03:47Z, intent):** "Why does this scope the whole rig? I said just the gripper? I imagine I will make this finished prototype will be replacing parts on my current prototype to make them better." So this list covers the gripper only. The rest of Stuart's current rig, Cracker, stays as it is and is fixed context: the motor, its mounting, the load cell, the angle sensor, the wiring and the way the rig sits on the desk.

**Layers 1 and 2 apply.** Layer 1, every printed part: the `printable-part-design` skill, `cad/README.md`, the filaments the Bambu Lab store sells, and room air of 9 to 32 °C (DH-13). Layer 2: Cracker as it stands.

## Terms

- **Contact point:** the dial number where the lever meets the drive cam's slope, felt as a rise in torque (Sparrows manual p. 2).
- **Standard deviation (SD):** the spread of repeated readings. R6, the project's contact-point target, is an SD of 0.13° or less (line 54).
- **Joint A:** the gripper on the motor shaft. **Joint B:** the gripper on the dial knob.
- **Demand:** a value a design must meet or be dropped. **Wish:** a better value that ranks designs in step 3; priority H first, M second. Where no wish is given, the wish equals the demand.
- **TBR (to be resolved):** a best estimate; section 5 says what settles it.
- **Types:** Fn function, Perf performance, Intf interface, Env environment, Life life. **Checks:** A analysis, I inspection, Dm demonstration, T test.

## 1. Functions

| ID | Function |
|---|---|
| FN-1 | Transmit torque from the motor shaft to the dial, both ways |
| FN-2 | Carry the dial's angle to the motor shaft without loss |
| FN-3 | Attach to the dial and release it by hand |
| FN-4 | Stay fixed on the motor shaft |

## 2. Requirements

| ID | Type | The gripper shall… | Value | Check | Brief |
|---|---|---|---|---|---|
| DH-1 | Perf | add at most this SD to contact-point readings, between dial and motor shaft | D 0.022°; W 0.015° (H) | A; then test T3 | Done 2 |
| DH-2 | Perf | twist no more than 1° for every 1.26 N·m of torque, between knob and motor shaft | D 1.26 N·m per degree or stiffer (TBR-3) | A | Done 2 |
| DH-3 | Perf | carry torque both ways without slip at either joint up to | D 0.44 N·m | A; in use, the firmware's slip check | Done 1 |
| DH-4 | Perf | add at most this fixed offset between the dial number and the motor's angle | D 0.87°; W 0.57° (M) | A; Dm: opens | Done 1 |
| DH-5 | – | Deleted 12 Dec: met by the existing set-up (section 3) | – | – | – |
| DH-6 | Fn | go on and come off the dial by hand, with no tools, while staying on the shaft | D pass/fail | Dm | Done 3 |
| DH-7 | Fn | leave no mark or damage on the dial, the dial ring or the vault | D pass/fail | I after each set-up | Done 3, 4 |
| DH-8 | Life | keep DH-1 to DH-4 while left on the dial for | D months | A: creep | Item 4 |
| DH-9 | Life | be built to last for the foreseeable future, with generous margin on the press fits and other parts that wear | D pass/fail; no fixed number | A: margins in step 4 | Item 4 |
| DH-10 | Intf | fit the knob as measured (section 3) | D pass/fail | I: model, then knob | Item 6 |
| DH-11 | Intf | fit the motor's front shaft: plain round 5 mm, 0 to −0.012 mm, 24 ± 1 mm long | D pass/fail | I: model | Item 6 |
| DH-12 | Intf | fit between Cracker's motor and the vault as they sit now | D pass/fail | I: model | Item 3 |
| DH-13 | Env | work in room air from | D 9 to 32 °C | A | Layer 1 |
| DH-14 | Fn | leave the number at the opening index line readable from in front to | D ¼ graduation | I | Done 1 |
| DH-15 | Intf | be printed on the X1C or bought off the shelf, with no machining | D pass/fail | I: print check | Item 6 |

## 3. Derivations

**DH-1 and DH-2, the gripper's share of R6 (calc §1).**
- Method: Slocum's error apportionment: equal shares, so no source "should 'work harder' than another", combined by the average of the linear sum and the root sum square ([Slocum, error budget guide](https://web.mit.edu/course/2/2.70/Lecture%20Materials/Documents/Week%2003/Error%20budget%20how%20to%20use%20spreadsheet.pdf), pp. 1-2).
- Known shares: the angle sensor, 0.030° (one count 0.088°, slow-filter noise 0.015°; [AS5600 datasheet](https://cms.soldered.com/products/333183/documents/ic-datasheet/333183_ic-datasheet_38e612.pdf), Figure 12), and sampling, 0.013° (0.045° of dial per sample, line 238).
- Three equal unknown shares: the lock's own scatter, the torque electronics, and the rig's mechanical path. The mechanical path gets 0.045° (Slocum's average) and splits evenly between the angle path and the torque path, 0.022° each.
- The gripper is the angle path between the dial and the motor shaft. Cracker's other parts stay as they are, so the gripper takes that whole share: 0.022° (demand); 0.015° by linear sum (wish).
- DH-2: twist from a drag change ΔT is ΔT divided by the stiffness. With ΔT up to 28 mN·m (TBR-3), 0.022° needs at least 1.26 N·m per degree. Step 4 counts the motor shaft's own twist inside this.

**DH-3, no slip.** Stuart's intent, 12 Dec 03:59Z: "it just has to go on and not slip. Not the exact correct tightness". So the press fit is a best guess with margin, not a calculated exact tightness. In steady driving the motor cannot pass its 0.44 N·m holding torque at 1.68 A ([motor drawing](https://www.omc-stepperonline.com/download/17HS19-1684D.pdf); line 1118). A fault impact can briefly pass that (calc §4, upper bound 0.9 to 2.7 N·m), and the firmware already clears the dial position after a stall or hard-stop fault until Set zero (lines 1112-1133). No series of test prints to prove it never slips: "I don't want to get into paralysis by analysis by printing a bunch of test pieces to make sure that never happens. Just catch it and we will revisit it if it becomes an issue" (11 Dec 12:08Z). The firmware's dial slip check is the catch (line 1156). Best-practice test prints are still used where indicated, such as a small press-fit test piece. Stuart, 12 Dec 05:17Z: "When I said no test prints it was about you wanting to print a bunch of gripper models or some thing wasteful and a bad idea. Can and should do industry best practice type test prints when indicated"; 05:15Z: "We can print some small test piece for press fit". This sentence was added on those words after his approval of this list.

**The lock.** No requirement caps the torque on the lock. FF-L-2740B 3.5.6 requires a lock to survive at least 0.353 N·m at the open stop, and 3.6.2.1 requires an installed dial to "withstand a turning torque of 50 inch pounds" (5.65 N·m) ([FF-L-2740B](https://ftp.sargentandgreenleaf.com/2740B/pdf/2740_Federal_Spec_FF-L-2740B.pdf)). Both are floors, not damage limits, and no source read gives a break torque. Stuart: "We will at most break some plastics stuff on our rig" (11 Dec 05:20Z).

**DH-4, dialing accuracy (calc §2).** Locks open within "anywhere between ±.75 and ±1.25 in each dialed number" (Blaze 2004, p. 5). Best estimate ±0.75 graduation, ±2.7° (TBR-4). The angle sensor's non-linearity (±1°) comes first; the gate centre, Set zero and the gripper share the rest: 0.87° by Slocum's average (demand), 0.57° by linear sum (wish). An uneven coupling at joint B would turn the dial unevenly and add here.

**DH-5, deleted.** Blaze 2004, p. 26: "there will sometimes be an inward/outward play in the dial, which can cause inconsistent results. One can correct this by pulling gently on the dial before taking each reading." On the robot, Cracker holds the motor in place and the gripper grips the knob, so the dial cannot slide in or out unless the gripper slips on the knob or the shaft. Nothing more is needed. Stuart asked why it was a requirement (12 Dec 04:18Z).

**DH-6, on and off by hand.** Stuart: "yes it will come on and off dial" (10 Dec 21:13Z); "1. dial" (12 Dec 02:09Z): the gripper comes off the dial and stays pressed on the shaft. His current fit "has been on and off a million times" (10 Dec 21:16Z).

**DH-7, no marks.** Brief done 3 and 4: "the lock undamaged". The dial "is a precision instrument" (Sparrows manual p. 1). The knob's material and finish are not in the model (TBR-6).

**DH-8, months on the dial.** Stuart, 12 Dec 03:35Z: "It could stay attached for months if I lose interest in a bit and come back but my one right now has too without issue". His current gripper has held months, which is evidence a similar printed design will. Printed PETG creeps under held load (Stankevics et al. 2025, cited in the step 2 definition); step 4 checks creep over 6 months, my reading of "months".

**DH-9, life.** Stuart, 12 Dec 02:06Z: "I think if we design it to be sturdy as it needs to be to solidly connect to everything and transmit the torque accuretely it will take care of itself. I wouldn't use life as a major design criteria either way. If it wears out we can address then". So no fixed life and no life test. The press fits get generous margin, because a printed PETG press fit lost about a third of its press-in force on its second cycle (Jovanović Pešić et al. 2025, cited in the step 2 definition). A worn part is reprinted. Use per opening, from the Sparrows manual pp. 2-6: about 240 readings, 360 torque reversals and one hard stop (calc §7; TBR-7).

**DH-10, the knob** (brief item 6, from `prototype.step`, measured from Stuart's vault): 20 mm tall, 51.5 mm across at its base, tapering to about 50.0 mm at its flat top; 36 grooves 1.2 mm wide, open at the top, 18 mm long, about 1.4 mm deep at the bottom and 0.8 mm at the top; below it a cone from 79 mm to 51.5 mm across, 10 mm tall.

**DH-11, the shaft.** Motor drawing: front shaft Ø5 mm, 0 to −0.012 mm, 24 ± 1 mm. Stuart: plain round 5 mm, cannot be changed (11 Dec 05:53Z).

**DH-12, Cracker as it is.** Scope above. The gap between the motor's mounting face and the knob comes from `prototype.step` in step 3.

**DH-13, room air.** NREL living-room logs run from about 48 °F to 90 °F, 9 to 32 °C ([Roberts & Lay 2013](https://www1.eere.energy.gov/buildings/publications/pdfs/building_america/meas_space_temp_60homes.pdf), Figures 1 and 16).

**DH-14, the index.** Set zero needs Stuart to read the number at the index line (line 1133); the manual records "1/2's and even 1/4's of a number" (p. 2).

**DH-15, building.** Brief item 6; `cad/README.md`.

## 4. Load cases at joints A and B

| Case | Size and direction | Hold time | Count |
|---|---|---|---|
| Running | 0.113 to 0.169 N·m, both ways | Seconds per move | Every move |
| Bolt retraction | Up to 0.225 N·m, clockwise (TBR-8) | About 1 s | 1 per opening |
| Open hard stop | Up to the torque limit, at most 0.44 N·m, clockwise | To the end of the Final turn | 1 per opening |
| Stall | Up to 0.44 N·m, either way | Until the fault stops the motor | Up to 1 per opening |
| Impact, fault only | Peak at most 0.9 to 2.7 N·m (calc §4) | 0.1 to 0.5 ms (line 1123) | 0 planned |
| Torque reversals | Sign change of running torque | – | About 360 per opening (TBR-7) |
| On and off the dial | Axial push and pull by hand | Seconds | Each set-up |

## 5. To be resolved

| ID | Input | Best estimate | Settled by |
|---|---|---|---|
| TBR-1 | Contact slope, for converting torque to angle | 0.55 mN·m per degree (project memory index; unconfirmed) | Design document; else test T4 |
| TBR-2 | Angle sensor filter setting | Slow filter | Firmware sensor driver |
| TBR-3 | Drag change between readings | Up to 28 mN·m, the federal wheel-pack torque band (FF-L-2740A 3.4.10) | Robot's torque log in bring-up |
| TBR-4 | Sparrows opening window | ±0.75 graduation | Robot's bring-up log |
| TBR-6 | Knob material and finish | Unknown; his current gripper already grips it | Step 3 starts from his gripper |
| TBR-7 | Readings and reversals per opening | 240 and 360 | Firmware procedure |
| TBR-8 | Sparrows bolt retraction torque | 0.225 N·m | Robot's torque log in bring-up |

## 6. Traceability

| Brief, done | Requirements |
|---|---|
| 1. Follows the motor with no slip flag | DH-3, 4, 14 |
| 2. Readings meet R6 | DH-1, 2 |
| 3. On and off the dial, lock undamaged | DH-6, 7 |
| 4. Survives hard stops, lock undamaged | DH-3, 7, 9 |
| Item 4, use through life | DH-8, 9 |
| Item 6, constraints | DH-10, 11, 15 |

## 7. Carried to step 3

- Start from Stuart's own gripper (`cad/trial/prototype/prototype.step`). His decision, 11 Dec 11:38Z: "Let's us my gripper as a starting point then. Executive decision."
- Plastic-only press fit on the shaft (11 Dec 12:08Z, brief item 6). It "just has to go on and not slip. Not the exact correct tightness" (12 Dec 03:59Z).

## 8. Parked

Rig-wide items from the first draft are parked, since Cracker stays as it is: the vault and rig staying put on the desk, the load cell's range and cable, the angle sensor's magnet and cable, the motor's mounting, the vault interface. Motor heat and burns were settled as not a real problem (Stuart, 12 Dec 03:36Z). The parked draft is `/mnt/project-files/design-step2/requirements.md`.

## 9. Sources read for this list, beyond the brief's

- FF-L-2740B (2011): https://ftp.sargentandgreenleaf.com/2740B/pdf/2740_Federal_Spec_FF-L-2740B.pdf
- FF-L-2740A (1997), text extraction: https://corpora.tika.apache.org/base/docs/govdocs1/527/527849.pdf
- StepperOnline 17HS19-1684D drawing: https://www.omc-stepperonline.com/download/17HS19-1684D.pdf
- Slocum 2017, error budget guide: https://web.mit.edu/course/2/2.70/Lecture%20Materials/Documents/Week%2003/Error%20budget%20how%20to%20use%20spreadsheet.pdf
- AS5600 datasheet, ams v1-00: https://cms.soldered.com/products/333183/documents/ic-datasheet/333183_ic-datasheet_38e612.pdf
- Roberts & Lay 2013, NREL/TP-5500-58059: https://www1.eere.energy.gov/buildings/publications/pdfs/building_america/meas_space_temp_60homes.pdf
- Blaze 2004 and the Sparrows manual (project files)
