# Dialing procedure: the moves and phases of a manipulation run

This note belongs to the Dialing procedure work package (`firmware/README.md`, "Working in parallel"). It gives the source of every dialing rule the firmware will follow in phases 1 and 3 to 8 of the design's "Manipulation procedure" (`../firmware-architecture.md`). Phase 2 and one reading are already written. Four findings need a change to the design. They are marked **Design change** and were sent to the Integration thread.

The exact steps of the three lock operations (test a combination, read contact points, count wheels), checked against best practice on 8 Dec, are in `procedures.md`.

**Nothing here has run on a board.** The rules were checked against the documents below and against the simulated wheel pack, not against a lock. Written: the moves and every phase, 1 to 8. On the simulated wheel pack a run finds the combination and opens the lock (`wheel_id_run_test.cpp`).

## Files

- `firmware/libraries/SafecrackerCore/src/safecracker/moves.h` and `.cpp`: `DialSequence` works out the turns that dial a number onto a wheel (Reset, Go to number, the turn into the contact region, the plan of a Final turn, and which Mapping positions a reading would disturb). `FinalTurn` says when a Final turn has met the hard stop.
- `procedure.h` and `.cpp`: the sequencer. It holds the run's list of trial combinations, dials each with the moves above, and asks the state machine for a watched travel (`ProcStep::Kind::Watch`) for the Final turn.
- `procedure_block.cpp`: the procedure's part of the checkpoint (`Procedure::save`, `accepts`, `restore`).
- `reading.h` and `.cpp`: one reading, with its confirmation travel and the shape that the false-contact checks use.
- `wheel_count.h` and `.cpp`: `WheelCount` takes the samples of the six turns and gives the count, the mean torque of each turn and where each wheel was picked up.
- `low_point.h` and `.cpp`: the low point of a graph of contact region widths, for Mapping and Narrowing.
- `wheel_id.h` and `.cpp`: which wheel a gate number belongs to, from the widths of the test combinations.
- `firmware/host/tests/moves_test.cpp`: the sequence checked against the lock makers' instructions and dialed on the simulated wheel pack (`host/sim/lock_model.h`).
- `firmware/host/tests/procedure_test.cpp`: the sequencer with scripted readings (suite `Procedure`), and carried out step by step on the wheel-pack model with no motor and no clock (suite `WheelPack`), and the checkpoint's block (suite `Block`).
- `firmware/host/tests/trial_test.cpp`: trial combinations on the whole simulated robot, with the wheel-pack model as the lock.
- `firmware/host/tests/wheel_count_test.cpp`: the count from scripted turns. `count_run_test.cpp`: the wheel count on the whole simulated robot.
- `firmware/host/tests/reading_test.cpp`: one reading from scripted samples. `false_contact_test.cpp`: the false-contact checks on simulated real contacts, drag bumps and bad samples.
- `firmware/host/tests/low_point_test.cpp`: the low point from scripted graphs. `mapping_run_test.cpp`: Mapping and Narrowing on the whole simulated robot.
- `firmware/host/tests/wheel_id_test.cpp`: the wheel from scripted test widths. `wheel_id_run_test.cpp`: a whole run on the simulated robot, from Start to the open lock.

## Sources

| Short name | Document |
| --- | --- |
| Blaze | Matt Blaze, "Safecracking for the computer scientist", 2004 ([PDF](https://www.mattblaze.org/papers/safelocks.pdf)). Peer-level technical report; the design's method is its section 3.3.3 |
| Sparrows | Sparrows Vault Ops Manual, version 1.04.00, 2019, the manual of the first target ([product page](https://sparrowslockpicks.com/product_p/sdial.htm); the copy in the project files). Pages are the printed "PG." numbers |
| S&G guide | Sargent and Greenleaf, Mechanical Safe Lock Guide, 2006, models 6730, 6735, 6738, 6741 ([PDF](https://manuals.chudov.com/Sargeant-and-Greenleaf-Mechanical-Locks-Guide.pdf)). Pages are the printed numbers |
| S&G four-wheel | S&G, Operating and Combination Changing Instructions, Four Wheel Safe Locks, models 6631, 6643, 6651, 6731, document 630-653.5, 2003 ([PDF](https://classlocks.com.au/downloads/Safe%20Instructions/S&G%204%20Wheel.pdf)) |
| S&G Group 2 card | S&G dial combination lock operating instructions ([PDF](https://cdn.shopify.com/s/files/1/0647/2279/6780/files/Grp_II_S_G_Dial_Combination_Lock_Instr.pdf)) |
| S&G help | S&G help centre, "How do I open my mechanical spin dial lock" ([page](https://resources.sargentandgreenleaf.com/migration/knowledge/how-do-i-open-my-mechanical-spin-dial-lock)) |
| AMSEC | American Security, Operating Instructions, UL Listed Mechanical Locks ([PDF](https://cdn.shopify.com/s/files/1/0070/7919/8775/files/Combination-Instructions-UL-Listed-Mechanical-Locks.pdf)) |
| US 4,905,490 | "Lock combination decoder", patent issued 1990: a servo motor, an encoder and contact-point readings ([Google Patents](https://patents.google.com/patent/US4905490A/en)) |
| Moore | US 4,803,860, "Manipulation assistance device and method", R. L. Moore, 1989: a dial encoder and a display of contact points for a locksmith ([Google Patents](https://patents.google.com/patent/US4803860)) |
| Detection theory | S. H. Chan, ECE 645 lecture 1 notes, Purdue University, 2015, Example 3: the Bayes decision between two Gaussians of equal variance ([PDF](https://engineering.purdue.edu/ChanGroup/ECE645Notes/StudentLecture01.pdf)); R. Nowak, ECE 830 lecture 5, University of Wisconsin, 2011: the likelihood ratio test ([PDF](https://nowak.ece.wisc.edu/ece830/ece830_fall11_lecture5.pdf)) |
| Kaba-Mas | US 2005/0261804 A1, "Mechanical lock manipulation device and method", published 2005 ([Google Patents](https://patents.google.com/patent/US20050261804A1/en)) |
| Currie | L. A. Currie, "Limits for Qualitative Detection and Quantitative Determination", Analytical Chemistry 40, 1968, as summarised with its table by NIST ([NIST SP 958, pp. 164–166](https://nvlpubs.nist.gov/nistpubs/sp958-lide/html/164-166.html)) |
| IEEE 181 | N. Paulter, D. Larson and J. Blair, "The IEEE Standard on Transitions, Pulses, and Related Waveforms, Std-181-2003", IEEE Trans. Instrum. Meas. 53(4), 2004, which quotes the standard's definitions ([NIST copy](https://tsapps.nist.gov/publication/get_pdf.cfm?pub_id=31389)) |
| Tosi 2017 | D. Tosi, "Review and Analysis of Peak Tracking Techniques for Fiber Bragg Grating Sensors", Sensors 17(10):2368, 2017 ([MDPI](https://www.mdpi.com/1424-8220/17/10/2368)). Read to the end of section 3.3.1; its later sections were not reachable |
| Tosi 2012 | D. Tosi, M. Olivero and G. Perrone, "Performance analysis of peak tracking techniques for fiber Bragg grating interrogation systems", J. Microw. Optoelectron. Electromagn. Appl. 11(2):252–262, 2012 ([doi](https://doi.org/10.1590/S2179-10742012000200003)) |
| NIST outliers | NIST/SEMATECH e-Handbook of Statistical Methods, section 1.3.5.17, "Detection of Outliers" ([page](https://www.itl.nist.gov/div898/handbook/eda/section3/eda35h.htm)) |
| NASA handbook | NASA-HDBK-8739.19-4, "Estimation and Evaluation of Measurement Decision Risk", section 3.5 ([PDF](https://standards.nasa.gov/sites/default/files/standards/NASA/Baseline/0/nasa-hdbk-873919-4.pdf)) |
| Mosher | M. Mosher, A. Pryor and E. Huff, NASA Ames, "Evaluation of standard gear metrics in helicopter flight operation" ([PDF](https://ntrs.nasa.gov/api/citations/20020006173/downloads/20020006173.pdf)) |
| Design | [Design document](https://claude.ai/artifact/9Q9X86SykJi6WSMuqWM3oy), [dial speeds document](https://claude.ai/artifact/PdmwYNfszf2C1TBCoD49bp), [short back-off review](https://claude.ai/artifact/A9twsrgBMPyrWmCYFax1xD), `../firmware-architecture.md` |

The two patents are autodialers and are the closest machines to this robot. The lock makers' instructions are the authority on how a lock is dialed. Blaze and Sparrows are the authority on the manipulation method.

## Words and directions

- Wheels are numbered as the trade does: on an N-wheel lock the wheel next to the drive cam is wheel N and carries the last number. "On an N-wheel lock, the wheel directly behind the cam is usually considered wheel N" (Blaze p. 15). S&G: "Wheel number 4 carries the fourth number of the combination" (S&G guide p. 11).
- Turning left (counterclockwise) raises the number at the opening index. "Wheel #1 is dialed left when entering the combination, so numbers go from lower to higher as you turn the dial" (S&G guide p. 13). The firmware names directions by the numbers: toward higher numbers, toward lower numbers.
- **Left and right contact point: the sources conflict.** S&G: "the left contact area is detected by turning the dial to the right, and the right contact area is determined by turning the dial to the left" (S&G guide p. 7). Sparrows agrees: left 31, right 41 (p. 3). Blaze uses the opposite: "we would check the left contact point by dialing counterclockwise toward 10 and the right contact point by dialing clockwise toward 5" (p. 26). The firmware already follows S&G and Sparrows: `left` is the contact point toward lower numbers. Blaze's remarks about "the left" below are restated in the firmware's naming.

## The dialing sequence

Every source gives the same sequence for a three-wheel lock.

| Source | First number | Second | Third | Opening turn |
| --- | --- | --- | --- | --- |
| Blaze p. 15 | Left, "the fourth time" | Right, "the third time" | Left, "the second time" | "clockwise (to the right) slowly, until the lock bolt retracts and the dial will turn no further" |
| S&G Group 2 card | "left, past 45 three times stopping on the fourth time" | Right, third time | Left, second time | "right until dial comes to a complete stop" |
| AMSEC | "LEFT ... the 4th time" | "RIGHT ... the 3rd time" | "LEFT ... the 2nd time" | "slowly to the RIGHT (clockwise) until it stops" |
| Sparrows p. 10 | "4 CCW #" | "3 CW #" | "2 CCW #" | "1 CW (open)" |

The four-wheel lock adds one number at the front and keeps the opening turn: "turn the dial right (clockwise), stopping when the first combination number comes to the opening index the FIFTH time", then left the fourth time, right the third, left the second, then "Turn the dial slowly to the right until it comes to a positive stop, indicating the bolt has retracted" (S&G four-wheel).

**Rule for N wheels**, which all five sources fit:

1. The opening turn has one direction for the lock, the opening direction. It is toward lower numbers (right) in every source.
2. The last number is dialed against the opening direction. Directions alternate from there back to the first number. So the first number's direction depends on the wheel count: left for 3 wheels, right for 4.
3. Wheel k stops on its number the (N + 2 − k)th time the number comes to the index.

**Design change 1: one setting, not one per phase.** The design says "The direction of each phase is a setting, because the Sparrows manual is inconsistent about reset direction". The manual is consistent. Its counterclockwise reset parks all wheels before a graph or a combination (pp. 1, 4, 9). Its clockwise reset comes once, in "Graphing the Second Wheel" (p. 6): "Reset the dial by turning it CW for at least four complete turns stopping on 0", then "Turn the dial CCW going past your first graphed number once then stoping on the first graphed number". That clockwise reset is what lets the next counterclockwise turn carry only wheel 3 to its number. The firmware takes one lock-profile setting, the opening direction, and derives every other direction from rule 2. With a setting for each phase, a mix that parks the wrong wheels would give a run of wrong readings with nothing to show it. No downside found: none of the sources describes a lock that breaks rule 2.

### Why the sequence works, and its two limits

A wheel is carried only after the part behind it has turned far enough to meet its fly. On locks with movable flys "wheels are positioned at the same place whether rotated to the left or to the right" (Blaze p. 28). The fly's travel "is equal to twice the width of the fly plus the width of the associated drive pin. This is the optimum amount of fly travel which will allow use of every number on the dial" (S&G guide p. 12). So after a reversal the drive cam picks up wheel N when the dial comes back to the number where it left that wheel, one full turn later, and each further turn picks up one more wheel. S&G's own test shows it: the wheels are parked at 60, the dial is reversed, and "you might feel metal-to-metal contact on the 1st three turns of the dial, at 60 1/2, 61 and 61 1/2" (S&G guide p. 11). The rest of this section is my reasoning from those statements.

- **Travel of a Go to number.** To move wheel k after a reversal the dial turns N − k + 1 full turns, which picks up wheels N down to k, plus the part turn to the number. That is rule 3 in travel terms.
- **Limit 1: numbers close together.** If the part turn is nearly a whole turn, wheel k arrives next to the fly of wheel k − 1, and a pickup that comes early moves that wheel. S&G treats a pickup within 2 numbers of the last one as healthy (S&G guide p. 11), and its combination rules keep numbers apart: "Leave at least a ten number margin between adjacent numbers of the combination" (S&G guide p. 3); "Adjacent combination numbers should not be closer than five numbers to each other" (S&G four-wheel). Manipulation cannot keep that margin, because Mapping with a known wheel parked tests every number beside it (Blaze p. 29: "0–38–0, 2.5–38–2.5, 5–38–5"). A wheel moved by this is off by no more than the pickup tolerance, about 2 numbers. The simulator test will include a pickup tolerance, and the first on-target run checks it (see On-target checks).
- **Limit 2: fixed flys.** "Most modern Group 2 locks have movable flys; many direct-entry fence locks, however, have fixed flys and stop at slightly different positions depending on whether they were dialed from the left or the right" (Blaze p. 28, footnote 9). Mapping parks every wheel in one direction, so on fixed flys the numbers found for wheels that the combination dials the other way are off by the fly offset. The Sparrows manual does not say which flys the vault has. Phase 3 records where each wheel is picked up, which shows it. See "Open points".

## The four moves

| Move | Rule | Source |
| --- | --- | --- |
| Reset | Wheel count + 1 full turns, then on to the number. Ends with every wheel parked on the number. Direction: the first number's direction when a combination follows; against the opening direction when all wheels are read on one number, so that the turn to the contact region moves no wheel | Sparrows p. 1: "Reset the dial by turning it CCW at least four complete turns", then on to the first number. The lock makers count arrivals instead (table above), which is between N and N + 1 turns. The design's rule is the Sparrows one and is never shorter. Blaze maps a three-wheel lock "by rotating all wheels to the left four times" (p. 28), which is against the opening direction |
| Go to number | Direction from rule 2. Travel: N − k + 1 full turns plus the part turn to the number. A number equal to the one already under the index needs the full turns only | Rule 3 and "Why the sequence works" |
| Reading | `../firmware-architecture.md`, "One reading", with the start of each reading as "Short back-off" below sets it. The dial reaches the middle of the contact region by turning in the opening direction, less than one turn, so no wheel moves | Blaze p. 28: "measuring the relative fence depth by returning to the contact region" |
| Final turn | Rapid speed in the opening direction to the watch margin (1 number) before the contact region, then the watch speed through the watch zone. A hard stop in the zone means opened. The end of the zone without one means not opened. A last number in the contact region is handled as "Where the Final turn starts and where it must end" says | Dial speeds document, stage 6. "Turn the dial slowly to the right until it comes to a positive stop, indicating the bolt has retracted" (S&G four-wheel). Kaba-Mas relies on the same stop: "the lock had opened and the bolt was retracted preventing further movement of the lock dial" |

### How the Final turn sees the hard stop

**Design change 2.** The design says "Hard stop on a final turn: Result: opened" and does not say how the firmware tells a hard stop from a fault. Two ways were compared.

| Option | How | Result |
| --- | --- | --- |
| A. End the turn on a torque rise, as a reading does | The turn ends when the load has risen by a set amount, the stop rise, above the turn's own baseline | The lock sees less than the torque limit. The driver stays enabled and the run ends in Completing |
| B. Let the torque limit or the following error trip, and read it as opened inside the watch zone | The fault monitors stop the motor | Every opening puts the full torque limit on the lock, and the driver is switched off at the stop |

A is coded (`FinalTurn` in `moves.h`). The first code measured the rise from the reference tare value and put the stop halfway between the run's highest rapid-move load and the torque limit. Neither had a source. The research of 28 Nov changed the first and found no number for the second.

**Where the rise is measured from: the turn's own baseline.** The instruments the design follows for a reading all measure a contact from a value taken at the start of the same move (`../firmware-architecture.md`, "What ends a reading"):

- Klipper's load cell probe: "When a homing move starts the endstop tares itself with the current reading from the load cell. `trigger_force` is measured from that tare value." Its safety limit is separate and fixed: "the maximum absolute force, relative to `reference_tare_counts`" ([Klipper, Load Cell](https://www.klipper3d.org/Load_Cell.html)). The firmware's torque limit is that second value.
- Atlas Copco's tightening controller and the atomic force microscope's relative trigger do the same (quotes in "What ends a reading").

The baseline is the mean load over the first degree of watched travel past the reversal zone, the same rule as a reading (`kBaselineMdeg`). Until it is known, and always, the torque limit is the safety stop. On the wheel-pack model the watched travel runs at 30 mN·m, the drive cam alone, where a Reset that carries three wheels runs at 150 mN·m.

**How large the rise is: the run setting `fin_stop_unm`.** No source gives a number, and none gives a rule such as halfway. What the sources say:

- Keep it low, because the stop overshoots. Klipper: "Keep `trigger_force` low. The default is `75`g", beside a safety limit of 2 kg; "There is always some overshoot of this value when the probe collides with the bed, so be conservative. e.g. a setting of 100g could result in 350g of peak force before the toolhead stops. This overshoot will increase with faster probing `speed`, a low ADC sample rate" (same page).
- Take it from the machine's own data. Limits come from the process's own data (NIST 6.3.2, already decided for the cutoffs of a reading: short back-off review, item 5). Klipper's sensorless homing guide finds two settings by test on the machine, the most sensitive that homes and the least sensitive that homes with one touch, and takes "*minimum_sensitivity + (maximum_sensitivity - minimum_sensitivity)/3*" ([Klipper, TMC drivers](https://www.klipper3d.org/TMC_Drivers.html)). That signal is the driver's own load measure, not a load cell, so the one-third figure does not carry over.
- The design's own torque limit sits "above the worst case in normal running and below the damage limit", starting at 2 × the measured running torque, and "the factor 2 itself is unsourced" (design document, R11).
- Two robotics papers set a collision threshold from the collision-free signal's own variation ([Guo 2018](https://consensus.app/papers/details/w:79a96d68-3c63-446a-835d-921d829218ec/?utm_source=claude_code), [Wang 2026](https://consensus.app/papers/details/w:a62f817d-392d-44dc-abdb-ef76e9a84d88/?utm_source=claude_code)). Read as abstracts only; they are multi-joint arms, a loose fit.

The sources agree on the direction and on where the number comes from. They leave the value before any opening is logged open.

**How large the rise is: the rule once turns are logged (added 29 Nov, Stuart: "Yes" to writing it).** The stop rise has to stay above the load of a turn that meets no stop, and the sources above say to take it from the machine's own data and keep it low. Statistics gives the rule for a limit that a stated share of future values stays below, from a sample of past ones: the one-sided upper tolerance limit.

- The data. Every trial combination whose Final turn meets no stop reports its highest rise above the turn's own baseline, `peak_unm` of the `trial` event (added 29 Nov). That is the load that must not end a turn: on a wrong combination, the nose climbing out of the cam gate. Phase 8 alone gives up to 40 a run, so the data gathers by itself. Only turns on the same lock with the same watch speed and run current belong in one sample.
- The limit. NIST: "What interval guarantees that p percent of population measurements will not exceed an upper limit?", answered by Y_U = Ȳ + k1·s, with Ȳ and s the mean and standard deviation of the N logged rises and k1 from p, the confidence γ and N (Natrella's formula, [NIST e-Handbook 7.2.6.3](https://www.itl.nist.gov/div898/handbook/prc/section2/prc263.htm)). `fin_stop_unm` is set to Y_U, rounded up. Set no higher: "Keep `trigger_force` low" (Klipper, above).
- The coverage p. A run makes at most 96 Final turns: 16 trial combinations from the run's list and 80 in phase 8, its two passes of 40 (`procedures.md`, "Searching the last number", 8 Dec). A false "opened" in any of them ends the run with the lock shut. Holding that to 1 run in 20, the same 5% as the wheel count's critical level (Currie, "The smallest rise that counts"), needs p^96 ≥ 0.95, so p = 0.95^(1/96) = 0.99947 per turn (my arithmetic). It treats the turns as independent. With γ = 0.95 and p = 0.99947, k1 is 5.45 for N = 10, 4.54 for N = 20, 4.07 for N = 40 and 3.80 for N = 80 (Natrella's approximation as NIST gives it, my arithmetic). The laptop uses the exact factor from the noncentral t distribution, k1 = t′(γ; N − 1, z_p √N) / √N, which NIST gives beside the approximation because it "may give more accurate results for small values of N" (same page): 5.50, 4.56, 4.09 and 3.81. Until 8 Dec phase 8 had one pass, 56 turns and p = 0.99908. Here the approximation is the lower one, on the side that lets more turns end early. The code reproduces NIST's own example (1.8740 for N = 43, p = 0.90, γ = 0.99, and 4.4111 for N = 6). A test for an open in phases 4 to 7 (decision 2, once coded) adds Final turns; p is then worked out again from the new count.
- Normal data only. The k1 factor assumes normal data, and NIST warns that "If the distribution is not normal, tolerance intervals based on this assumption will not provide coverage for the intended proportion" ([7.2.6.4](https://www.itl.nist.gov/div898/handbook/prc/section2/prc264.htm)). The logged rises are first drawn on a normal probability plot: "the points should form an approximate straight line" ([1.3.3.21](https://www.itl.nist.gov/div898/handbook/eda/section3/normprpl.htm)). If they do not, the Box-Cox normality plot finds a transformation that does ([1.3.3.6](https://www.itl.nist.gov/div898/handbook/eda/section3/boxcox.htm)), and the limit is worked out on the transformed values. ISO 5479:1997, the standard on tests for departure from the normal distribution, agrees on the order: "it is recommended first to do a normal probability plot" (4.2), with plotting positions (k − 3/8)/(n + 1/4) (5.2), and "the level of significance has to be stipulated before the test is performed" (4.8); its tests "may be applied either to observed values or to functions of them, such as the logarithm" (1.5). The laptop judges the straight line with the Shapiro-Wilk test at 0.05, set before any turn is logged; NIST: "This test has done very well in comparison studies with other goodness of fit tests" ([7.2.1.3](https://www.itl.nist.gov/div898/handbook/prc/section2/prc213.htm)). It searches λ from −2 to 2, the range of NIST's Box-Cox plots; no source fixes a range, so that is judgment, and a best λ at either end counts as no transformation found. Box-Cox rises with the value, so the share of turns below the limit is the same on both scales and the limit is transformed back. When the rises are not normal either way, no limit is given and `fin_stop_unm` stays as it is. The limit that needs no assumption, the largest of N values, is no use here. NIST 7.2.6.4 gives it for two sides; for one side the largest of N values stays above a share p with confidence 1 − p^N, and for p = 0.99947 and γ = 0.95 that needs about 5,600 turns (my arithmetic).
- The ceiling. The limit must leave room for the overshoot below the torque limit: at least (1 + the load cell's latency in samples) × 13 mN·m between baseline + `fin_stop_unm` and the torque limit (calculation below). If Y_U leaves less, the stop and the climb-out cannot both be told apart and stopped in time at that watch speed. Every `trial` event carries `base_unm` (added 7 Dec), how far its turn's baseline lay from the reference tare value; the laptop takes the largest logged and the overshoot k × speed × (12.5 ms + `lc_latency_us`), with k the motor's stiffness at the run current. The watch speed is lowered, which shrinks the rise per sample in proportion, or the torque limit is raised within the damage limit (design document, R11).
- The bolt. On an opening the bolt slides before the stop, and that load is seen only on openings: on-target check 3. If it is above Y_U, a turn ends while the bolt is still moving. The robot then reports opened with the right combination and a stop short of where the bolt is fully back. That error costs less than a false "opened", so the rule is set by the turns that meet no stop, and check 3 says whether the bolt's load is below it.

**Calculation: how fast the load rises at the stop (my arithmetic).** The torque limit is checked on every sample before anything else, so an opening would end as a fault if the load passed the limit in the same sample as the stop rise. At the feed rate it cannot, because the stepper motor is itself a spring between the commanded angle and the dial.

- The motor's torque follows "T = - h sin ( ((π / 2) / S) θ )", with h the holding torque and S the step angle ([Jones, Stepping Motor Physics](https://homepage.cs.uiowa.edu/~dwjones/step/physics.html)). At small angles that is a stiffness of (π/2)(h/S). With h = 0.44 N·m at the rated current (motor data sheet, `motor_model.h`) and S = 1.8°: 22 N·m/rad, or 0.38 N·m/°. The design document uses the same formula.
- The motor is in series with the coupling, so the chain is never stiffer than the motor. With stand-in holder stiffnesses of 63 to 1,000 N·m/rad (design document, row "Your stepper motor (owned)"), the chain is 16 to 22 N·m/rad. The rig v2 dial holder's calculated stiffness replaces the stand-ins.
- At 0.75 number/s the commanded angle advances 2.7°/s × 12.5 ms = 0.034° per sample. The load at the stop rises at most 0.38 N·m/° × 0.034° = 13 mN·m per sample. A lower run current lowers it in proportion.
- With the model's baseline of 30 mN·m and torque limit of 300 mN·m, a stop rise of half the room leaves 135 mN·m: 10 samples between the stop rise and the limit. A stop rise of 20 mN·m leaves 250 mN·m: 19 samples.

The same figures bound a faster watch speed: speed ≤ room ÷ (0.38 N·m/° × (12.5 ms + the load cell's latency)). With 135 mN·m of room that is 7.8 number/s with no latency and 1.6 number/s with 50 ms, the example value of `../firmware-architecture.md`, "Torque limit". The dial speeds document's impact ceiling applies as well.

**What is coded.**

- `fin_stop_unm` set: that rise ends the turn.
- Not set: half the room between the baseline and the torque limit. The half is preliminary and has no source. It is kept as the starting value because the two ways of being wrong differ. Too high, and every opening puts more load on the lock and the gripper, and less room is left for a faster watch speed; the opening is still seen. Too low, and the load of the nose climbing out of the cam gate, or of the bolt sliding, ends the turn early: the robot reports opened when the lock is not, or reports the stop short of where the bolt is fully back.
- Every turn that meets no stop sends `peak_unm`, its highest rise above its baseline, in the `trial` event. Once enough are logged, `fin_stop_unm` is set to their upper tolerance limit (on-target checks 3 and 4; rule in "How large the rise is: the rule once turns are logged"). The laptop works it out (added 7 Dec): `python -m safecracker_dashboard.stop_rise` from `dashboard/`, given the runs of one lock (default `~/safecracker-runs`, which holds the run folders and the robot's copies in `robot-runs/`). It counts each turn once, groups the turns by watch speed, graduations and run current, and prints the limit and the room check or why there is none; `--out` writes the turns and the normal probability plot. The dashboard's screens do not offer it yet.
- On the simulator's wheel pack (7 Dec), 22 wrong combinations in two runs at 1 number/s and 900 mA rose 3.2 to 3.6 mN·m above a baseline of 30 mN·m. Two runs of the test gave limits of 3.57 and 3.62 mN·m, with 43 of 300 mN·m used with the overshoot. In a third the rises were not normal (one turn at 3.62 beside the others at 3.19 to 3.44, Shapiro-Wilk p = 0.036), and the rule gave no limit.
- On the simulated robot the Final turn of the right combination ends at 165 mN·m with the dial at 1.93; the model's hard stop begins at 2.1. With a wrong combination the watched travel stays below 40 mN·m (`trial_test.cpp`, `procedure_test.cpp`).

### Where the watch zone ends

The zone must reach the stop. Until the first opening the robot does not know where the stop is; after it, the lock profile holds the learned opening stop position (dial speeds document).

You asked what best practice is for a search like this (28 Nov). The sources agree: search the whole range the stop can be in, report "not found" as its own result, and shorten the search once the stop has been found.

- Machine-tool and printer firmware search for an end stop over the whole axis times a margin, never over a typical distance. Grbl: 1.5 × max travel, "Must be > 1 to ensure limit switch will be engaged" ([limits.c](https://github.com/gnea/grbl/blob/master/grbl/limits.c#L27)). Marlin: `1.5f * max_length` ([motion.cpp](https://github.com/MarlinFirmware/Marlin/blob/2.1.x/Marlin/src/module/motion.cpp#L2034)). Klipper: 1.5 × the axis range ([cartesian.py](https://github.com/Klipper3d/klipper/blob/master/klippy/kinematics/cartesian.py#L85)). LinuxCNC: "twice the overall range of the joint" ([homing.c](https://github.com/LinuxCNC/linuxcnc/blob/master/src/emc/motion/homing.c#L161)).
- LinuxCNC's rule for a continuous rotary joint is the closest to a dial: "set it to a little over one revolution" ([HOME_SEARCH_DIST](https://github.com/LinuxCNC/linuxcnc/blob/master/docs/src/config/ini-homing.adoc?plain=1#L163)).
- A search that finds nothing is an error, not a silent pass. Klipper: "No trigger on %s after full movement" ([homing.py](https://github.com/Klipper3d/klipper/blob/master/klippy/extras/homing.py#L119)). LinuxCNC G38.2: "If the probe state does not change before the destination is reached G38.2 and G38.4 will signal an error" ([g-code](https://github.com/LinuxCNC/linuxcnc/blob/master/docs/src/gcode/g-code.adoc?plain=1#L1499)). The `trial` event's `opened: false` is that result.
- Once the stop is found they search a short distance around it. Grbl's second pass is the pull-off distance × 5 ([limits.c](https://github.com/gnea/grbl/blob/master/grbl/limits.c#L30)); Marlin's is twice the bump distance ([motion.cpp](https://github.com/MarlinFirmware/Marlin/blob/2.1.x/Marlin/src/module/motion.cpp#L2078)). The learned opening stop position does the same here.
- Lock makers give the person no distance: "Turn the dial CW until the safe bolt retracts and comes to a hard stop" (Sparrows p. 1). The stop comes within one turn: "It will not be a full revolution of the wheel" (S&G help).
- S&G's own locks stop 11 to 26 numbers past the contact region: the contact area is "between #6 and #14" (S&G guide p. 12), the dial "should stop between 95 and 85" (S&G Group 2 card) and "should stop before reaching 80" (S&G help). No source gives the Sparrows vault's figure.
- The autodialer patents test for an open after every combination and give no travel: "After dialing each combination, the lock is checked to see if the lock will open" (Kaba-Mas).
- The dial speeds document assumed 4 numbers of bolt travel. It has no source for that figure.

One difference from those machines counts here: they home once in a session, and the robot makes a Final turn on every trial combination, so a longer zone costs run time. That made the default a trade-off for you. Decided 28 Nov (Stuart: "Whatever best practice is"): with no opening stop position and no `fin_past_mnum`, the zone is just under one turn. The options and their times are in "Decisions", item 1.

Five run settings give the zone and the stop (`firmware/README.md`, "Host protocol"):

| Setting | Meaning | Default and its source |
| --- | --- | --- |
| `fin_margin_mnum` | Final-turn watch margin: the zone starts this far before the contact region | 1 number. "The final turn runs fast to 1 number before the contact region" (dial speeds document, stage 6) |
| `fin_past_mnum` | The zone ends this far past the contact region while no opening stop position is known | Not set, which means just under one turn (decided 28 Nov). A lock profile for an S&G lock can set 26 numbers, the largest S&G figure above |
| `open_stop_mnum` | Opening stop position. With it, the zone ends the watch margin past it | Not set. The `trial` event of an opening gives it as `stop`, and the lock profile keeps it (dial speeds document: "The robot learns where the stop is the first time it opens the lock, and the lock profile keeps it"). The margin past the stop has no source: it is the same length as the margin before the region |
| `fin_mnps` | Final-turn watch speed | Not set, which means the measurement feed rate (dial speeds document: "the default stays at the measurement feed rate until the gripper design gives a calculated stiffness") |
| `fin_stop_unm` | Final-turn stop rise: the rise above the turn's own baseline that ends it | Not set, which means half the room between the baseline and the torque limit. Preliminary until turns are logged; then the upper tolerance limit of their `peak_unm`: "How the Final turn sees the hard stop" |

The contact region is the one phase 2 measured. During phase 1, which comes before phase 2, it is the one the run settings give: `cr_mid_mnum` plus and minus `cr_span_mnum`.

### Where the Final turn starts and where it must end

The Final turn starts from the last number, which can lie anywhere on the dial.

| Where the last number lies | What the Final turn does |
| --- | --- |
| In the contact region or in the watch margin before it | The rest of the zone is watched from there. Nothing is done at the rapid speed |
| Anywhere else | Rapid speed to the start of the zone, then the zone is watched |

- The rapid part is safe because the bolt can only move once "the cam gate moves under the lever nose" (Blaze pp. 9–10), and the dial speeds document plans it: "The final turn runs fast to 1 number before the contact region" (stage 6).
- The first code also watched the stretch from a last number inside the zone to the end of the zone before going round. That was my own caution and had no source; it is gone.
- **The whole Final turn stays 2 numbers short of one turn from the last number.** One turn after the last number the drive cam picks the last wheel up again, and the load steps up by that wheel's running torque: 40 mN·m on the model, more than a low stop rise. The 2 numbers are S&G's pickup tolerance (S&G guide p. 11).
- A lock whose last number obeys its maker's rule stops the dial before that point. The rule keeps the last number out of the part of the dial past the contact region: "the range of numbers allowable for the last combination is restricted, avoiding those that would position the last wheel gate too close to the cam gate. This region of the dial is usually called the forbidden zone" (Blaze p. 15); "Never select 0 - 20 for the final number" (Sparrows p. 11). On-target check 8.
- With a zone of a whole turn this rule sets the watched length: from the start of the zone round to 2 numbers before the last number. Over the 40 last numbers of phase 8 that is 56 numbers on average, not 100 (my arithmetic, a contact region 8 numbers wide).

### Short back-off

**Written.** Decided by Stuart on 28 Nov in the [short back-off review](https://claude.ai/artifact/A9twsrgBMPyrWmCYFax1xD), "Decided", items 1, 3 and 6. Before this step every reading started from the middle of the contact region.

**Where a reading starts.**

| Reading | Start | Source |
| --- | --- | --- |
| Repeat (kept for the median) | The reversal zone (1°) plus the free-running line before the contact point that this side's locating reading found | Dial speeds document, stage 5: "Start 4° before the known contact point (1° reversal zone + 3° free-running line)". The line is 5° to start with: "Phase 1 starts with a 5° free-running line, the preliminary value" (review, item 1) |
| Locating (first on each side of a position) | One hundredth of a turn more than a repeat, before the last position's contact point on that side | Dial speeds document, stage 5: "The first reading at a position starts 1 number (3.6°) earlier, because the contact point is predicted from the previous position" |
| Locating, when no contact point is known | The middle of the contact region | Blaze p. 26: "The contact point is determined by dialing from within the contact region outward" |

- No contact point is known at the first position of a run, after a hold, and after a locating reading whose fit was rejected. The last case covers a position whose contact region is so much narrower than the last one's that the load was already rising where the locating reading started: "A reading that meets the contact inside its free-running line is rejected and repeated" (dial speeds document, stage 5).
- A reading also starts from the middle when its lead is longer than the way from the middle to the contact point.
- Every reading ends at the same place as before: `cr_span_mnum` from the middle, or the stop rise.
- The locating reading is not one of the readings of the median. The review's item 3: "Every reading that goes into a median runs the same procedure. With the short back-off, the first, locating reading is discarded". A side therefore takes `n_read` + 1 readings.
- After a hold the side that was being read keeps its readings and takes a new locating reading from the middle.

**The cycle of variants.** The positions of a Mapping or a Narrowing take three lines in turn, by position: 3°, 5° and 8° (`rd_bo_lo_mdeg`, `rd_bo_mdeg`, `rd_bo_hi_mdeg`). This is Box's Evolutionary Operation: run "the best conditions of operation known at the time" with "a carefully planned cycle of minor variants" ([Box 1957](https://www.gwern.net/doc/statistics/decision/1957-box.pdf); review, item 6). `rd_bo_cycle` 0 turns the cycle off. The one position of phase 2 takes `rd_bo_mdeg`. Which line gives the smallest variance × time is worked out on the laptop from the logged readings.

**Run settings.** `rd_bo_mdeg` 5000 (0.001°), `rd_bo_lo_mdeg` 3000, `rd_bo_hi_mdeg` 8000, `rd_bo_cycle` 1. `rd_bo_mdeg` 0 is the long approach: every reading from the middle and no locating reading, which test T3 needs for its 10 long approaches a side. The shortest line is 1.5°, the shortest one the review refits a logged reading with; Start is refused below it (`under_limit:rd_bo_mdeg`).

**The reversal zone** in the lead is the state machine's (`DialUnits::reversalMdeg`): 1° with the angle sensor, and 1° plus the robot setting `rev_play_mdeg` (1.2° to start with) when the dial angle comes from the step count, because the step count moves at once while the dial waits for the windup and the play (firmware architecture; PR #102). The samples of that travel do not count for the fit, so the free-running line starts after it.

**The `reading` event** gains `s0`, the first sample of the reading's move (asked for by the dashboard); `bo`, the position's line in degrees; and `"loc":true` on a locating reading.

**On the simulated robot** (`machine_test.cpp`, `mapping_run_test.cpp`). Each repeat starts 6° before its contact point and the locating readings start from the middle; every reading is within 0.125 of a number. A whole run with the three lines in turn finds the gate at 53 as before. Time for one Mapping position on the model, whose contact region is 7 numbers wide, at 1 number/s and 1 rev/s (measured in the simulation):

| Readings kept per side | Long approach | Short back-off, cycle on |
| --- | --- | --- |
| 3 | 36.7 s | 34.7 s |
| 5 | 56.7 s | 47.6 s |

The saving is smaller than the review's 88 s to 45 s, which is for a contact region 10 numbers wide, where the long approach is 18°, and does not count the locating reading.

**A failure this adds.** The move to a locating reading's start is at the rapid speed and ends 1 number plus the lead before the last position's contact point. A contact region that is narrower than the last position's by more than that on one side would be met at the rapid speed. With the 3° line that is 2.1 numbers on a side. On the model a gate narrows the whole region by 0.75 of a number. On the vault this is on-target check 10.

### False contact points

**Written.** Decided by Stuart on 28 Nov in the [short back-off review](https://claude.ai/artifact/A9twsrgBMPyrWmCYFax1xD), "Decided", item 4: "Each reading goes 0.5° past the trigger, then a line check and a slope check run. The starting cutoffs are set at a 0.27% false-reject rate: rising-line RMS within 2.0× noise, and slope within 0.91× to 1.11× of this side's earlier slope, widened by the slope variation that T4 measures. Both are run settings."

**Why.** A rise that is not the contact also ends a reading and can be fitted: a drag bump, or one bad load cell sample. A bump tied to the dial angle comes back on every repeat, so the median keeps it. The checks follow Kalico's load cell probe, which "validates each tap's shape" and for which "Invalid taps are rejected (is_valid=False) and retried" (quoted in the review, "False contact points").

**What is coded** (`reading.cpp`, `Procedure::checkShape`).

| Step | Rule | Run setting |
| --- | --- | --- |
| Confirmation travel | The move goes on 0.5° past the sample that reached the stop rise. Those samples are not part of the fit | `rd_confirm_mdeg` 500; 0: none |
| Rising line | Fitted again to the samples from the contact point to the stop rise, as the review's script does. The fit's own rising line starts at the split with the smallest residual, which can lie a few samples before the contact point | |
| Line check | The RMS distance of the confirmation samples from the rising line, over the load cell noise, is at most 2.0. Otherwise the result is `line_check` | `rd_line_max` 2000; 0: off |
| Slope check | The rising slope over this side's earlier slope is 0.91 to 1.11. Otherwise the result is `slope_check` | `rd_slope_lo` 910, `rd_slope_hi` 1110; hi 0: off |
| Slope check with no earlier slope | The rising slope itself is inside the range of test T4. Until T4 has run the range is not set and such a reading has no slope check | `rd_slope_min`, `rd_slope_max`, µN·m per degree, not set |

- The noise is the load cell noise the run's tare measured, the figure of the `lc_noise` event. The review's cutoff of 2.0 was worked out against the load cell's noise of 0.11 mN·m. The `fit` event also sends the RMS distance of the reading's own samples from its two lines (`rs`), so the re-evaluation can compare the two.
- The earlier slope is the median of the rising slopes of the last position's kept readings on that side. Before a position is complete it is the first accepted reading's.
- A reading that a check rejects is handled as one whose fit was rejected: repeated, and after four in a row the robot holds with `reading_rejected`. A rejected locating reading is repeated from the middle.
- Each rejection has its own result in the `reading` event, and the `fit` event that follows carries what each check measured.
- The `read` command in Manual mode is unchanged: no confirmation travel and no checks.
- A reading now ends above the stop rise by the stiffness times the confirmation travel: 0.3 mN·m more at 0.55 mN·m/°, and 1 mN·m more at 2 mN·m/° (my arithmetic). The torque limit (`torque_lim_unm`) has to leave that room, or the confirmation travel ends in a `torque_limit` fault.

**On simulated readings** (`false_contact_test.cpp`: the review's cases through the firmware's own reading and fit; noise 0.11 mN·m, stop rise 2 mN·m, 0.75 number/s; 2,000 real contacts a case, 500 faulty readings a case).

| Case | Line check rejects | Slope check rejects |
| --- | --- | --- |
| Real contact, 0.55 mN·m/°, free-running line 3° or 17° | 0 of 2,000 | 0 of 2,000 |
| Real contact, 2 mN·m/°, line 3° | 0.15% | 0.60% |
| Real contact, 2 mN·m/°, line 17° | 0.40% | 0.75% |
| Drag bump 0.3° wide, 2.2 to 5 mN·m | 100% | 100% |
| Drag bump 1° or 3° wide, 2.5 mN·m | 2.8% and 1.0% | 100% |
| One bad sample, 2.5 or 10 mN·m | 100% | 100% |

The slope column holds each reading against the true slope, as the review did. On the robot the earlier slope is a measurement too. Against the median of three earlier readings the slope check rejects 0 of 2,000 real contacts at 0.55 mN·m/° and 2.55% at 2 mN·m/° (same test file). A rejected reading costs one repeat, about 3 s on the simulated robot; four in a row hold the run. This is an input for the planned re-evaluation of the cutoffs (review, item 6).

**On the simulated robot.** Every reading of a whole run passes both checks, and the run finds the gate at 53 as before (`mapping_run_test.cpp`). At one position every reading's dial went on 0.5° past the stop rise, and its `fit` line carries both lines and the line check's value (`machine_test.cpp`).

### Defer

**Written.** Decided by Stuart on 28 Nov ([dashboard design document](https://claude.ai/artifact/VrA8VVpLCVSadChkMRLEP4), "When a reading fails"): "Hold stays the default, and Defer is a run setting, off by default." The rule, option C of that section: "Logs the rejected reading, skips to the next position (Opentrons "Skip to next step", ABB TRYNEXT), and retries the deferred positions at the end of mapping, before the low point is found. Escalates to Hold after 3 consecutive rejected positions, or when a deferred retry fails". Defer is OpenPnP's word for a job that logs a failed step and carries on.

**What is coded** (`Procedure::deferPosition`, `afterPosition`). The run setting is `rd_defer`, 0 until the run sets 1.

| Case | With `rd_defer` 1 |
| --- | --- |
| A reading of a Mapping or Narrowing position, or of a test combination of Wheel identification, finds no contact point, or is rejected four times in a row | Event `deferred`. The position is left out and the run goes on with the next one |
| The third position in a row fails | The robot holds with `reading_rejected` at that position. The two before it stay deferred. Unhold takes the reading again |
| The last position of the phase is done and positions are deferred | Event `redo`. The deferred positions are dialed and read again, lowest first. Only then is the low point or the gate number worked out, or the tests compared: "Defers. Retries after the other two, before they are compared" (same document, "By phase") |
| A deferred position is read | Its `position` event, then `redone` with `ok` true |
| A deferred position fails again | `redone` with `ok` false, and the robot holds with `reading_rejected`. Unhold takes the reading again |
| A reading of the contact region (phase 2) fails | The robot holds at once, as with `rd_defer` 0: "Every later reading needs the contact region, because its travel has to reach the contact point" (same document, "By phase") |

- The count of positions in a row starts again only when a position is read. After the hold at the third position, a reading that fails again holds again.
- A position that is left out gives no contact points, so the locating readings of the next position start from the middle of the contact region, as after a hold. So do those of a position that is read again.
- A position that is read again takes the free-running line of its own place in the cycle of variants.
- A Mapping that is read again after `no_low_point` starts with nothing deferred.
- In Wheel identification (phase 6) a position is a test combination. Every test has the gate number as its `pos`, so `deferred` and `redone` also carry `wheel`, the wheel that test moves off the gate. The deferred tests are read again lowest wheel first.
- Phase 6 has two or three tests on a three-wheel lock. With three, the third to fail in a row holds. With two, both can be deferred, and the robot then holds when the first fails again: three failed tests either way.
- Tests that are dialed again after `wheel_unclear` start with nothing deferred.
- No Final turn comes before a failed reading is deferred or held: nothing tests for an open in phases 4 to 7 until on-target check 7 (decision 2).

**What it costs** (same document, "How each option plays out over the rest of the run").

- A cause that lasts, such as a gripper that slips, is seen at the third position and not at the first: two positions later.
- A cause that comes and goes, never three positions in a row, is seen at the end of the phase, when the first deferred position fails again: up to one Mapping later than with Hold.
- A position that is read again is measured up to one phase later than its neighbours. Its `redone` line marks it.

**Tests.** `procedure_test.cpp`, suite `Defer`, with scripted readings: each row of the table, the gate at a deferred position of the Mapping and of the Narrowing, the start from the middle, and for phase 6 a deferred test that is read again, the owner's own test deferred, a test that fails again, three in a row, and the tests dialed again after `wheel_unclear`. No reading fails on the whole simulated robot, so Defer has no test there.

## Phases

Counts are for a three-wheel lock with 100 graduations. Other dials scale the spacing: 40 Mapping positions per turn, and Narrowing in steps of one hundredth of a turn (my reasoning: a gate is a fixed part of the wheel, whatever is printed on the dial).

### 1. Trial combinations

Each combination in the run settings is dialed with the sequence above and ended with a Final turn. This is how the robot learns the opening stop position on a lock whose combination you know.

- The host sends the list before Start, one `trial` command for each combination, and empties it with `trials_clear`. The robot keeps it in memory, as it keeps the run settings.
- The list holds 16. No source sets a number; what the list must hold is known. The setup requirements limit it to "manufacturers' published factory defaults + his guesses only" (U8, reviewed 24 Nov). Makers publish one or two defaults for a lock: S&G's factory shipping combination is 50, and "If your factory set lock does not open on 50, it will undoubtedly open on 41" (S&G guide p. 2); Sparrows ships each vault with its own code "in the envelope" (p. 1). The rest is your guesses, and the dashboard's lock profile sets how many it lets you enter. The Dashboard thread has been asked for that number; the list will hold at least as many. Raising it has no real downside: 16 bytes of memory and of the run's saved settings for each entry.
- Start is refused when a combination does not have one number for each wheel (`trial_wheels`) or has a number that is not on the dial (`trial_out_of_range`).
- Each combination ends with a `trial` event: its numbers, `opened`, and the stop position when it opened.
- A hard stop ends the run: the dial stays at the stop, where the bolt is retracted, and the state machine goes to Completing, which switches the driver off.
- After a hold in the middle of a combination, the combination is dialed again from its Reset.

### 2. Contact region

Coded before this package: the readings at the middle of the contact region. This package adds the Reset the design asks for ("Parks all wheels, turns into the drive cam gate"). Every wheel is parked half a turn from the middle of the region, against the opening direction, and the dial then turns into the region the opening way. From there a reading, which travels no further than the contact region, moves no wheel (my arithmetic: after the Reset and the half turn back, the drive pin is about half a turn from the last wheel's fly on either side). On the simulated robot the three wheels of the model are still at the parked number after the readings (`trial_test.cpp`).

### 3. Wheel count

**Written.** S&G's technician procedure is the source (S&G guide p. 11): "Before beginning our diagnostics, it will be necessary to count the number of wheels in the lock ... Turn the dial right (clockwise) at least six times, stopping at 60 on the last turn." Then, turning left, the technician feels one pickup per turn as the dial passes 60: "you might feel metal-to-metal contact on the 1st three turns of the dial, at 60 1/2, 61 and 61 1/2. The fourth turn of the dial will reveal nothing. This most likely means you have a three-wheel lock", and "You should check another revolution of the dial to be sure you are not dealing with a four-wheel lock." US 4,905,490 starts the same way: "the first step is to rotate the dial to determine the number of wheels."

The technician listens for the pickup. The robot measures torque, so it counts the rises in running torque, as the design says.

**The moves.**

- Park: six full turns in the opening direction (S&G's right), on to the number opposite the contact region. S&G parks at 60 for contact points near 6 and 14.
- Count: six and a quarter turns the other way, watched. Turning against the opening direction cannot retract the bolt, whatever the wheels hold. The first turn carries no wheel, and each later turn carries one more. The extra quarter turn is where the dial slows down, so the sixth turn is at full speed to its end: with no acceleration setting a move slows down over at most a quarter turn.
- Speed: 0.4 rev/s, and never above the rapid speed. A pickup is located to compare it with S&G's 2 numbers (2 hundredths of a turn). A measurement is taken at a quarter of its tolerance or finer: ANSI/NCSL Z540.3 "requires that the measurement's 'test uncertainty ratio' or TUR, shall be greater than or equal to 4:1" (NASA handbook, section 3.5). Half a hundredth of a turn between samples, at the load cell's 80 samples per second, is 0.4 rev/s. The six and a quarter turns take 15.6 s. The dial speeds document timed this phase at the rapid speed, about 13 s less.

**The count** (`wheel_count.cpp`).

- The mean torque of each turn is taken over all its samples. What repeats every turn (drag ripple, and the nose passing through the cam gate once) is the same in every mean and drops out of the differences. The contact region is not left out, as an earlier version of this note planned: on the model it changes a turn mean by less than 0.1 mN·m, the same in every turn.
- A rise from one turn to the next that reaches the smallest rise (`count_rise_unm`) is a pickup. The count is the number of rises on consecutive turns from the first.
- Every turn after them must be level with the one before, and there is at least one: S&G's extra revolution. So six turns confirm 2, 3 or 4 wheels.
- A fall, a rise after a level turn, fewer than 2 rises or more than 4 is not a clear count. The run then goes on with the lock profile's `wheels`, and the `wheel_count` event carries `"meas":null`, which is the flag the design asks for (U6).
- With `count_wheels` 0 the run goes on with the profile's `wheels` whatever the turns show, and holds with the cause `wheel_count` when they clearly show another count: "A measured value disagrees with your override: hold, and ask on the dashboard" (design, U6). Resume goes on with the profile's count. The dashboard's answer can also be the measured count: `unhold` with `"wheels"` set to it (`Procedure::chooseCount`). Only the hold's two counts are accepted, and the `wheel_count` event is sent again with the count in use, so the run's log holds the choice.

**Where each wheel was picked up.**

- Each turn is also kept as 100 means, one per hundredth of a turn. The last turn, in which nothing is picked up, gives the drag ripple at each dial angle, and it is subtracted from the others. Comparing turns at the same angle of rotation is the practice for rotating machines: "Synchronously averaging periodic signals to increase the signal-to-noise ratio is a common practice" (Mosher). That the ripple repeats is an assumption until test T5 measures it. If it does not repeat, the subtraction adds noise and no offset.
- A pickup is placed at the first hundredth, within half a turn either side of the parked number, where the torque reaches the level halfway between the turn before and the turn after. IEEE 181 defines where a step happens the same way: the transition occurrence instant is "the first 50% reference level instant ... on the transition of a step-like waveform".
- The firmware reports the places (`pick` of the event) and does not judge them. S&G's limits, "between 60 and 62" and "within two numbers of the last contact", are for its own movable flys, and a lock with fixed flys picks up early by design (Blaze p. 28, footnote 9). The count is right either way: on the model with every fly offset by 10 numbers the turn means still rise three times, and the pickups are reported at 49, 39 and 29 for wheels parked at 59. What an offset means for the numbers found is the open point "Fixed or movable flys".

**The smallest rise that counts.** The rule is Currie's critical level for a difference of two measurements ("paired observations"): 2.33 × σ, where σ is the standard deviation of a turn mean when nothing is picked up, at a 5% chance of counting a rise that is not there. A real rise is found 95 times in 100 when it is at least 4.65 × σ (Currie, Table I). σ for this lock is not known until wheel counts are logged on it: the turns after the last pickup supply it, 2 or 3 per count. Until then `count_rise_unm` is 2 mN·m, the same value as a reading's stop rise. It is preliminary and has no source of its own. It is right if σ is 0.86 mN·m or less. The noise of one sample is 0.11 mN·m (design), which over the 200 samples of a turn gives 0.008 mN·m. Drift and changes in drag from turn to turn come on top and are not known.

**Size of the rise** (my arithmetic). S&G sets the wheel pack torque of its four-wheel locks "between 18 and 20 inch-ounces", "never ... less than 12" (S&G four-wheel). That is 127 to 141 mN·m, at least 85 mN·m. If each wheel carries an equal share (an assumption), one pickup adds about 21 to 35 mN·m, 10 to 17 times the preliminary smallest rise.

**On the simulated robot** (`count_run_test.cpp`; cam drag 30 mN·m, 40 mN·m per wheel, load cell noise 0.11 mN·m): turn means 30, 70, 110, 150, 150, 150 mN·m within 1 mN·m; count 3; each pickup within 2 numbers after the parked number, 59. A two-wheel and a four-wheel model are counted as 2 and 4 with the profile left at 3.

### 4. Mapping

**Written.** "40 positions, at intervals of 2.5 dial graduations (e.g., at 0, 2.5, 5, 7.5, 10, 12.5, etc). Each test is performed (on a three wheel lock) by rotating all wheels to the left four times, stopping at the number under test, and measuring the relative fence depth by returning to the contact region" (Blaze p. 28). Why 2.5 is enough: "The fence will usually partially lower into the gate even if it is too far away to drop far enough into it" (Blaze p. 28, footnote 8). Sparrows graphs "0, 2.5, 5, 7.5, 10, 12.5 etc to 100" (p. 4), and US 4,905,490 uses "positions separated by two and one-half integers".

**One position.**

- The 40 positions are the fortieths of a turn from 0, which is every 2.5 numbers on a dial with 100 graduations.
- Each position is a full Reset to the number, the turn into the contact region in the opening direction, then the readings on both sides. The position's contact points are the medians of its readings, and its width is the right one minus the left one.
- A wheel whose gate is known stays on its gate (phase 7). The position is then dialed as a combination, with the full sequence.
- Sparrows moves from one position to the next with a short turn: "Turn the dial CCW, STOP exactly on 2.5" (p. 4). The dial speeds document compared the two and kept the full Reset.
- **Design change 3: positions the reading itself would disturb.** When the number under test lies inside the travel of a reading, turning toward it would push the parked wheels. Blaze gives two ways (p. 26): take each side separately and go round between them, or, because such a number is in the forbidden zone for the last wheel, "the last wheel could simply be moved out of the way to a fixed position before readings are taken". The firmware takes the second: at those positions it dials the combination p, …, p, q, where p is the number under test and q is the number opposite the contact region. Wheels 1 to N − 1 sit on p and wheel N sits out of the way. The positions affected are those within the contact region setting (`cr_mid_mnum` ± `cr_span_mnum`) plus 2 numbers of pickup tolerance on each side: 6 of the 40 on the model. A last wheel that is already known sits on its gate and is moved the same way if its gate lies in that range.
- Each position sends a `position` event with the phase, the number under test, the number dialed on each wheel and both contact points.
- Kaba-Mas maps differently: one wheel at a time, in steps of 1 number, with the other wheels at park positions. The design follows Blaze, and nothing found here argues for changing it.

**The low point** (`low_point.cpp`).

- "at 'low points' in the wheel pack the range between the left and right contact points narrows" (Blaze p. 24). The width does not depend on which side a source calls left. Blaze notes that one side moves more than the other, and "Some locks will not show any changes in the right contact point at all" (p. 26, his naming). The width catches a change on either side.
- The high level of the graph is the median of the 40 widths.
- Whether the narrowest position is a low point at all. The lock sources read the graph by eye and give no number: the size difference must be "sufficient to detect unambiguously the gate location" (Blaze p. 27); the contact point "will move noticeably, perhaps by as much as one-half of a digit, but often by considerably less" (US 4,905,490); "a strong indication of a gate location" (Sparrows p. 5). The firmware uses the rule for labelling an outlier in the NIST handbook: "Iglewicz and Hoaglin recommend using the modified Z-score", 0.6745 (x − median) / MAD, "with MAD denoting the median absolute deviation", and "recommend that modified Z-scores with an absolute value of greater than 3.5 be labeled as potential outliers" (NIST outliers). The narrowest width is a low point when its score is above 3.5. The scatter comes from the same 40 widths, so the rule needs no value from a bench test.
- With none, the robot sends `low_point` with `"n":null` and holds with the cause `no_low_point`. Resume maps the wheel pack again. Holding and asking is the design's response to a measurement that fails (`../firmware-architecture.md`, "Conditions the procedure handles"); the lock sources do not cover a machine that finds nothing. Blaze's other procedure for such locks (section 3.3.4) is outside the design.
- Where the low point is. The low area is the run of positions next to the narrowest one whose width is at or below the level halfway between the high level and the narrowest width, and the low point is its centre. The run can pass through 0.
- Where that rule comes from (checked again on 29 Nov, after Stuart asked where the halfway level of phase 6 came from). No lock source gives a level: Blaze asks for "the center of the gate" (p. 28) and reads it from the graph. The rule is the centre of the full width at half maximum, a method from two other fields of measurement, so it is an analog and not a lock source:
  - Pulses over time. IEEE 181: a pulse's duration is "The difference between the first and second transition occurrence instants", each at the 50% reference level, and "The pulse center instant is the average of two instants used to calculate the pulse duration".
  - Peaks in a spectrum. Tosi 2017, section 3.1.2: a threshold is set below the maximum, and the peak "is estimated as the center of the inner bandwidth"; "The value X is often set to 3 dB", half the maximum, and "in this case the X-BW coincides with the evaluation of the center of the FWHM".
  - Measured against other methods. Tosi 2012 simulated a noisy peak and asked what signal-to-noise ratio each method needs for an error under 10 pm in 96% of trials (section IV.B): taking the highest point, "the minimum required SNR is 34.2 dB in the best case"; the middle of the half-maximum width "lays on a floor (19.4 dB – 24.4 dB)" for weak to medium gratings (κL 0.4 to 3); the centroid is better than the middle of the width only for the strongest gratings (κL above 9); and correlation with a reference shape of the peak is "by far the most efficient technique, since it requires the lowest SNR".
- What does not fit, and what it leaves open:
  - Both peak studies sample the peak densely (a 1 pm grid). A Mapping has one or two positions in a gate and a Narrowing about five on the model, so the centre comes in steps of half a position: 1.25 numbers in a Mapping and 0.5 in a Narrowing. Neither study varies the sampling step.
  - An asymmetric peak shifts the middle of the width: "the estimated wavelength is the center of the X-dB bandwidth and may differ from the Bragg wavelength" (Tosi 2017). A gate whose two edges differ would shift the gate number the same way.
  - The method that did best, correlation with a reference shape, needs the shape of a gate on this lock, which only a first Mapping and Narrowing of a known combination can give. On-target check 9 records those widths; with them the two methods can be compared on this lock.
  - The half level itself is those fields' convention. Nothing here derives it for a lock.
- What the rule does not catch (my arithmetic, for widths that scatter as a normal distribution): a score above 3.5 comes by chance at 1 position in about 4,300, so about 1 Mapping in 110 with no gate shows a low point. The Narrowing then has to show it again (about 1 in 400 by chance), and phase 6 tests it once more.

### 5. Narrowing

**Written.** "repeat the mapping procedure of the previous step at the eleven graduated dial positions ±5 from the identified low point" (Blaze p. 28). Sparrows does the same over 9 numbers (p. 9), and US 4,905,490 over "about a ten digit span".

- The 11 positions are whole hundredths of a turn, 5 either side of the low point rounded to the nearest hundredth. On a dial with 100 graduations they are whole numbers. Each is read as a Mapping position is.
- The gate number is the centre of the low area of the 11, by the same rules as the Mapping: Blaze's "to find the center of the gate" (p. 28). The high level and the scatter are the Mapping's, because most of the 11 positions lie in the low area and their own median is not a high level.
- With an even number of positions in the low area the gate number is a half number.
- If the narrowest of the 11 does not stand out below the Mapping's high level, the robot holds with `no_low_point`, and Resume maps again.
- The run sends `low_point` with `"ph":5` and the gate number (`Procedure::gate`), and goes on to phase 6.

**On the model.** The fence rests on wheel 3 (gate at 53). The contact region is 7 numbers wide and 6.25 with the gate under the fence.

- `procedure_test.cpp`, suite `WheelPack`, no motor and no noise: the Mapping is narrow at 52.5 and 55 and gives 53.75; the Narrowing is narrow at 51 to 55 and gives 53. With wheel 3 parked on 53 the next Mapping and Narrowing give 80, the gate of wheel 2. A four-wheel model, a lock that opens toward higher numbers and one with fixed flys give their gates too. After every position's readings the wheels are where the position dialed them.
- `mapping_run_test.cpp`, the whole simulated robot with load cell noise: the same widths within 0.125 of a number, and the gate number 53. Phases 2 to 5 take about 14.5 minutes of dialing at 1 rev/s and 1 number/s with one reading a side. The simulator's plain lock, which has one contact region whatever is dialed, ends in the `no_low_point` hold.

### 6. Wheel identification

**Written.** "we can measure the relative fence depth with three test combinations, one for each wheel. In each test combination, we dial the low point on two of the wheels but some number other than the low point on the wheel under test. We should measure a higher relative fence depth with the test combination that moves the largest wheel away from the discovered low point" (Blaze pp. 28–29). The Sparrows manual reads its one test the same way: "If the contact points still read low then it is the first wheel that is indicating #82. If it is high it will be the second wheel that is indicating #82" (p. 10).

**The test combinations.**

- One for each wheel whose number is not known yet, wheel 1 first. A known wheel stays on its gate (phase 7). So a three-wheel lock takes 3 tests for the first gate and 2 for the second: Blaze's N(N − 1) − 1 = 5 (p. 29).
- The wheel under test goes 10 hundredths of a turn from the gate number; the other unknown wheels go on the gate number. "the test number is spaced ten digits from the true number, i.e., 26 or 46" (US 4,905,490, quoted in an earlier step; the patent page returned an error when it was looked up again on 28 Nov). Moore moves it 10 too: the dial "continues 10 more increments to "86" displacing the wheel closest to the drive cam" for a gate at 76. Sparrows moves its wheel 12 (82 to 70, p. 10).
- Of the two numbers 10 away, the test takes the one whose nearest Mapping position was wider. With every wheel on one number, the Mapping measures the wheel the fence rests on, which is the wheel that owns the gate (Blaze p. 27: "No matter what position the other wheels are in, the relative fence depth is always determined by the same wheel"). So the wider side is where that wheel holds the fence highest, which gives its test the largest rise. My reasoning from that sentence; no source chooses a side.
- The last wheel's test takes the other number when the first lies within the travel of a reading (design change 3). Each test is dialed as a combination with the full sequence and read as a Mapping position: a `position` event with `"ph":6`.

**The rule.**

- The lock sources judge each test against two known levels: the low reading at the gate and the reading away from it. Moore: "if the low indication, i.e. "1.0", is lost and the display is frozen at about "5", then the gate 30 of wheel 26 was most likely aligned at "76"", and "If the reading now returns to reference, e.g. "5" , then gate 31 of wheel 27 was producing the contact shift". Sparrows: "still read low" or "high" (p. 10). None gives a number for where low ends.
- The firmware's two levels are the Narrowing's narrowest width (the gate) and the Mapping's high level (away from it). A test whose width is at or below the level halfway between them still shows the low point; above it, the test reads high.
- The halfway level is the decision rule with the fewest wrong calls between two known levels with the same normal noise, when both are equally likely and both errors cost the same: for H0: N(0, σ²) against H1: N(µ, σ²) the Bayes rule decides H1 when y > σ² ln η / µ + µ/2, and η = 1 in that case (Detection theory, Chan Example 3; it is the likelihood ratio test of Nowak). The assumptions and how well they hold here:
  - Same noise on both levels: both are widths of one position, read the same way. Holds as far as the reading noise sets the scatter.
  - Normal noise: an assumption until the vault's widths are logged (on-target check 9).
  - Equally likely: not quite. On a three-wheel lock one test in three is the owner's, so η = 2 and the level moves up by σ² ln 2 / µ. That is 0.0008 of a number on the model and 0.2 σ at the weakest gate the low-point rule passes (µ = 3.5 σ). The firmware leaves it at halfway.
  - Equal costs: not known. A wrong wheel costs a wasted phase 7 and phase 8, about 40 minutes on the model, and a run that ends unopened; a misread that leaves no owner or two costs a hold.
- An earlier version of this note sourced the halfway level to IEEE 181's 50% reference level. That standard places the instants of a step or pulse in a waveform; it does not cover sorting a reading between two levels, so it was the wrong source for this rule.
- The gate belongs to the one wheel whose test reads high. That wheel's test is also the widest, which is the choice that best fits the readings when exactly one wheel owns the gate (my arithmetic with the same normal model: comparing "wheel k owns it" with "wheel j owns it" comes down to whether test k is wider than test j). The halfway level adds the check that the other tests still read low. The run sends `wheel_id` with the gate number, the wheel and each test's width, keeps the number for that wheel and goes on to phase 7, or to phase 8 when only one number is left.
- No test reading high, or more than one, is not a clear result. The robot holds with the cause `wheel_unclear`, and Resume dials the tests again. Holding and asking is the design's response to a measurement that fails, as for `no_low_point`; the lock sources do not say what to do.
- Why a single halfway level and not the 3.5 modified Z-score of the low point. The gate has already passed that test. The tests ask a different question: is this width nearer the gate's width or the high level? On a graph with no scatter (MAD 0, the model without noise) a Z-score calls every width below the median low, so a test 0.01 of a number under the high level would read low.
- How often noise could mislead it (my arithmetic, for test widths that scatter as a normal distribution with the Mapping's scatter σ). A gate that barely passes the low-point rule lies 3.5 σ below the high level, so the halfway level is 1.75 σ from both. One test then reads the wrong way 4 times in 100. A wrong wheel needs the owner's test and one other wrong at once, about 3 in 1,000 on a three-wheel lock; one wrong test gives no owner or two, which holds. On the model with noise the gate is 0.75 of a number deep, every test lay 0.30 to 0.38 of a number from the halfway level, and the Mapping's widths scattered within 0.125.

**On the model.** `procedure_test.cpp`, suite `WheelPack`, and `wheel_id_run_test.cpp` on the whole simulated robot with load cell noise:

- The first gate, 53: the tests of wheels 1 and 2 read 6.25 and the test of wheel 3 reads 7, so 53 is wheel 3's.
- The Sparrows manual's example with lever #1, which opens on two numbers: 82 is wheel 3's, then 25 wheel 2's at a width of 0.5, "extremely close" (p. 6), and the first trial of phase 8 opens.
- A four-wheel lock and a lock that opens toward higher numbers open too.
- Fixed flys: see "Open points". A gate found first on a wheel that the combination dials against the Mapping's direction gives two high tests on the model, and the run holds with `wheel_unclear`.

### 7. Remaining wheels

**Written.** "instead of dialing all wheels to the same number when mapping the wheel pack, we must park the known wheel at its low point ... testing 0–38–0, 2.5–38–2.5, 5–38–5, and so on. We similarly park the previously mapped wheel at its known gate location when we narrow down the next wheel's exact low point and when we identify which wheel it is" (Blaze p. 29). US 4,905,490: "the dial is cleared and then turned to the known number for that wheel, and then back to the contact area".

- After each identification the run maps the wheel pack again with every known wheel on its gate, then narrows and identifies as before. The events are those of phases 4 to 6 (`ph` 4, 5 and 6); `n` of each `position` event shows the known wheels on their numbers.
- When every number but one is known, phase 8 searches the last one. A three-wheel lock takes two passes of phases 4 to 6, a four-wheel lock three, a two-wheel lock one.
- On the model with noise the whole run takes about 60 minutes of dialing at 1 rev/s and 1 number/s with one kept reading a side: about 19 minutes to the first gate, 1.3 minutes for its 3 tests, 22 minutes to the second gate, 0.8 minutes for its 2 tests, and 17 minutes for 15 trials of phase 8 with the whole-turn watch zone.
- Blaze's refinement for locks where the wheels cannot be mapped one at a time (section 3.3.4, repeated mapping) is outside the design.

### 8. Last number

"The combination of the final wheel is most efficiently discovered by a straightforward exhaustive search; there is no need to explicitly map its low points" (Blaze p. 29). Sparrows: "You test from 0-100 in 2 1/2 increments" (p. 9). Kaba-Mas: the last wheel "is parked at each of its dial positions and a test for open is done at each of the positions". US 4,905,490 maps the last wheel as well. The design follows Blaze and Sparrows: up to 40 trial combinations in a first pass and 40 in a second, each ended with a Final turn.

- The unknown number can belong to any wheel. The other numbers stay at their found values, and the unknown one is tried at 0, 2.5, 5 and so on.
- **A second pass (8 Dec).** When none of the 40 opens, the unknown number is tried again at the 40 places halfway between: 1.25, 3.75, 6.25 and so on. Locks open within "between ±.75 and ±1.25 in each dialed number, depending on the lock model" (Blaze p. 5), and S&G's R6730 is ±.75 (Blaze p. 6, note 1). Steps of 2.5 leave up to 1.25 between a gate and the nearest number tried, so on a ±0.75 lock 2 gate positions in 5 open on no number of the first pass. Both passes together step 1.25, within ±0.625. A lock of ±1.25 or wider, such as the vault, opens in the first pass as before. The cost falls on a run whose known numbers are wrong: it makes 40 more Final turns before it ends, about 50 minutes at the times in "Decisions", item 1. Reasons and the other options weighed: `procedures.md`, "Searching the last number".
- Every trial dials the whole combination from its Reset, as the run-time script of the dial speeds document counts it ("A trial combination on a 3-wheel lock: 4 + 3 + 2 turns plus a part turn to each number"). Leaving the earlier wheels in place between trials would be faster; it is not coded.
- The phase runs once phases 6 and 7 have given every number but one (`Procedure::know`). On the wheel-pack model, with 35 and 80 known, the 22nd trial (52.5) opens the lock, inside the model's dialing tolerance of the gate at 53 (`procedure_test.cpp`, suite `WheelPack`). After a whole run, with 80 and 53 found, the 15th trial (35) opens it. A model with a dialing tolerance of ±0.75 and the last gate at 54 opens on the 62nd trial, 53.75 of the second pass (`ATightLockMissedByTheFirstPassOpensInTheSecond`).

### Opening before phase 8

**Design change 4.** The lock can open during phases 4 to 7. The vault's installed lever opens on two numbers (Sparrows p. 6), and the manual says what happens then: "If while checking your contact points for the second wheel the points become extremely close the leaver has fallen into the gate: If you now rotate CW the VAULT will open." The design aborts on a hard stop outside a Final turn and holds on a reading that fails its checks.

The first draft of this change made a Final turn when a reading on the opening side found no contact point or was rejected, on the claim that this reading is the one that fails when the lever has dropped. No source gives that claim. The manual's sign is a narrow width, not a failed reading, and on the model with lever #1 the readings at 25 pass with a width of 0.5, against 6.25 at a normal gate (`procedure_test.cpp`, `WheelPack.TheSparrowsManualsLockWithLeverOneOpens`). Nothing tests for an open in phases 4 to 7 until on-target check 7 shows which sign the vault gives (decision 2). Until then such a lock opens on the first trial of phase 8, about 18 minutes later than it could (my arithmetic: the rest of phase 7's Mapping and Narrowing, 40 positions at the 22 minutes for 51, plus the tests). The result is the same.

## Dial slip check

**Written** (`slip_check.h` and `.cpp`, `Procedure::slipped`; 11 Dec). Nothing has run on a board or a lock.

**Why.** Stuart decided on 11 Dec that the dial holder will be a plastic press fit on the motor shaft, with software to catch a slip: "Put put something in software to catch drift and flagging error and if that starts happening, then we will go back and redesign." His idea: "use known contact point position as a registration for the gripper on shaft and monitor for slipping? Like if those start drifting, we know it's slipping". The angle sensor reads the motor's rear shaft, so a slip at either joint of the holder leaves the motor angle right and every dial number wrong by the slip. Before this check, only a stall or a hard-stop fault cleared the dial position (`../firmware-architecture.md`, "Dial position after a stall or a hard stop"); a slip with no fault went unseen.

**Why the contact points show a slip.** The contact region is a mark on the dial side of the holder. It "remains at about the same dial location regardless of the state of the wheel pack" (Blaze p. 26), because the drive cam is fixed to the spindle. A gate under the fence only narrows it: "at 'low points' in the wheel pack the range between the left and right contact points narrows" (Blaze p. 24), and on the vault "both the left and right contact points move in to each other" (Sparrows p. 5). One side can move more than the other, and "Some locks will not show any changes in the right contact point at all" (Blaze p. 26). A slip moves both contact points the same way by the same amount. A gate moves them toward each other or moves one alone, so both points moving the same way is the sign of a slip. The middle of the region is not used: where one side moves alone, a gate shifts the middle by half its narrowing.

**Comparable practice.** A machine that measures its position at the motor checks it against a mark on the load side. Yaskawa's fully closed loop servos compare the motor encoder with an encoder on the load and stop with alarm A.d10, "Motor-Load Position Deviation Overflow": "There was too much position deviation between the motor and load during fully-closed loop control." One listed cause is "an error in the connection between the load (e.g., stage) and external encoder coupling" ([Yaskawa Σ-7S SERVOPACK product manual, alarm list and alarm causes](https://www.yaskawa.eu.com/_downloads/download_d5575)). Trinamic's motion controllers latch the motor position at a reference switch "for consistency checks on-the-fly" ([TMC5130A datasheet](https://cdn.sparkfun.com/assets/8/f/b/2/e/TMC5130_datasheet.pdf), sections 1.9 and 14.4). A metrology lab watches a check standard the same way: "Bias and long-term variability are controlled by monitoring measurements on a check standard over time" ([NIST e-Handbook 2.2.2](https://www.itl.nist.gov/div898/handbook/mpc/section2/mpc22.htm)). The Kaba-Mas autodialer patent mentions only that "slippage of the belt may be tracked throughout the program" ([US 2005/0261804 A1](https://patents.google.com/patent/US20050261804A1/en)). No source found describes a slip check on contact points. Using the two contact points' directions is my reasoning on the sourced lock behaviour above.

**The rule.**

1. The reference of each contact point is its median over the run's first 41 positions: phase 2 and the first Mapping, which goes round the whole dial. Its scatter is the median absolute deviation (MAD) of the same positions, so a few gate positions do not change it.
2. Every later position is compared with the reference. It stands out on a side when its modified Z-score, 0.6745 (x − median) / MAD, is beyond 3.5: Iglewicz and Hoaglin's outlier rule, as the NIST handbook gives it (NIST outliers), the rule the low point already uses.
3. A slip is a position that stands out on both sides in the same direction. When the reference is set, the 41 positions that set it are checked too, so a slip inside them can still show.
4. The comparison is always with the reference, not with the position before. Small slips that add up show once their sum stands out.
5. The smallest scatter used is 0.032°, the resolution of the coarser angle source (the step count at 16 microsteps, 0.1125°) as a standard uncertainty, 0.1125 / √12 ([GUM, JCGM 100:2008](https://www.bipm.org/documents/20126/2071204/JCGM_100_2008_E.pdf), F.2.2.1). A MAD of 0 would otherwise make any change stand out.

**What the robot does on a slip.**

1. Sends `dial_slip` with the size of the slip, each side's distance from its reference, and the limits.
2. Clears the dial position, as after a stall: `dial_zero` with `why` `dial_slip`.
3. Holds with `why` `dial_slip`. Unhold is refused with `dial_position_lost` until Set zero. Set zero is a Manual-mode command, so the way on is Stop, Set zero, then Resume.
4. Starts the phase again from its first position, because the positions read since the slip may lie in the wrong place. Positions from earlier phases were read before the slip, so they stay.
5. Takes a new reference after the Set zero. A by-eye Set zero sits a little apart from the last one, so comparing with the old reference would flag that difference.

**Feasibility** (`firmware/tools/slip_check_sim.py`: a three-wheel run of 108 positions; 2,000 runs per row for holds with no slip, 400 for each slip). The read-to-read scatter of one contact point on the vault is not measured yet. The model runs at 0.09° and at three times that, 0.27°, as stand-ins until the vault's runs give it.

| Scatter of one contact point | Slip caught after the first Mapping (every run) | Slip caught during the first Mapping (82 % or more) | Runs held with no slip |
| --- | --- | --- | --- |
| 0.09° | 1.0° (0.28 number) | 2.0° | 0 to 5.5 % |
| 0.27° | 1.0° | 2.0° | 0 to 1.5 % |

- The false holds come only from a lock whose right contact point never moves and whose second Mapping reads narrower throughout (an assumed 0.3°): the left side then stands out by itself, and the right side's noise decides. Wheels that are not perfectly round widen the scatter and remove them.
- Does a slip too small to catch matter? Stuart, 11 Dec: "If the slip doesn't stand out from normal scatter, then it probably wouldn't be introducing bias". On the vault that holds. The last-number search leaves a gate up to 0.625 numbers from a number tried, and the vault opens within ±1.25 or wider (`procedures.md`, "Searching the last number"), which leaves 2.25° for every other error. A slip of 1° after the first Mapping is caught. On a lock of ±0.75, which leaves 0.45°, a slip between 0.45° and 1° could cost the opening and go unseen.
- A slip before the reference is set is not lost: the rest of the run shares it, so the gates found and the numbers dialed move together and the lock still opens. Only the numbers reported for dialing by hand are off by it.

**What it does not catch.**

- Phase 8 reads no positions, so a slip during the search for the last number is not seen; the search then ends with every number tried and the lock shut.
- A slip smaller than the limits above.
- A slip of whole turns, which changes no dial number.
- A slip during a power cut before a resume: the reference is taken again after every resume.
- A Manual `position` cycle is not checked.

**On-target check.** Add to check 9 (a Mapping and a Narrowing of a known combination): record each `dial_slip` event and the `lim` it reports. With no slip, the logged contact points give the vault's scatter and show whether the right side moves at a gate. Those two inputs set the false-hold rate above.

## Decisions

Both are decided. They can be changed later.

**1. Length of the watch zone before the stop position is known. Decided 28 Nov: whole turn.** Stuart: "Whatever best practice is". This is the default of the run setting `fin_past_mnum`. Times are for the 40 trial combinations of phase 8 at 0.75 number/s, the dial speeds document's feed rate, on a contact region 8 numbers wide (my arithmetic). They count the watched travel only; the dialing before it is the same for all three.

| Option | Gain | Cost |
| --- | --- | --- |
| Whole turn (not set). What the sources above do | Finds the stop on any lock | 75 s per trial on average, 131 s at most; 50 minutes for phase 8 |
| 26 numbers past the contact region | 41 s per trial on average, 27 minutes | A lock whose stop is further round is reported as not opened with the right combination dialed, and the run ends without a result. Covers S&G's figures only |
| 4 numbers past: the dial speeds document's assumption | 17 s per trial, 11 minutes | The same failure on any lock whose stop is more than 4 numbers past, which includes S&G's own 11 to 26 |

Whichever you choose, the zone shrinks to the learned stop after the first opening: 12 numbers, 17 s, on the simulated lock. The Sparrows factory code is "in the envelope" (p. 1), so one trial combination with that code teaches the stop. The times also fall with the watch speed (`fin_mnps`), which stays at the feed rate until the gripper's stiffness is calculated (dial speeds document).

**2. When to test for an open during phases 4 to 7. Decided 29 Nov: wait for on-target check 7.** Stuart chose it on the card. Nothing is coded now. Brute-force autodialers, which try every combination, are left out of the comparison (Stuart, 29 Nov: "Should separate out brute force autodialers since they are checking everything"); that drops the alternative mode of US 4,905,490, "working through each possible combination from 00-00-00 to 99-99-99".

| Option | Gain | Cost |
| --- | --- | --- |
| Wait for on-target check 7 (chosen) | The trigger is taken from the vault's own data | Until then a lock that can open early opens on the first trial of phase 8, about 18 minutes later. The result is the same |
| A Final turn after a failed opening-side reading | No added time | No source says the reading fails when the lever drops; on the model it never fires |
| A Final turn at every position of phase 7 (Kaba-Mas) | Opens at the first position where it can | 53 positions at 20 to 47 s: about 18 to 42 minutes added to every run (my arithmetic) |

- Kaba-Mas is a manipulation device, and its open tests sit inside its manipulation steps: "As with the low point analysis 1204 the check for open … is performed at each sample point", and "for the high wheel analysis, a test for open … is conducted at each test point" (US 2005/0261804 A1). It maps one wheel at a time with the others at park positions, so each sample point is a whole combination. That fits phase 7, where the known wheels sit on their gates. It does not fit phases 4 and 5, where every wheel is parked on one number (Blaze p. 28) and only a lever that opens on fewer numbers can drop.
- Sparrows tests only on a sign, "the points become extremely close" (p. 6), and gives no number for it.
- US 4,905,490 and Moore (US 4,803,860) describe no test for an open during mapping (their Google Patents text searched 29 Nov).

## Open points

- **Fixed or movable flys on the vault.** Phase 3 shows it: on movable flys each pickup comes at the parked number, and S&G reads a pickup "ten to twelve numbers before" as a fly that is not moving (S&G guide p. 11). If the vault's flys are fixed, the numbers for wheels dialed against the Mapping direction need the offset. S&G gives the correction for its locks, 10 numbers (S&G guide p. 12). Nothing is coded for this until the first wheel count is logged. On the model with fixed flys, a first gate on wheel 3 is identified and the run opens, because phase 7 dials its Mappings as combinations; a first gate on wheel 2 (dialed the other way) gives two high tests, and the run holds with `wheel_unclear` rather than keep a wrong number.
- **Whether wheel pickups show in the torque.** The feasibility figure above rests on S&G's torque for its own locks and an equal share per wheel. The first logged wheel count on the vault answers it without a separate measurement.
- **A lock that opens with the last number past the contact region.** The wheel-pack model puts the hard stop at every dial position from 5.6 to 50 numbers past the contact point as soon as every gate is aligned and the dial turns the opening way, whether or not the dial has passed the contact region since. A real lock has to pass the region first (Blaze pp. 9–10). On the model, a Final turn from such a last number would start inside the model's stop, so the tests use combinations whose last number lies outside that part. The Integration thread has the finding; on-target check 8 covers the real lock.
- **Forbidden zone in phase 8.** The last number of a combination avoids part of the dial: "Do not set the fourth number between 0 and 20 if your lock uses a dial with the spindle splined on 50" (S&G four-wheel); "Never select 0 - 20 for the final number" (Sparrows p. 11). Phase 8 could skip those numbers when the unknown wheel is wheel N. The range differs by lock, so the firmware skips nothing.

## Decided items this package codes

These were decided on 28 Nov and are not reopened here ([short back-off review](https://claude.ai/artifact/A9twsrgBMPyrWmCYFax1xD)).

- False-contact checks as run settings: confirmation travel 0.5°, line check (RMS no more than 2.0 × noise), slope check (0.91 to 1.11 × the earlier slope), each with its own rejection reason. **Written**: "False contact points" above.
- Defer, a run setting, off by default: a failed reading is skipped and redone at the end of the phase; the robot holds after 3 in a row or a failed redo. The contact region reading always holds at once. **Written**: "Defer" above.
- Short back-off, a run setting, default 5°, with the long approach kept for test T3. **Written**: "Short back-off" above.

## What a checkpoint must hold

**Written** (`procedure_block.cpp`: `Procedure::save`, `accepts`, `restore`). It has not run on a board, and the state machine does not call it yet.

The Run storage package saves one block that this package defines (`ProcedureBlock`, `checkpoint.h`). The block is 626 bytes for any dial, of the 1,536 the checkpoint allows (`kProcedureBlockMax`), and its layout version is 1 (`kProcedureBlockVersion`).

**What a resume does.**

- "A run resumes at the first unfinished position" (firmware architecture, "Checkpoints and resume"). The block holds what finished positions and trial combinations gave. A position or a trial combination that was not finished is dialed again from its first move, and its readings so far are not stored. A wheel count that was not finished starts again with its park.
- The widths already read are stored, so a Mapping or a Narrowing goes on from the next position and not from its first.
- A hold the procedure was asking for is asked for again: Held "waits for Unhold" (firmware architecture, state table), and a power cut is not an Unhold. After a restore `step()` gives the same hold with the same cause. The `wheel_count` hold still offers both counts and sends the `wheel_count` event with the turns it measured.
- The positions Defer has left out are stored: "Deferred positions must survive a power cut: the checkpoint keeps their list, so a resume still redoes them" (dashboard design document, "When a reading fails").
- The run's list of trial combinations is stored, because the checkpoint's settings slots hold one value per named setting and the list is not one (agreed with the Run storage thread, 28 Nov).
- Not stored, and started as after a hold: the contact points the next locating readings start before, and the earlier slope of the slope check. The first position after a resume locates from the middle of the contact region, and its first accepted reading gives the slope again.
- Not stored: an opening stop position. An opening ends the run, so a run in hand has none.

**The three calls.**

- `save(block)`: whenever the motor is still.
- `accepts(block)`: the resume check "The procedure accepts its block" (run storage note, check 10). It changes nothing and does not read the settings, because the run's settings go back after it (check 11). `Procedure` is the `ProcedureCheck` that `planResume` takes.
- `restore(block)`: after the run's settings are back. False, with nothing changed, when `accepts` refuses the block or one of its dial numbers is not on the dial of the settings. `step()` then gives the first move of the unfinished position or trial combination, or the hold.

**Checks.** The block is stored data, so it is "checked and never asserted" (run storage note). `accepts` refuses a block when: the version or length is another one; the phase, wheel count, a flag or the hold is not a value the firmware writes; a dial number or a width is below 0 or at or above 1,000 numbers (the top of the `grad` setting); the place in the phase lies past its end; a deferred position lies past the end of the phase or, outside a redo, at or after the position that is due; the tests of Wheel identification are not one for each unknown wheel in order; fewer than two wheels are unknown in phases 4 to 6, or not exactly one in phase 8; a hold stands in a phase where the procedure never asks for it; the contact points are missing after phase 2.

**Layout**, version 1. All numbers little-endian; dial numbers and widths are 4-byte signed, in thousandths of a number.

| Bytes | Holds |
| --- | --- |
| 0 | Phase: 0 Trial combinations, 1 Contact region, 2 Wheel count, 3 Mapping, 4 Narrowing, 5 Wheel identification, 6 Last number, 7 done |
| 1 | The wheel count the run goes on with |
| 2 | Flags: 1 opened, 2 contact points known, 4 gate number known, 8 the phase is reading its deferred positions again |
| 3 | Hold being asked for: 0 none, 1 `reading_rejected`, 2 `no_low_point`, 3 `wheel_unclear`, 4 `wheel_count` |
| 4 | Which trial combination of the phase is due |
| 5 | Which position of the phase is due |
| 6 | Positions that failed in a row (Defer) |
| 7 | Tests in this Wheel identification |
| 8 to 15 | Deferred positions, one bit each, the phase's first position in bit 0 |
| 16 to 23 | The left and the right contact point of phase 2 |
| 24 to 43 | For each of 4 wheels: one byte, its number is known; then the 4 numbers |
| 44 to 67 | The Mapping's high level, its scatter, its low point, the middle number of the Narrowing, the gate number, the Narrowing's narrowest width |
| 68 to 227 | The 40 Mapping widths |
| 228 to 271 | The 11 Narrowing widths |
| 272 to 303 | Wheel identification: the wheels under test in order (4 bytes), whether each wheel is tested (4 bytes), each wheel's test width (4 numbers), the test number and the other test number |
| 304 to 352 | The last wheel count: the measured count (0 for none), whether each pickup was found (4 bytes), the parked number, the mean torque of the six turns in µN·m, the 4 pickup numbers |
| 353 to 625 | The list of trial combinations: the count, 16 lengths, 16 × 4 numbers |

**Tests** (`procedure_test.cpp`, suite `Block`).

- A simulated run on the wheel-pack model, with a wrong trial combination first, is saved at 21 of its 125 save points, from the first trial to the search of the last number. A second procedure restored from each block, on a copy of the lock as it stood, sends the same lines to the open lock as the run that was not interrupted.
- With scripted readings: an unfinished position is dialed again and the positions read before it count in the low point; an unfinished trial combination starts from its Reset; the list of trial combinations comes back; the `reading_rejected` and `wheel_count` holds are asked for again; deferred positions are read again, also when the cut comes during the redo; a block for another dial is accepted and then refused by `restore`.
- 9,000 damaged blocks, one to three bytes changed in blocks from six places of a run: each is refused, or restored and run on for 400 steps with no failed assertion.

**What it leaves to the state machine** (Integration thread): calling `save` at each save point and `restore` after `planResume` (run storage note, "What the state machine must call", items 3 and 5).

## On-target checks

None of these can be done before a board and a lock exist.

1. Wheel count on the vault: the torque rises once per turn for 3 turns and is level after. Record the size of each rise and the dial number of each pickup.
2. Pickup numbers in both directions: within 2 numbers of the parked number means movable flys.
3. A known combination as a trial combination: the Final turn ends at a hard stop inside the watch zone, below the torque limit, and the robot reports opened. Record the stop position, the highest torque, and from the samples the load while the bolt slides before the stop. That load should be below `fin_stop_unm`.
4. Wrong combinations: the Final turn passes the contact region without ending. Record `peak_unm` of each `trial` event, the highest rise while the nose climbs out of the cam gate. At least 20 turns, drawn on a normal probability plot, give the first upper tolerance limit for `fin_stop_unm` (k1 = 4.3); a whole phase 8 gives up to 40.
5. The same number dialed 10 times from different starting numbers, read back with the encoder: the spread of the stopping position.
6. Mapping positions beside a parked wheel (within 5 numbers): the parked wheel's readings do not change. This checks limit 1.
7. The vault with lever #1 and its combination known: phase 7's Mapping and Narrowing with the known wheel on its gate. Record each reading's result and the widths at and next to the second gate. This shows the sign of a dropped lever, a failed opening-side reading or a width far below the gate's, and decision 2's trigger is coded from it.
8. A known combination whose last number lies just outside the maker's forbidden zone (on the vault, 21): the dial goes round to the contact region at the rapid speed and meets nothing on the way, and the Final turn ends at the hard stop before the dial is back within 2 numbers of the last number. Record where it stops.
9. A Mapping and a Narrowing on the vault with its combination known: the 40 widths, their median and their median absolute deviation, how much narrower the region is at the gate, and whether the gate number found is the wheel's number. This gives the modified Z-score of a real gate on this lock, to compare with the 3.5 of the rule.
10. Short back-off on the vault: the left and the right contact point of every Mapping position, to see how much either one moves from one position to the next. The locating reading allows 1 number plus its lead. Also the first degree of each repeat's free-running line after the reversal zone: level, or still settling.
11. False-contact checks on the vault: the `fit` lines of every reading of a Mapping. The line-check values, the slope-check values and the spread of the rising slope from position to position give the cutoffs their first real data. With the combination known, each rejected reading is looked at: real contact or not. Also the highest torque of each reading, against the torque limit.
12. Wheel identification on the vault with its combination known: the width of each test, how far the owner's test is above the halfway level and the others below it, and whether the wheel found is the wheel that carries the number.
13. Defer on the vault: a Mapping, a Narrowing and a Wheel identification with `rd_defer` 1. How many positions were deferred, whether they came singly or in a row, and whether each one was read on its second try. This checks the reasoning Defer rests on, that a rejected fit is more often a one-off than a lasting fault (same document, "Physics and data").
14. Contact points with no gate under the fence. Stuart, 5 Dec: by hand on the vault he feels no contact points unless a gate is under the fence with levers #3 and #4, the unstepped ones (Sparrows p. 9), and does feel them with levers #1 and #2. Run the check with lever #4 installed, the standard three-wheel lever (Sparrows p. 8), and once with lever #1 for comparison. With the combination known, read the contact region with every wheel parked off its gate (as in phase 2) and again with the known wheel on its gate: 5 readings a side each, samples kept. The outcomes and what each means are fixed before the run:
    - Every reading gives a contact point that passes both false-contact checks: the contact is there but too light to feel by hand. Nothing changes.
    - The load rises by the stop rise but the line check rejects the reading: the nose climbs out of the cam gate within the confirmation travel. Record how far each rise lasts; the stop rise and `rd_confirm_mdeg` are run settings.
    - `no_contact` with the wheels off their gates and contact points with the gate under the fence: the fence holds the lever nose clear of the drive cam. Phase 2 and every Mapping position without a gate would then hold. How the procedure treats a position with no contact becomes a design decision, made from these samples.

## Pull requests

One step each: the four moves (merged, PR #62); phases 1 and 8 (merged, PR #74); phase 3 (merged, PR #87); phases 4 and 5 (merged, PR #90); the wheel count named on Unhold (merged, PR #92); the decided items, one step each: the short back-off (merged, PR #94), the false-contact checks with the fit details (merged, PR #99), Defer (merged, PR #109), Defer in phase 6 (merged, PR #113); phases 6 and 7 (merged, PR #101, from a thread of its own); the Final-turn stop rule (merged, PR #112, from the same thread); the procedure's block of the checkpoint (this step, PR #118).

What Defer changed outside the package's own files (the same PR takes the reversal zone of the short back-off from the state machine, asked for by the firmware thread: `DialUnits::reversalMdeg`, and `Machine::reversalMdeg` is its override):

- `settings.h` and `.cpp`: the run setting `rd_defer`.
- `protocol.h` and `.cpp`: `Reporter::deferred`, `redo` and `redone`, the three new events. For phase 6, `deferred` and `redone` take the wheel under test.
- `machine.h`: `reversalMdeg()` moves beside `mdegToMnum()` as an override.
- `../firmware-architecture.md`, "Conditions the procedure handles": the row for a rejected reading.
- `firmware/README.md`, "Host protocol", and `firmware/protocol/protocol.schema.json`.

What the Final-turn stop rule changed outside the package's own files: `protocol.h` and `.cpp`, the `trial` event's `peak_unm` and `base_unm` (`Reporter::trial`); `firmware/protocol/protocol.schema.json` and the `trial` row of `firmware/README.md`, "Host protocol".

What phases 6 and 7 changed outside the package's own files:

- `protocol.h` and `.cpp`: the `wheel_id` event (`Reporter::wheelId`); the `position` event can carry `"ph":6`.
- A run holds with the new cause `wheel_unclear`.
- `host/tests/mapping_run_test.cpp`: its first test now stops at the end of the Narrowing, because the run goes on.
- `dashboard/tests/test_simulator.py`, `test_a_whole_run_on_the_wheel_pack`: the run now has two Mappings, two gates and five test combinations before Complete. `dashboard/safecracker_dashboard/recorder.py`: the `ph` column of `contacts.csv` names phase 6.
- `../firmware-architecture.md`, "Conditions the procedure handles": one row, no owner found. `firmware/README.md`, "Status", "Host protocol" and the work package table, and `firmware/protocol/protocol.schema.json`.

What the false-contact checks changed outside the package's own files:

- `settings.h` and `.cpp`: six run settings, `rd_confirm_mdeg`, `rd_line_max`, `rd_slope_lo`, `rd_slope_hi`, `rd_slope_min`, `rd_slope_max`.
- `protocol.h` and `.cpp`: `FitReport` and `Reporter::fitDetail`, the new `fit` event.
- `machine.cpp`: `procStartReading` passes the confirmation travel to the reading; `procFinishReading` passes the reading's shape and the tare's noise to the procedure.
- `../firmware-architecture.md`, "What ends a reading": one sentence on the confirmation travel.

What the short back-off changed outside the package's own files:

- `settings.h` and `.cpp`: four run settings, `rd_bo_mdeg`, `rd_bo_lo_mdeg`, `rd_bo_hi_mdeg`, `rd_bo_cycle`.
- `protocol.h` and `.cpp`: `Reporter::reading` takes the line, the locating flag and the move's first sample; the `reading` event gains `s0`, `bo` and `loc`.
- `machine.cpp`, `procFinishReading`: one line, the move's first sample into the outcome.
- `machine_test.cpp`, `Production.OnePositionGivesBothContactPoints`: 8 readings instead of 6, and where each one started.
- `../firmware-architecture.md`, "One reading", step 4.

What the wheel count on Unhold changed outside the package's own files:

- `protocol.h` and `.cpp`: `unhold` can carry `wheels`, 2 to 4 (`Message::wheels`).
- `machine.h` and `.cpp`: `cmdUnholdWheels`, called for an `unhold` that names a count. It is refused with `wrong_state` outside Held and with `wheels_not_offered` in a hold with another cause or for a count that is neither of the hold's two.

What phases 4 and 5 changed outside the package's own files:

- `protocol.h` and `.cpp`: the `position` event gains `ph` and `n`; the new `low_point` event.
- A run holds with the new cause `no_low_point`.
- A run with no trial list no longer ends after the wheel count. `host/tests/helpers.h` gains `runUntilEvent`, and the whole-robot tests that waited for Complete after phase 2 or 3 wait for their event (`machine_test.cpp`, two tests of suite `Production`).
- `../firmware-architecture.md`, "Conditions the procedure handles": one row, no low point.

What phase 3 changed outside the package's own files:

- `machine.cpp`: a watched travel never runs faster than the rapid speed (`procStartWatch`). `machine.h`: `countsToUnm` is now part of `TorqueLevels`.
- `protocol.h` and `.cpp`: the `wheel_count` event. `settings.h` and `.cpp`: the run settings `count_wheels` and `count_rise_unm`.
- A run holds with the new cause `wheel_count` in the one case above.

What phases 1 and 8 changed outside the package's own files, as agreed with the Integration thread:

- `machine.h` and `.cpp`: the move kind `Watch`; in `tickProcedure` the start and the end of a watched travel; in `onSample` the hand-off of its samples past the reversal zone; `TorqueLevels` next to `DialUnits`, which now also gives `unmToCounts`; the `trial` and `trials_clear` commands (`cmdTrial`); one condition in `startAllowed`.
- `protocol.h` and `.cpp`: the two commands and the `trial` event. `settings.h` and `.cpp`: seven run settings.
- `machine_test.cpp`: two Production tests hold and stop the run after 9 s instead of 3 and 4 s, because a run now starts with the Reset of phase 2.
- `firmware/README.md`, "Host protocol", and `firmware/protocol/protocol.schema.json`.
