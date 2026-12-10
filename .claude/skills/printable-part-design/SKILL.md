---
name: printable-part-design
description: Use when designing, modeling, changing or reviewing a part Stuart will 3D print on his Bambu Lab X1C, including a part he drew himself, or preparing one for printing.
---

# Designing a printable part

A part that fits the robot can still fail as a print: too big for the X1C, full of supports, weak because its load pulls the layers apart, or loose where it holds a bought part. These steps make printability a design input instead of something found at the slicer. The printer facts and design rules, each with its source, are in `cad/README.md`; read it first.

Choosing the concept (what the part is, printed or stock metal) belongs to the `design-decision` skill. This skill starts once a part is to be printed, and carries out the printing side of steps 4 and 5 of the design process in `docs/design-process/`. Print settings follow step 4, item 12: each setting gets a stated basis.

## Steps

1. **Write the part's requirements.** List the loads (force or torque, direction, steady or repeated), the stiffness the measurement needs, the bought parts it holds with their datasheet dimensions, the fasteners, and the highest temperature it sees. When a dimension of a bought part is not in a datasheet, get it from the seller's drawing, a photo or ruler scan Stuart already shared, or a design that makes it not matter (locate on the face that sets the gap, self-centring tapered pins). Ask Stuart to measure only when none of these settles it, because his time is the scarcest input.
2. **Find the stretched direction.** For each load, say which way the material is stretched: for a beam in bending, its long axis; for a boss a screw pulls on, the screw axis. Layers pulled apart are the weakest direction (`cad/README.md`, "Strength across layers").
3. **Choose the print orientation before the details.** Rank candidate orientations by these, most important first; supports can rescue an overhang, but nothing in the slicer rescues the first three:
   1. the stretched direction runs along the layers;
   2. the part fits 256 x 256 mm and 250 mm high;
   3. fit-critical holes have vertical axes, and flat mating faces lie on the bed or stand vertical;
   4. the least overhang over 45 degrees from vertical.
   When the first two conflict, split the part or move the load into a stock metal part. When the stretched direction must cross the layers, size the part with the filament's Z-direction strength from its data sheet.
4. **Model to the design rules** in `cad/README.md`: walls, overhangs, bridges, holes, pins, chamfers on bed edges, heat-set inserts for threads. Build the part in Fusion through the Fusion MCP server, so Stuart can watch and edit it: one design per part, bought parts as their own designs inserted as linked components ([Autodesk](https://www.autodesk.com/products/fusion-360/blog/fusion-files-links-components/)), every dimension a user parameter whose comment gives its source, sketches fully constrained. Never save over Stuart's designs; put new geometry in new designs or a scratch assembly until he agrees. Export each part as STEP to `cad/trial/<part>/` for the check. Use the clearances under "Measured on Stuart's X1C" in `cad/README.md`; until one is measured, use the sources' starting value and say so.
5. **Run the check.** Export the part and run `python cad/tools/print_check.py <file> --stress <x,y,z> --views <png>`. Look at the views image yourself, because a model cannot see geometry it wrote. Fix what it flags, or explain why a flag does not matter (for example, a 2 mm roof over a hole).
6. **Get a fresh-context review** of orientation and load path, as in the `design-decision` skill ("Fresh-context review"), before sending Stuart a part that carries load or sets an alignment.
7. **Hand it over.** Give Stuart the STEP (to place in his Fusion assembly) and the print package from design-process step 5, item 10, or at least a 3MF or STL. Keep the print record (step 5, item 11). In a few lines say: the filament and why, the orientation, the supports expected, and what to look for in the Bambu Studio preview. Stuart slices and prints; the slicer preview has the last word.
8. **Test fit-critical features first.** For a hole or slot that holds a bought part, offer a small test piece cut from the part, so a wrong fit costs minutes of printing, not hours. Ask Stuart what fit he got, and record measured clearances and hole sizes under "Measured on Stuart's X1C" in `cad/README.md`, so later parts use them.

## Stuart's own parts

Review a part Stuart drew the same way: steps 1 to 3 on his design, then the check on his export. Say what holds, and for a problem give the fix and the reason.
