# Rig version 2 (Sparrows vault): task brief

Step 1 of the design process ([step-1-frame.md](../../design-process/step-1-frame.md)). Draft of 10 Dec 2026, for Stuart's OK. It frames the problem only: no shapes, sketches or new parts. Each item names its source or is marked **Assumed** or **Open**. Times are UTC.

**Summary.** Stuart asked on 10 Dec 17:29Z: "Let's start final sparrows specific gripper design". The process runs steps 1-3 once for the whole rig before any single part ([design-decision skill](../../../.claude/skills/design-decision/SKILL.md)), so this brief covers the rig; the gripper (the part that holds the dial) gets its own brief after the rig's step 3. "Cracker" is Stuart's first rig (version 1). Four questions (Q1-Q4) are asked; everything else is sourced or assumed below.

Who set each decision ([design-process README](../../design-process/README.md), "Who set each decision"): **S** = Stuart asked for it or chose it, changed only after a case and his decision; **C** = Claude proposed it and Stuart accepted, changed for a compelling reason and reported.

## 10. Open items and assumptions

| # | Item | Status | Assumed until settled |
|---|---|---|---|
| Q1 | "Gripper" means the whole rig, or only the part that holds the dial? For the whole rig: 9 Dec 15:58Z, "the rig I want to design is the next prototype rig". For the dial part only: the same message says "universal gripper" for the dial part | Asked | The whole rig. If only the dial part, the rest of Cracker becomes a fixed constraint and steps 1-3 shrink to that part |
| Q2 | No vault trial of Cracker was found (breadboard stage 1 was running on 8 Dec). Stuart, 9 Dec 02:10Z: "Will see how well it does cracking safe". Wait for that trial, or go ahead? | Asked | Go ahead. Trial results that arrive later revise the requirements under change control; decisions that hinge on them stay open (project rule 4) |
| Q3 | Between sessions, does the rig stay at the vault or come off? What may it rest on or fix to, and what must stay unmarked? | Asked | It comes off for hand practice and lever swaps. It may rest on and clamp to the table or vault without marking them; no holes in either |
| Q4 | Do the electronics (breadboard now, carrier board later) and the Stop button ride on the rig? | Asked | No, they stay on the bench; the rig carries the motor, load cell, angle sensor board and cable anchors |
| O5 | Vault and table numbers: dial centre height above the table, dial diameter and depth, distance from the vault face, the vault's footprint | Open | Read from Cracker's Fusion design (v57, with the linked vault model) when Stuart's Mac is online; it was offline on 10 Dec. The printed Cracker fits the vault (Stuart 9 Dec 16:39Z), but its pegs were shaved by hand, so any number the shaving touched is checked against the print |
| O6 | Load cell model and capacity | Open | A TAL221-type beam load cell (5 Dec mounting analysis); capacity not recorded. Settled from its label or listing in step 2 |
| O7 | Which levers version 2 must open | Assumed | All four; levers #3 and #4 are the hardest case (lesson 8) |
| O8 | Room temperature; runs over the rig's life; schedule | Assumed | Indoors at home; tens of runs over months; no deadline stated. Step 2 sets numbers |
| O9 | Filaments on hand | Step 4 | Any of PETG, PLA, ABS, ASA, Nylon ([project instructions](../../project-instructions.md)) |
| O10 | The motor, load cell, bearings and 1-2-3 block are fitted in Cracker | Assumed | They move to version 2 once its parts are printed; no second set is bought unless Stuart wants both rigs working |

## 1. Mission statement

Let the existing firmware open the Sparrows vault, with any lever, in unattended runs, on a rig Stuart sets up without adjustment; step 2 sets the success rate and the error budget (the total angle and torque error the rig may add).

## 2. Version

- **This version (2):** "the next prototype rig that is a polished version of what I have now (specific to sparrows vault, doesn't need to be adjustable as a proof of concept but fully functional)" (Stuart 9 Dec 15:58Z, intent). On 10 Dec he called it "final"; this brief reads "final" as final for the Sparrows vault.
- **In:** everything mechanical between the dial and the table: drive, torque path, dial coupling, mounts for the owned sensors, location on the vault, cable anchors.
- **Out, unless Q4 says otherwise:** electronics enclosure, carrier board, Stop button mount.
- **Later versions:** "maybe a universal gripper, safe mount with magnets or something" (same message); the home safe ([project instructions](../../project-instructions.md)). Ideas, not requirements.

## 3. Place in the rig

| Neighbour | Crosses the joint |
|---|---|
| Vault dial | Torque both ways; dial angle; ideally no side or push load (the [design doc](https://claude.ai/artifact/9Q9X86SykJi6WSMuqWM3oy)'s early ideas M1, M2) |
| Vault body and table | The reaction to the dial torque; the rig's position relative to the dial |
| Electronics on the bench (assumes Q4) | Four motor coil wires; the load cell's bridge wires; the angle sensor's I²C bus (a two-wire digital link) |
| Stuart | Setting up; reading the dial numbers to set the dial position (`dial_zero`, [firmware README](../../../firmware/README.md)); removing |

## 4. Use through its life

Stuart is the only user, so this list replaces a stakeholder list (step-1 definition).
1. **Build:** print the parts and assemble them with the owned motor, load cell and angle sensor; one-time assembly set-up (such as the magnet gap) is allowed.
2. **Mount:** place the rig at the vault on a table, couple it to the dial, then set the dial position by reading the dial's number at the index mark.
3. **Run:** a whole run takes about 2 h (project file `dial-speeds/full_run_time.py`, run 10 Dec: 1.95 h at the 2.4 rev/s default rapid speed). Nobody watches it.
4. **Adjust for fit:** none (Stuart 9 Dec 16:39Z: "I really don't want to go down an unnecessary rabbit hole of making it adjustable", not a hard prohibition).
5. **Remove:** for hand practice and lever swaps (assumes Q3); the next setup must give the same readings.
6. **Store and repair:** store between sessions; reprint a part or swap a bought part.

## 5. Resources

- **Stuart's time:** spent on intent and real trade-offs (project rule 7). He does the measurements (rule 4), but calculation or lookup comes first (his 8 Dec rule).
- **Parts on hand:** STEPPERONLINE 17HS19-1684D double-shaft stepper motor; beam load cell (O6) with XFW-HX711 board at 80 samples/s; AS5600 angle sensor board with a 4 x 2 mm magnet; BTT TMC2209 motor driver; Arduino Nano ESP32; 12 V supply; two 5 x 16 x 5 mm ball bearings; a 1-2-3 block (a precision steel block); Cracker itself (O10).
- **Tools:** Bambu Lab X1C; Fusion (education license) through its MCP server; CalculiX for simulation (S, Stuart 10 Dec 00:57Z); a 600 dpi scanner for flat parts (used 8 Dec).
- **Budget:** Stuart declined a hard cap on 23 Nov; the [price survey](https://claude.ai/artifact/QbSBPGkbgPH65UuH9Y2AaH) is the yardstick.

## 6. Constraints

Layer 1 (every printed part): [cad/README.md](../../../cad/README.md), plus room temperature and filaments on hand (O8, O9). The rows below are layer 2 (the whole rig) and apply to every rig part.

| Constraint | Reason and source |
|---|---|
| Printed on the X1C or bought; no metal machining | Stuart's fabrication limits ([project instructions](../../project-instructions.md)) |
| A stepper motor drives the dial | S: Stuart's intent ([project instructions](../../project-instructions.md)) |
| Torque is read as the motor body's reaction on the load cell | C: architecture A, Claude's proposal of 23 Nov, tested first with architecture C as the fallback ([design doc](https://claude.ai/artifact/9Q9X86SykJi6WSMuqWM3oy), feasibility calculations); Stuart agreed to one load cell on 26 Nov. The firmware rests on it. With the stepper row, it fixes the sensing principle, so step 3 varies the mechanical layout |
| The angle sensor's magnet sits on the motor's rear shaft | S: Stuart's decision of 8 Dec ([breadboard-wiring.md](../../breadboard-wiring.md), dial angle sensor). It cannot see slip between motor and dial, which the design doc's early idea M7 (sensor on the dial side) avoided. Step 3 brings Stuart a case if that should reopen |
| The chips and pin map carry over: Nano ESP32, TMC2209, HX711, AS5600 | The firmware is written for them ([firmware/](../../../firmware/README.md)); the load cell's capacity is a firmware setting, so the load cell itself is not fixed |
| Fits the Sparrows vault only; fixed geometry unless a requirement shows a specific need | S: Stuart 9 Dec 15:58Z and 16:39Z |
| Fixed geometry comes from Cracker's vault and table numbers (O5) | S: Stuart 9 Dec 16:39Z, "we have the info from first prototype and can remeasure if needed" |
| Dial torque stays below the firmware's torque cap | Design doc R11: "well below" 0.575 N·m, the wheel-centre slip-test minimum for US federal-spec locks (FF-L-2937 §3.12.1); the Sparrows vault's own limit is unpublished |
| The torque path is stiff enough for the error budget | Lesson 1; step 2 sets the number |
| Printed parts near the motor take its body heat | PLA bends under load at 54 °C ([cad/README.md](../../../cad/README.md)); step 2 finds the motor's temperature |
| The dial's numbers and index mark stay readable with the rig mounted | Stuart sets the dial position by reading them (section 3) |

The design doc's early idea M3 says the reaction and alignment should reference the safe itself; Cracker and the vault both stand on a table (Stuart 9 Dec 16:39Z). Step 2 sets the allowed drift and stiffness; step 3 chooses the reference within Q3's answer.

## 7. What "done" means

1. The rig opens the Sparrows vault, with each lever, in unattended runs of the existing firmware.
2. Dial-angle resolution (design doc R1) and torque resolution (R6) are met, with the rig's share inside the step-2 error budget.
3. It sets up the same way every time, without adjusting or remeasuring, and the dial stays readable.
4. Movement under the dial's loads stays inside the step-2 budget ("kind of wobbly" no longer applies).
5. The motor and dial cannot slip against each other unseen.
6. The load cell survives a stall at full motor torque (design doc R5).
7. The rig cannot tip, slide or walk on the table during a 2 h run.
8. Readings stay the same after a run, after removal and storage, and over the planned number of runs.
9. It cannot harm the vault: torque stays under the cap, and side and push loads on the dial stay inside the step-2 limit.
10. Every printed part prints on the X1C at the settings step 4 gives it.

## 8. Lessons from Cracker, as problems seen

1. "Currently model is good for testing but seems kind of wobbly" (Stuart 9 Dec 02:10Z, project memory). Where and how much is not measured.
2. A printed fit was modelled without allowing for a corner radius, so mounts sat about 0.7 mm out of place (calculated in the Fusion review, 9 Dec); Stuart corrected it by hand.
3. Overlaps between parts in the model were not checked before printing; an interference check found them on 9 Dec.
4. The dial holder grips the shaft by friction alone, and with the sensor on the motor a slip would not show (project memory, 8-9 Dec).
5. Risk, not observed: the load cell's printed overload stop may sit farther away than the load cell bends at full load, so it may not protect it (fresh-context reviewer's estimate, 5 Dec: about 0.1 mm against about 1 mm; not checked).
6. A load ramp at reversals on the first rig: torque rising gradually after the dial changes direction (Stuart, 23 Nov, not verified). The design doc traces it to motor wind-up and play in the joints ("Reversal ramp").
7. Risk, not observed: motor leads can carry torque around the load cell (design doc early idea M6).
8. Vault lesson: by hand, Stuart feels no contact points off the gate with levers #3 and #4 (5 Dec). Claude's inference: the torque rise the rig must pass can be small.

## 9. Stuart's ideas

Candidates for step 3 unless he marks one binding:
- "polished version of what I have now" (9 Dec 15:58Z, intent).
- "I figured we'd probably use the original prototype at least for alignment and such" (9 Dec 16:39Z). Read as using Cracker's dimensions, from the same message's "we have the info from first prototype"; using Cracker as a physical fixture stays a candidate.
- "may have better result with more sturdy design" (9 Dec 02:10Z).
- From November, before this request: his push-only fork between the motor's arm and the load cell; the rolling version (a small ball bearing between two pins) is Claude's change ([design doc](https://claude.ai/artifact/9Q9X86SykJi6WSMuqWM3oy): "build your push-only idea with a rolling contact").
- Claude's proposal for the dial holder from 8 Dec (a clamping hub, [breadboard-wiring.md](../../breadboard-wiring.md)) stays open until step 3.
