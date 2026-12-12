# Detail design: rig v2 dial holder (gripper)

Rig v2 · Status: Draft

Design process step 5 (`docs/design-process/step-5-detail.md`) for the dial holder, the part Stuart calls the gripper. The baseline is the step-4 layout (`layout.md`) with the closed cup, which Stuart chose on 12 Dec 2026 at 13:30Z ("No, use the closed cup": the windows in his gripper had no job). Part-upgrade mode: only the gripper changes; the rest of Cracker is fixed context.

The Fusion design is the part's definition. `detail/detail_reference.py` builds the same parameters independently in the cloud, so that the checks can run before and after the Fusion model and the Fusion export can be compared with it. "Run x" is a CalculiX run by `layout/layout_fea.py`; results are in `detail/fea_results.json`.

## Report for Stuart (one screen)

To be written when the checks, the test prints and the review are done.

## 1. Model specification

Gripper coordinates as in `layout.md` item 1: z = 0 at the ring's dial-side face, +z toward the motor. Each row is one Fusion user parameter.

**Table P. Gripper**

| Parameter | Value | Source |
|---|---|---|
| `ring_od` | 61.425 mm | Stuart's gripper, read from his model (cylinder face radius 30.7125 mm) |
| `tooth_root_d` | 51.425 mm | Same (radius 25.7125 mm) |
| `ring_h` | 5.0 mm | Same |
| `tooth_n` | 36 | Same |
| `tooth_w` | 1.05 mm | Same (flank to flank); straight sides |
| `tooth_tip_d` | 49.1 mm | Same; tips are flat faces 24.55 mm from the axis |
| `wall` | 5.0 mm, = (`ring_od` − `tooth_root_d`) / 2 | Layout item 10 |
| `cup_h` | 37.0 mm | Layout item 1: plate face 2.0 mm below the front mount |
| `plate_t` | 4.0 mm | Layout item 10 |
| `hub_od` | 20.0 mm | Layout item 10 |
| `bore_z0` | 25.0 mm | Layout item 1: shaft tip flush with the bore's lower end |
| `bore_len` | 12.0 mm, = `cup_h` − `bore_z0` | Layout item 10 |
| `bore_d` | Set by the fit test piece; 5.05 mm until then | Layout items 6 and 15 |
| `ramp_angle` | 45° from vertical, under each tooth's motor-side end, from z 5.0 to 6.16 mm | `cad/README.md` overhang rule; layout item 9 |
| `bore_chamfer` | 0.5 mm × 45° at the bore mouth (bed side) | `cad/README.md` bed edges; layout "Left for step 5". Size: my choice (below) |
| `bed_chamfer` | 0.5 mm × 45° on the plate's outer edge | Same |

Fusion adds one modelling parameter, `tooth_overlap` 0.2 mm: each tooth runs 0.2 mm into the wall so the solids join, as in the reference build; it adds no material outside the wall.

The chamfer size is my choice: the sources (`cad/README.md`, [University of Melbourne Next Lab](https://ms-kb.msd.unimelb.edu.au/next-lab/3d-printing/key-techniques/fillets-and-chamfers-from-design-consideration), [Tom's Hardware](https://www.tomshardware.com/3d-printing/how-to-fix-elephant-foot-issues-in-3d-prints), [Bambu Lab wiki](https://wiki.bambulab.com/en/software/bambu-studio/parameter/elephant-foot)) recommend a bed-edge chamfer but give no size. 0.5 mm is more than the 0.2 mm first layer and the profile's 0.15 mm elephant foot compensation, and it shortens the press fit's contact by only 0.5 mm (item 3).

**Table P2. Pusher** (a printed tool for pressing the gripper on; item 9)

| Parameter | Value | Why |
|---|---|---|
| Stem | 18.0 mm across, flat end | Pushes on the hub's 20 mm end face, never the ring; 1 mm per side for centring error. The flat end stops on the shaft tip, so the tip ends flush |
| Head | 48.5 mm across, 0.5 mm chamfer on its bed edge | 0.3 mm per side inside the teeth tips (49.1 mm), the starting clearance for sliding parts (`cad/README.md`), so the head centres the pusher in the gripper |
| Head position | From 4.5 mm inside the ring face to 5.0 mm beyond it | Stays below the ramps (z 5); a clamp pad or vise jaw cannot reach the ring |
| Length | 30.0 mm | Hub face (z 25) to 5 mm beyond the ring face |

**Table P3. Test pieces** (layout item 15; item 7 below)

| Piece | Geometry |
|---|---|
| Fit test piece, five hubs | The gripper's hub: 20 mm across, 12 mm tall, bore drawn 4.85, 4.90, 4.95, 5.00 and 5.05 mm with the same 0.5 mm mouth chamfer, mouth on the bed. Lever 12 mm wide × 8 mm tall, 5 mm hole 100 mm from the bore axis. Bore size engraved on the lever's top face (or 1 to 5 notches if text is awkward) |
| Ring-only piece | The gripper cut at z = 8 mm: ring, teeth, ramps and 3 mm of wall. Printed with the cut face on the bed, as the gripper prints |
| Calibration beam | 104 × 10 × 3 mm, printed flat. A 0.4 mm deep line across the top 20 mm from one end marks the clamp edge; a 3 mm hole 80 mm beyond the line takes the weight |

**Fusion designs** (Stuart's Fusion, folder Safe Cracker > rig v2; drafts exported to `cad/trial/gripper-rig-v2/` on his Mac). Volumes from Fusion against the reference build:

| Design | Version | Fusion | Reference build |
|---|---|---|---|
| Gripper rig v2 (bore 5.05 mm) | v2 | 43,593.6 mm³ | 43,594 mm³ |
| Gripper, bore 5.00 mm | v2 | 43,598.4 mm³ | 43,598 mm³ |
| Gripper pusher rig v2 | v1 | 22,748.5 mm³ | 22,749 mm³ |
| Gripper ring piece rig v2 (linked to the gripper) | v1 | 7,335.4 mm³ | 7,335 mm³ |
| Calibration beam rig v2 | v1 | 3,096.4 mm³ | 3,096 mm³ |
| Gripper fit test hub rig v2, bore 5.05 mm | v2 | 12,488.8 mm³ | 12,524 mm³ without the label |

The engraved bore size (bold Arial, 7 mm tall, 0.6 mm deep, strokes about 1.2 mm) removes 31 to 35 mm³ per hub, which the reference build leaves out. Every sketch is fully constrained except the label sketch, where Fusion counts the text as unconstrained.

## 2. Design rules

| Rule (`cad/README.md`) | Gripper | Test pieces and pusher |
|---|---|---|
| Overhangs at most 45° | Ramps at 45° replace the teeth's flat ends | None |
| Walls at least 1 mm | Thinnest 1.05 mm (the teeth, as Stuart drew them) | Thinnest 2.6 mm |
| Bed edges chamfered | Plate edge and bore mouth, 0.5 mm | Hub bore mouths; pusher head edge |
| Vertical holes print small | The fit test piece picks `bore_d` | |
| No supports | None needed (item 5) | None needed |

## 3. Change control

The step-4 layout is the baseline. Three features added here sit in the load path:

| Change | Step-4 check touched | Result |
|---|---|---|
| Ramps under the teeth ends | Stiffness; fit on the knob | Adds material and leaves the bearing faces (z 0 to 5) unchanged. Stiffness: runs below. Clearance to the knob: item 4 |
| Bore mouth chamfer: contact 12.0 → 11.5 mm | Press fit; stiffness | The same grip needs 4% more stretch (0.86 → 0.90%). The fit test hubs carry the same chamfer, so the test's pass level still applies |
| Ring sizes read exactly (61.425 / 51.425 mm, in place of 61.4 / 51.4) | None | Step 4's simulations already used Stuart's drawn ring |

Stiffness runs on the detailed gripper (bore 5.00 mm, all three changes), against the step-4 runs:

| Case | Step 4 | Step 5 |
|---|---|---|
| Every tooth bearing, mesh 1.4 mm | 6.69 N·m per degree (w5_h14) | 6.65 (d5_h14), −0.6% |
| Four teeth bearing (design case), mesh 1.4 mm | 5.97 N·m per degree (w5c4k_h14) | 5.96 (d5c4k_h14), −0.1% |

The small drop comes from the bore chamfer, which shortens the fixed length of the bore, and the plate-edge chamfer. With four teeth bearing, the whole path still meets DH-2 unless more than 26 mm of shaft twists inside the motor (25 mm if the model is 9% too stiff, 22 mm if 25%), the same as step 4 (`layout_calcs.py` `inside_max`).

For the Fusion simulation's comparison (Fusion takes only an isotropic material), the same two cases were run with isotropic PETG, E 1460 MPa and ν 0.36: every tooth 6.86 N·m per degree (d5i_h14), four teeth 6.16 (d5c4ki_h14). They are about 3% stiffer than the design runs above, because the design runs use the lower modulus across the layers. Agreed marks for the Fusion run, set before any result: a difference over 3% from these is explained before use, and over 9% fails (the model allowance DH-2's margin already carries).

## 4. Interference and fit check

Cloud check of the reference build placed in Stuart's model (`detail/interference.py`, output `detail/interference_output.txt`), then Fusion's Inspect > Interference on the design "Gripper rig v2 fit check" (Cracker v57 and the gripper as linked components, Dial Mount hidden in that design only, 25 bodies). In Fusion the gripper overlaps nothing, with the same nearest gaps as below. Fusion's only overlap, 0.15 mm³, is the encoder bracket's designed pin grip in the AS5600 board's holes, which has nothing to do with the gripper.

| Pair | Overlap | Nearest gap | Note |
|---|---|---|---|
| Gripper and dial | None | 0.075 mm | The teeth's side play, as Stuart's gripper has today (also 0.075 mm). The ramps come no closer |
| Gripper and shaft (bore drawn 5.05 mm) | None | 0.025 mm | The press fit comes from the printed bore coming out small (fit table) |
| Gripper and front mount, front bearing | None | 2.000 mm | Layout item 6 |
| Gripper and motor body, load cell, load interface | None | 8.0 mm or more | |
| Pusher and gripper | None | Touching the hub's end face only | Head 0.300 mm from the teeth |
| Pusher and shaft | None | Touching the shaft tip | The depth stop |

The parametric ring and teeth match Stuart's drawn ring: both measure 4650.984 mm³, and offset by 0.002 mm they differ by 2.8 mm³, what the offset alone gives.

## 5. Printability check

`cad/tools/print_check.py` on the files that go to the printer: Fusion's exports in the print orientation (`detail/print_check_fusion_output.txt`). The reference build gives the same results (`detail/print_check_output.txt`, pictures `detail/print_check_*.png`) except the 45-60° area, because those faces sit right on the 45° line and the two exports facet them differently.

| Part | Size (mm) | On the bed | Overhang 45-60° | Over 60° | Thinnest wall |
|---|---|---|---|---|---|
| Gripper, plate down | 61.4 × 61.4 × 37.0 | 2837 mm² | 123 mm², all at 45.0 to 45.8° (ramps and chamfers) | 0 (step 4: 46 mm²) | 1.05 mm |
| Ring-only piece | 61.4 × 61.4 × 8.0 | 886 mm² | 41 mm², all at 45.0° | 0 | 1.05 mm |
| Pusher, head down | 48.5 × 48.5 × 30.0 | 1771 mm² | 53 mm², the head's 0.5 mm bed-edge chamfer | 0 | 9.0 mm |
| Fit test hub, each | 116 × 20 × 12 | 1409 to 1411 mm² | 0 | 0 | 1.18 mm (engraved label) |
| Calibration beam | 104 × 10 × 3 | 1033 mm² | 0 | 0 | 2.5 mm |

All parts are closed solids and fit the bed. The check's default load direction runs along each part's build axis. For the pusher it reads "pulls layers apart", but the pusher is only ever squeezed along that axis while pressing, so no layer is pulled apart (`cad/README.md`, "Strength across layers"). The bores print with 5° facets; a flat sits 2.4 µm inside the drawn circle, too small to matter against the 0.05 mm steps of the fit test.

## 6. Fit table

| Feature | Drawn | Intended fit | Acceptable | How step 6 checks it |
|---|---|---|---|---|
| Bore on the 5 mm motor shaft | From the fit test piece | Press fit | The fit test's pass: after 24 h on the test shank, the hub holds a full 1.5 L bottle 100 mm out (1.47 N·m; pass level 1.35 N·m) for 2 minutes without turning or cracking | Fit test piece; then the firmware's dial slip check |
| Teeth in the knob's grooves | As Stuart drew them | Sliding, 0.075 mm a side | Slides on and off by hand, no play felt | Ring-only piece |
| Plate to front mount | 2.0 mm gap | Clearance | 1.0 to 3.0 mm (shaft length 24 ± 1 mm) | Look at the gap after pressing |
| Pusher head in the teeth | 0.3 mm a side | Sliding | Goes in by hand | At assembly |

## 7. Test prints

One plate, in Bambu PETG Basic with the item 10 settings: the five fit test hubs, the ring-only piece and the calibration beam. Each answers one question (layout item 15):

| Piece | The one question |
|---|---|
| Fit test piece | Which drawn bore holds the design grip on a 5 mm shaft without cracking? |
| Ring-only piece | Do the printed teeth slide onto the knob by hand with no play you can feel? |
| Calibration beam | Does the simulation's stiffness match a real print? |

How to run each and its pass level are in layout item 15. Results go into `cad/README.md`, "Measured on Stuart's X1C".

## 8. Engineering and manufacturing review

To follow.

## 9. Parts list and assembly

| Item | Qty | How it is made |
|---|---|---|
| Gripper | 1 | Printed, PETG Basic |
| Pusher | 1 | Printed, PETG Basic |
| Encoder magnet cap | 1 | Stuart's existing cap, pressed back on. A fresh one, printed from his design, only if the old one turns on the shaft (below) |
| Clamp | 1 | A 6 in C-clamp, or any clamp or vise that opens at least 130 mm and reaches around Cracker. Example: [Wilton 140 series](https://wiltontools.com/41408), 0 to 6 in opening, 3-1/4 in throat, rated 1,400 lb against the press's 270 lb (1200 N) |
| Isopropyl alcohol and a cloth | | |

No bought parts go into the gripper.

**Pressing access, checked on Stuart's model.** The rear shaft tip stands 5 mm behind the rear bearing, and nothing of Cracker lies within 15 mm of the axis for 30 mm behind it once the encoder bracket is off. So the press can be done with the motor left in Cracker: the clamp's fixed jaw on the rear tip, its pad on the pusher. At the start the span is 126 mm. Above the axis Cracker reaches 21 mm (the motor), well inside the clamp's throat. REV Robotics presses motor pinions the same way: the encoder cover comes off and the shaft's far end rests on the press plate ([REV pinion pressing guide](https://docs.revrobotics.com/duo-build/motion/motors/hd-hex-motor/pinion-pressing-guide); [NEO pinion pressing](https://docs.revrobotics.com/brushless/neo/v1.1/pinion-pressing)).

**Assembly**

1. Lift Cracker off the vault.
2. Loosen the encoder bracket's one M3 clamp screw and lift the bracket off upward; the board stays on it. Pull the magnet cap off the rear shaft.
3. Take your current gripper off: loosen the set screw in its metal collar and pull it off the shaft.
4. Wipe the front shaft and the new gripper's bore with isopropyl alcohol and let them dry.
5. Start the gripper square on the shaft tip (the bore's chamfer is the lead-in) and set the pusher in the cup.
6. Put the clamp's fixed jaw on the rear shaft tip and its pad on the pusher's head. Tighten steadily. Stop when the pusher meets the shaft tip: the force rises sharply.
7. Check the gap between the gripper's back face and the front mount: about 2 mm (1 to 3 mm is fine).
8. Press the magnet cap back onto the rear shaft until it stops on the shaft tip, which sets the magnet's gap to the sensor. If it needs more than a push by hand, use the clamp again: fixed jaw on the pusher, still in the gripper, and pad on the cap, so the front shaft tip takes the force. Twist the cap with your fingers: if it does not turn, it is done. If it turns, print a fresh cap; the old one has to be broken to free the magnet, which is glued into a blind pocket. Refit the encoder bracket and tighten its screw.
9. Set zero in the dashboard, because the gripper sits at a new angle on the shaft.

**Why the old magnet cap can go back on.** Layout item 14 called for a fresh cap, because a second press on a printed PETG fit held about 17% less (Jovanović Pešić). The cap carries almost no torque: the cap (9 mm across, 6.3 mm long, PETG at 1.25 g/cm³, about 0.40 g) and magnet (4 × 2 mm, NdFeB at 7.5 g/cm³, about 0.19 g) make about 0.6 g, or 6 × 10⁻⁹ kg·m² at most (½ m r², r = 4.5 mm). Even reaching the 2.4 rev/s rapid speed in 15 ms (1000 rad/s²) needs only 6 µN·m. A fit you cannot turn with your fingers holds far more than that. Stuart's cap design (v5) holds the magnet with a slip fit and a drop of glue in a blind pocket with a solid 1.5 mm floor behind it, so moving the magnet would mean breaking the old cap.

**Taking it off again** (only if it ever has to be replaced): keep the force out of the bearings, as for pressing on. Hold the gripper's plate from the motor side and push the front shaft tip out of the bore with a steel pin. The holder for this is designed if the need arises (Stuart, 12 Dec 02:06Z: "If it wears out we can address then").

## 10. Print package

Test plate: `cad/trial/gripper-rig-v2/print/test_plate.3mf` on Stuart's Mac (2,061,363 bytes), sliced from the command line with Bambu Studio 02.09.02.65: five fit test hubs, the ring-only piece and the beam, 2 h 36 min, 87.06 g. The settings below were read back from the file's own `Metadata/project_settings.config` and `slice_info.config`. The gripper's own package follows once the fit test sets the bore.

| Setting | Value |
|---|---|
| Printer, nozzle | Bambu Lab X1 Carbon, 0.4 mm |
| Build plate | Textured PEI (Stuart, 12 Dec 14:48Z); bed 70 °C (profile) |
| Filament profile | Bambu PETG Basic @BBL X1C; nozzle 255 °C, first layer 245 °C (profile) |
| Process profile | 0.20mm Standard @BBL X1C, with the changes below |
| Infill | 100%, rectilinear (zig-zag). The profile's grid pattern cannot run at 100%: Bambu Studio allows only its top-surface patterns there ([ConfigManipulation.cpp, line 629](https://github.com/bambulab/BambuStudio/blob/58a36385bf78ae1583071c22d962dd5bc1c915c7/src/slic3r/GUI/ConfigManipulation.cpp#L629)) |
| Speeds | Every speed above 150 mm/s set to 150 mm/s: outer wall (profile 200), inner wall (300), internal solid infill (250), top surface (200), gap infill (250), sparse infill (270) |
| Walls; top and bottom layers | 2; 5 top, 3 bottom (profile) |
| Elephant foot compensation | 0.15 mm (profile) |
| Seam | Back, in place of the profile's Aligned (below) |
| X-Y hole and contour compensation | 0 (profile) |
| Supports | Off |
| Brim | Auto (profile) |

**Seam position.** A seam is the start and end of each wall loop; it leaves a line on the surface ([Bambu Lab wiki, Seam](https://wiki.bambulab.com/en/software/bambu-studio/Seam)). Layout item 15's premortem (item 3) expected the profile's Aligned setting to put it on the tooth roots, which sit outside the knob. The G-code says otherwise. On the ring-only piece, Aligned started every toothed layer's inner loop at the corner where one tooth's tip meets its flank, the face that bears on the knob, on the same tooth all the way up (`detail/seam_check_aligned.txt`, 25 of 40 layers on the tip, 5 climbing a ramp). With Back, all 40 start on the root circle, about 2 mm from the nearest tooth's centre, halfway between two teeth (`detail/seam_check_back.txt`). The root circle is 0.14 to 0.33 mm outside the knob (`layout_fea.py` `r_knob` against the 25.70 mm root), and no tooth face bears there. So Back is set for every part on the plate, and the gripper's slice gets the same check. Stuart's Mac kept the first slice as `test_plate_seam_aligned.3mf`; the new `test_plate.3mf` differs from it in `seam_position` only (2,050,163 bytes, 2 h 36 min, 87.06 g).

Profile values: [0.20mm Standard @BBL X1C](https://github.com/bambulab/BambuStudio/blob/58a36385bf78ae1583071c22d962dd5bc1c915c7/resources/profiles/BBL/process/0.20mm%20Standard%20%40BBL%20X1C.json) inherits `fdm_process_single_0.20` (5 top layers, elephant foot compensation 0.15 mm), which inherits, through `fdm_process_single_common` (speeds only), the [process base profile](https://github.com/bambulab/BambuStudio/blob/58a36385bf78ae1583071c22d962dd5bc1c915c7/resources/profiles/BBL/process/fdm_process_common.json) (2 walls, 3 bottom layers, aligned seam).

## 11. Print record

To be filled at printing: filament (brand, type, colour), settings file, Bambu Studio version, nozzle, printer, date, part revision, STEP git commit, Fusion version.

## 12. Verification plan

Written before printing, so the pass marks are fixed before any result exists. Requirements met by analysis alone (DH-2, DH-8, DH-9, DH-13) are in `layout.md`; the calibration beam checks the model behind DH-2.

| Requirement | Method | Instrument | Steps | Repeats | Pass |
|---|---|---|---|---|---|
| DH-3, DH-8 (press fit grips) | Test: fit test piece | Full 1.5 L bottle hung 100 mm out (1.47 N·m); pen line across hub and shank end | Layout item 15 | One hang per hub; the chosen hub again at 1 week and 1 month | Line unbroken after 2 minutes; no crack. Use the loosest passing size |
| DH-10 (teeth fit the knob) | Demonstration: ring-only piece | Hand | Push onto the knob, turn back and forth, pull off | 3 times | Slides on and off by hand; no play felt |
| DH-2 (model check) | Test: calibration beam | Steel ruler read to 0.5 mm; 200 g weight | Clamp at the line, read the tip height, hang the weight at the hole, read again | 3 | Tip drop 8.7 to 11.7 mm (10.2 mm ± 15%) |
| DH-11 (gripper sits right on the shaft) | Inspection after pressing | 1 mm and 3 mm drill bits as gauges | Slide each into the gap between the gripper's back face and the front mount | 1 | 1 mm bit goes in, 3 mm bit does not |
| DH-6 (on and off the dial by hand, stays on the shaft) | Demonstration after assembly | Hand; pen line across the hub and shaft tip | Put the rig on the dial and take it off | 3 times | No tools needed; line unbroken |
| DH-7 (no marks on the dial) | Inspection | Eye | Look at the dial and its ring after each set-up | Each set-up | No new mark |
| DH-12 (fits between motor and vault) | Inspection | Eye | Seat the rig on the vault with the new gripper | 1 | Seats as today; nothing touches but the teeth on the knob |
| DH-14 (number readable) | Inspection | Eye, from in front | Read the number at the opening index line | 1 | Readable to a quarter graduation |
| DH-1, DH-4 | Robot tests | Test T3 (contact-point repeatability, R6) and opening the vault | As written in the robot's test plan | As written | As written |

Instrument check (rule 3, one third of the tolerance): the beam's band is ±1.53 mm. Reading a ruler to 0.5 mm gives a standard uncertainty of 0.14 mm per reading (0.5/√12); two readings give 0.20 mm, or 0.41 mm expanded (k = 2), under the 0.51 mm limit. The load's place along the beam (±0.5 mm of 80 mm) moves the drop by about 2%, because the drop grows with the cube of the length. The fit test's bottle gives 1.47 N·m against the 1.35 N·m pass level, 9% above it; a 1 mm error in the 100 mm lever moves it by 1%.

## Changes from step 4

- Layout item 12 said "3 top and 3 bottom layers". The profile chain gives 5 top layers, and it also sets elephant foot compensation to 0.15 mm (item 10).
- The ring sizes are read exactly: 61.425 and 51.425 mm, in place of 61.4 and 51.4 mm (item 1).
- Layout item 14 left the motor in or out of Cracker for pressing. Stuart's model shows the press can be done with the motor left in Cracker (item 9).
- Layout item 14 said step 5 designs the supports for pressing the gripper off. That holder waits until a replacement is needed (item 9).
- Layout item 14 called for a fresh magnet cap. The old cap goes back on unless it turns on the shaft, because it carries almost no torque and its magnet is glued in (item 9).
- Layout item 15's premortem (item 3) expected the Aligned seam to land on the tooth roots. The sliced G-code put it on a tooth's bearing flank, so the seam is set to Back, which puts it on the root circle (item 10).

## Reproducing

From `detail/`, after `pip install -r cad/requirements.txt` at the repository root:

1. `python3 detail_reference.py <out folder> [bore mm]` builds every part.
2. `python3 interference.py <path to prototype.step> <out folder>` places the gripper and pusher in Stuart's model.
3. From `../layout/`, with `LAYOUT_WORK` set: `python3 layout_fea.py <out>/gripper_bore5.00.step 1.4 ortho 440 d5_h14 2.65 all`, and `KNOB_R=1 python3 layout_fea.py <out>/gripper_bore5.00.step 1.4 ortho 440 d5c4k_h14 2.65 flanks4`. The isotropic runs: the same with `1460` in place of `ortho`, tags d5i_h14 and d5c4ki_h14.
4. `python3 -I seam_check.py <sliced .3mf> [object name]` lists where each wall loop starts on the toothed inner contour.
