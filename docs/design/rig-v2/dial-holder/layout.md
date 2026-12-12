# Layout and sizing: rig v2 dial holder (gripper)

Rig v2 · Status: Draft

Design process step 4 (`docs/design-process/step-4-layout.md`) for the dial holder, the part Stuart calls the gripper. Part-upgrade mode: only the gripper is designed, and the rest of Cracker is fixed context. Inputs: the approved requirements (`requirements.md`, DH-1 to DH-15), the step-3 concept (`concepts.md`: Stuart's gripper as the starting point), and his model `cad/trial/prototype/prototype.step` on his Mac. The scripts in `layout/` reproduce every number: "calc §n" is `layout/layout_calcs.py` (output in `layout_calcs_output.txt`), and "run x" is a CalculiX run by `layout/layout_fea.py` (all runs in `layout/fea_results.json`). Model files derived from Stuart's STEP stay out of this public repository; they are in the project files under `design-step4/dial-holder/`.

## Report for Stuart (one screen)

- **Your gripper as drawn twists too much.** It measures 0.97 N·m per degree with every tooth bearing, and DH-2 needs 1.26 N·m per degree for the whole path, motor shaft included. About a fifth of the twist is in the short hub, nearly half in the tapered spokes, and a third in the arms (twist map below).
- **Recommended layout: a closed cup.** Your ring and its 36 teeth stay exactly as drawn. The four arms and the cross plate become a solid wall 5 mm thick, as thick as the ring, and a solid 4 mm plate. The hub grows to 20 mm across with a 12 mm long bore (5 mm today).
- **How many teeth bear sets the stiffness.** The teeth have 0.15 mm of side play, so only the teeth that touch first carry torque. The cup measures 6.7 N·m per degree with every tooth bearing, 6.0 with four and 3.7 with two. At running torque one tooth alone would let the ring turn 0.04 to 0.06 mm, more than printed teeth vary (0.03 to 0.04 mm), so more teeth close up and share the load. I design for four teeth, fewer than the half (a third when accuracy is poor) that metal spline design assumes. With four bearing, the whole path meets DH-2 unless more than 25 mm of shaft twists inside the 48 mm motor, with the model allowed to be 9% too stiff.
- **Alternative that keeps your arms and windows** (arms 20 mm, spokes 16 mm): 4.6 N·m per degree with every tooth bearing, 3.9 with four and 2.0 with two, so it meets DH-2 in fewer cases than the cup.
- **Press fit (plastic only, your decision of 11 Dec):** the longer bore needs about half the squeeze of today's 5 mm bore for the same grip (0.86% against 1.92% stretch). A small fit test piece picks the drawn bore size: five hubs with bores drawn 4.85 to 5.05 mm, pressed onto a 5 mm drill bit's shank. Pass: holds a full 1.5 L water bottle hung 100 mm out (1.47 N·m) without turning, with no cracks. The chosen hub stays on the shank and is tested again at one week and one month.
- **Long-term grip:** published PETG data reach only 28 hours and disagree, keeping 64% to 96% of the grip. The gripper still holds the motor's full 0.44 N·m as long as the fit keeps 47% of its grip, and the firmware's slip check catches a slip if one ever happens.
- **Pressing it on:** about 420 to 590 N by friction alone. Plan for up to about 1200 N (120 kg), because printed PETG fits took about twice their pull-out force to press in. A bench vise gives that. Push on the hub's end face with the rear shaft tip held, so no force goes through any bearing.
- **Printing:** Bambu PETG Basic, motor-side face down on the bed, solid (100% infill), Bambu's standard PETG settings, no supports. Across the layers, even the worst fault impact could grow more than 10 times before the layers fail.
- **Test prints (three small pieces):** the fit test piece, a ring-only piece to check the teeth on the knob, and one calibration beam to check the simulation against a real print.
- **Your call (on the card):** did the windows in your gripper do a job, such as letting you see something? If not, the closed cup goes to step 5.

## 0. Published design practice

| Element | What the practice says | Source | How it is used here |
|---|---|---|---|
| Plastic hub pressed on a metal shaft | Size the interference from the hub's allowed strain with thick-cylinder (Lamé) equations; holding torque from pressure times friction; joints creep and relax, so knurl, groove or test at the use temperature; heating the hub eases assembly | [DuPont General Design Principles](https://academic.sun.ac.za/mad/catalogs/dfmguidelines/dupontgeneraldesignprinciples.pdf), press fittings pp. 81-82 | Calc §3 equations; the fit test piece is re-tested over a month (item 15); knurling is ruled out because the shaft cannot be changed (Stuart, 11 Dec 05:53Z) |
| Allowed strain for a first design | "20% of the strain at the yield point" for plastics with high elongation; use the creep modulus for long-term stress; test prototypes. Metal shaft in a plastic hub: Fig. 7.11, case B | [Ticona, Designing With Plastic: The Fundamentals](https://res.cloudinary.com/engineering-com/image/upload/v1639229518/tips/Designing_With_Plastics_-_Ticona_Brochure_vghwzt.pdf), 3.5.4 and 7.5 | Calc §3: the cap gives 0.66 to 0.80% strain; the design needs 0.86%, so the fit test piece decides |
| Printed PETG press fits | Bearings pressed into printed PETG housings drawn 0.1 and 0.2 mm under size took up to 583 and 588 N. Press-in took about twice the pull-out force (about 600 N against 300 N); a second press took about 33% less force and pull-out about 17% less | [Petrović et al. 2024](https://scidar.kg.ac.rs/bitstream/123456789/21571/1/M33_MVM%20Petrovic.pdf); [Jovanović Pešić et al. 2025](https://doi.org/10.24874/ti.1947.04.25.06) | Press force plan up to about 1200 N (calc §6); a fresh magnet cap instead of re-pressing the old one (item 14) |
| Fit-critical printed holes | Make test prints of fits in the same filament, orientation and settings | printable-part-design skill, step 8 (Prusa, CNC Kitchen, Protolabs Network); `cad/README.md`: a 5.05 mm drawn bore fitted the same shaft (9 Dec, filament not recorded) | The fit test piece brackets 5.05 mm |
| Friction, PETG on dry steel | Static friction about 8 N at 30 N load (about 0.27), falling slightly as load rises; samples sanded to Ra 0.12 µm | [Stoimenov et al. 2024](https://doi.org/10.24874/ti.1546.08.23.10), Tribol. Ind. 46(1):97-106 | First sizing only; the fit test piece measures the real grip |
| Long-term grip of a held fit | (a) Printed PETG: the time-independent part of the stress is 94 to 96% of the applied stress up to about 20 MPa (model fitted to 10,000 s relaxation stages). (b) Moulded PETG-type copolyester at 30 °C and 1.5% strain: about 28 to 18 MPa in 28 h (64%), still falling; annealed samples kept far more. (c) Printed PETG creep: at half its strength, creep strain was 5% of the elastic strain in 5 h and 10% in 20 h. (d) Practitioner: in an interference fit "the stress will initially reduce, then plateau" | (a) [Cui 2022, MSc thesis](https://era.library.ualberta.ca/items/6804e126-f0f4-4629-b74c-b361bea84b67), Fig. 3-4d, 3-5d; (b) [Weyhe et al. 2023](https://doi.org/10.1016/j.mtcomm.2023.107241), Fig. 5B and 8C, read from the plots; (c) [Stankevics et al. 2025](https://doi.org/10.3390/polym17152075), sec. 4.3; (d) [The Madison Group](https://madisongroup.com/?p=1526), case study (experience, not a test) | Calc §6 carries 64% and 94% as the two cases; no data past 28 h were found, so the fit test piece is re-tested at one week and one month |
| Pressing onto a motor shaft | "In order to avoid damage to the motor, always support the motor shaft during the press-on assembly"; never press at an angle. A screw "is intended to support the end of the NEO's shaft while pressing on the pinion". A 42 mm stepper allows 15 N axial load | [IMS Gear assembly instructions](https://www.imsgear.com/fileadmin/user_upload/IMS_Montageanleitung_Tabelle_E.pdf); [REV Robotics, pinion pressing](https://docs.revrobotics.com/brushless/neo/v1.1/pinion-pressing); [Oriental Motor PKP catalog](https://www.orientalmotor.com/products/pdfs/2018-2019/A/PKP-Series-2-Phase-5-Phase-Stepper-Motors-Drivers.pdf), p. 43 | Item 14: the press force goes from the hub through the shaft to its supported rear tip |
| Teeth sharing the load | Metal splines are sized as if "only half the teeth carry the load" "because of spacing errors"; "With poor manufacturing accuracies", as if a third do (factor 6 in place of 4) | [Dudley 1957, "When splines need stress control"](https://files.engineering.com/files/0839775a-6613-4fe3-9f75-e03535411646/WhenSplinesNeedStressControl_ArtY1957_Dudley.pdf), Product Engineering, p. 318 | Item 5: design case four teeth of 36 |
| Accuracy of printed teeth | Chordal tooth thickness of printed spur gears spread over 0.03 to 0.04 mm, standard deviation 0.008 to 0.009 mm (Nylon CF15, gear tooth caliper read to 0.01 mm) | [Bakardzhiev et al. 2026](https://doi.org/10.3390/ma19112297), Materials 19(11):2297, Tables 18 and 20 | Item 5 and calc §4; no such data were found for the X1C or PETG |
| Seam placement | Aligned and Nearest seams go first to a "concave non-overhang vertex"; a seam is "a kind of gap between the start point and the end point of each perimeter" | [Bambu Lab wiki, Seam](https://wiki.bambulab.com/en/software/bambu-studio/Seam) | Item 12 |
| Combined stress across layers | The Tsai-Hill criterion predicted the tensile strength of PETG printed at 45° within 0.6 to 3.5%; measured shear strength 20.8 to 31.4 MPa | [Popa et al. 2025](https://doi.org/10.3221/IGF-ESIS.73.11), Fract. Struct. Integr. 73:153-165 | Item 13, applied across layers by analogy (labelled) |
| Commercial auto-dialers | Searched makers' pages and trade press for how they couple to the dial; found no coupling details | none | Nothing taken |

## 1. Spatial layout

All heights are in gripper coordinates: z = 0 at the ring's bottom face (dial side), +z toward the motor (calc §1; `concepts_measure_output.txt`).

| Item | z (mm) | Note |
|---|---|---|
| Ring with 36 teeth (kept as drawn) | 0 to 5 | Outside 61.4 mm, inside 51.4 mm |
| Knob top | 15 | 10 mm of free space above it |
| Bore (shaft tip flush with its lower end) | 25 to 37 | 12 mm long; today 25 to 30 |
| Plate, motor-side face | 37 | 2 mm below Cracker's front mount |
| Front mount and front bearing, lower faces | 39 | Fixed context |
| Motor mounting face | 49 | Fixed context |

Both layouts stay inside Stuart's ring, 61.4 mm across, so from straight in front they cover no more of the dial than his gripper does today (DH-14). No wiring or sensor sits near the gripper; the angle sensor is on the rear shaft. Two layouts were sized, because the closed cup is the stiffer shape and the open form keeps his look:

| | Closed cup (recommended) | Arms and windows kept |
|---|---|---|
| Body | Wall 5 mm, plate 4 mm, hub 20 mm across | Wall 3 mm with four windows between 20 mm arms; plate 4 mm with four openings between 16 mm spokes; hub 20 mm |
| Stiffness, body alone, with every / four / two teeth bearing | 6.69 / 5.97 / 3.75 N·m per degree | 4.57 / 3.86 / 2.05 N·m per degree |
| Most shaft twist inside the motor that still meets DH-2, four teeth bearing | 26 mm (25 mm if the model is 9% too stiff) | 19 mm (17 mm if the model is 9% too stiff) |
| Filament | 43.6 cm³, about 54 g | 24.5 cm³, about 31 g |
| Overhangs at 45 to 60° | None | 467 mm² |
| Walls under 1 mm to fix in step 5 | None (thinnest 1.05 mm, the teeth) | About 161 mm² |

Filament mass uses the profile's 1.25 g/cm³. Why the cup is stiffer: a closed tube resists twisting far better than separate arms, because the whole wall carries shear around the axis. Why the wall is 5 mm: when few teeth bear, the ring and wall carry the torque as point loads at those teeth, so a thick wall helps most then. With two teeth bearing, 5 mm of wall gives 3.75 N·m per degree against 2.80 for 3 mm; with every tooth bearing, 6.69 against 6.54. At 5 mm the wall's inside lines up with the tooth roots, so the 45° chamfer under the ring is gone.

## 2. Load path

Every load case (requirements section 4) takes one path: knob → teeth (contact on the groove sides) → ring → wall or arms → plate or spokes → hub → press fit → motor shaft → rotor. The torque reacts in the motor; the vault and Cracker carry the rest as built. The press fit carries torque by friction. The teeth carry torque by bearing on the groove sides. The gripper's own weight, about 54 g, has no load case.

## 3. Constraint check

- The press fit fixes the gripper to the shaft in all six directions, and the motor's bearings locate the shaft.
- The teeth fix rotation only. They have 0.15 mm of side play (grooves 1.2 mm, teeth 1.05 mm), so the teeth that touch first carry the torque; how many depends on print scatter (item 5). The ring has 0.14 to 0.32 mm radial clearance on the knob, and the tooth tips 0.24 to 0.28 mm (calc §4, straight knob taper assumed). The gripper is free to slide along the knob: the knob top is 10 mm below the hub.
- So nothing forces the shaft and the dial together; each direction is held once. Stuart reports the motor and dial are in line, and the model agrees to 0.000 mm (12 Dec 05:14Z; `concepts_measure_output.txt`).

## 4. Internal loads

| Load | Value | Where | Source |
|---|---|---|---|
| Running torque | 0.113 to 0.169 N·m, both ways | Whole path | Requirements section 4 |
| Bolt retraction | up to 0.225 N·m | Whole path | Same |
| Open hard stop and stall | 0.44 N·m (motor holding torque) | Whole path; sizing case | DH-3 |
| Fault impact | 0.9 to 2.7 N·m for 0.1 to 0.5 ms; cracking acceptable | Teeth, hub | Requirements calc §4; Stuart 11 Dec 05:34Z |
| Press-fit pressure at the bore | about 8 MPa; hoop stress about 10 MPa | Hub | Calc §3 |
| Pressing force | 421 N for the design fit and 589 N for a fit that just holds the test weight, by friction alone; plan for up to 842 to 1177 N, because press-in ran about twice pull-out | Hub end face → shaft → rear shaft tip | Calc §3, §6 (F = 2T/d); Jovanović Pešić 2025 |
| Putting it on the dial | Friction of the ring sliding on the knob, along the shaft; the ring has radial clearance (item 3) | Hub → press fit → shaft → motor bearings; a comparable 42 mm stepper allows 15 N axial load | Oriental PKP catalog p. 43 |

## 5. Error budget split

- **DH-2 (1.26 N·m per degree, knob to shaft):** the motor shaft and the gripper are springs in series, so the gripper's share depends on how much shaft twists. Calc §2 counts 12 mm of free shaft plus the full 12 mm bore (conservative) plus 0, 10 or 23 mm inside the motor. 23 mm is about the middle of the 48 mm motor body, where the rotor's torque would centre if the rotor filled the body; this bound is my assumption, because the motor drawing does not show the rotor.

| Shaft inside the motor | Shaft alone | Body stiffness needed | Cup, every tooth | Cup, four teeth | Cup, two teeth | Arms and windows, every tooth | Stuart's body, every tooth |
|---|---|---|---|---|---|---|---|
| 0 mm | 3.35 | 2.02 | 2.23 | 2.14 | 1.77 | 1.93 | 0.75 |
| 10 mm | 2.36 | 2.70 | 1.75 | 1.69 | 1.45 | 1.56 | 0.69 |
| 23 mm | 1.71 | 4.80 | 1.36 | 1.33 | 1.17 | 1.24 | 0.62 |

Values in N·m per degree, whole path except "body stiffness needed", which is what the gripper alone must reach for the path to make 1.26 (calc §2, §4).

- **How many teeth bear.** The teeth carry torque only where they touch the groove sides, and with 0.15 mm of side play the first teeth to touch take it all. Fewer teeth make the body softer, because the ring and wall then carry point loads: one tooth 1.16, two 3.75, four 5.97, every tooth 6.69 N·m per degree. Three things set the design case:
  1. Metal splines are sized as if half the teeth bear, a third when accuracy is poor (Dudley 1957).
  2. Printed teeth vary in thickness over 0.03 to 0.04 mm (Bakardzhiev 2026). At running torque, 0.113 to 0.169 N·m, one tooth alone would let the ring turn 0.04 to 0.06 mm at the teeth, so every tooth within that distance of touching closes up and bears too (calc §4).
  3. My estimate in calc §4, with the gaps spread evenly, puts 8 to 14 teeth in contact at running torque, and 5 or 6 if the knob's grooves scatter as much as the teeth. This is my own model, not a published method.

  So the design case is four teeth (a ninth of 36), and two teeth is shown as a worse case. With four, the cup meets DH-2 unless more than 26 mm of shaft twists inside the motor (25 mm if the model is 9% too stiff, 22 mm if 25%). With two, the limit is 18 mm (16 mm, 11 mm).
- **DH-1 (0.022°):** met through DH-2, which was derived from it (requirements, DH-1 and DH-2).
- **DH-4 (fixed offset, 0.87° demand, 0.57° wish):** tooth play 0.35° plus the running twist both ways, 0.16 to 0.25° with four teeth bearing, gives 0.51 to 0.60°. That meets the demand, and the wish only when little shaft twists inside the motor. With two teeth bearing it is 0.54 to 0.64° (calc §4).

## 6. Tolerance stack

- **Along the shaft:** the pusher stops on the shaft tip, so the tip sits flush with the bore's lower end. The plate's top face then sits 2.0 mm below the front mount, against a 0.3 to 0.5 mm starting clearance for moving parts (`cad/README.md`). The shaft's length tolerance, 24 ± 1 mm (DH-11), moves the gap to 1.0 to 3.0 mm.
- **Bore:** the drawn size comes from the fit test piece, because printed vertical holes come out smaller than drawn and vary with filament and settings. `cad/README.md` records only one result: a 5.05 mm drawn bore "fits" the same shaft.
- **Ring on the knob:** clearances in item 3, as Stuart's gripper has today. The ring-only piece checks them on his X1C.

## 7. Bought parts

None. The motor shaft is Cracker's.

## 8. Filament

| Screen (limits a bigger section cannot fix) | Need | Bambu PETG Basic | Result |
|---|---|---|---|
| Temperature | Room air up to 32 °C (DH-13) | Heat deflection 65 °C at 1.8 MPa; the Bambu Studio profile's `temperature_vitrification` is 55 °C | Passes |
| Sunlight, oil | Indoors; none | Resists most oils | Passes |
| Rubbing | Ring slides on at set-up only | | Passes |

PETG ranks first by Stuart's order (PETG, PLA, ASA; 10 Dec 22:02Z). Stiffness, strength and long-term grip are met by sizing (items 10 to 13). Sources: [Bambu PETG Basic data sheet V2.0](https://cdn.shopify.com/s/files/1/0380/5149/files/Bambu_PETG_Basic_Technical_Data_Sheet.pdf); [Bambu Studio PETG Basic profile](https://github.com/bambulab/BambuStudio/blob/58a36385bf78ae1583071c22d962dd5bc1c915c7/resources/profiles/BBL/filament/Bambu%20PETG%20Basic%20%40base.json)

Creep and relaxation (item 8; DH-8, months on the dial): no torque is held on the gripper between runs, so only the press fit carries a lasting load, and it is held at a fixed squeeze (relaxation, not creep). Item 0 gives the evidence; calc §6 shows DH-3 holds down to 47% of the grip. No published PETG relaxation data reach past 28 h, so DH-8's months cannot be shown by analysis alone; the fit test piece's one-week and one-month retests and the firmware's slip check cover the gap (item 15).

## 9. Orientation

**Plate down:** the motor-side face sits on the bed, the ring is at the top, and the bore and ring axes are vertical.
- The bore is fit-critical, so it prints vertical (skill step 3), with its opening on the bed, as the measured 5.05 mm fit was printed.
- The press fit's hoop stress runs around the bore, along the layers (print check: 0° to the layers).
- Torque on the hub and wall puts shear on the layer planes in any orientation that keeps the bore vertical; item 13 sizes it with the Z strength.
- Ring down instead would leave the 55 mm plate as a flat roof over the cup.

Print check (`layout/print_check_output.txt`, pictures `layout/print_check_closed_cup.png` and `print_check_open_form.png`): both fit the bed (61.4 × 61.4 × 37 mm). The closed cup has 2940 mm² on the bed, no overhang at 45 to 60° and no wall under 1 mm; the 3 mm wall's 45° chamfer under the ring (202 mm²) is gone. Both have 46 mm² over 60°: the downward ends of the teeth, about 1.1 × 1.1 mm each, 32 mm up. Step 5 gives them 45° ramps.

## 10. First-order sizing

- **Bore length 12.0 mm:** the 14.0 mm of shaft below the front mount, less a 2.0 mm gap (calc §1). Stuart's hunch of 11 Dec 05:57Z, a tighter fit and a longer hole for more contact, holds: at 12 mm the fit needs 0.86% stretch and about 10 MPa hoop stress to hold 0.88 N·m hot and relaxed, against 1.92% and 21.5 MPa at 5 mm (calc §3).
- **Margin on the fit:** 2 × 0.44 N·m. It is my choice inside DH-9's "generous margin", because no source sets one for this; it leaves room for friction scatter and relaxation. The gripper is pressed on once, so Jovanović Pešić's one-third loss on a second press does not apply to it.
- **Hub 20 mm across:** a thick hub turns interference into pressure efficiently (geometry factor 1.13; calc §3). Its 7.5 mm wall also stiffens the body (runs: hub 16 mm, 4.97; hub 20 mm, 6.06 N·m per degree, both with a 3 mm plate, every tooth bearing). Most of the cup's remaining twist is in the hub, where the torque crosses outward from the 5 mm bore (calc §8: hub 9.4, plate 55.5, wall 182 N·m per degree in series).
- **Plate 4 mm:** a thicker plate helps (3 → 4 mm: 6.06 → 6.54, every tooth bearing).
- **Wall 5 mm:** with every tooth bearing, the wall barely matters (3, 4, 5 mm: 6.54, 6.63, 6.69). When few teeth bear it matters more: two teeth 2.80 → 3.75, four teeth 5.73 → 5.97 (3 → 5 mm). At 5 mm the cup uses 9 cm³ (11 g) more filament.
- **Teeth carried up the grooves (checked, not adopted):** the knob's grooves are open at the top, so the teeth could run 8 mm further up, to 13 mm. With two teeth bearing this gave 4.42 against 3.76 N·m per degree at the same mesh, 18% more (runs w5t13c2ki_h20, w5c2ki_h20). Four teeth already meet DH-2, and the longer teeth would bear only if the grooves keep their 1.2 mm width up the knob, which was not measured.
- **Teeth:** kept as Stuart drew them. At 0.44 N·m, root bending is 5.7 MPa on four teeth. A 2.7 N·m fault impact on one tooth alone gives 139 MPa and could crack it, which Stuart accepts (calc §4). At that torque two teeth alone would bend about 0.3 mm, far more than the scatter, so many teeth share it.

## 11. Simulation S1: torsional stiffness

**Question, written first:** how stiff, knob to shaft, is the ring-arm-spoke-hub body as drawn and as resized? Beam estimates put Stuart's body at 0.9 to 2.3 N·m per degree, which straddles DH-2, so hand calculation could not settle it. **Question added after the fresh-context review:** how much softer is each body when only a few teeth touch the knob?

**Set-up** (`layout/layout_fea.py`): CalculiX, quadratic tetrahedra (C3D10). The bore surface is fixed: a rigid shaft and a perfect fit, so the fit itself adds no twist. A rigid knob takes 0.44 N·m. Material: PETG Basic data sheet, 1460 MPa in the layers and 1120 MPa across them. Poisson's ratio 0.36 is inside the published 0.35 to 0.38 ([Materials 2025, 18(5):1086](https://www.mdpi.com/1996-1944/18/5/1086)). The shear moduli (537 and 412 MPa) come from the isotropic relation in each direction, which is my assumption; the run with 1120 MPa everywhere bounds it.

**Knob contact:** the first runs tie every tooth surface to the knob ("every tooth"). The teeth-bearing runs tie only one side face of 1, 2 or 4 evenly spaced teeth, and only the part of that face inside the knob's groove, with the knob pivoting on the dial's axis; the mesh is 0.2 mm around the loaded teeth. Three large runs used CalculiX's iterative solver to fit in memory; on the same model it matched the direct solver within 0.03% (runs w5c2k_h14, w5c2ki_h14). Earlier teeth-bearing runs tied the whole side face, including the part above the knob (runs whose `knob` field lacks `knob_r` in `fea_results.json`); they came out 3 to 6% stiffer and are superseded.

**Known-answer check first** (`layout/torsion_check.py`): a tube twisted through the same rigid-body tie matched G·J/L within 0.01%, both isotropic and with the orthotropic constants above (`torsion_check_output.txt`).

| Body and knob contact | Mesh size (mm): stiffness (N·m per degree) | Reaction moment (N·mm) |
|---|---|---|
| Stuart's gripper as drawn, every tooth | 3.0: 0.982; 2.0: 0.979; 1.4: 0.972; 1.0: 0.969; 0.7: 0.969 | −440, equal to the load |
| Same, two teeth | 1.4: 0.656 | −440 |
| Closed cup, 5 mm wall, every tooth | 2.0: 6.693; 1.4: 6.690; 1.0: 6.708 | −440 |
| Same, four teeth | 1.4: 5.965 | −440 |
| Same, two teeth | 2.0: 3.763; 1.4: 3.747; 2.0 with 0.15 mm at the teeth: 3.760 | −434 to −440 (iterative runs within 1.3%) |
| Same, one tooth | 1.4: 1.156 | −440 |
| Same, teeth up the grooves to 13 mm, two teeth | 2.0: 4.424 | −438 |
| Closed cup, 3 mm wall (first sizing), every tooth | 2.0: 6.553; 1.4: 6.545; 1.0: 6.567 | −440 |
| Same, torque reversed | 1.4: 6.545 | +440 |
| Same, 1120 MPa everywhere (lower bound) | 1.4: 5.195 | −440 |
| Same, four teeth / two teeth | 1.4: 5.734 / 2.796 | −440 |
| Arms and windows kept (arms 20 mm, spokes 16 mm), every tooth | 1.4: 4.570; 1.0: 4.574 | −440 |
| Same, four teeth / two teeth | 1.4: 3.86 / 2.046 | −440 |
| Same with arms 14 mm, spokes 10 mm, every tooth | 1.4: 3.205 | −440 |

- **Hand estimates against the runs:** Stuart's body: 0.9 to 2.3 by beam formulas before the run, 0.97 simulated, at the soft end. The twist map (`twistmap_output.txt`) shows why: about 22% of the twist is in the 5 mm hub, about 47% in the spokes, which taper toward the arms, and about 31% in the arms. The closed cup (calc §8): hub, plate and wall as torsion springs in series give 7.5 for the 3 mm wall and 7.7 for the 5 mm wall, and the simulations are 13% softer, as expected from the plate's corners and the chamfer, which the formulas leave out. Treating the hub as a plain tube instead gave 12.5; the bore is held along its whole length, so the torque crosses the hub radially, and that is where most of the cup's twist is. A pre-run estimate for the first cup variant (3 mm plate, 16 mm hub) gave 6.6 against 4.97 simulated. Neither pre-run estimate was saved as a script. The calc §8 estimates assume every tooth bears; the teeth-bearing runs have no hand estimate and rest on their convergence and reactions.
- **Both directions and symmetry:** Stuart's body is mirror-symmetric (section mismatch 0.00 to 0.05%; `symcheck_output.txt`), and the cup is round. The reversed run matches, so large-deflection analysis is not needed.
- **Expected error:** published stiffness models of printed parts were within about 9% at full density and up to 25% too stiff with infill (Gonabadi 2022; Martulli 2021, as cited in step 4 item 11). The gripper prints solid, so 9% is the expected error; calc §4 shows both. The calibration beam checks the material on Stuart's printer.

Picture summaries, each showing the shape cut in half, the twist drawn many times larger, the stress, and the mesh convergence: `layout/stuart_sim.png`, `layout/layout_sim.png` (5 mm wall cup, every tooth), `layout/layout_sim_two_teeth.png`, `layout/open_sim.png`. The convergence plot shows each answer staying flat as the mesh gets finer.

## 12. Print settings

| Setting | Value | Basis | Source |
|---|---|---|---|
| Nozzle temperature | 255 °C (first layer 245 °C) | Data valid at these settings: data-sheet specimens printed at 255 °C | Data sheet; Bambu Studio X1C profile |
| Bed | 70 °C | Data-sheet specimens at 70 °C | Same |
| Layer height | 0.20 mm | The data sheet gives none; maker's standard profile | Bambu Studio 0.20 mm Standard |
| Line width | 0.42 mm (inner walls 0.45 mm) | Maker's profile | Same |
| Walls; top and bottom layers | 2 walls; 5 top and 3 bottom layers (corrected in step 5 from "3 top") | Maker's profile; with 100% infill the rest is solid infill, so the part is solid either way | Process profile |
| Elephant foot compensation | 0.15 mm (added in step 5) | Maker's profile, `fdm_process_single_0.20` | Process profile |
| Speed, walls and solid infill | 150 mm/s or less | Data-sheet specimens at 150 mm/s | Data sheet |
| Cooling | Maker's profile | The data sheet gives none | Bambu Studio |
| Infill | 100% | The press fit needs a solid hub to match the equations and the test piece; the simulation and the data-sheet specimens are solid; no mass or print-time wish exists (item 12d) | Calc §3; S1 |
| Seam position | Aligned (profile default) | Aligned seams go first to concave corners; on the toothed face those are the tooth roots, which sit 0.14 to 0.32 mm outside the knob, clear of the groove sides the teeth bear on | Bambu Lab wiki; calc §4 |
| X-Y hole compensation | 0 (profile default) | The fit test piece must use the same value for its result to carry over | Profile |
| Supports | None | Teeth ends get 45° ramps in step 5 | Item 9 |
| Annealing | None | The calibration beam and fit test piece measure the part as printed | |

Bambu Studio profiles cited: [Bambu PETG Basic @BBL X1C](https://github.com/bambulab/BambuStudio/blob/58a36385bf78ae1583071c22d962dd5bc1c915c7/resources/profiles/BBL/filament/Bambu%20PETG%20Basic%20%40BBL%20X1C.json) and the [process base profile](https://github.com/bambulab/BambuStudio/blob/58a36385bf78ae1583071c22d962dd5bc1c915c7/resources/profiles/BBL/process/fdm_process_common.json).

## 13. Across-layer check

Criterion: Tsai-Hill on the layer planes, (σ_z/39 MPa)² + (τ/22.5 MPa)², failure at 1. Here σ_z is tension across the layers and τ is shear on the layer planes. 39 MPa is the data sheet's Z strength. 22.5 MPa (39/√3) is my estimate of layer shear strength; it sits at the low end of Popa's measured 20.8 to 31.4 MPa. Popa validated Tsai-Hill for raster angles within the layers, so using it across layers is by analogy.

| Body, every tooth bearing | Reserve at 0.44 N·m | Reserve at 2.7 N·m fault impact |
|---|---|---|
| Closed cup, 5 mm wall (mesh 1.4 mm) | 76 | 12.3 |
| Closed cup, 3 mm wall (mesh 1.0 mm) | 67 | 10.9 |
| Arms and windows kept | 50 | 8.2 |
| Stuart's gripper as drawn | 21 | 3.4 |

Reserve = 1/√(index). The peaks sit at the edges of the fixed bore and the rigid teeth, where the model's rigid ties overstate stress and the peak grows as the mesh is refined (3 mm cup: 12.3 at 1.4 mm, 10.9 at 1.0 mm), so the true reserves are larger (`stresses_output.txt`). In-plane stresses in both layouts are about 7 MPa at 2.7 N·m, against 48 MPa. Hub shear by hand: 0.28 MPa at 0.44 N·m (calc §5). Every stress is in the linear range.

With two teeth bearing at 0.44 N·m, run w5c2k_h14 peaks at 24 MPa in the layers and 9 MPa across them (reserve 4.1), at the edge of the tied patch on each loaded tooth face. That edge is where the rigid tie stops, a point where computed stress keeps growing as the mesh is refined: going from 0.2 to 0.15 mm there raised the peak in-layer stress from 23 to 27 MPa and the layer shear from 3 to 8 MPa, while the stiffness moved 0.07% (runs w5c2ki_h20, w5c2ki_h20_f15). So it is not a real stress. By hand, two teeth at 0.44 N·m carry 9 N each: about 2 MPa of bearing on the engaged faces and 11 MPa of root bending, against 48 MPa along the layers (calc §4).

Fatigue: step 2 sets no cycle count (DH-9: no fixed life), so no fatigue check is made. For scale, root bending at the top running torque is about 2 MPa on four teeth, 5% of the strength along the layers.

## 14. Assembly and maintenance

1. Take the magnet cap off the rear shaft.
2. Hold the motor's rear shaft tip against a solid stop: one jaw of a bench vise or bar clamp. Reaching it with the motor in Cracker or taken out is settled in step 5 from the model.
3. Start the gripper square on the front shaft (the bore mouth gets a chamfer as a lead-in).
4. Press with a flat printed pusher on the hub's end face inside the cup, never on the ring. The pusher stops on the shaft tip, so the tip ends flush.
5. Fit a freshly printed magnet cap. It is a press fit too (5.05 mm bore, `cad/README.md`), and a second press on a printed PETG fit took about a third less force and held about 17% less (Jovanović Pešić).

The force path is pusher → hub → shaft → rear tip, so no force passes through the motor's or Cracker's bearings. That follows the makers' rule above; the 15 N rating of a comparable motor shows why. The gripper comes off the dial by hand and stays on the shaft (DH-6). To replace it, press it off the same way in reverse: with the motor out of Cracker, rest the hub's motor-side face on supports either side of the shaft and push the shaft tip with a pin punch from inside the cup, so the force again stays out of the bearings. Step 5 designs the supports. One piece is right: splitting the part would add a joint to the measurement path.

## 15. Test prints, premortem and review

**Test prints** (printable-part-design step 8), PETG Basic, the item 12 settings, and the gripper's orientation:

| Piece | The one question | How | Pass |
|---|---|---|---|
| Fit test piece: five hubs, 20 mm across, 12 mm bore drawn 4.85, 4.90, 4.95, 5.00, 5.05 mm, each with a 12 × 8 mm lever arm and a hole 100 mm from the bore | Which drawn bore holds the design grip on a 5 mm shaft without cracking? | Wipe the shank and each bore with isopropyl alcohol, as for the motor shaft. Press each hub onto the shank in a vise the way the real one goes on: the bit's point in a shallow hole in a scrap of wood, a flat block on the hub's far face, closed until the block meets the shank end. Wait 24 h. Clamp the bit by its fluted end, draw a pen line across hub and shank end, and hang a full 1.5 L bottle from the hole for 2 minutes. Leave the chosen hub on the shank and hang the bottle again after one week and one month | No turning (line unbroken) and no crack. Use the loosest size that passes |
| Ring-only piece: the ring and teeth with 5 mm of wall | Do the printed teeth slide onto the knob by hand with no play you can feel? | Push it onto the vault's knob and turn it back and forth | Slides on and off by hand; no felt play |
| Calibration beam: 80 × 10 × 3 mm, printed flat | Does the simulation's stiffness match a real print? | Clamp one end, hang 200 g at 80 mm, read the tip drop against a ruler | Within 15% of 10.2 mm (calc §7) |

- **Pass level:** the design fit holds 1.05 N·m new on the smallest motor shaft. A drill bit's shank size is not published, so the pass level allows the shank to be up to 12 µm bigger than the smallest shaft: 1.35 N·m, met by the 1.47 N·m bottle. Waiting 24 h puts the first day of relaxation, the fastest part, inside the result (calc §6). If the motor shaft is looser than the shank, the slip check catches it; if it is tighter, the press force and stretch rise, and a crack would show on the part.
- **Why a plain hub:** the test hub is the part's hub without its plate. The real hub's 4 mm plate stiffens one end, so at the same drawn bore the real part grips a little more and its bore's hoop stress is no higher. The test errs on the safe side for both.
- **The retests:** the one-week and one-month hangs extend the relaxation evidence past the 28 h of published data, on Stuart's own print. DuPont's guide calls for testing press fits because joints creep and relax (item 0).

**Premortem** (it is six months on and the gripper failed; why?):
1. *The fit relaxed and slipped.* Countermeasures: a 12 mm bore, a measured pass level, the 24 h wait and the one-week and one-month retests. The firmware's dial slip check flags it (Stuart, 11 Dec 12:08Z). If it happens, the first fix is a tighter drawn bore from the same test-piece set. Annealing the hub before pressing cut relaxation sharply in Weyhe's tests; using it on this part would be my idea and would need its own test.
2. *Fewer teeth bore than planned, or the model is too stiff, and DH-2 was missed.* Countermeasures: the 5 mm wall (two teeth: 3.75 against 2.80 N·m per degree), a design case of four teeth, below spline practice, and the calibration beam.
3. *A seam bump on a tooth face made one tooth carry the load.* Countermeasure: aligned seams go to concave corners, the tooth roots, which sit outside the knob; step 5 checks this in the slicer preview.
4. *Pressing cracked the hub or loaded the motor.* The fit test piece checks for cracks at the same fit; the force path skips the bearings; the vise is planned for up to about 1200 N.
5. *A tooth cracked at a fault impact.* Accepted; reprint (Stuart, 11 Dec 05:34Z).

**Fresh-context review** (a reviewer with no earlier context read the draft and the scripts):

| Finding | Response |
|---|---|
| The simulation tied every tooth to the knob, but with 0.15 mm of play only some teeth bear | Agreed. Teeth-bearing runs added, the wall raised to 5 mm, and a design case of four teeth set (items 5, 10, 11) |
| The shaft and dial axes could be offset | Not changed: Stuart reports them in line and the model agrees (item 3) |
| DH-8's months cannot be shown from 28 h of data | Agreed. Said so; the fit test piece is re-tested at one week and one month; the slip check stays the catch (items 8, 15) |
| The worst-case grip formula in calc §6 was wrong | Fixed |
| The test piece should be cut from the part; the shank's size is unknown | The test hub is the part's hub; why the missing plate errs safe and what a different shank does are added (item 15) |
| The press force ignored press-in running about twice pull-out | Fixed: plan for up to about 1200 N (items 4, 14) |
| The 2× margin had no basis | Relabelled as my choice inside DH-9 (item 10) |
| The magnet cap was re-pressed, and the gripper was cut off to replace it | A fresh magnet cap, and pressing off in place of cutting (item 14) |
| The calibration beam checks only one modulus | Kept: the run with 1120 MPa everywhere (5.20) bounds both shear moduli (item 11) |
| Walls and top and bottom layers, fatigue, the axial load on the motor, and which estimates have scripts were missing | Added (items 4, 11, 12, 13) |

## Changes from step 3

- Step 3, DH-2 row: "Yes, by sizing the arms and spokes". Finding: Stuart's arms and spokes as drawn give 0.97 N·m per degree with every tooth bearing. Resized (arms 20 mm, spokes 16 mm) they give 4.57 with every tooth bearing and 2.05 with two. A closed cup with a 5 mm wall gives 6.69 with every tooth bearing and 5.97 with four, and meets DH-2 in the design case (item 5).
- Step 3, premortem item 4 (a longer hub rubbing on the front mount): the plate stops 2.0 mm below the front mount (item 6).

## Left for step 5

- 45° ramps under the teeth ends.
- Chamfer the bore mouth (lead-in and elephant's foot) and the bed edge.
- Check in the slicer preview that the seams land on the tooth roots.
- Settle access to the rear shaft tip for pressing; design the pusher and the supports for pressing off.
- Draw the bore at the size the fit test piece picks.

## Reproducing

From `layout/`, after `pip install -r cad/requirements.txt` at the repository root and with CalculiX (`ccx`) installed; `LAYOUT_WORK` (default `/tmp/fea`) holds model files and solver output.

1. `python3 layout_calcs.py`
2. `python3 extract_dial_mount.py <path to prototype.step>`
3. `python3 layout_body.py 5 4 20 5 $LAYOUT_WORK/body_w5.0_p4.0_h20.0.step` (recommended cup; `3 4 20 5` for the first sizing; add `13` as a sixth argument for teeth up the grooves); `python3 layout_body_open.py 3 4 20 5 20 16 $LAYOUT_WORK/open_a20_s16.step` (arms and windows)
4. `python3 torsion_check.py`, then `python3 layout_fea.py <step> <mesh mm> ortho 440 <run name>` for each every-tooth run in `fea_results.json` (`1120` in place of `ortho` for the lower bound, `-440` for the reversed run). Teeth-bearing runs: `KNOB_R=1 python3 layout_fea.py <step> <mesh mm> ortho 440 <run name> 2.65 flanksN` with N = 1, 2 or 4, and `TOOTH_Z=13`, `FLANK_H=0.15` or `CCX_ITER=1` where the run's `knob` field in `fea_results.json` names them. Run one at a time: the largest need about 12 GB of memory.
5. `python3 stresses.py <run> 440`, `python3 twistmap.py g_h10`, `python3 symcheck.py`, `python3 pictures.py <png> <stl> <run> <label>`
6. `python3 platedown.py <stl> <out.stl>`, then from the repository root `python cad/tools/print_check.py <out.stl> --stress 1,0,0 --as-exported`
