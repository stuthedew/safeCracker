"""Rough layout body for step 4: Stuart's ring and teeth kept as drawn (his z 0-5 mm), joined to the bore by a
closed cup (wall + plate) and a 12 mm hub. Local z: 0 = ring bottom (dial side); +z toward the motor."""
import os
WORK = os.environ.get("LAYOUT_WORK", "/tmp/fea")   # working folder for model files and solver output
import sys
from build123d import *
WALL, PLATE, HUB_OD, BORE, OUT = float(sys.argv[1]), float(sys.argv[2]), float(sys.argv[3]), float(sys.argv[4]), sys.argv[5]
TOOTH_TOP = float(sys.argv[6]) if len(sys.argv) > 6 else 5.0   # teeth carried up the wall to this height (needs WALL >= 5)
Z_TOP = 37.0            # plate's motor-side face: 2.0 mm below the front mount (local 39.0)
Z_BORE0 = 25.0          # bore's dial-side end: shaft tip flush (concepts_measure)
R_OUT, R_ROOT = 30.7, 25.7
src = import_step(f"{WORK}/dial_mount.step")
z0 = src.bounding_box().min.Z
src = src.moved(Location((0, 0, -z0)))
ring = src & Box(80, 80, 5.0, align=(Align.CENTER, Align.CENTER, Align.MIN))
ri = R_OUT - WALL; zp = Z_TOP - PLATE
pts = [(BORE/2, Z_BORE0), (HUB_OD/2, Z_BORE0), (HUB_OD/2, zp), (ri, zp), (ri, 5.0 + (ri - R_ROOT)),
       (R_ROOT, 5.0), (R_OUT, 5.0), (R_OUT, Z_TOP), (BORE/2, Z_TOP)]
if ri <= R_ROOT + 1e-9:   # wall as thick as the ring (5 mm or more): no chamfer, the inside runs straight up from the ring
    pts = [(BORE/2, Z_BORE0), (HUB_OD/2, Z_BORE0), (HUB_OD/2, zp), (R_ROOT, zp), (R_ROOT, 5.0),
           (R_OUT, 5.0), (R_OUT, Z_TOP), (BORE/2, Z_TOP)]
with BuildPart() as bp:
    with BuildSketch(Plane.XZ):
        Polygon(*pts, align=None)
    revolve(axis=Axis.Z)
body = bp.part + ring
if TOOTH_TOP > 5.0:      # copy the drawn teeth (constant section, z 0-5) up the wall; tip radius unchanged
    assert R_OUT - WALL <= R_ROOT + 1e-9, "teeth up the wall need the wall's inside at the tooth root (WALL >= 5)"
    teeth = ring & Cylinder(R_ROOT, 5.0, align=(Align.CENTER, Align.CENTER, Align.MIN))
    z = 5.0
    while z < TOOTH_TOP - 1e-9:
        body = body + teeth.moved(Location((0, 0, min(z, TOOTH_TOP - 5.0))))
        z += 5.0
body = body.clean()
print(f"volume {body.volume:.0f} mm3, solids {len(body.solids())}, bbox {body.bounding_box()}")
export_step(body, OUT); export_stl(body, OUT.replace('.step', '.stl'))
