# Task brief: rig v2

Rig v2 · Status: Approved by Stuart 12 Dec 2026

Design process step 1 (frame the task) for rig v2, the polished prototype. Stuart approved it on a decision card on 12 Dec 2026 at 02:12Z. No designs here. Stuart's words carry the day and UTC time of his message. Repository files are at main, commit 0bb4858. On 12 Dec, after that approval, item 6 gained his 11 Dec decision on lock damage, which the approved draft left out.

Terms: a **contact point** is the dial number where the lever meets the drive cam's slope, felt as a rise in torque (Sparrows manual p. 2). The **hard stop** is where the dial stops once the bolt has retracted, the end of every opening (manual p. 1, step 5). **Cracker** is Stuart's current rig, rig v1.

## 10. Open items and assumptions

- **Changed after approval:** item 3 no longer asks for a clean interface at the vault for a later safe mount. Stuart: "No swappable joint. This is designed only for sparrows vault proof of concept. Will start over for final" (12 Dec 04:12Z).
- **Settled (question 2): service life is not a major design criterion.** Stuart: "I think if we design it to be sturdy as it needs to be to solidly connect to everything and transmit the torque accuretely it will take care of itself. I wouldn't use life as a major design criteria either way. If it wears out we can address then" (12 Dec 02:06Z).
- **Settled (question 3):** the vault in Stuart's model `prototype.step` (named "Challenge Vault" there) is measured from his Sparrows vault. Stuart: "1. dial, 3.Yes." (12 Dec 02:09Z)
- **Settled, with his hedges (question 4):** the electronics stay on a breadboard, and the controller board is "maybe" left out of rig v2. Stuart: "the board I'm less sure how to answer. It will be semi-agnostic to rig. Once we get to the final design that is semi-proffesional-ish, I'd probably clean it up, but honestly, will be bread boarding. So maybe leave out controller board, but maybe version circuit itself because that's where we would tweak on breadboard. I don't want to be ordering multiple versions of the board to prototype. All that will be on breadboard. Ideally, any custom circuit board would be one and done" (12 Dec 02:09Z). My reading: rig v2 holds the motor, load cell and angle sensor, and cables join them to the breadboard beside it.
- **Assumed:** same motor, sensors and controller as now: the 17HS19-1684D stepper motor, a load cell read by an HX711 amplifier, the AS5600 angle sensor on the motor's rear shaft, and the Nano ESP32 (`docs/firmware-architecture.md` lines 13, 229, 241, 694, 1116). Basis: "a polished version of what I have now" (9 Dec 15:58Z).
- **Assumed:** rig and vault stand loose on the same desk, indoors. Basis: "My current prototype fits the sparrows vault with both sitting on a table" (9 Dec 16:39Z).
- **Assumed:** the rig comes off the dial before the vault door opens, since the dial is on the door (manual p. 8).
- **Open, for step 2 without Stuart:** runs, readings and hard stops per session, counted from the firmware procedure; the room temperature range.

## 1. Mission

Turn the Sparrows vault's dial and sense its torque and angle well enough to read contact points to a standard deviation of 0.13° or less (target R6, `docs/firmware-architecture.md` line 54), on Stuart's desk for days to weeks at a time, without harming the lock.

## 2. Version

- **In version 2:** everything that turns and senses the Sparrows vault's dial: "the next prototype rig that is a polished version of what I have now (specific to sparrows vault, doesn't need to be adjustable as a proof of concept but fully functional)" (9 Dec 15:58Z). Intent for where it leads (10 Dec 21:04Z): "the polished prototype should let us work towards a fully functional device that works with gui, and at the end, we will have a largely finished and working device with full features, but will only fit the sparrow vault. The "final" device is more about making it fit the generic safe and not be locked into sparrow vault. But only minor tweaks anticipated to actual functionality, software, etc anticipated".
- **Out of rig v2, "maybe":** the controller board (item 10).
- **Later versions:** "maybe a universal gripper, safe mount with magnets or something, etc" (9 Dec 15:58Z). Ideas, not commitments.

## 3. Place in the world

| Neighbour | What crosses |
|---|---|
| The vault's dial | Torque both ways and the dial's angle, through the dial holder (`docs/design/rig-v2/dial-holder/brief.md`) |
| The vault body and the desk | The motor's reaction torque goes to ground; the motor must stay in line with the dial. How: steps 2 and 3 |
| The electronics, on a breadboard beside the rig (item 10) | Motor power; load cell and angle sensor signals, by cable (firmware lines 13, 229, 241) |
| The laptop | Commands and data over Wi-Fi or USB; no mechanical joint (requirement F11, host communication, line 83) |

## 4. Use through its life

| Event | How often | What must still be true afterwards |
|---|---|---|
| Build | Once | Parts print on the X1C and assemble |
| Set up on the vault | No life target (item 10) | Motor and dial line up again (how closely: step 2) |
| Run | Per session: Open, counted in step 2. Each opening ends at the hard stop | Readings meet R6; lock undamaged |
| Stay set up | "days/weeks" (10 Dec 21:49Z) | Nothing has crept |
| Adjust | None planned (9 Dec 16:39Z) | – |
| Remove and store | Assumed: on the desk | Nothing bent or loose |
| Door opened to change the lever or code (manual pp. 6-11) | Open | Rig taken off first (Assumed) |
| A part cracks or wears out | Unknown; "If it wears out we can address then" (item 10) | Reprint it (11 Dec 05:34Z: "I don't care if the parts crack. can reprint. that's a fine failsafe") |
| Stall or hard-stop fault | Open; the firmware logs each one | Lock undamaged; dial position restored with Set zero, the re-zero command (firmware lines 1112-1157) |

**Failure definition:** damage to the lock (11 Dec 05:34Z: "Only concern would be safe lock damage"), or readings that no longer meet R6.

**Objective (guides step 2, not a requirement):** "durable and robust and last for foreseeable future", not built "to last a nuclear blast" (10 Dec 23:28Z).

## 5. Resources

- Stuart's time is the scarcest input (`printable-part-design` skill, step 1). He does the measurements, as a last resort (project rule 4).
- Cracker and its electronics (`prototype.step`; project memory, hardware context).
- Bambu Lab X1C and the filaments the Bambu Lab store sells (`printable-part-design` skill, "Choosing the filament").
- Fusion, education license, driven through the Fusion MCP server (skill, step 4; hardware context). CalculiX for simulation, run by Claude (`docs/design-process/README.md`).
- Budget: no hard cap (hardware context).

## 6. Constraints

- **Every printed part:** the `printable-part-design` skill and `cad/README.md`.
- **Printed on the X1C or bought off the shelf; no machining** (project instructions). Reason: Stuart's tools.
- **Printed first:** "Fully printed is the null hypothesis" (11 Dec 00:26Z); "find where it doesn't make sense based on simulation or my input or print failure" (00:22Z). Bought hardware where "clearly the right move" (10 Dec 21:43Z), common sizes, "mccmaster as last resort" (21:43-21:45Z, project memory). Reason: easily accessible (project memory, printing rules).
- **Sparrows vault only, on a desk** (9 Dec 15:58Z, 16:39Z). Reason: the generic safe is for the "final" device (10 Dec 21:04Z).
- **Vault geometry from Stuart's model** (`prototype.step`, 8 Dec; measured from his vault, item 10): the dial's axis is at the centre of the vault's 149.5 mm wide by 152.5 mm tall front, 76.25 mm above the desk; rig and vault rest on the same desk plane. Reason: "we have the info from first prototype and can remeasure if needed" (9 Dec 16:39Z).
- **No adjustability unless a requirement shows a need.** Not "a hard prohibition", but "I really don't want to go down an unnecessary rabbit hole of making it adjustable" (9 Dec 16:39Z).
- **The robot cannot damage the lock** (Stuart's decision, 11 Dec 05:20Z): "We will not damage a safe with our little robot overpowering. We will at most break some plastics stuff on our rig". So no requirement caps the torque on the lock, and the rig's own parts set the torque limit. Later steps cite this and do not re-check it. The evidence, and why a lock specification's test torque is a floor and not a damage limit, are in `docs/lock-torque.md`.
- **One-off build:** no life tests and no scheduled inspections (11 Dec 00:12Z: "We aren't doing life cycle testing. This isn't a production part. It's a one off"; README line 41).

## 7. What "done" means

1. The rig reads contact points on the Sparrows vault that meet R6.
2. It opens the vault with the firmware procedure: the bolt retracts and the dial reaches its hard stop (manual p. 1, step 5).
3. It works with the dashboard ("works with gui", 10 Dec 21:04Z).
4. It sets up on the vault and stays aligned for days to weeks.
5. The lock shows no damage.

## 8. Lessons from earlier builds

- Cracker "seems kind of wobbly ... may have better result with more sturdy design" (9 Dec 02:10Z, project memory index).
- Stuart reported a load ramp at direction reversals on Cracker; not yet verified (hardware context; reversal log, test T9, firmware line 56).

## 9. Stuart's ideas

- "I figured we'd probably use the original prototype at least for alignment and such" (9 Dec 16:39Z). Candidate for step 3.
- Later versions: item 2.
