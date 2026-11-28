# Dialing procedure: the moves and phases of a manipulation run

This note belongs to the Dialing procedure work package (`firmware/README.md`, "Working in parallel"). It gives the source of every dialing rule the firmware will follow in phases 1 and 3 to 8 of the design's "Manipulation procedure" (`../firmware-architecture.md`). Phase 2 and one reading are already written. Four findings need a change to the design. They are marked **Design change** and were sent to the Integration thread.

**Nothing here has run on a board.** The rules were checked against the documents below and against the simulated wheel pack, not against a lock. Written so far: the moves, phase 1 (trial combinations), the Reset of phase 2, and phase 8 (the last number). Phases 3 to 7 are not written yet, so nothing supplies phase 8 with the known numbers and a run ends after phase 2.

## Files

- `firmware/libraries/SafecrackerCore/src/safecracker/moves.h` and `.cpp`: `DialSequence` works out the turns that dial a number onto a wheel (Reset, Go to number, the turn into the contact region, the plan of a Final turn, and which Mapping positions a reading would disturb). `FinalTurn` says when a Final turn has met the hard stop.
- `procedure.h` and `.cpp`: the sequencer. It holds the run's list of trial combinations, dials each with the moves above, and asks the state machine for a watched travel (`ProcStep::Kind::Watch`) for the Final turn.
- `reading.h` and `.cpp`: one reading.
- `firmware/host/tests/moves_test.cpp`: the sequence checked against the lock makers' instructions and dialed on the simulated wheel pack (`host/sim/lock_model.h`).
- `firmware/host/tests/procedure_test.cpp`: the sequencer with scripted readings (suite `Procedure`), and carried out step by step on the wheel-pack model with no motor and no clock (suite `WheelPack`).
- `firmware/host/tests/trial_test.cpp`: trial combinations on the whole simulated robot, with the wheel-pack model as the lock.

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
| Kaba-Mas | US 2005/0261804 A1, "Mechanical lock manipulation device and method", published 2005 ([Google Patents](https://patents.google.com/patent/US20050261804A1/en)) |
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
| Reading | Unchanged: `../firmware-architecture.md`, "One reading". The dial reaches the middle of the contact region by turning in the opening direction, less than one turn, so no wheel moves | Blaze p. 28: "measuring the relative fence depth by returning to the contact region" |
| Final turn | Rapid speed in the opening direction to the watch margin (1 number) before the contact region, then the watch speed through the watch zone. A hard stop in the zone means opened. The end of the zone without one means not opened. A last number that already lies inside the zone is handled as "A last number inside the watch zone" says | Dial speeds document, stage 6. "Turn the dial slowly to the right until it comes to a positive stop, indicating the bolt has retracted" (S&G four-wheel). Kaba-Mas relies on the same stop: "the lock had opened and the bolt was retracted preventing further movement of the lock dial" |

### How the Final turn sees the hard stop

**Design change 2.** The design says "Hard stop on a final turn: Result: opened" and does not say how the firmware tells a hard stop from a fault. Two ways were compared.

| Option | How | Result |
| --- | --- | --- |
| A. End the turn on a torque rise, as a reading does | The turn ends when the load rises to a level between the run's highest running torque and the torque limit | The lock sees less than the torque limit. The driver stays enabled and the run ends in Completing. A wrong combination climbs out of the cam gate below that level, because the running torque the firmware already tracks is the highest torque of the run's rapid moves, and every rapid turn passes the cam gate (my reasoning; on-target check 4) |
| B. Let the torque limit or the following error trip, and read it as opened inside the watch zone | The fault monitors stop the motor | Every opening puts the full torque limit on the lock, and the driver is switched off at the stop |

A is coded (`FinalTurn` in `moves.h`). The level is halfway between the highest running torque and the torque limit. That value is preliminary and has no source; the first logged opening on the vault sets it.

- Both are measured from the reference tare value, as the torque limit is (`sampler.h`), and in both directions.
- The highest running torque is the highest load of the run's moves at the rapid speed so far. The state machine logs it on every such move, whatever the rapid speed setting. Every trial combination starts with a Reset, so a value is there before the first Final turn.
- On the wheel-pack model the running torque is 150 mN·m and the torque limit 300 mN·m, so the level is 225 mN·m. On the simulated robot the Final turn of the right combination ends at 228 mN·m with the dial at 1.83, where the model's hard stop is at 2.1. With a wrong combination no sample of the run is above 152 mN·m, the running torque of the Reset; the watched travel itself stays below 40 mN·m (`trial_test.cpp`, `procedure_test.cpp`).

### Where the watch zone ends

The zone must reach the stop. Until the first opening the robot does not know where the stop is; after it, the lock profile holds the learned opening stop position (dial speeds document).

- S&G locks stop 11 to 26 numbers past the contact region: the contact area is "between #6 and #14" (S&G guide p. 12), the dial "should stop between 95 and 85" (S&G Group 2 card) and "should stop before reaching 80" (S&G help).
- The stop comes within one turn: "It will not be a full revolution of the wheel" (S&G help).
- The dial speeds document assumed 4 numbers of bolt travel, a zone of 15 numbers. No source gives the Sparrows vault's figure.

This is a trade-off for you (decision 1 below).

Four run settings give the zone (`firmware/README.md`, "Host protocol"):

| Setting | Meaning | Default and its source |
| --- | --- | --- |
| `fin_margin_mnum` | Final-turn watch margin: the zone starts this far before the contact region | 1 number. "The final turn runs fast to 1 number before the contact region" (dial speeds document, stage 6) |
| `fin_past_mnum` | The zone ends this far past the contact region while no opening stop position is known | 26 numbers, the largest S&G figure above. Decision 1 |
| `open_stop_mnum` | Opening stop position. With it, the zone ends the watch margin past it | Not set. The `trial` event of an opening gives it as `stop`, and the lock profile keeps it (dial speeds document: "The robot learns where the stop is the first time it opens the lock, and the lock profile keeps it"). The margin past the stop has no source: it is the same length as the margin before the region |
| `fin_mnps` | Final-turn watch speed | Not set, which means the measurement feed rate (dial speeds document: "the default stays at the measurement feed rate until the gripper design gives a calculated stiffness") |

The contact region is the one phase 2 measured. During phase 1, which comes before phase 2, it is the one the run settings give: `cr_mid_mnum` plus and minus `cr_span_mnum`.

### A last number inside the watch zone

The Final turn starts from the last number, which can lie anywhere on the dial.

| Where the last number lies | What the Final turn does |
| --- | --- |
| Before the zone | Rapid speed to the start of the zone, then the zone is watched |
| Inside the zone, in the contact region or in the margin before it | The rest of the zone is watched from there. Nothing is done at the rapid speed |
| Inside the zone, past the contact region | The rest of the zone is watched from there. If no hard stop came, the dial goes on at the rapid speed to the start of the zone, most of a turn away, and the whole zone is watched |

- The third case exists because the bolt can only move once "the cam gate moves under the lever nose" (Blaze pp. 9–10): from a last number past the contact region the dial has yet to pass the region. Its first watched part should meet nothing on a real lock (my reasoning). It is watched all the same, so that no travel inside the zone is ever at the rapid speed.
- In the third case the dial turns more than one full turn in the opening direction before the zone ends, so the drive cam picks the last wheel up again near the end. On a lock that has opened, the dial stops before that or at that point (my reasoning: the fence is in the gates, so the wheel cannot turn). On-target check 8.
- Lock makers keep the last number out of this part of the dial: "the selection of the last number is usually constrained to about 80% of the dial" (Blaze p. 6); "Never select 0 - 20 for the final number" (Sparrows p. 11). Phase 8 tries every number, so the firmware must handle it.

## Phases

Counts are for a three-wheel lock with 100 graduations. Other dials scale the spacing: 40 Mapping positions per turn, and Narrowing in steps of one hundredth of a turn (my reasoning: a gate is a fixed part of the wheel, whatever is printed on the dial).

### 1. Trial combinations

Each combination in the run settings is dialed with the sequence above and ended with a Final turn. This is how the robot learns the opening stop position on a lock whose combination you know.

- The host sends the list before Start, one `trial` command for each combination, and empties it with `trials_clear`. The robot keeps it in memory, as it keeps the run settings. The list holds 16. That figure is a size in memory and has no source.
- Start is refused when a combination does not have one number for each wheel (`trial_wheels`) or has a number that is not on the dial (`trial_out_of_range`).
- Each combination ends with a `trial` event: its numbers, `opened`, and the stop position when it opened.
- A hard stop ends the run: the dial stays at the stop, where the bolt is retracted, and the state machine goes to Completing, which switches the driver off.
- After a hold in the middle of a combination, the combination is dialed again from its Reset.

### 2. Contact region

Coded before this package: the readings at the middle of the contact region. This package adds the Reset the design asks for ("Parks all wheels, turns into the drive cam gate"). Every wheel is parked half a turn from the middle of the region, against the opening direction, and the dial then turns into the region the opening way. From there a reading, which travels no further than the contact region, moves no wheel (my arithmetic: after the Reset and the half turn back, the drive pin is about half a turn from the last wheel's fly on either side). On the simulated robot the three wheels of the model are still at the parked number after the readings (`trial_test.cpp`).

### 3. Wheel count

S&G's technician procedure is the source (S&G guide p. 11): "Before beginning our diagnostics, it will be necessary to count the number of wheels in the lock ... Turn the dial right (clockwise) at least six times, stopping at 60 on the last turn." Then, turning left, the technician feels one pickup per turn as the dial passes 60. "The fourth turn of the dial will reveal nothing. This most likely means you have a three-wheel lock", and "You should check another revolution of the dial to be sure you are not dealing with a four-wheel lock." US 4,905,490 starts the same way: "the first step is to rotate the dial to determine the number of wheels."

The technician listens for the pickup. The robot measures torque, so it counts the rises in running torque, as the design says.

- Park all wheels opposite the contact region with a Reset in one direction. Turn 6 times the other way. Each turn after a pickup carries one more wheel.
- Take the mean torque of each turn, leaving out the contact region. Count the turns whose mean is higher than the turn before.
- The count is accepted when the rises come on consecutive turns from the first, each pickup lies within 2 numbers of the parked number (S&G's limit for a healthy fly), and the last two turns are level (S&G's extra revolution). Six turns confirm up to 4 wheels. Otherwise the profile's default count is used and the result is flagged, as the design says (U6).
- Size of the rise (my arithmetic). S&G sets the wheel pack torque of its four-wheel locks "between 18 and 20 inch-ounces", "never ... less than 12" (S&G four-wheel). That is 127 to 141 mN·m, at least 85 mN·m. If each wheel carries an equal share (an assumption), one pickup adds about 21 to 35 mN·m. The noise of one sample is 0.11 mN·m (design), so a rise 100 times smaller than assumed would still stand out. Drag ripple repeats every turn and cancels in a whole-turn mean.
- Speed: the rapid speed, but no faster than 0.4 rev/s, so that 2 numbers of dial travel hold 4 samples at 80 samples per second (my arithmetic).
- The smallest rise that counts is 2 mN·m, the rise that ends a reading. No source gives this figure. The first logged wheel count on the vault sets it.

### 4. Mapping

"40 positions, at intervals of 2.5 dial graduations (e.g., at 0, 2.5, 5, 7.5, 10, 12.5, etc). Each test is performed (on a three wheel lock) by rotating all wheels to the left four times, stopping at the number under test, and measuring the relative fence depth by returning to the contact region" (Blaze p. 28). Why 2.5 is enough: "The fence will usually partially lower into the gate even if it is too far away to drop far enough into it" (Blaze p. 28, footnote 8). Sparrows graphs "0, 2.5, 5, 7.5, 10, 12.5 etc to 100" (p. 4), and US 4,905,490 uses "positions separated by two and one-half integers".

- Each position is a full Reset to the number, then the readings.
- Sparrows moves from one position to the next with a short turn: "Turn the dial CCW, STOP exactly on 2.5" (p. 4). The dial speeds document compared the two and kept the full Reset.
- **Design change 3: positions the reading itself would disturb.** When the number under test lies inside the travel of a reading, turning toward it would push the parked wheels. Blaze gives two ways (p. 26): take each side separately and go round between them, or, because such a number is in the forbidden zone for the last wheel, "the last wheel could simply be moved out of the way to a fixed position before readings are taken". The firmware takes the second: at those positions it dials the combination p, …, p, q, where p is the number under test and q is the number opposite the contact region. Wheels 1 to N − 1 sit on p and wheel N sits out of the way. About 7 of the 40 positions are affected on a contact region 10 numbers wide (my arithmetic: the region, the travel past each contact point and 2 numbers of pickup tolerance on each side).
- Kaba-Mas maps differently: one wheel at a time, in steps of 1 number, with the other wheels at park positions. The design follows Blaze, and nothing found here argues for changing it.

### 5. Narrowing

- The low point is the Mapping position with the narrowest contact region: "at 'low points' in the wheel pack the range between the left and right contact points narrows" (Blaze p. 24). The width is right minus left, so it does not depend on which naming a source uses. Blaze notes that one side moves more than the other, and "Some locks will not show any changes in the right contact point at all" (p. 26, his naming). The width catches a change on either side.
- "repeat the mapping procedure of the previous step at the eleven graduated dial positions ±5 from the identified low point" (Blaze p. 28). Sparrows does the same over 9 numbers (p. 9), and US 4,905,490 over "about a ten digit span".
- The gate number is the narrowest of the 11. If several are equally narrow, it is the middle one (my reasoning).

### 6. Wheel identification

"we can measure the relative fence depth with three test combinations, one for each wheel. In each test combination, we dial the low point on two of the wheels but some number other than the low point on the wheel under test. We should measure a higher relative fence depth with the test combination that moves the largest wheel away from the discovered low point" (Blaze pp. 28–29).

- The other number is 10 away: "the test number is spaced ten digits from the true number, i.e., 26 or 46" (US 4,905,490). Sparrows uses 70 against 82 (p. 10). Of the two numbers 10 away, the firmware takes the one whose Mapping position was wider (my reasoning: it is further from any low point).
- Each test combination is dialed with the full sequence and ends with readings, not a Final turn.
- The wheel whose test gives the widest contact region owns the gate. If the widest does not stand clear of the others by more than the spread of the readings, the robot holds and asks, as it does for a rejected reading (my reasoning; the hold gets its own cause).
- For the second gate, only the wheels still unknown are tested, and on a three-wheel lock the last is known by elimination (US 4,905,490: "the third wheel is selected by process of elimination"). That is 3 tests, then 2, the N(N − 1) − 1 of Blaze's count (p. 29).

### 7. Remaining wheels

"instead of dialing all wheels to the same number when mapping the wheel pack, we must park the known wheel at its low point ... testing 0–38–0, 2.5–38–2.5, 5–38–5, and so on. We similarly park the previously mapped wheel at its known gate location when we narrow down the next wheel's exact low point and when we identify which wheel it is" (Blaze p. 29). US 4,905,490: "the dial is cleared and then turned to the known number for that wheel, and then back to the contact area".

Each of these positions is dialed as a combination with the full sequence. Blaze's refinement for locks where the wheels cannot be mapped one at a time (section 3.3.4, repeated mapping) is outside the design.

### 8. Last number

"The combination of the final wheel is most efficiently discovered by a straightforward exhaustive search; there is no need to explicitly map its low points" (Blaze p. 29). Sparrows: "You test from 0-100 in 2 1/2 increments" (p. 9). Kaba-Mas: the last wheel "is parked at each of its dial positions and a test for open is done at each of the positions". US 4,905,490 maps the last wheel as well. The design follows Blaze and Sparrows: up to 40 trial combinations, each ended with a Final turn.

- The unknown number can belong to any wheel. The other numbers stay at their found values, and the unknown one is tried at 0, 2.5, 5 and so on.
- Every trial dials the whole combination from its Reset, as the run-time script of the dial speeds document counts it ("A trial combination on a 3-wheel lock: 4 + 3 + 2 turns plus a part turn to each number"). Leaving the earlier wheels in place between trials would be faster; it is not coded.
- The phase runs once phases 6 and 7 have given every number but one (`Procedure::know`). They are not written yet, so today only the tests reach phase 8. On the wheel-pack model, with 35 and 80 known, the 22nd trial (52.5) opens the lock, inside the model's dialing tolerance of the gate at 53 (`procedure_test.cpp`, suite `WheelPack`).

### Opening before phase 8

**Design change 4.** The lock can open during phases 4 to 7. The vault's installed lever opens on two numbers (Sparrows p. 6), and the manual says what happens then: "If while checking your contact points for the second wheel the points become extremely close the leaver has fallen into the gate: If you now rotate CW the VAULT will open." The design aborts on a hard stop outside a Final turn and holds on a reading that fails its checks, and the reading on the opening side is the one that fails when the lever has dropped.

Rule: in phases 4 to 7, when a reading on the opening side finds no contact point or is rejected, the robot makes a Final turn from there before it holds. A hard stop means opened. Otherwise the hold goes ahead as now. Kaba-Mas tests for an open at every position instead; that is decision 2 below.

## Decisions for you

Both are setting defaults and can be changed later. The first option of each is what I will code unless you say otherwise.

**1. Length of the watch zone before the stop position is known.** This is the default of the run setting `fin_past_mnum`: 26 numbers past the contact region in the first row, 4 in the second. Times are at 0.75 number/s, the dial speeds document's feed rate, for the 40 trial combinations of phase 8 (my arithmetic).

| Option | Gain | Cost |
| --- | --- | --- |
| 35 numbers: covers the S&G figures | Reaches the stop on any lock that stops within 26 numbers of its contact region | 47 s per trial, 31 minutes for phase 8. A lock with longer bolt travel is still missed |
| 15 numbers: the dial speeds document's assumption | 20 s per trial, 13 minutes | On a lock whose stop is more than 4 numbers past the contact region the robot turns back before the stop and reports the right combination as wrong. The S&G figures are 11 to 26 |

Either way the zone shrinks to the learned stop after the first opening.

**2. When to test for an open during phases 4 to 7.**

| Option | Gain | Cost |
| --- | --- | --- |
| Only when the opening-side reading fails (Sparrows) | No added time | If such a reading passes every check, the run carries on and opens in phase 8 instead. Time is lost; the result is not wrong |
| After every position (Kaba-Mas) | Opens at the first position where it can | One watch zone per position: 20 to 47 s × 107 positions, 36 to 84 minutes per run |

## Open points

- **Fixed or movable flys on the vault.** Phase 3 shows it: on movable flys each pickup comes at the parked number, and S&G reads a pickup "ten to twelve numbers before" as a fly that is not moving (S&G guide p. 11). If the vault's flys are fixed, the numbers for wheels dialed against the Mapping direction need the offset. S&G gives the correction for its locks, 10 numbers (S&G guide p. 12). Nothing is coded for this until the first wheel count is logged.
- **Whether wheel pickups show in the torque.** The feasibility figure above rests on S&G's torque for its own locks and an equal share per wheel. The first logged wheel count on the vault answers it without a separate measurement.
- **A lock that opens with the last number past the contact region.** The wheel-pack model puts the hard stop at every dial position from 5.6 to 50 numbers past the contact point as soon as every gate is aligned and the dial turns the opening way, whether or not the dial has passed the contact region since. A real lock has to pass the region first (Blaze pp. 9–10). On the model, a right combination whose last number lies there therefore reports its stop at the last number itself. The Integration thread has the finding; on-target check 8 covers the real lock.
- **Forbidden zone in phase 8.** The last number of a combination avoids part of the dial: "Do not set the fourth number between 0 and 20 if your lock uses a dial with the spindle splined on 50" (S&G four-wheel); "Never select 0 - 20 for the final number" (Sparrows p. 11). Phase 8 could skip those numbers when the unknown wheel is wheel N. The range differs by lock, so the firmware skips nothing.

## Decided items this package codes

These were decided on 28 Nov and are not reopened here ([short back-off review](https://claude.ai/artifact/A9twsrgBMPyrWmCYFax1xD)).

- False-contact checks as run settings: confirmation travel 0.5°, line check (RMS no more than 2.0 × noise), slope check (0.91 to 1.11 × the earlier slope), each with its own rejection reason.
- Defer, a run setting, off by default: a failed reading is skipped and redone at the end of the phase; the robot holds after 3 in a row or a failed redo. The contact region reading always holds at once.
- Short back-off, a run setting, default 5°, with the long approach kept for test T3.

## What a checkpoint must hold

The Run storage package saves and restores one fixed-size block that this package defines. It holds: phase, position index and wheel under test; the contact region; the wheel count and whether it was measured; each found number with its wheel; the 40 Mapping results, the 11 Narrowing results and the test results of the wheel being worked on; the deferred positions; the learned opening stop position. About 545 bytes for any dial, inside the 1,024 bytes offered.

## On-target checks

None of these can be done before a board and a lock exist.

1. Wheel count on the vault: the torque rises once per turn for 3 turns and is level after. Record the size of each rise and the dial number of each pickup.
2. Pickup numbers in both directions: within 2 numbers of the parked number means movable flys.
3. A known combination as a trial combination: the Final turn ends at a hard stop inside the watch zone, below the torque limit, and the robot reports opened. Record the stop position and the highest torque.
4. A wrong combination: the Final turn passes the contact region without ending. Record the highest torque while the nose climbs out of the cam gate.
5. The same number dialed 10 times from different starting numbers, read back with the encoder: the spread of the stopping position.
6. Mapping positions beside a parked wheel (within 5 numbers): the parked wheel's readings do not change. This checks limit 1.
7. The vault with lever #1: the run notices the opening during phase 7.
8. A known combination whose last number lies in the watch zone past the contact region (on S&G's figures, 80 to 5): the first watched part meets nothing, and the Final turn ends at the hard stop after the dial has gone round. Record where it stops.

## Pull requests

One step each: the four moves (merged, PR #62); phases 1 and 8 (this step); phase 3; phases 4 and 5; phases 6 and 7; the decided items.

What this step changed outside the package's own files, as agreed with the Integration thread:

- `machine.h` and `.cpp`: the move kind `Watch`; in `tickProcedure` the start and the end of a watched travel; in `onSample` the hand-off of its samples and the log of the highest load of every move at the rapid speed; `TorqueLevels` next to `DialUnits`; the `trial` and `trials_clear` commands (`cmdTrial`); one condition in `startAllowed`; the reset of the logged load in `tickStarting`.
- `protocol.h` and `.cpp`: the two commands and the `trial` event. `settings.h` and `.cpp`: six run settings.
- `machine_test.cpp`: two Production tests hold and stop the run after 9 s instead of 3 and 4 s, because a run now starts with the Reset of phase 2.
- `firmware/README.md`, "Host protocol", and `firmware/protocol/protocol.schema.json`.
