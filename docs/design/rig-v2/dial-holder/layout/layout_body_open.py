"""Open variant keeping Stuart's form: his ring and teeth, four arms with windows between them, a cross of four
spokes on the plate, and the 12 mm hub. Arms and spokes resized for DH-2. Same room limits as layout_body.py."""
import os
WORK = os.environ.get("LAYOUT_WORK", "/tmp/fea")   # working folder for model files and solver output
import sys, math
from build123d import *
WALL, PLATE, HUB_OD, BORE, ARM_W, SPOKE_W = map(float, sys.argv[1:7]); OUT = sys.argv[7]
Z_TOP, Z_BORE0, R_OUT, R_ROOT = 37.0, 25.0, 30.7, 25.7
src = import_step(f"{WORK}/dial_mount.step"); z0 = src.bounding_box().min.Z
ring = src.moved(Location((0, 0, -z0))) & Box(80, 80, 5.0, align=(Align.CENTER, Align.CENTER, Align.MIN))
ri = R_OUT - WALL; zp = Z_TOP - PLATE
pts = [(BORE/2, Z_BORE0), (HUB_OD/2, Z_BORE0), (HUB_OD/2, zp), (ri, zp), (ri, 5.0 + (ri - R_ROOT)),
       (R_ROOT, 5.0), (R_OUT, 5.0), (R_OUT, Z_TOP), (BORE/2, Z_TOP)]
with BuildPart() as bp:
    with BuildSketch(Plane.XZ): Polygon(*pts, align=None)
    revolve(axis=Axis.Z)
body = bp.part + ring
# windows in the wall between arms (arms centred on 0/90/180/270 deg like Stuart's), pointed 45-degree top for printing
win_z0, win_z1 = 6.0, zp - 1.0   # pointed end at the ring: it is the top of the window when printed plate-down
half = math.degrees((ARM_W / 2) / R_OUT)
for k in range(4):
    a = 45 + 90 * k
    span = 90 - 2 * half                      # window angular width
    w = 2 * R_OUT * math.sin(math.radians(span / 2)) * 1.0
    with BuildPart() as cut:
        with BuildSketch(Plane.XZ.offset(0)):
            h = win_z1 - win_z0
            Polygon((0, win_z0), (w/2, win_z0 + w/2), (w/2, win_z1), (-w/2, win_z1), (-w/2, win_z0 + w/2), align=None)
        extrude(amount=40, both=True)
    c = cut.part.moved(Location((0, 0, 0), (0, 0, 1), a))
    # keep only the outer wall region
    c = c & (Cylinder(R_OUT + 1, 60, align=(Align.CENTER, Align.CENTER, Align.MIN)) - Cylinder(ri - 0.01, 60, align=(Align.CENTER, Align.CENTER, Align.MIN)))
    body = body - c
# openings in the plate between spokes
for k in range(4):
    a = 45 + 90 * k
    with BuildPart() as cut:
        with BuildSketch(Plane.XY.offset(zp - 1)):
            Rectangle(ri - HUB_OD / 2 - 2, 2 * (ri) , align=(Align.MIN, Align.CENTER))
        extrude(amount=PLATE + 2)
    c = cut.part.moved(Location((HUB_OD / 2 + 1, 0, 0))).moved(Location((0, 0, 0), (0, 0, 1), a))
    # spokes are the material left on the 0/90 deg lines: trim the opening to a wedge leaving SPOKE_W
    wedge = Cylinder(ri, 60, align=(Align.CENTER, Align.CENTER, Align.MIN))
    for s in (a - 45, a + 45):
        strip = Box(2 * ri + 2, SPOKE_W, 80, align=(Align.MIN, Align.CENTER, Align.MIN)).moved(Location((0, 0, -10))).moved(Location((0, 0, 0), (0, 0, 1), s))
        wedge = wedge - strip
    body = body - (c & wedge)
body = body.clean()
print(f"volume {body.volume:.0f} mm3, solids {len(body.solids())}")
export_step(body, OUT); export_stl(body, OUT.replace('.step', '.stl'))
