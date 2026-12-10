# Dial holder: task brief (design step 1)

Subject: the dial holder of the polished Sparrows prototype. Stuart, 10 Dec 2026 19:04Z: "It's dial holder. The whole thing is the safe cracker." His request, 17:29Z: "Let's start final sparrows specific gripper design"; he later said this is not the final device (item 2).

Status: draft for Stuart's OK. Process: [step 1](../../design-process/step-1-frame.md). Labels: **S** = Stuart set it; **C** = Claude proposed, Stuart accepted; **Assumed**; **Open**. Dates are 2026, times UTC.

## Decisions Stuart set (S)

Scope confirmed 10 Dec 21:56Z: "we can agree gripper is the thing that attaches to the stepper shaft and the dial on the other end right?" and "update my decisions now that im agreeing to with that update". Each changes only after a case is presented and he decides.

1. The dial holder ("gripper") is the part between the stepper's front shaft and the dial (19:04Z, 21:55Z).
2. Polished prototype, Sparrows dial only; no adjustability unless a requirement needs it (item 2).
3. Designed from scratch; Cracker's holder is a touchstone, not a default; simple, robust, gets the job done (item 9).
4. Comes on and off the dial by hand without tools and stays firmly attached; about 310 cycles as a touchstone, not a requirement (item 4.7).
5. Stays on the dial for days or weeks between sessions (item 4.8).
6. Printed on the X1C; common, easily bought hardware where clearly the right move, fully printed when both are good (item 6).

## 10. Open items and assumptions

| # | Item | How it gets settled |
|---|---|---|
| O1 | Dial size and grip surface, and the raised ring behind the dial | Cracker's Fusion vault model first; it leaves out the ring (project memory, 9 Dec), so the ring may need one measurement by Stuart in step 2 |
| O2 | How far the motor shaft and dial axis can be apart (offset, tilt, and the gap from motor face to dial) | Step 2 sets what the holder must tolerate; that limit then binds the rest of the polished rig. Cracker's real values need Stuart's measurement only if step 2 cannot set the limit without them |
| O3 | Shaft temperature over a 2-hour run | The motor drawing allows a temperature rise of up to 80 °C above room ([17HS19-1684D](https://www.omc-stepperonline.com/download/17HS19-1684D.pdf)). Motor current is still an unset setting, so step 2 uses the drawing's worst case or asks Stuart to measure Cracker's front flange after a long run |
| O4 | Play and twist of Cracker's dial holder | Not measured; the robot's reversal log (test T9) gives it once the robot runs. No step-1 decision depends on it |
| A1 | **Assumed.** This brief comes before the rig's brief, a departure from the agreed order ("Steps 1-3 run once for the whole rig before any part", [design process](../../design-process/README.md#agreed-flow)), because Stuart asked to start with the dial holder. Motor, load cell, angle sensor and mounts stay as on Cracker for now. This brief carries the rig items that touch the holder (O2, O3) until a rig brief exists | — |
| A2 | **Assumed.** Indoors, 15 to 30 °C (no source; layer 1 asks for a range) | Stuart corrects if wrong |

## 1. Mission statement

Connect the motor to the Sparrows dial so that the dial angle and torque the robot records differ from the dial's by less than the contact-point target allows (a standard deviation of 0.13° or less, [firmware-architecture.md](../../firmware-architecture.md), R6), through every full run and every time the holder comes off the dial.

## 2. Version

The polished prototype (S). Stuart, 9 Dec 15:58Z: "polished version of what I have now (specific to sparrows vault, doesn't need to be adjustable as a proof of concept but fully functional)". 10 Dec 21:04Z: "a largely finished and working device with full features, but will only fit the sparrow vault. The "final" device is more about making it fit the generic safe".

- In: the Sparrows dial only. Fixed geometry; adjustability only if a requirement shows a specific need (Stuart 9 Dec 16:39Z: "I really don't want to go down an unnecessary rabbit hole of making it adjustable").
- Later: other safes, "maybe a universal gripper" (9 Dec 15:58Z). The shaft-to-holder joint is kept as a clean interface for that swap (C, 9 Dec 16:00Z).

## 3. Place in the rig

| Joint | What crosses it |
|---|---|
| Motor front shaft to holder | Torque both ways: running torque, the torque limit, and the impact peak when the dial hits a hard stop. The peak grows with speed and with the holder's stiffness and inertia: 0.13 to 0.5 N·m at 1 rev/s for 63 to 1,000 N·m/rad, the stiffness range assumed so far (`dial-speeds/speed_limits.py`, project files). Also sideways force, bending and push-pull from misalignment (O2) and from putting on and taking off. Shaft 5 mm (+0/−0.012 mm), 24 ± 1 mm long, round; a 22 mm boss stands 2 mm proud of the motor face (motor drawing) |
| Holder to dial | The same torques and forces. The dial's knob and spindle take them |
| Holder to angle sensor | Nothing. The magnet is on the motor's rear shaft (S, 8 Dec), so slip or twist in the holder never shows in the angle, and no check catches a slip ([breadboard-wiring.md](../../breadboard-wiring.md#dial-angle-sensor)) |
| Holder to load cell | Nothing directly. The load cell reads the motor body's reaction, so a holder that rubs on the vault, frame or table bypasses it, and a force that varies once per turn shows up as false dial torque. The torque rise the robot must find is about 2 mN·m (firmware-architecture.md, "What ends a reading") |
| Holder to firmware | After a reversal, samples are skipped until the angle sensor has moved 1° (firmware-architecture.md, "Backlash at reversals"). The following-error budget already holds "Drive windup and gripper play: About 1.2°" (same document, "Following error") |

## 4. Use through its life

1. Build: printed on the X1C, with bought parts if needed.
2. Put on the dial, with vault and rig on a table. The method and order are concepts for step 3. Stuart 9 Dec 16:39Z: "we'd probably use the original prototype at least for alignment and such".
3. Set the dial position: Stuart jogs the dial and sends `dial` with the number at the OPENING index line, the 12 o'clock mark ([firmware/README.md](../../../firmware/README.md), "dial"; Sparrows manual p. 1).
4. Run: about 1.95 h and 153 positions at 2.4 rev/s rapid speed, with a reversal at every reading (`dial-speeds/full_run_time.py`). The motor warms the shaft throughout (O3).
5. Faults: a hard stop at speed, such as the bolt's stop on the final turn (manual p. 1, step 5), or a stall.
6. Hand turning with the motor off, holder on (breadboard bring-up checks).
7. Take off: at every lever change, which needs the door open (manual pp. 6-7). Stuart 21:13Z: "yes it will come on and off dial."
   Life touchstone, Stuart 21:41Z: "comes on and off by hand without tools, stays firmly attached and is lets so goes on and off 3 times a week for 2 years as a life time design target (that's way longer than anticipated). Use that as a touch stone only. Not a requirement." That is about 310 cycles (3 × 52 × 2, my arithmetic).
8. Store between sessions: Stuart 21:49Z: "It will probably stay attached for days/weeks with both sitting on my desk for whenever I want to come over and tinker". A grip held on printed plastic for weeks slowly relaxes (Stankevics et al. 2025, cited in step 2's definition), so step 2 carries a held-load case for it.

## 5. Resources

- Stuart prints and slices; Claude models in Fusion through the Fusion MCP server while he watches (C, 8 Dec). Simulation: CalculiX where a written question needs it (S, 10 Dec 00:57Z).
- X1C; PETG, PLA, ABS, ASA, Nylon (project instructions). Spools on hand: not recorded; step 4 picks the filament.
- Budget: no hard cap; the [price survey](https://claude.ai/artifact/QbSBPGkbgPH65UuH9Y2AaH) is the yardstick (project memory, 23 Nov).

## 6. Constraints

- Every printed part: [cad/README.md](../../../cad/README.md), plus A2.
- Printed or bought only; no metal machining (project instructions). Stuart 21:43Z: common hardware ("nuts bolts bearings, rods, etc") "where clearly the right move"; when fully printed and printed-plus-hardware are both good, "Choose 100% 3d printed for convenience"; "if something like a rod or bearing is clearly the best solution, don't do a janky 3d printed rod." Stuart 21:45Z: "Real, easily accessible, off the shelf hardware, with as standard of sizes/common/widely available as possible (amazon, hardware store, mccmaster as last resort)"; common hardware over exotic (21:48Z).
- Sparrows dial only; adjustability only if a requirement needs it (S, item 2).
- Goes on and off by hand without tools and stays firmly attached (Stuart 21:41Z); not permanently attached, and does not "fall apart coming on and off" (21:16Z).
- Leaves the number at the OPENING index line readable, because setting the dial position depends on it (item 4.3).
- Touches nothing fixed to the vault, frame or table except the dial, so no torque bypasses the load cell (item 3).
- Clears the motor's 22 mm boss (item 3).

## 7. What "done" means

1. No slip on the shaft or the dial up to the hard-stop impact peak (step 2 sets it). Slip goes undetected and spoils every later reading.
2. Holder play, plus the change in holder twist when the torque reverses, plus the dial's own lash, fit inside the 1° skipped after a reversal.
3. Stiffness and inertia in a band: stiff enough for item 2; not so stiff or heavy that a hard stop at top dial speed exceeds the impact limit. Stiffer is not always better.
4. Adds no force that varies once per turn large enough to mask the 2 mN·m contact rise.
5. Comes back to the same axis position and tilt each time it goes on. The angle need not repeat, since the dial position is set again after mounting (item 4.3).
6. Keeps working through repeated full runs and removals.
7. Prints on the X1C and passes `cad/tools/print_check.py`.

Step 2 turns each into a number with a verification method.

## 8. Lessons from earlier builds (problems, not shapes)

Cracker's dial holder, as Stuart describes it (information, 10 Dec):
- 21:16Z: "Not saying it's a good or final design but my quick and dirty gripper that attaches to the dial with press fit seems to do the job without issue and has been on and off a million times."
- 21:20Z: "more it's plausible. It's a tight fit and seems to work ok."
- 21:19Z: "it's a little janky attaching to the shaft, so that point could be more robust", and the link between the shaft mount and the dial mount was "free styled" and he "wouldn't be surprised if there was slop or play or flexing etc. that might reduce fidelity".

Cracker as a whole "seems kind of wobbly ... may have better result with more sturdy design" (Stuart 9 Dec 02:10Z). On his earlier 2023 rig he reported a load ramp at reversals (23 Nov, not verified); holder play is one candidate cause (design doc, test T9).

## 9. Stuart's direction and ideas

- Direction, 21:22Z (S): "I want you to start from scratch and reassess my assumptions, but design should be simple robust, and get the job done." Cracker's holder is "More of a touch stone": the reference in step 3's comparison, not a default.
- 21:21Z: the dial side "does subjectively seem good enough, that i'd rather keep that portion if the only alternative was hours of iteration on overly complex designs". Read with 21:22Z: avoid over-engineering; it does not keep the press fit.
- Suggestion, 21:19Z, with his caveat "(again, don't take my idea as a good or best approach, still look things up)": "you'd probably do some math or simulation or something to optimize that connection". A candidate for steps 3 and 4.
