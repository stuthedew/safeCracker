"""Step 5 interference and access check: places the reference gripper and pusher (detail_reference.py output) in
Stuart's rig model and reports overlaps and nearest gaps, the ramps' gap to the dial, Stuart's own gripper for
comparison, and the free space behind the rear shaft tip for pressing.
Usage: python3 interference.py <prototype.step> <reference folder>"""
import sys
from build123d import *
c = import_step(sys.argv[1]); R = sys.argv[2]
# solids in global coordinates, in the order the STEP file lists them (names from its assembly tree)
NAMES = ["Dial Mount", "Case", "Dial", "Shaft", "Motor body", "Load cell", "123 block", "Shim base",
         "Front bearing outer ring", "Front bearing inner ring", "Front bearing shield", "Front bearing shield",
         "Rear bearing outer ring", "Rear bearing inner ring", "Rear bearing shield", "Rear bearing shield",
         "Rear Mount", "Stepper load interface", "Front Mount"]
solids = dict(zip(NAMES[:4], c.solids()[:4])); allsol = list(zip(NAMES, c.solids()))
Z0 = 19.8   # gripper z 0 (ring's dial-side face) = absolute z of Stuart's Dial Mount's lower face
g = import_step(f"{R}/gripper.step").moved(Location((0, 0, Z0)))
pu = import_step(f"{R}/pusher.step").rotate(Axis.X, 180).moved(Location((0, 0, Z0 + 25.0)))   # press face on the hub
print(f"pusher placed at absolute z {pu.bounding_box().min.Z:.2f}..{pu.bounding_box().max.Z:.2f}")
for label, part in (("gripper", g), ("Stuart's Dial Mount", allsol[0][1])):
    for n, s in allsol[1:]:
        print(f"{label} vs {n}: overlap {(part & s).volume:.4f} mm3, nearest gap {part.distance_to(s):.3f} mm")
dial = solids["Dial"]; up = lambda zl, hz: Box(80, 80, hz, align=(Align.CENTER, Align.CENTER, Align.MIN)).moved(Location((0, 0, Z0 + zl)))
inner = Cylinder(25.6, 60, align=(Align.CENTER, Align.CENTER, Align.MIN))
ramps = g & up(5.0, 1.3) & inner; teeth = g & up(0.0, 5.0) & inner
print(f"ramps (volume {ramps.volume:.1f} mm3 inside r 25.6) to dial: {ramps.distance_to(dial):.3f} mm")
print(f"teeth z 0-5 to dial: {teeth.distance_to(dial):.3f} mm")
print(f"pusher vs gripper: overlap {(pu & g).volume:.4f} mm3, gap {pu.distance_to(g):.3f} mm")
print(f"pusher vs ring, teeth and ramps (z 0-7): gap {pu.distance_to(g & up(0.0, 7.0)):.3f} mm")
print(f"pusher vs shaft: overlap {(pu & solids['Shaft']).volume:.4f} mm3, gap {pu.distance_to(solids['Shaft']):.3f} mm")
tip = solids["Shaft"].bounding_box().max.Z
print(f"rear shaft tip at absolute z {tip:.1f}; rear bearing back face {allsol[12][1].bounding_box().max.Z:.1f}")
for Rr in (10, 15, 20):
    probe = Cylinder(Rr, 30, align=(Align.CENTER, Align.CENTER, Align.MIN)).moved(Location((0, 0, tip + 0.1)))
    hits = [n for n, s in allsol if n != "Shaft" and (s & probe).volume > 1e-3]
    print(f"within {Rr} mm of the axis, 30 mm behind the rear tip: {hits or 'clear'}")
for n, s in allsol[1:]:
    bb = s.bounding_box()
    if bb.max.Z > 2.8 and bb.min.Z < tip and n not in ("Case", "Dial"):
        print(f"  {n}: reaches y {bb.max.Y:.1f} above the axis, x {bb.min.X:.1f}..{bb.max.X:.1f}")
