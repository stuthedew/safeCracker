# Dial holder: concepts (design step 3)

Subject: the dial holder of the polished Sparrows prototype ([brief](brief.md), [requirements](requirements.md)). Process: [step 3](../../design-process/step-3-concepts.md). Calculations: [concepts_calc.py](concepts_calc.py) (Python 3, run from the repository root); "calc 2" means its section 2. Sketches: [concepts_sketch.png](concepts_sketch.png) (made by `concepts_sketch.py`, needs matplotlib).

Status: concept B chosen by Claude, 11 Dec 2026 (C: Claude's engineering choice, reported to Stuart; his rule, 10 Dec 21:34Z and 11 Dec 01:55Z: concept choice is an engineering question, not his to decide). B is the baseline for step 4; A is the backup. Dates are 2026, times UTC.

## Rules this step follows (Stuart, 11 Dec)

- 00:22Z: "Always attempt to use only 3d printed parts for sake of argument and find where it doesn't make sense based on simulation or my input or print failure." 00:26Z: "Fully printed is the null hypothesis." Every concept starts fully printed; a bought part enters only where a number rejects the printed one.
- 00:12Z: "This isn't a production part. It's a one off". No life tests; a failure shows in normal use and the part is reprinted.
- 00:31Z: "If you have a hypothesis ... Look it up to see if it's a valid concern before accepting it as true or presenting it to me". Concerns without evidence were dropped (PRs 205, 207).
- 00:08Z: "Supports aren't contradicted but minimize as able".
- Ideas first: Stuart was asked for his ideas before any concept was shown (card, 11 Dec about 00:00Z); his answer is concept A.

## Main findings

1. **Every joint can be printed at first order.** No calculation rejects a fully printed holder, so no concept has a bought part.
2. **The shaft end can be a printed press fit or a printed collet with a printed nut.** Holding 0.565 N·m on the round 5 mm shaft over 15 mm needs about 3.6 to 4.8 MPa of contact pressure, under a tenth of any Bambu filament's bending strength (calc 1). A press fit needs at least 0.015 to 0.023 mm of interference on the diameter in PETG or ASA; holes print undersize, which grips harder, and crush ribs are the usual printed press fit. It then takes about 226 N to pull off, so it is pressed on once; only the dial end comes off at lever changes (brief S4). A collet needs about 1.1 to 1.9 N·m on its nut (calc 4).
3. **At the dial, a smooth press fit has a margin of at most 1.2; ribs in the grooves carry torque by shape.** A smooth fit that pulls off at the 27 N hand limit (R8) slips at no more than 0.69 N·m. To meet 0.565 N·m it must pull off at 22.2 to 27 N and stay there for weeks on the dial (calc 2). Ribs carry 0.565 N·m at 0.25 MPa bearing stress, so the pull-off force no longer sets the torque. Whether ribs cam out of the 0.75 mm grooves under load is not known: the grooves' shape is from the Fusion model and unconfirmed (R17).
4. **The arms set the stiffness.** About 40 to 60 N·m/rad is the target (R2, R3). At 50 N·m/rad the holder uses 0.39° of its 0.5° lost-motion share, with no play from a clamp or press fit (calc 6). A straight printed rod would need to be about 12 mm across solid (calc 5).
5. **A printed spring may change stiffness by 12 to 19 % during a run** (calc 3). PETG's storage modulus is reported falling from about 1,100 to 883 between 20 and 40 °C ([Polymers 16(21):3018](https://pmc.ncbi.nlm.nih.gov/articles/PMC11548368/), Table 9, read through a fetch summary, units not given), about 1 % per °C. A room steady within a few degrees keeps it inside. Nothing is assumed to warm the arms.

## 1. Function-means chart

Pooled from Claude and three independent helper sessions (precision machine design, robotics, design for 3D printing), none of which saw prior builds.

| Function | Printed means | Bought means (only if printed is rejected) |
|---|---|---|
| F1 Transmit torque, set stiffness | Friction (press fit, collet); shape (ribs in the 36 grooves); arms: straight, curved, flat spoke discs, solid rod | Beam coupling, clamp hub, steel pins |
| F2 Locate on shaft | Crush-rib press fit; collet with printed nut | Clamp hub; set screw |
| F3 Locate on dial | Smooth press fit; ribbed press fit; ribbed snap fingers; stop on the knob's front face | Spring-loaded steel pins |
| F4 On and off by hand | Pull the dial end off; shaft end stays | Thumb screw |
| F5 Index readable | Cup no wider than Cracker's (~62 mm), nothing over the number ring | — |
| F6 Touch only shaft and dial | Clear the Ø22 mm boss; stop short of the Ø79 mm base | — |

Not carried: sliding joints such as an Oldham coupling (Ruland: "the sliding of the disk over the tenons will create wear to the point where the coupling will cease to be zero backlash").

## 2. Strategies

- **S1, one printed body:** hub, arms and cup printed together; the arms' shape sets stiffness.
- **S2, grip the knob by shape:** ribs in the grooves carry torque.
- **S3, grip the knob by squeeze:** a press fit carries torque by friction, as on Cracker.

## 3. Concepts

Sketches: [concepts_sketch.png](concepts_sketch.png). Filament PETG unless a number or a print failure says otherwise (R15, R21). The shaft end of each is a crush-rib press fit or a printed collet and nut; both pass, and step 4 chooses.

- **A. Stuart's concept (S1 + S3).** His words: "it mounts to the dial ok, it's a little janky attaching to the shaft, so that point could be more robust, and i free styled the 4 ribs or arms ... you'd probably do some math or simulation or something to optimize that connection" (10 Dec 21:19Z, with "don't take my idea as a good or best approach, still look things up"); "Size of arms but also geometry optimization" (11 Dec 00:07Z); "I've been using squeezed plastic to grip the combo dial and it's worked fine" (00:19Z). One body: firmer shaft end, four arms whose size and shape are calculated, smooth press fit on the knob.
- **B. A with ribs (S1 + S2).** As A, but the ring on the knob has ribs that sit in the grooves, held on by a light press fit.
- **C. Spoke discs (S1 + S2).** Two flat discs with four spokes each, folded together by a sleeve, printed flat so the spokes bend in the print plane; ribbed cup. Four printed parts.
- **D. Stiff body (S1 + S3).** A solid rod about 12 mm across between hub and cup; smooth press fit. Ruland: rigid couplings suit only "situations where misalignment can be tightly controlled".

## 4. Demand screen (first order)

| Demand | A | B | C | D |
|---|---|---|---|---|
| R1 shaft | Pass (calc 1, 4) | Pass | Pass | Pass |
| R1 dial | Unproven: needs 22–27 N pull-off kept for weeks | Pass by shape; cam-out ? | As B | As A |
| R2, R3 stiffness band | Set by arm shape | As A | Set by spoke width | Rod 12 mm (calc 5) |
| R5 drift | Pass if the room is steady | As A | As A | As A |
| R6 ripple, R18 misalignment | ? (no number for side force) | ? | ? | ? |
| R8 by hand | Pass (Stuart's fit) | Pass if the fit is light | As B | As A |
| R11 touches only shaft and dial | Pass | Pass | Pass | Pass |
| R12, R14 weeks on, many removals | Evidence mixed | Torque by shape, so loosening matters less | As B | As A |
| R16 fits 22 mm of shaft | Press fit: pass; collet and nut: check length in step 4 | As A | As A | As A |
| R19 index readable | Pass (Cracker's ~62 mm cup) | Pass | Pass | Pass |
| R20 print check | Step 4 | Step 4 | Step 4 | Step 4 |
| R22 hand into the stop | Slips (allowed), then `dial` | ? (cam-out) | ? | As A |

No concept fails a demand. A and D hinge on how tightly the press fit holds; B and C on whether ribs stay in the grooves.

## 5. FRDPARRC for the key requirements (A and B)

| Functional requirement | Design parameter | Analysis | Reference | Risk | Countermeasure |
|---|---|---|---|---|---|
| R1 at the shaft | Press-fit interference or collet nut torque | Calc 1, 4 | Lamé; Stoimenov 2024 friction | Grip loosens over time (evidence mixed) | Collet can be re-tightened; slip shows as an index mismatch |
| R1 at the dial | A: interference; B: rib count and depth | Calc 2 | Requirements R8 | A: margin ≤1.21; B: groove shape unconfirmed | B; confirm groove shape before step 5 |
| R2, R3 stiffness | Arm count, section, length, curve | Calc 3, 5, 6; step 4 model | Requirements calc 3, 4 | Stiffness goes with thickness cubed | Robot's reversal log measures it; firmware speed ceiling uses the measured value |
| R19 index | Cup diameter | Inspection | Cracker ~62 mm | None found | — |

Error-budget shares: lost motion 0.39° of 0.5° at 50 N·m/rad (calc 6); drift and ripple take the step-2 shares (0.029° each direction; R6 table) for every concept, with no concept-specific number yet.

## 6. Prior builds (looked at after the concepts above existed)

- **Cracker (Stuart's holder).** A thin ring pressed on the knob's base, four curved arms, a printed hub on the shaft with a 5.15 mm hole (Fusion model; renders in project files). Stuart: the shaft end is "a little janky"; the arms were "free styled". Their size and curve were not read because the Fusion connection was unavailable, so they have no stiffness number yet.
- **SparkFun safe-cracking robot (2017).** "The dial on our safe was modeled, and a coupler was 3D printed. This was attached to our motor with a 6mm clamping hub. We found that hubs with set screws would loosen quickly and wreak havoc with our control algorithms." Also: "Any slack in the system will cause problems later." ([SparkFun](https://learn.sparkfun.com/tutorials/building-a-safe-cracking-robot/all)). A printed coupler modelled on the dial supports B's shaped grip; the set-screw lesson supports a clamp or press fit at the shaft.
- **US 4,905,490, lock combination decoder.** The dial gripper is "a cup of molded plastic synthetic resin" with "a cylindrical socket that fits snugly over the hub of the dial", "secured onto the shaft" ([Google Patents](https://patents.google.com/patent/US4905490)). Supports A.
- **US 5,017,851, combination lock opening device.** A "resilient gripper" cup on the motor shaft, or a rigid cup with internal grooves holding "O" rings sized to common dial diameters ([Google Patents](https://patents.google.com/patent/US5017851)). Supports a friction grip (A, D).
- **Ruland servo coupling guide.** Beam couplings are "a good place to start"; rigid couplings are "rigid under loads caused by misalignment" and suit only tightly controlled misalignment ([Ruland](https://www.ruland.com/media/wysiwyg/PDF/Servo-Couplings-Article-web.pdf)). Industrial guidance; how much it matters at these small forces is not known.
- **Professional autodialers.** How they couple to the dial is not published (searched: Locksmith Ledger autodialer review, Lockmasters listings, JACK PRO).
- Reading: published dialers grip the knob by friction, rigidly; none of them senses torque, so none shows whether their grip holds without slipping at a known torque.

## 7. Comparison (Pugh)

Criteria are the wishes (R2, R3, R4), Stuart's "simple robust" (10 Dec 21:22Z) and minimal supports. + better, − worse, S same, ? not known.

**Run 1, datum Cracker.** Cracker's stiffness, side stiffness and play are not measured, so those rows are ?.

| Criterion | A | B | C | D |
|---|---|---|---|---|
| R3 speed: stiffness in band | ? | ? | ? | ? |
| R2 no play at the shaft | ? | ? | ? | ? |
| R4 light on the dial side | S | S | ? | S |
| Side softness | ? | ? | ? | ? |
| Torque margin at the dial | S | + | + | S |
| Simple, few parts | S (press fit) or − (nut) | S or − | − | S or − |
| Few supports | ? | ? | ? | ? |

Run 1 separates only on the dial grip and part count. The ? rows are design outputs of step 4 (stiffness, side softness, supports) or Cracker measurements nobody has.

**Run 2, datum B** (a different datum, per Frey et al.).

| Criterion | A | C | D |
|---|---|---|---|
| Torque margin at the dial | − | S | − |
| Simple, few parts | S | − | S |
| Side softness | S | ? | ? |
| R4 dial-side weight | S | ? | S |

**Hybrid:** B is itself the hybrid of A (Stuart's body and arms) and C (ribbed cup). C's flat-printed spokes are kept as a way to shape A's or B's arms in step 4 if the arms need to bend sideways.

## 8. Unknowns

| Question | Decides | How it is settled |
|---|---|---|
| Does Cracker's knob ring have ribs, or a smooth bore? | Whether A already is B | Stuart's answer (asked 11 Dec 00:20Z) or the Fusion model when it is reachable |
| Groove shape: depth, flank angle, along the axis? | B's cam-out; R17 | Fusion model's source; then a fit print on the knob in step 4 |
| Arm geometry for 40–60 N·m/rad | R2, R3 | Step 4 calculation and model |

## 9. Choice and backup

- **Chosen: B, Stuart's concept with ribs at the knob.** It keeps everything he asked for (firmer shaft end, arms sized and shaped by calculation, a ring pressed on the knob) and adds ribs, so the torque no longer depends on how tight the fit is. A smooth fit's margin is at most 1.2 before it loosens. If his ring already has ribs, A and B are the same holder.
- **Backup: A, smooth press fit,** which published dialers and Stuart's own use support.
- C adds parts for side softness that has no number yet; D is the simplest but needs a 12 mm solid rod and is stiff sideways.

## 10. Premortem on B

Assume B failed in use. Reasons with some evidence, and countermeasures:

1. The ribs ride out of the grooves at a hard stop. Evidence: groove shape unconfirmed (R17). Countermeasure: confirm the shape and make a fit print before step 5; a slip shows as an index mismatch.
2. Arm stiffness misses the band. Evidence: bending stiffness goes with thickness cubed, and printed thickness varies. Countermeasure: the reversal log measures it; the speed ceiling uses the measured value.
3. Arms break across layers. Evidence: printed parts are weaker between layers (cad/README.md strength table). Countermeasure: orient the arms in the print plane at layout.
4. The shaft press fit loosens. Evidence mixed (R14). Countermeasure: the collet and nut instead.

## 11. Requirement changes found

None beyond PRs 203 to 207.

## Sources

- [Ruland, What to look for in a servo coupling](https://www.ruland.com/media/wysiwyg/PDF/Servo-Couplings-Article-web.pdf), read in full
- [SparkFun, Building a Safe Cracking Robot](https://learn.sparkfun.com/tutorials/building-a-safe-cracking-robot/all), read in full
- [US 4,905,490](https://patents.google.com/patent/US4905490) and [US 5,017,851](https://patents.google.com/patent/US5017851), dial-gripper passages through a fetch summary
- [Bambu Lab filament guide](https://cdn1.bambulab.com/filament/a5e185aed14e6/filament-guide-en-4.pdf), read in full
- [Stoimenov et al. 2024, Tribology in Industry 46(1)](https://tribology.rs/journals/2024/2024-1/9-1546.pdf): PETG on steel, static friction 8 N at 30 N load
- [Polymers 16(21):3018 (2024)](https://pmc.ncbi.nlm.nih.gov/articles/PMC11548368/), Table 9, through a fetch summary
- [Engineering Toolbox, bolt torque](https://engineeringtoolbox.com/amp/bolt-torque-load-calculator-d_2065.html), nut factor 0.2
- Seo et al. 2008, FF-L-2937, Frey et al. 2009: via the requirements and the step-3 process
