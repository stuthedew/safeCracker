# What torque the lock can take

The robot cannot damage the lock by turning the dial too hard. Stuart decided this, and no published source contradicts it. So no requirement caps the torque on the lock. The firmware's torque limit and dial speed ceiling protect the rig's own parts instead.

This file keeps the decision and its evidence in one place, so no thread has to work the question out again. Two threads did, on 11 and 12 Dec 2026. Both read a lock specification's test level as the torque where damage starts.

## The decision

Stuart set it, so it changes only after a case is put to him and he decides (project rule 6). His words:

- 11 Dec 2026, 05:20Z: "We will not damage a safe with our little robot overpowering. We will at most break some plastics stuff on our rig"
- 11 Dec 2026, 05:34Z: "I don't care if the parts crack. can reprint. that's a fine failsafe. Only concern would be safe lock damage"
- 12 Dec 2026, 03:18Z, after the second misreading: "Didn't it make the same mistake that it thinks it can damage the lock."

Design and firmware work cite the decision and do not re-check it (design-decision skill, "Research questions", step 2). A new source or measurement that shows a lock damaged at or below the robot's torques is a case to bring to Stuart.

## How to read a lock specification's figures

A lock specification lists tests a lock must pass. A pass level, such as "shall not cause damage" or "must withstand" at a stated torque, is the least a compliant lock survives: a floor. It shows that a lock built to that specification survives that torque. It does not show where damage starts, and it says nothing about locks built to another specification or to none. Project rule 1 asks for this check on every sourced figure: the same physical scenario and the same kind of figure.

## The robot's torque

The **hard stop** is where the dial stops once the bolt has retracted, at the end of every opening (Sparrows manual, p. 1, step 5). A normal opening meets it at the slow measurement speed. Only a fault meets it at speed.

| Load | Peak torque | Source |
|---|---|---|
| Steady driving at the full run current, 1.68 A | 0.44 N·m, the motor's holding torque | [Motor drawing](https://www.omc-stepperonline.com/download/17HS19-1684D.pdf) |
| Fault: the dial meets a stop at speed, torque in the dial holder | Up to 1.2 N·m at 2.4 to 4 rev/s (holder 40 to 200 N·m/rad) | `firmware/tools/hard_stop_check.py`, section 2 |
| Fault: the same, torque on the lock side | Up to 2.8 N·m at 2.4 rev/s and 4.5 N·m at 4 rev/s, with the largest dial-side inputs tried | Same script, section 4 |

The model has no damping, which the firmware architecture treats as a working upper bound ("Torque limit"). The lock-side inputs, the dial's inertia and the stiffness of the spindle, cam and bolt, are unknown. 2.4 rev/s is the rapid speed before the robot has logged a running torque (`kRapidBeforeTorqueLogMrps` in `machine.h`), and 4 rev/s is the maximum dial speed setting (`docs/firmware-architecture.md`, settings table).

## The evidence on the lock

Both specifications were read in full on 12 Dec 2026.

| Source | What it says | Kind of figure | What it shows |
|---|---|---|---|
| [FF-L-2740B](https://ftp.sargentandgreenleaf.com/2740B/pdf/2740_Federal_Spec_FF-L-2740B.pdf) 3.5.6 | "When the bolt is in the open position, application of a torque of 50 inch-ounces (0.353 N-m) to the dial shall not cause damage to the dial, spindle or any other part of the lock" | Pass level at the hard stop | A compliant lock survives at least 0.353 N·m there |
| FF-L-2740B 3.6.2.1 | "When installed, the dial of a graduated dial must withstand a turning torque of 50 inch pounds" (5.65 N·m) | Pass level; what holds the dial is not stated | A compliant dial survives at least 5.65 N·m, 12.8 times the motor's 0.44 N·m |
| FF-L-2740B 4.6.3 | "the lock shall have the dial turned at 600 rpm for a period of not less than 8 hours" while locked | Pass test | A compliant lock survives long fast turning |
| [FF-L-2937](https://everyspec.com/FED_SPECS/F/FF-L-2937_19603/) 3.12.1 and 3.12.2 | "The wheel centers shall resist slippage when torqued to 5 inch-pound-force (lbf.in) (0.575 Newton meter (N.m))"; the test: "Mount each wheel so that it remains stationary" | Pass level for one wheel's own build, with the wheel held still | Nothing about the dial or the hard stop |

**Fit to our locks.** FF-L-2740B covers electromechanical locks that protect national security information (its 1.1). FF-L-2937 covers mechanical locks (its 1.1) and has no dial torque test. The Sparrows vault is a practice lock built to neither. Its manual gives no torque figure; it says "'Turn' the dial; do not 'spin' the dial" (p. 1). [Lockwiki's summary of UL 768](https://lockwiki.com/index.php/UL_768) (the standard itself is sold) lists no torque test and says the standard "does not test against forced entry methods".

**Break torque.** No source gives a torque at which a safe dial or lock breaks. Searched: the two specifications, the UL 768 summary, the Sparrows manual, Blaze (2004, *Safecracking for the Computer Scientist*, project files), and a web search on 12 Dec 2026 for dial and spindle break torque. Its hits were the same specifications and lock patents. The one "frangible spindle" patent, US 4,667,994 (Best Lock, 1987), is for door lever locksets, not safe dials.

**What it adds up to.** Every published figure is a floor. The robot's steady torque is above one floor (0.353 N·m at the hard stop) and below another (5.65 N·m on the dial), and its modeled fault impacts stay below 5.65 N·m. Torque above a floor is untested by that specification, not shown to cause harm. No source shows harm at any of the robot's torques, so nothing published contradicts the decision.

## What limits torque instead

- **The rig's parts that carry the torque,** such as the dial holder and the load cell. Stuart accepts a cracked printed part as the failsafe (05:34Z, above). Rig v2 design sets their limit: step 2 writes the load cases and step 4 sizes the parts (`docs/design-process/`).
- **The firmware's torque limit** sits below that limit and above the torque the lock needs to open. A lock built to FF-L-2740B needs at most 0.225 N·m to retract its bolt (3.5.6: "shall not exceed 32 inch-ounces (0.225 N-m)"). The Sparrows vault's figure is unpublished; the robot logs it.
- **A hard-stop speed ceiling,** if rig v2 design finds one is needed, comes from the same rig limit through section 3 of `firmware/tools/hard_stop_check.py`.
