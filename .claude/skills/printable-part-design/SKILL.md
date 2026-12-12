---
name: printable-part-design
description: Use when designing, modeling, changing, reviewing or preparing to print a part on Stuart's Bambu Lab X1C, including a part he drew himself, and whenever a statement, estimate, limit or decision depends on how a 3D-printed part behaves (strength, stiffness, fit, failure, filament, orientation, print settings), in any work, including relays, briefs and answers. Printed parts are weak across layers, so the answer depends on print orientation and general engineering knowledge is not enough.
---

# Designing a printable part

A part that fits the robot can still fail as a print: too big for the X1C, full of supports, weak because its load pulls the layers apart, or loose where it holds a bought part. These steps make printability a design input instead of something found at the slicer. The printer facts and design rules, each with its source, are in `cad/README.md`; read it first.

Choosing the concept (what the part is, printed or stock metal) belongs to the `design-decision` skill. In design work, this skill starts once a part is to be printed, and carries out the printing side of steps 4 and 5 of the design process in `docs/design-process/`. Print settings follow step 4, item 12: each setting gets a stated basis.

## Checking a claim about a printed part

Before stating or acting on anything that depends on how a printed part behaves, such as a strength limit, a failure mode, a fit or a filament, run steps 1 to 3 on it, also outside design work and in a relay or brief: name the load, find the stretched direction, and compare it with the layers in the part's actual or planned print orientation. When the orientation is not known, say so instead of stating the limit. Reason: a limit that sounds like general engineering can be wrong for a printed part, because the print orientation decides which direction is weak.

## Steps

1. **Write the part's requirements.** List the loads (force or torque, direction, steady or repeated), the stiffness the measurement needs, the bought parts it holds with their datasheet dimensions, the fasteners, the highest temperature it sees, and anything it rubs on or is exposed to (sunlight, oil). Then screen the filaments as in "Choosing the filament" below. When a dimension of a bought part is not in a datasheet, get it from the seller's drawing, a photo or ruler scan Stuart already shared, or a design that makes it not matter (locate on the face that sets the gap, self-centring tapered pins). Ask Stuart to measure only when none of these settles it, because his time is the scarcest input.
2. **Find the stretched direction.** For each load, say which way the material is stretched: for a beam in bending, its long axis; for a boss a screw pulls on, the screw axis. Layers pulled apart are the weakest direction (`cad/README.md`, "Strength across layers").
3. **Choose the print orientation before the details,** from the part's functional surfaces, as in "When a limit fails" below. Rank candidate orientations by these, most important first; supports can rescue an overhang, but nothing in the slicer rescues the first three:
   1. the stretched direction runs along the layers;
   2. the part fits 256 x 256 mm and 250 mm high;
   3. fit-critical holes have vertical axes, and flat mating faces lie on the bed or stand vertical;
   4. the least overhang over 45 degrees from vertical.
   When the first two conflict, split the part or move the load into a stock metal part. When the stretched direction must cross the layers, size the part with the filament's Z-direction strength from its data sheet.
4. **Model to the design rules** in `cad/README.md`: walls, overhangs, bridges, holes, pins, chamfers on bed edges, heat-set inserts for threads. Build the part in Fusion through the Fusion MCP server, so Stuart can watch and edit it: one design per part, bought parts as their own designs inserted as linked components ([Autodesk](https://www.autodesk.com/products/fusion-360/blog/fusion-files-links-components/)), every dimension a user parameter whose comment gives its source, sketches fully constrained. Never save over Stuart's designs; put new geometry in new designs or a scratch assembly until he agrees. Export each part as STEP to `cad/trial/<part>/` for the check. Use the clearances under "Measured on Stuart's X1C" in `cad/README.md`; until one is measured, use the sources' starting value and say so. Design supports out with the strategies under "Avoiding supports" in `cad/README.md`, and use supports where none is a good option and they are the best choice (Stuart, 11 Dec 2026).
5. **Run the check,** first on the rough layout body in design-process step 4 and again on the finished model. Export the part and run `python cad/tools/print_check.py <file> --stress <x,y,z> --views <png>`. Look at the views image yourself, because a model cannot see geometry it wrote. Fix what it flags, or explain why a flag does not matter (for example, a 2 mm roof over a hole).
6. **Get a fresh-context review** of orientation and load path, as in the `design-decision` skill ("Fresh-context review"), before sending Stuart a part that carries load or sets an alignment.
7. **Hand it over.** Give Stuart the STEP (to place in his Fusion assembly) and the print package from design-process step 5, item 10, or at least a 3MF or STL. Keep the print record (step 5, item 11). In a few lines say: the filament and why, the orientation, the supports expected, and what to look for in the Bambu Studio preview. Stuart slices and prints; the slicer preview has the last word.
8. **Test prints where best practice calls for them.** Stuart, 12 Dec 2026 (standing intent): "Can and should do industry best practice type test prints when indicated". What he does not want is "a bunch of gripper models or some thing wasteful". So a test print checks one feature or property in a small piece, at whichever design step the question comes up, and states up front the one question it answers, as every test does (`docs/design-process/step-5-detail.md`, item 12). Two kinds are already defined:
   - **Fit test piece.** Printed sizes depend on the printer, filament, orientation and settings, so makers call for test prints of fits: "You will have to make test prints before you can consider it final" ([Prusa](https://help.prusa3d.com/article/modeling-with-3d-printing-in-mind_164135), "Iterations of your design"); insert-hole test parts printed in "the same material and the same settings" you will use ([CNC Kitchen](https://www.cnckitchen.com/blog/tipps-amp-tricks-fr-gewindeeinstze-im-3d-druck-3awey)); for vertical holes, "Several test prints may be needed to achieve the desired accuracy" ([Protolabs Network](https://www.hubs.com/knowledge-base/how-design-parts-fdm-3d-printing/)). For a fit-critical feature (press fit, bearing seat, insert hole, locating pin) with no result yet under "Measured on Stuart's X1C" in `cad/README.md`, plan a small piece cut from the part, in the same filament, orientation and settings, so a wrong fit costs minutes of printing, not hours.
   - **Calibration beam,** checking a simulation's stiffness against a print (design-process step 4, item 11; from NAFEMS R0098 10.4, correlation to test).

   Another kind of test print is indicated when a published practice calls for it for that kind of feature; cite it. Ask Stuart what he got, and record measured clearances and hole sizes under "Measured on Stuart's X1C" in `cad/README.md`, so later parts use them.

## Choosing the filament

Stuart set the candidates and the tie-break (10 Dec 2026, intent): "use bambulabs store for material they sell as the types of material available for us to consider using. use best practice material selection (assuming something like what we need from it in terms of mechanical strength, and what the material offers) to pick, if multiple good options and it's largely an arbitrary choice and it really doesn't matter, PETG, PLA, ASA are preferred (in order of preference for me)." He asked how to avoid "selecting a more expensive, harder to print filament when all we had to do was add a couple more walls or infil to a PETG part". The method is Ashby's translate, screen, rank, document ([Ashby, Ansys Granta lecture unit](https://ansys.com/content/dam/web/academic/education-resources/2025r1/material-selection-lecture-unit-pptselen25.pdf)): apply the constraints first, then rank the survivors. The section size is free, so stiffness and strength are met by sizing, not by a stronger filament.

1. **Translate** the step 1 requirements into two groups:
   - limits a bigger section cannot fix: the highest temperature the part sees, against the heat deflection temperature on the filament's Bambu technical data sheet; sunlight, oil or solvents; a sliding or rubbing surface; printer needs such as an enclosure or a hardened nozzle;
   - limits sizing can meet: stiffness, strength, across-layer strength, and creep under a held load. Creep falls as stress falls ([Stankevics et al. 2025](https://www.mdpi.com/2073-4360/17/15/2075)), so more section reduces it.
2. **Screen** the filaments sold in the [Bambu Lab store](https://us.store.bambulab.com/collections/bambu-lab-3d-printer-filament) on the first group only, using each filament's technical data sheet. Keep a filament whose data sheet is silent on a limit, and note the gap.
3. **Rank** the survivors PETG, then PLA, then ASA, then any other by price and ease of printing on the X1C.
4. **Size the top survivor first** in design-process step 4: shape, orientation, walls and infill together (`step-4-layout.md`, item 12). Move down the ranking only after "When a limit fails" below finds no fix within the space and print limits.
5. **Document** a screen table (filament, limit, pass or fail, data-sheet value, source). When the choice is not PETG, name the limit and the fixes tried that ruled out each filament ranked above it.

## When a limit fails

Stuart asked (10 Dec 2026, question): when "PETG couldn't work because of x geometry", can the geometry or the print orientation change instead? Yes. Settling the orientation early makes that loop cheap:

- **Orient at layout, from the functional surfaces.** List the surfaces that do the part's job (a bearing seat, a clamp face, the dial interface), find each one's best orientation, weight them by their importance to the function, pick the part's orientation, then shape the rest of the part to suit it ([Leutenecker-Twelsiek et al. 2016](https://doi.org/10.1016/j.procir.2016.05.016), Procedia CIRP 50: 70% of the FDM design rules they analysed depend on orientation).
- **Check printability before the design sets.** Designers seldom change a part once it is modelled in detail, so a printability check works best before that ([Booth et al. 2017](https://engineering.purdue.edu/cdesign/wp/wp-content/uploads/2017/08/Joran-JDM.pdf), Journal of Mechanical Design: 81% fewer poorly designed parts in a print lab that required their check). Hence step 5's check on the rough layout body.

When the part misses a limit or prints badly, try these before another filament, re-checking after each change:

- shape: more section where stress is highest, a deeper section, chamfers instead of fillets facing the bed, 45 degree faces instead of flat overhangs (`cad/README.md`, design rules);
- orientation, re-ranked by step 3;
- split the part so each piece prints in its best orientation, joined by pins or bolts ([Prusa](https://help.prusa3d.com/article/modeling-with-3d-printing-in-mind_164135)), or move the load into a stock metal part (step 3);
- walls and infill, sized as in `step-4-layout.md`, item 12.

## Stuart's own parts

Review a part Stuart drew the same way: steps 1 to 3 on his design, then the check on his export. Say what holds, and for a problem give the fix and the reason.
