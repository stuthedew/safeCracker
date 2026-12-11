# Printed parts

Parts of the robot rig that Stuart prints on his Bambu Lab X1C, and the check that catches parts that would print badly before anyone slices them. The procedure for designing a part is the `printable-part-design` skill (`.claude/skills/printable-part-design/SKILL.md`). This file holds the printer facts and design rules it uses, each with its source.

## Run the check

```sh
pip install -r cad/requirements.txt
python cad/tools/print_check.py part.step --stress 0,0,1 --views part-views.png
python -m pytest -q cad/tests
```

The check reads STEP, STL, 3MF or OBJ. Without `--as-exported` it tries each stable resting position of the part (the positions it can lie in on the bed) plus the exported one, and reports for each:

- size against the build volume, and whether it fits;
- bed contact area (the first layer);
- overhang area at 45 to 60 degrees from vertical, and over 60 degrees (where Bambu Studio adds support by default);
- each flat downward area (a bridge or a support area), with its size;
- the angle between the layers and the stretched direction given with `--stress`;
- walls thinner than 1.0 mm, from rays cast inward at 4000 surface points.

`--views` draws four views of the position with the least support area: blue faces sit on the bed, orange faces overhang 45 to 60 degrees, red faces need support. The exit status is 1 when the part is not a closed solid or fits in no position.

The check does not slice. Bambu Studio's preview has the last word on supports, bridges and print time.

## Printer

| Fact | Value | Source |
|---|---|---|
| Build volume | 256 x 256 x 256 mm | [X1-Carbon Combo Quick Start Guide](https://cdn1.bambulab.com/documentation/Quick%20Start%20Guide%20for%20X1-Carbon%20Combo.pdf), Specification |
| Usable height in Bambu Studio | 250 mm | [Bambu Lab wiki, print volume limitations](https://wiki.bambulab.com/knowledge-sharing/print-volume-limitations) |
| Area kept clear for the filament cutter | 18 x 28 mm, front left | same page |
| Stock nozzle | 0.4 mm (0.2, 0.6 and 0.8 mm optional) | Quick Start Guide, Specification |
| Line width | close to the nozzle diameter; keep within 0.75 to 1.5 times it | [Bambu Lab wiki, line width](https://wiki.bambulab.com/en/software/bambu-studio/parameter/line-width) |

## Design rules

Rules for a 0.4 mm nozzle. Where sources differ, the table gives the range and the check uses the stricter value.

| Feature | Rule | Source |
|---|---|---|
| Overhang | Up to 45 degrees from vertical prints without support | [Protolabs Network FDM guide](https://www.hubs.com/knowledge-base/how-design-parts-fdm-3d-printing/); [UZH FDM design guideline](https://www.amf.uzh.ch/dam/jcr:fd1ee024-1a98-488b-89ec-ffd85befa786/Design-Guideline-FDM.pdf) |
| Overhang | 45 to 60 degrees, depending on nozzle and settings | [Prusa, modeling with 3D printing in mind](https://help.prusa3d.com/article/modeling-with-3d-printing-in-mind_164135) |
| Support default | Bambu Studio supports surfaces within 30 degrees of horizontal | [Bambu Lab wiki, support](https://wiki.bambulab.com/en/software/bambu-studio/support), threshold angle |
| Bridge | Sag or support marks appear unless the bridge is under 5 mm | Protolabs Network FDM guide |
| Wall | At least 1.0 mm; about 0.9 mm is two perimeters | UZH guideline; Prusa (0.45 mm per perimeter) |
| Hole | At least 2.0 mm diameter | UZH guideline |
| Pin | At least 3.0 mm; under 5 mm, add a fillet at the base or use a steel pin in a printed hole | UZH guideline; Protolabs Network FDM guide |
| Clearance between parts | 0.3 mm for moving parts as a start (Prusa); 0.5 mm (UZH). Stuart's tolerance coupon replaces both | Prusa; UZH guideline |
| Vertical holes | Print undersize; holes come out small. Drill critical holes, or use X-Y hole compensation | Protolabs Network FDM guide; [Bambu Lab wiki, X-Y hole compensation](https://wiki.bambulab.com/en/software/bambu-studio/xy-hole-contour-compensation) |
| Horizontal holes | Turn the part so the hole axis is vertical, or shape the top of the hole so it needs no support | Protolabs Network FDM guide, hole orientation |
| Bed edges | 45 degree chamfer or a radius on edges touching the bed, against elephant's foot; or elephant foot compensation | Protolabs Network FDM guide; [Bambu Lab wiki, elephant foot](https://wiki.bambulab.com/en/software/bambu-studio/parameter/elephant-foot) |
| Downward edges | Chamfer rather than fillet: a fillet facing the bed is a steep overhang | Prusa |
| Too big or needs support | Split the part and join the pieces with pegs, pins or bolts | Prusa; Protolabs Network FDM guide |
| Threads | Brass heat-set inserts for anything taken apart more than once. Blind hole about 1 mm deeper than the insert, straight, no chamfer; diameter from the insert maker's table and a test print | [CNC Kitchen, heat-set inserts](https://www.cnckitchen.com/blog/tipps-amp-tricks-fr-gewindeeinstze-im-3d-druck-3awey) |
| Mesh | A closed (manifold) solid, or the slicer cannot slice it | Prusa |

## Avoiding supports

Supports cost filament and print time, add chances for a print to fail, and leave marks on the faces they touch ([Protolabs Network FDM guide](https://www.hubs.com/knowledge-base/how-design-parts-fdm-3d-printing/); [Prusa](https://help.prusa3d.com/article/modeling-with-3d-printing-in-mind_164135); [Pinshape via Onshape](https://www.onshape.com/en/resource-center/tech-tips/top-5-design-tips-for-3d-printing)). Design them out where a sound shape or orientation does it; where none does and supports are the best choice, use them (Stuart, 11 Dec 2026: "Don't use supports when there is a good way to avoid (like 45 deg angle ledges instead of hard over hangs etc) but if there is no other good option, and they are the best choice then use them"). A published review of 57 support studies sums up the shared rules: avoid large holes parallel to the bed, steep overhangs, and supports trapped where they cannot be removed ([Jiang, Xu & Stringer 2018](https://www.mdpi.com/2504-4494/2/4/64/htm), J. Manuf. Mater. Process. 2(4):64, sec. 5.3).

Try these in order, re-checking strength after each, because an orientation that saves support can put the load across the layers (Jiang et al. sec. 5.1; "Strength across layers" below):

| Strategy | When | Source |
|---|---|---|
| Reorient the part | First, within the strength ranking of the `printable-part-design` skill, step 3. For several holes in different directions, keep blind holes vertical first, then smallest to largest, then the most critical | Protolabs Network, hole orientation and build direction; Prusa, orientation |
| Slope overhangs to 45 degrees or less from vertical (a "Y" shape, not a "T") | Any ledge or flat underside | Protolabs Network; Prusa (45 to 60 degrees); [Pinshape via Onshape](https://www.onshape.com/en/resource-center/tech-tips/top-5-design-tips-for-3d-printing), "YHT rule" |
| Chamfer, not fillet, on edges facing the bed | Downward edges | Prusa; [Slant 3D via Hackaday](https://hackaday.com/2022/12/05/designing-to-remove-supports) |
| Keep bridges short | Flat roofs between two walls: under 5 mm prints clean; longer ones sag a little | Protolabs Network |
| Teardrop or diamond top on a horizontal hole | Hole axis must lie flat | Protolabs Network (shape the top); [Tom's Hardware](https://www.tomshardware.com/how-to/3d-print-without-supports) (diamond holes); Stuart's diamond pin under "Measured on Stuart's X1C" |
| Sacrificial bridge layers under a hole that starts in mid-air (a bolt hole over a counterbore or nut pocket) | Small hole near a wall: cut a 0.2 mm racetrack groove tangent to the hole, then a rectangle at right angles, so each layer bridges onto the last; or one thin solid layer drilled out after | [Bambu Lab (MakerWorld)](https://makerworld.com/en/community/post/728077); [Maker's Muse via Hackaday](https://hackaday.com/2023/05/28/3d-printing-bores-without-support); [Hackaday 2017](https://hackaday.com/2017/10/17/sacrificial-bridge-avoids-3d-printed-supports) |
| Chamfer the floor of a pocket instead of leaving it flat | The hole's shape matches the pocket and there is room above. Bambu suggests more than 20 degrees from horizontal; the 45 degree rule is the conservative value | Bambu Lab (MakerWorld) |
| Anchor an outstanding feature to the body | A feature that would stick out unsupported | Pinshape via Onshape |
| Split the part and join the pieces with pegs, pins or bolts | Nothing above works in one piece | Protolabs Network; Prusa |

When supports are the best choice:

- Paint supports only where needed instead of using auto support. In Bambu Lab's example this saved 20 g of filament and 28 minutes with no visible change in quality (Bambu Lab, MakerWorld).
- Bambu Studio's auto support starts at faces within 30 degrees of horizontal. It always supports a cantilever (an overhang held at one end), however small ([Bambu Lab wiki, support](https://wiki.bambulab.com/en/software/bambu-studio/support)).
- Keep supports off fit-critical and sliding faces, and out of pockets they cannot be removed from (Jiang et al. sec. 5.3).
- A dedicated support filament on the interface layer, such as Bambu Support for PLA/PETG, gives a smooth supported face and still peels off. It needs a second filament slot (Bambu Lab wiki, support).
- Remove supports within 2 hours of printing, especially on nylon (Bambu Lab wiki, support).

## Strength across layers

A printed part is weakest where the layers are pulled apart. Orient each part so that the direction its material is stretched runs along the layers. For a beam in bending, that is the beam's long axis; for a boss that a screw pulls on, it is the screw axis.

How much weaker the build direction (Z) is depends on the filament, so size a part from the data sheet of the filament it is printed in:

| Filament | Tensile strength, in plane (X-Y) | Tensile strength, build direction (Z) | Source |
|---|---|---|---|
| Bambu PLA Basic | 39 ± 2 MPa | 35 ± 3 MPa | [Bambu PLA Basic technical data sheet](https://cdn.shopify.com/s/files/1/0380/5149/files/Bambu_PLA_Basic_Technical_Data_Sheet.pdf) |
| Bambu PETG-CF | 59 ± 4 MPa | 38 ± 3 MPa | [Bambu PETG-CF technical data sheet](https://cdn.shopify.com/s/files/1/0380/5149/files/Bambu_PETG-CF_Technical_Data_Sheet.pdf) |

Both data sheets test specimens printed at 100 % infill and annealed and dried for 8 hours before testing, so a real part is at best this strong. The road (extruded line) direction inside a layer matters too: in [Ahn et al. 2002](https://iss.mech.utah.edu/wp-content/uploads/sites/103/2012/10/Ahn-Anisotropic_material-2002.pdf) (Rapid Prototyping Journal 8(4)), printed ABS bars reached between 10 and 73 percent of injection-moulded strength depending on road direction, and the usual criss-cross pattern reached 65 to 72 percent.

The same data sheets give the heat deflection temperature, the temperature at which a loaded bar bends: 54 °C at 1.8 MPa for PLA Basic. Check it for any part that touches the stepper motor or sits in the sun.

## Measured on Stuart's X1C

Clearances and hole sizes that Stuart's own test prints gave, by filament and orientation. Use these instead of the starting values above once they exist.

| Feature | Print orientation | Drawn size | Result (date) |
| --- | --- | --- | --- |
| Locating pin into a drilled PCB hole of about 3.8 mm (AS5600 board; hole size from Stuart's 600 dpi scan, ±0.2 mm) | Pin axis horizontal, part standing | Square turned 45° (diamond), 4.1 mm across corners, 45° lead-in | Snug, no play; board pushed on by hand, then screwed down (9 Dec 2026) |
| Same hole | Same | 45° cone, 3.5 mm where the board sits | Fits with noticeable play (8 Dec 2026) |
| Same hole | Same | 45° cone, 3.9 mm where the board sits | Board would not go on (8 Dec 2026) |
| Bore onto the 5 mm stepper shaft (magnet cap) | Bore axis vertical, opening on the bed | 5.05 mm | Fits (9 Dec 2026) |
| Pocket for a 4.0 x 2 mm magnet (magnet cap) | Pocket axis vertical, opening up | 4.1 mm | Very tight: magnet only just seats (9 Dec 2026). Draw about 4.2 mm for an easy push fit |

Filament for these prints was not recorded. A square or octagonal pin in a round hole locates on its corners, which deform slightly, so it can be drawn a little larger than the hole; a round pin needs clearance and so keeps some play ([Make, press-fit tips](https://makezine.com/2015/07/22/tips-3d-printing-press-fit-parts)). A straight round pin standing out of a vertical wall has a flat underside with nothing below it, so give pins printed sideways 45° faces.
