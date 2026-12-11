# Dial holder: requirements (design step 2)

Subject: the dial holder ("gripper") of the polished Sparrows prototype, the part between the stepper motor's front shaft and the dial ([brief](brief.md), decision 1). Process: [step 2](../../design-process/step-2-requirements.md). Calculations: [requirements_calc.py](requirements_calc.py) (Python 3 with numpy; run from the repository root). "Calc 3" means section 3 of its output.

Status: approved by Stuart, 10 Dec 23:53Z ("Approve as written" on the step-2 card), with hand turning into the stop as a load case per his 23:53Z answer (R22). This is the baseline for step 3. Changed by Stuart 11 Dec 00:12Z: no life testing (R12, R13); durability by analysis and margin. Layers 1 (every printed part, [cad/README.md](../../../cad/README.md)) and 2 (whole rig) apply. No rig brief exists yet (brief A1), so the rig items this part touches are carried here as TBR and become rig requirements later.

## Terms used here

- **Demand (D)**: a concept that misses it is dropped. **Wish (W)**: ranks concepts in step 3; priority 1 is highest. Labels are Claude's proposal for Stuart to confirm (step 2, item 7).
- **TBR**: to be resolved. A best estimate is used until the named action settles it.
- **Objective**: Stuart's usage target. It guides the requirements but is not one (NASA 4.1, as adopted in the process change of 10 Dec).
- **Judgment**: Claude's choice where no source sets the value; the reason is given.
- **Lost motion**: dial angle the motor turns through at a reversal before the dial follows: play plus the change in twist.
- **Rotor side, dial side**: the parts of the holder between the motor and its springy section, and between that section and the dial.
- **Hard-stop impacts**: the torque peaks when the dial meets a hard stop at speed, counted until stall detection has switched the motor off.
- **In use**: seen during normal work (the robot's reversal and torque logs, the number at the OPENING index against where the robot says the dial stopped, the lock opening), with no separate test or scheduled inspection; a part that fails is reprinted. This is a one-off build (Stuart, 11 Dec 00:12Z: "This isn't a production part. It's a one off").
- Brief references such as "S4" are the brief's decisions list; "7.1" is brief item 7, point 1.

## Main findings

1. **The holder must carry 0.565 N·m without slipping, at both ends.** That is the federal lock specification's wheel-slip test torque, 5 lbf·in ([FF-L-2937](https://exwc.navfac.navy.mil/Portals/88/Documents/EXWC/DoD_Locks/PDFs/FF-L-2937.pdf) 3.12.1). The specification prints the conversion as 0.575 N·m; 5 lbf·in is 0.565 N·m (calc 1). It is above the motor's 0.44 N·m stall torque at 1.68 A, the highest current the firmware accepts. A slip goes unseen, because the angle sensor is on the motor's rear shaft.
2. **The torsional stiffness target is about 40 to 60 N·m/rad, with little play and little weight near the shaft.** Lost motion at a reversal needs at least 39 N·m/rad with no play, 65 N·m/rad with 0.2° of play (calc 4). Hard-stop impacts at 1.68 A stay under 0.565 N·m at 1.0 rev/s only up to about 63 N·m/rad with the rotor alone, and about 50 N·m/rad if the holder adds 80 g·cm² near the shaft (calc 3). At 1.2 A, 2.4 rev/s is possible up to about 70 N·m/rad with the rotor alone. Run current is still unset, so the band widens once it is.
3. **The firmware's impact formula was too low; it is now fixed.** The first impact is the running torque plus ω√(kJ), not ω√(kJ) alone, and later impacts, while the motor keeps driving until stall detection trips, are higher still. The firmware thread confirmed both and added `firmware/tools/hard_stop_check.py`, which this list now uses (PR 198).
4. **Small ripple matters only at many waves per turn.** Through the firmware's own two-line fit, a once-per-turn torque ripple may reach 4.8 mN·m before the contact point moves its share; 8 waves per turn, 0.50 mN·m; 36 waves per turn, 0.028 mN·m (calc 6).
5. **Shaft temperature is not known and does not drive the filament choice.** No measurement of a stepper's shaft temperature was found; the 110 °C first used here was the motor drawing's allowed winding rise, not a shaft reading (R15). PETG stays the default at the shaft; a part that softens in use is a print failure, and only then does the filament change (Stuart, 11 Dec 00:22Z).

## Functions

| # | Function |
|---|---|
| F1 | Transmit torque, both directions, from motor shaft to dial |
| F2 | Locate on the motor shaft |
| F3 | Locate on the dial |
| F4 | Attach and release by hand |
| F5 | Keep the OPENING index readable |
| F6 | Keep clear of everything but shaft and dial |

## Requirements

| # | The dial holder shall | Value | D/W | Verification | Brief |
|---|---|---|---|---|---|
| R1 | Carry torque without slipping, at the shaft and at the dial, both directions | 0.565 N·m | D | Analysis with margin; in use: dial number against robot angle | 7.1 |
| R2 | Keep lost motion at a reversal small, at running torque | D 0.5° (TBR); W 0.1° | D, W2 | In use: reversal log (test T9) | 7.2 |
| R3 | Keep stiffness and rotor-side inertia low enough that hard-stop impacts stay under 0.565 N·m at speed | D 1.0 rev/s at 1.68 A; W 2.4 rev/s at the run current | D, W1 | Analysis (calc 3) with measured stiffness | 7.3 |
| R4 | Keep inertia on the dial side low | Value TBR; reported | W2 | Analysis from the model | 7.3 |
| R5 | Hold the motor-to-dial angle offset steady through a full run | 0.029° each direction | D | Analysis; in use: dial number against robot angle | 1, 7.1 |
| R6 | Add only small torque ripple | Per waves per turn, calc 6, 8° line column | D | In use: torque log at two holder positions | 7.4 |
| R7 | Meet R2 and R6 after each re-mount | Every mounting | D | In use: reversal and torque logs | 7.5 |
| R8 | Go on and come off by hand, without tools | Push and pull 27 N or less | D | First fit, by hand | S4 |
| R9 | (Dropped 11 Dec: no evidence that pulling a holder off pulls a dial off its spindle) | — | — | — | — |
| R10 | (Dropped 11 Dec: no evidence that a holder creeps along the shaft or dial in use) | — | — | — | — |
| R11 | Touch only the motor shaft and the dial | Pass or fail | D | Inspection | 3, 6 |
| R12 | Last through its on/off cycles | 332 counted | D | Analysis with margin; failure seen in use | S4, 4.7 |
| R13 | Last through its running | 322 runs counted (below) | D | Analysis with margin; failure seen in use | 4.4, 7.6 |
| R14 | Still meet R1 after sitting on the dial unused | 30 days at up to 30 °C | D | Analysis; in use | S5, 4.8 |
| R15 | Meet R1, R2 and R5 at the shaft's running temperature | Not known; no measurement found | D | In use: a part that softens is a print failure | O3 |
| R16 | Fit the motor's front shaft and clear its boss | Below | D | Inspection | 3, 6 |
| R17 | Fit the Sparrows dial and clear its base and ring | Below (TBR) | D | Inspection, trial fit | O1 |
| R18 | Meet R1 and R6 with the rig's misalignment | Offset, tilt, gap TBR | D | Analysis; in use: torque log | O2 |
| R19 | Leave the OPENING index line and its number readable | Pass or fail | D | Inspection from Stuart's seat | 4.3, 6 |
| R20 | Print on the X1C and pass the print check | Pass or fail | D | `print_check.py` | 7.7 |
| R21 | Use filament the Bambu Lab store sells, and common hardware | Stuart's rules, quoted below | D | Inspection | 6 |
| R22 | Survive being turned by hand into the bolt's stop | Up to 10 N·m without damage; R1 still met afterwards | D | Analysis | 4.6 |

## How each value was set

**R1, 0.565 N·m.** A stall and a hard stop can push torque through the holder.

- The motor stalls at 0.44 N·m at its rated 1.68 A ([motor drawing](https://www.omc-stepperonline.com/download/17HS19-1684D.pdf)), the highest run current the firmware accepts (firmware-architecture.md, "SpreadCycle settings and motor current", PR 198).
- At a hard stop, the firmware's speed ceiling is meant to keep dial torque under the lock's damage limit (design document R11). That limit is FF-L-2937 3.12.1: "The wheel centers shall resist slippage when torqued to 5 inch-pound-force (lbf.in) (0.575 Newton meter (N.m))". The correct conversion is 0.565 N·m.
- The larger figure, 0.565 N·m, sets R1. The Sparrows vault's own limit is unpublished; a lower limit lowers the ceiling and eases R1.
- No safety factor is applied to the value itself. R1 is shown by analysis, with step 4 sizing the design margin from the chosen joint's own data, and watched in use.
- R1 holds only if the firmware's speed ceiling covers every impact until the driver is off. It now does for the rotor side (PR 198); the dial side is still open, because the lock's stiffness and the dial's inertia are not published (R4).
- Twisting the holder by hand cannot overload the load cell: the rotor turns at 0.44 N·m at most, under the TAL221's 0.603 N·m safe overload on the 82 mm arm ([TAL221](https://cdn.components.ru/media/PDF/2459570.pdf): 150 % of full scale).

**R2, lost motion 0.5°.** After each reversal the firmware skips samples until the angle sensor has moved 1°, then starts the reading's baseline ([firmware-architecture.md](../../firmware-architecture.md), "Backlash at reversals"). Lost motion longer than 1° leaves the reversal in the baseline. The holder and the dial's own lash share the 1°; the dial's lash is unknown. Judgment: half each, until the robot's reversal log (test T9) measures the total. Twist change is 2·T_run/k. T_run is up to 0.17 N·m (FF-L-2937 3.12.3; Sparrows value TBR). That needs k ≥ 39 N·m/rad with no play, 65 N·m/rad with 0.2° of play (calc 4). The other way out is a wider zone: each extra degree costs about 10 minutes per run (calc 4). The wish, 0.1°, needs k ≥ 195 N·m/rad, which R3 forbids even at 1 rev/s. **R3's wish ranks above R2's**, because a full run at 1 rev/s takes 15 % longer (2.25 h against 1.95 h, `full_run_time.py`) while lost motion under 0.5° costs nothing.

**R3, impact versus speed.** At a hard stop the rotor's speed, the torque already in the holder and the motor's own torque all load it. The firmware's model (`firmware/tools/hard_stop_check.py`, PR 198) drives the rotor with the motor's torque-angle curve, "T = - h sin ( ((π / 2) / S) θ )" ([Jones](https://homepage.cs.uiowa.edu/~dwjones/step/physics.html)), against the holder as a spring that already carries T_run, and counts every impact until stall detection has switched the driver off. It has no damping: the damping is unknown, and a little damping lowered most cases but raised one, so the undamped result is the working bound. The first impact is T_run + ω√(kJ) within 0.02 N·m; later impacts are higher, because the motor reaches its full stall torque before stall detection trips (calc 2). Fastest speed with every impact under 0.565 N·m (calc 3, rev/s):

| Stiffness | 1.2 A, rotor only | 1.2 A, + 80 g·cm² holder | 1.68 A, rotor only | 1.68 A, + 80 g·cm² holder |
|---|---|---|---|---|
| 40 N·m/rad | 3.7 | 2.5 | 1.7 | 1.1 |
| 63 N·m/rad | 2.9 | 2.0 | 1.5 | 1.0 |
| 100 N·m/rad | 1.7 | 1.1 | 1.0 | 0.6 |
| 200 N·m/rad | 1.1 | 0.7 | 0.6 | 0.4 |

- The rapid speed is a setting; 2.4 rev/s is the starting value ([dial speeds](https://claude.ai/artifact/PdmwYNfszf2C1TBCoD49bp)) and the firmware's top-speed setting defaults to 4 rev/s. 1 rev/s is the reset speed in the design document, so it is the demand, judged at 1.68 A because the run current is not yet set. The wish is judged at the run current once it is set (best estimate 1.2 A, TBR).
- Every move expected to end at a stop already runs at the feed rate (firmware-architecture.md, "Torque limit"). R3 covers an unexpected stop.
- The 80 g·cm² is a judgment: Cracker's holder is 10.4 cm³ in the Fusion model, about 13 g at 1.27 g/cm³, with its mass taken at 25 mm radius. The density has no source here: the Bambu PETG HF data sheet did not load.

**R4, dial-side inertia.** Inertia between the springy section and the dial stops against the lock's own stop, which is far stiffer than the holder. Its impact passes through the dial joint and into the lock without the holder's spring to soften it. The lock's stiffness is unknown (TBR), so no number is set; the step-4 model reports the dial-side inertia, and the firmware ceiling includes it.

**R5, offset drift.** Twist at running torque is T_run/k. If the lock's running torque changes during a run, or the holder's stiffness changes (printed plastic is temperature-sensitive: PETG's storage modulus falls from about 1,100 to 883 between 20 and 40 °C; "Wear and Dynamic Mechanical Analysis (DMA) of Samples Produced via FDM", [Polymers 16(21):3018, 2024](https://pmc.ncbi.nlm.nih.gov/articles/PMC11548368/), Table 9, read through a fetch summary), the twist changes and every contact point moves. Left and right contact points move opposite ways, so their spread, the signal on the manipulation graph, moves twice as far. Load noise already uses about 0.10° of the 0.13° contact-point target (firmware-architecture.md, sample-rate simulation, white noise at 80/s). Judgment: split what is left, 0.083°, equally by root-sum-square between drift (R5) and ripple (R6), 0.059° each; halve it for the spread: 0.029° each direction (calc 5, 6). Any slip counts against R5.

**R6, ripple.** The firmware fits two lines with free slopes, so a torque change that is straight across a reading cancels; curvature moves the contact point. Calc 6 adds a sine ripple to the firmware's own fit (`firmware/tools/reading_stop_check.py`), noise-free, over 24 phases, for the 3°, 5° and 8° free-running lines the firmware cycles through. It finds the amplitude at which the contact point moves 0.059° RMS. The 8° line binds: 4.8 mN·m once per turn, 2.4 twice, 1.2 four times, 0.50 eight times, 0.028 at 36 waves per turn. An earlier guide converted ripple to side force with an unsourced spindle friction of 0.2 at 4 mm radius; that conversion is unsupported and not used to judge concepts. Check in use: the ripple that moves with the holder when it is turned to a second position on the shaft is the holder's; the lock's own drag ripple stays put.

**R7, re-mounts.** Checked at every mounting from the robot's own logs; no separate re-mount test, because this is a one-off build (Stuart, 11 Dec 00:12Z).

**R8, 27 N by hand.** Judgment, a conservative stand-in. The FAA design value for a thumb-finger grip is 48 N for 5th percentile men, already 80 % of maximum; the guide bases limits on 5th percentile women, at 56.5 % of men's upper-body strength ([FAA HFDS ch. 14](https://hf.tc.faa.gov/hfds/download-hfds/hfds_pdfs/Ch14_Anthropometry_and_biomechanics_Oct2009.pdf), 14.5.2.1, 14.5.2.3; calc 9). That is a squeeze, not an axial pull; arm push and pull values there are higher (78 N and up for men). The squeeze limit is used because the holder is held in the fingers.

**R9 and R10, dropped 11 Dec.** Both were Claude's hypotheses with no evidence that they happen with parts like this one: a holder pulling the dial off its spindle, and a holder creeping along the shaft or dial. Stuart's own holder "has been on and off a million times" (21:16Z) without either. Stuart, 11 Dec 00:31Z: "If you have a hypothesis ... Look it up to see if it's a valid concern before accepting it as true or presenting it to me".

**R12 and R13, life.** Each kind of cycle is counted separately, then setup, test and contingency are added (NASA-STD-5017B 4.19.3, via the process change of 10 Dec). Failure: R1, R2 or R5 no longer met.

| Cycle | Use | Tests and contingency | Counted |
|---|---|---|---|
| On/off | 312 | 20 | 332 |
| Full runs | 312 | 10 | 322 | Counts below |
| Dial turns | 1,300 a run | | 421,000 |
| Torque reversals | 3,600 a run | | 1.15 million |
| Hard stops at feed rate | 1 a run | | 322 |

- Stuart 21:41Z: "goes on and off 3 times a week for 2 years as a life time design target (that's way longer than anticipated). Use that as a touch stone only. Not a requirement." That is 312 on/off cycles.
- Stuart 23:28Z: "I want it to be durable and robust and last for foreseeable future but not spend a lot of time over building it to last a nuclear blast. But I also don't want it to be designed to last a limited time." Claude's reading, for Stuart to correct: the life is counted at the top of his foreseen use, 312 on/off cycles with one full run per mounting, because a life requirement is best set at "a high stress value that accommodates most customers and applications" ([ReliaSoft, Reliability Basics 80](https://www.weibull.com/hotwire/issue80/relbasics80.htm)), and his later words rule out a short-life design. His 21:41Z status for 312, touchstone, is his; this count is Claude's design choice.
- Verification, set by Stuart 11 Dec 00:12Z: "We aren't doing life cycle testing. This isn't a production part. It's a one off". Durability is shown by analysis with margin instead, for whichever joint step 3 picks: a grip that depends on squeezed plastic must still meet R1 after its relaxation (R14) and its wear from sliding on and off (R12); cyclic stress is kept low in step 4. No scheduled inspection either (Stuart, 11 Dec 00:14Z, via the scoping thread). A slip or loosening shows in steps Stuart already does: the number at the OPENING index no longer matches where the robot says the dial stopped, the reversal log shows more lost motion, or a run fails to open the lock. A holder that fails is reprinted.

**R14, 30 days.** Stuart, 21:49Z: "It will probably stay attached for days/weeks". Evidence is mixed. Against a problem: Stuart's own press fit sits on the dial between sessions and "worked fine" (11 Dec 00:19Z). For one: PETG under constant load keeps creeping, less at lower stress (Stankevics et al. 2025, [Polymers 17(15):2075](https://www.mdpi.com/2073-4360/17/15/2075)). So R14 stays as a use condition, checked in use. Reading "weeks" as up to 30 days is a judgment.

**R15, shaft temperature.** The motor drawing allows the winding to rise up to 80 °C above room at the rated 1.68 A, both phases on; that is a limit for the coil, not a shaft reading. Searched for a measured stepper shaft temperature (maker documents, papers, printer forums): none found. One hobbyist measured a NEMA 17 case at 52 °C on 2 W in a 14 °C room ([softsolder.com](https://softsolder.com/2013/03/11/stepper-motor-thermal-coefficient/)); Prusa forum posts describe extruder motors as hot to the touch and blame PLA gears softening, without temperatures ([thread](https://forum.prusa3d.com/forum/assembly-and-first-prints-troubleshooting/extruder-getting-hot-enough-to-melt-pla-filament-on-gears)). An earlier draft treated the shaft as near case temperature and used 110 °C; that was Claude's inference and is withdrawn. Stuart, 11 Dec 00:22Z: "Always attempt to use only 3d printed parts for sake of argument and find where it doesn't make sense based on simulation or my input or print failure." So PETG stays the default, and softening at the shaft in use is the print failure that would change it.

**R16, motor side.** Shaft Ø5 mm (+0/−0.012 mm), round, no flat, 24 ± 1 mm from the motor face; a Ø22 mm boss stands 2 mm proud, so about 22 mm of shaft stands beyond the boss (motor drawing). The drawing gives no load limits for the motor's bearings; no evidence was found that push-on or side forces of this size harm them, so no limit is set.

**R17, dial side.** Cracker's Fusion vault model: base cone Ø79 mm, knob tapering from Ø51.5 to Ø50 mm over 19.5 mm, 36 grooves 1.2 × 0.75 mm. Where those numbers came from is not recorded, and the ring behind the dial is not modelled (brief O1).

**R18, misalignment.** Offset, tilt and gap are rig values (brief O2). Best estimates: gap 32 mm from dial front to motor face (Fusion model). Offset and tilt: no estimate yet; R6's in-use check shows how much the holder tolerates, and the rig layout must stay inside it.

**R22, hand turning.** Stuart, 23:53Z, asked whether he might turn the dial by hand into the bolt's stop with the holder on: "Maybe in 1. Wouldn't rule out". The torque goes from his hand through the holder and the dial joint into the lock; the shaft joint sees only the motor (above). Measured maximum twisting torque on a 51.2 mm cylindrical handle, about the knob's size: men 6.9 ± 1.3 N·m, women 2.8 ± 1.7 N·m (mean ± SD, 6 each, power grip; [Seo et al. 2008](https://pmc.ncbi.nlm.nih.gov/articles/PMC6774193), Table 1). Judgment: 10 N·m, above the men's mean plus 2 SD (9.5 N·m); a grip on a printed knob is likely weaker than a power grip on a handle. The holder must not break or loosen under it; a slip at the dial joint is allowed, but then the dial position must be set again with `dial` (item 4.3) before the robot runs, because the angle sensor cannot see the slip. R1 is checked again afterwards.

**R21, materials and hardware, in Stuart's words.** 22:02Z: "use bambulabs store for material they sell as the types of material available for us to consider using. use best practice material selection ... if multiple good options and it's largely an arbitrary choice and it really doesn't matter, PETG, PLA, ASA are preferred (in order of preference for me)." 21:43Z: "If there is a good way to make a part 100% 3d printed or include printed parts and hardware, but both are fine. Choose 100% 3d printed for convenience. But if something like a rod or bearing is clearly the best solution, don't do a janky 3d printed rod." 21:45Z: "Real, easily accessible, off the shelf hardware, with as standard of sizes/common/widely available as possible (amazon, hardware store, mccmaster as last resort)." The screening method is in the printable-part-design skill (PR 196).

## Load cases at the outer interfaces

| # | Case | Load | Duration and count |
|---|---|---|---|
| LC1 | Running | ±0.17 N·m (TBR), reversing | 1.95 h a run; 3,600 reversals, 1,300 turns |
| LC2 | Stall | Up to 0.44 N·m | Rare; seconds |
| LC3 | Hard stop | Up to 0.565 N·m peak at each joint, if the firmware ceiling holds | Under 1 ms; one opening a run, plus faults |
| LC4 | Put on, take off | Up to 27 N axial | 332 counted |
| LC5 | Stored on the dial | Grip only | Up to 30 days, 15 to 30 °C |
| LC6 | Misalignment | Side force from the rig's offset and tilt (TBR) | Every turn |
| LC7 | Warm shaft | Shaft at its running temperature (not known) | Whole run |
| LC8 | Hand turning | Up to 10 N·m into the bolt's stop, through the hand's grip on the holder and the dial joint; the shaft joint sees only the motor's detent (motor off) or at most its 0.44 N·m stall torque (motor on) | Occasional |

## Error budget (totals only)

| Quantity | Total for the measurement path | Holder's share here |
|---|---|---|
| Lost motion at a reversal | 1° (firmware zone) | 0.5° (R2, TBR) |
| Contact-point scatter | 0.13° standard deviation (R6 in firmware-architecture.md) | 0.059° drift, 0.059° ripple, after 0.10° of load noise |

## To be resolved

| Input | Best estimate | How it is settled |
|---|---|---|
| Shaft temperature | Not known | Seen in use: softening at the shaft is a print failure |
| Sparrows running torque | 0.17 N·m (federal upper value) | Robot logs it on its first spin |
| Dial's own lash | Half the zone kept for it | Reversal log, test T9 |
| Rotor-side holder inertia | 80 g·cm² | Step-4 model |
| Run current | 1.68 A bound; 1.2 A best estimate | Set from the first torque logs |
| Lock stiffness and dial inertia | Unknown | Firmware ceiling work |
| Knob size, ring behind the dial | Fusion model values | Check of the model's source; Stuart's caliper only if none |
| Rig offset, tilt, gap | Gap 32 mm | Rig layout |

Searched without a number: hand torque on a knob of about 50 mm (FAA HFDS ch. 14 has none).

## Completeness check

Life phases (brief item 4): build (R20, R21), put on (R8, R16 to R18), set dial position (R19), run (R1 to R6, R15), faults (R1, R3, R4), hand turning (R22, LC8), take off (R7, R8, R12), store (R14). Main headings: geometry (R16 to R18), kinematics (R2, R5), forces (R1, R3, R8), energy (R3, R4), material (R15, R21), signals (R6, R11), safety (R1 protects the lock; R8), ergonomics (R8, R19), production (R20), quality control (R7), assembly (R8), operation (R10, R19), service life (R12, R13), storage (R14). Transport, recycling and schedule: nothing for this part. Costs: no cap (brief item 5).

## Sources

- [brief.md](brief.md) and its sources
- [FF-L-2937](https://exwc.navfac.navy.mil/Portals/88/Documents/EXWC/DoD_Locks/PDFs/FF-L-2937.pdf), Combination Lock, Mechanical, 31 Jan 2005, 3.12.1 to 3.12.3
- [17HS19-1684D drawing](https://www.omc-stepperonline.com/download/17HS19-1684D.pdf)
- [Jones, Stepping Motor Physics](https://homepage.cs.uiowa.edu/~dwjones/step/physics.html)
- [TAL221 datasheet](https://cdn.components.ru/media/PDF/2459570.pdf)
- [FAA Human Factors Design Standard, ch. 14](https://hf.tc.faa.gov/hfds/download-hfds/hfds_pdfs/Ch14_Anthropometry_and_biomechanics_Oct2009.pdf)
- NASA-STD-5017B 4.19.3 and NASA SE Handbook 4.1, as written into the design process by the scoping-research thread (PR 195)
- [Stankevics et al. 2025](https://www.mdpi.com/2073-4360/17/15/2075), PETG creep
- Firmware: [firmware-architecture.md](../../firmware-architecture.md), [dialing-procedure.md](../../firmware/dialing-procedure.md), `firmware/tools/reading_stop_check.py`, `firmware/tools/hard_stop_check.py`; dial speeds scripts `speed_limits.py`, `full_run_time.py` (project files, `dial-speeds/`)
