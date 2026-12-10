# Sparrows dial gripper: task brief

Step 1 of the design process ([step-1-frame.md](../../design-process/step-1-frame.md)). Draft of 10 Dec 2026, for Stuart's OK. It frames the problem only: no shapes, sketches or new parts. Each item names its source or is marked **Assumed** or **Open**. Times are UTC.

**Project goal.** Stuart, 10 Dec 19:14Z: "I want this project to understand that's our current goal (polished prototype/proof of concept above)". "Above" is his 9 Dec 15:58Z intent (the coordinator's reading): "the rig I want to design is the next prototype rig that is a polished version of what I have now (specific to sparrows vault, doesn't need to be adjustable as a proof of concept but fully functional). Once that's all figured out, then down the road, expand to maybe a universal gripper, safe mount with magnets or something, etc".

**Scope.** Stuart, 10 Dec 17:29Z: "Let's start final sparrows specific gripper design"; 19:04Z: "It's dial holder. The whole thing is the safe cracker." So this brief covers the gripper, the part that connects the motor's front shaft to the vault's dial, as the first part of the polished prototype rig. The rest of the rig is Cracker (Stuart's first rig) today, and its other printed parts may be redesigned later for the same goal.

**Order of work, recorded.** The design-decision skill runs steps 1-3 for the whole rig before any part. The gripper goes first because Stuart asked for it and because gripper-to-shaft is one of the two clean interfaces in the agreed architecture (C, 9 Dec 16:00Z, [design-process README](../../design-process/README.md)): the gripper is designed to that interface, with Cracker giving today's numbers. Its step 2 sets what the gripper needs from the rest of the rig (how far off the dial's axis the shaft may sit) and passes it on as an interface requirement for the rig's later steps.

Who set each decision ([design-process README](../../design-process/README.md)): **S** = Stuart asked for it or chose it; changed only after a case and his decision. **C** = Claude proposed it and Stuart accepted; changed for a compelling reason and reported.

## 10. Open items and assumptions

| # | Item | Status | Assumed or planned until settled |
|---|---|---|---|
| O1 | Coupling (engaging the dial) and uncoupling each session | Sourced | Cracker must come off at least at every opening and every lever change: a lever change starts "After opening the safe door", and the lock is "mounted on the rear of the door" (Sparrows manual pp. 6-7). Claude's inference from the manual |
| O2 | No vault run of Cracker found (breadboard stage 1 running on 8 Dec) | Assumed: go ahead | Stuart asked to start. Cost: step 2 budgets the gripper's play without the reversal log (test T9) that a Cracker vault run would give; play stays "to be resolved" until then (project rule 4) |
| O3 | Dial numbers: diameter, depth, grip surface, the raised ring behind it, clearance to the vault face | Open | The manual gives no dial dimensions (searched 10 Dec). First source: Cracker's current gripper in Fusion, when Stuart's Mac is online (offline 10 Dec). Cracker's vault model has no dial ring (Fusion review, 9 Dec), so Stuart will likely measure the ring's diameter and its clearance to the dial |
| O4 | Motor front shaft: length past the front mount, round or with a flat | Open | Motor datasheet and Cracker's Fusion design, in step 2 |
| O5 | How far the shaft may sit off the dial's axis, offset and tilt, across setups | Open | A range, not one number: rig and vault are placed on the table at each setup (Stuart 9 Dec 16:39Z). Step 2 estimates today's range from Cracker's numbers and sets the limit the rig must meet |
| O6 | Shaft temperature over a 2 h run | Open | Step 2; the filament's heat deflection temperature (where a loaded bar starts to bend) must exceed it ([cad/README.md](../../../cad/README.md)) |
| O7 | Runs are unattended; tens of runs over months; indoors at home | Assumed | Step 2 sets numbers. Unattended matters: nobody would see a slip |
| O8 | The polished rig keeps the same motor and shaft | Assumed | Stuart 9 Dec 02:10Z: "Will eventually want to redesign cracker (3d printed parts) from scratch" names printed parts only |
| O9 | Filaments on hand | Open | Asked in step 4 |
| O10 | May the gripper mark the dial? | Assumed: no | It is Stuart's training lock |

## 1. Mission statement

Turn the Sparrows vault's dial with the motor, both ways, so that dial angle and dial torque reach the robot's sensors within the step-2 error budget (the total error allowed), on every setup, without fit adjustment unless a requirement shows a need.

## 2. Version

- **This version:** the gripper for the polished prototype rig (project goal, above).
- **Later:** "maybe a universal gripper" (same message). An idea, not a requirement.

## 3. Place in the rig

| Neighbour | Crosses the joint |
|---|---|
| Motor front shaft | Torque both ways; angle; the gripper's weight |
| Vault dial | Torque both ways; angle; side and push loads from misalignment |
| Load cell, through the motor body | Any side or push load at the dial becomes a twisting moment on the hung motor, which the load cell reads as false torque, once per turn if off-axis (design doc, early idea M1) |
| Angle sensor, on the motor's rear shaft | Sees the motor, not the dial: the gripper sits between them |
| Firmware | After each reversal, samples are skipped until the sensor has moved 1° ([firmware-architecture.md](../../firmware-architecture.md), backlash at reversals) |
| Stuart | Coupling; reading the dial at the OPENING index line (12 o'clock) and CHANGING line (11 o'clock) (manual p. 1) to set the dial position |

What matters for readings (Claude's reasoning, to be checked in step 2): a steady offset from play or twist shifts left and right contact points alike and cancels in the graph, which reads their gap. Readings suffer when lost motion (play plus twist) changes during a run, when it exceeds the firmware's 1° skip after a reversal, or when the gripper slips.

## 4. Use through its life

Stuart is the only user, so this list replaces a stakeholder list (step-1 definition).
1. **Build:** print it and fit it to the motor shaft; one-time assembly set-up is allowed.
2. **Couple:** bring Cracker to the vault on the table, engage the dial, then set the dial position by reading the dial (firmware `dial` command, [firmware README](../../../firmware/README.md)). So where the gripper sits around the dial does not matter; only its seating, play and twist must repeat.
3. **Run:** about 2 h (project file `dial-speeds/full_run_time.py`, run 10 Dec: 1.95 h at the default fast speed of 2.4 rev/s), reversing at every contact reading over 153 positions. A run ends by driving into the bolt's hard stop (manual p. 1).
4. **Uncouple:** open the door after a successful run, change levers or the combination, practise by hand (O1).
5. **Adjust for fit:** none unless needed (Stuart 9 Dec 16:39Z: "I really don't want to go down an unnecessary rabbit hole of making it adjustable if we didn't need to").
6. **Store and repair:** store with Cracker; reprint or swap it.

## 5. Resources

- **Stuart's time:** for intent and real trade-offs (project rule 7). He does the measurements (rule 4), after calculation or lookup (his 8 Dec rule).
- **On hand:** Cracker, with its current gripper; the vault and its manual.
- **Tools:** Bambu Lab X1C; Fusion (education license) driven by Claude through Autodesk's connector; CalculiX for simulation (S, Stuart 10 Dec 00:57Z).
- **Budget:** Stuart declined a hard cap on 23 Nov; the [price survey](https://claude.ai/artifact/QbSBPGkbgPH65UuH9Y2AaH) is the yardstick. Bought parts are allowed.

## 6. Constraints

Every printed part follows [cad/README.md](../../../cad/README.md) (printer limits and design rules), plus room temperature and filaments on hand (O7, O9).

| Constraint | Reason and source |
|---|---|
| Printed on the X1C or bought; no metal machining | Stuart's fabrication limits ([project instructions](../../project-instructions.md)) |
| Made for the Sparrows dial; fixed geometry unless a requirement shows a need | S: Stuart 9 Dec 15:58Z and 16:39Z |
| Works with the motor shaft and the Sparrows dial, within the misalignment limit step 2 sets (O3-O5); Cracker gives today's numbers | Stuart 9 Dec 16:39Z: "we have the info from first prototype and can remeasure if needed" |
| The angle sensor stays on the motor's rear shaft | S: Stuart's decision of 8 Dec ([breadboard-wiring.md](../../breadboard-wiring.md)). A slip at the gripper cannot be detected, so it must be prevented. It departs from the design doc's early idea M7 (sensor on the dial side) |
| Touches only the shaft and the dial | Anything else touching the motor body would carry torque around the load cell (design doc, early ideas M5, M6) |
| Readable OPENING and CHANGING index lines and dial numbers with the gripper on | Stuart sets the dial position by reading them (section 3) |
| Holds without slipping at the highest torque the motor can apply | Slip cannot be seen (row above). Load cases for step 2: running torque; the firmware's torque cap (design doc R11: start at 2x measured running torque, "well below" 0.575 N·m); the bolt's hard stop; the motor's 0.43 N·m holding torque on a fault (design doc) |

## 7. What "done" means

1. The gripper turns the dial both ways at every step-2 load case without slipping on the shaft or the dial.
2. Lost motion between shaft and dial fits inside the firmware's 1° skip after a reversal and changes by less than the step-2 budget over a run.
3. Misalignment (O5) adds no more false torque at the load cell, and no more side or push load on the dial, than step 2 allows.
4. It couples by hand the same way every time, seats fully, and leaves the index lines and numbers readable.
5. Readings stay the same after a 2 h run, after uncoupling and storage, and over the planned number of runs.
6. It leaves no mark on the dial.
7. It prints on the X1C at the settings step 4 gives it.

## 8. Lessons from Cracker, as problems seen

1. Foreseen, not seen: a slip at the gripper would go unnoticed, and the firmware README's skipped-step test still said a slip shows a following error (corrected in this change).
2. "Currently model is good for testing but seems kind of wobbly" (Stuart 9 Dec 02:10Z, about Cracker as a whole). How much is the gripper is not known.
3. A load ramp at reversals on the first rig (Stuart, 23 Nov, not verified). The design doc lists five possible causes; two involve the gripper: play (a flat stretch with no force) and twist (a longer ramp). Their size is unknown until the reversal log (test T9).
4. Input from the vault: by hand, Stuart feels no contact points with levers #3 and #4 unless a wheel's notch is under the lever (5 Dec). Claude's inference: the torque rise is small there, so false torque from misalignment (section 3) matters more.

## 9. Ideas in the request

None: the request names no concept. "maybe a universal gripper" comes after the current goal ("down the road"). Cracker's current gripper and Claude's earlier note on the shaft joint ([breadboard-wiring.md](../../breadboard-wiring.md), 8 Dec, a proposal still open) enter at step 3, after our own concepts. The gripper's concept is open, so step 3 runs in full ([step-3-concepts.md](../../design-process/step-3-concepts.md), per-part gate).
