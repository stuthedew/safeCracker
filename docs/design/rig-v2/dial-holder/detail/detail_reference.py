"""Step 5 reference build of the rig v2 gripper, its pusher and the three test pieces, from the parameters in
detail.md (table P). The Fusion design is the part's definition; this script builds the same parameters
independently so the Fusion export can be cross-checked (volume, bounding box) and so the checks can run in
the cloud. Gripper coordinates: z = 0 at the ring's dial-side face, +z toward the motor (layout.md item 1).
Usage: python3 detail_reference.py <out folder> [bore drawn diameter, mm]"""
import math, os, sys
from build123d import *

OUT = sys.argv[1]; os.makedirs(OUT, exist_ok=True)
P = dict(                     # name: value in mm (source in detail.md, table P)
    ring_od=61.425, tooth_root_d=51.425, ring_h=5.0, tooth_n=36, tooth_w=1.05, tooth_tip_d=49.1,
    cup_h=37.0, plate_t=4.0, hub_od=20.0, bore_z0=25.0, bore_d=float(sys.argv[2]) if len(sys.argv) > 2 else 5.05,
    ramp_angle=45.0, bore_chamfer=0.5, bed_chamfer=0.5,
    pusher_stem_d=18.0, pusher_head_d=48.5, pusher_head_in=4.5, pusher_head_out=5.0,
    hub_test_bores=(4.85, 4.90, 4.95, 5.00, 5.05), lever_w=12.0, lever_t=8.0, lever_arm=100.0, lever_hole_d=5.0,
    ring_piece_h=8.0, beam_free=80.0, beam_clamp=20.0, beam_w=10.0, beam_t=3.0, beam_hole_d=3.0,
)
R_OUT, R_ROOT, R_TIP = P["ring_od"] / 2, P["tooth_root_d"] / 2, P["tooth_tip_d"] / 2
DEPTH = R_ROOT - R_TIP                        # tooth depth at its centre line, 1.16 mm
RAMP_H = DEPTH / math.tan(math.radians(P["ramp_angle"]))   # ramp height along z, 1.16 mm at 45 degrees

def gripper(bore_d):
    b, c, e = bore_d / 2, P["bore_chamfer"], P["bed_chamfer"]
    zp = P["cup_h"] - P["plate_t"]; H = P["cup_h"]; hr = P["hub_od"] / 2
    pts = [(b, P["bore_z0"]), (hr, P["bore_z0"]), (hr, zp), (R_ROOT, zp), (R_ROOT, 0), (R_OUT, 0),
           (R_OUT, H - e), (R_OUT - e, H), (b + c, H), (b, H - c)]
    with BuildPart() as bp:
        with BuildSketch(Plane.XZ):
            Polygon(*pts, align=None)
        revolve(axis=Axis.Z)
    body = bp.part
    ov = 0.2                                  # tooth overlaps 0.2 mm into the wall so the solids fuse
    with BuildPart() as tp:                   # one tooth (z 0 to ring_h) plus its 45 degree ramp above it
        with BuildSketch(Plane.XZ):
            Polygon((R_TIP, 0), (R_ROOT + ov, 0), (R_ROOT + ov, P["ring_h"] + RAMP_H + ov),
                    (R_TIP, P["ring_h"]), align=None)
        extrude(amount=P["tooth_w"] / 2, both=True)
    tooth = tp.part   # flat tip, 24.55 mm from the axis, as Stuart drew it
    for k in range(P["tooth_n"]):
        body = body + tooth.rotate(Axis.Z, 360 * k / P["tooth_n"])
    return body.clean()

def pusher():   # own coordinates: press face at p = 0; head's outer face (on the bed) at p = L
    L = P["bore_z0"] + P["pusher_head_out"]   # hub end face (z 25) out to 5 mm beyond the ring face: 30 mm
    p_head = P["bore_z0"] - P["pusher_head_in"]   # head starts 4.5 mm inside the ring face
    rs, rh, e = P["pusher_stem_d"] / 2, P["pusher_head_d"] / 2, P["bed_chamfer"]
    pts = [(0, 0), (rs, 0), (rs, p_head), (rh, p_head), (rh, L - e), (rh - e, L), (0, L)]
    with BuildPart() as bp:
        with BuildSketch(Plane.XZ):
            Polygon(*pts, align=None)
        revolve(axis=Axis.Z)
    return bp.part

def test_hub(d):   # print coordinates: bore mouth on the bed (z = 0), as the gripper's bore
    h = P["cup_h"] - P["bore_z0"]; hr = P["hub_od"] / 2; c = P["bore_chamfer"]
    with BuildPart() as bp:
        with BuildSketch(Plane.XZ):
            Polygon((d / 2 + c, 0), (hr, 0), (hr, h), (d / 2, h), (d / 2, c), align=None)
        revolve(axis=Axis.Z)
    hub = bp.part
    arm, w, t = P["lever_arm"], P["lever_w"], P["lever_t"]
    lever = Box(arm, w, t, align=(Align.MIN, Align.CENTER, Align.MIN))   # from the axis, so no notch at the lever root
    lever = lever + Cylinder(w / 2, t, align=(Align.CENTER, Align.CENTER, Align.MIN)).moved(Location((arm, 0, 0)))
    lever = lever - Cylinder(P["lever_hole_d"] / 2, t, align=(Align.CENTER, Align.CENTER, Align.MIN)).moved(Location((arm, 0, 0)))
    lever = lever - Cylinder(hr - 0.01, t, align=(Align.CENTER, Align.CENTER, Align.MIN))   # keep the hub's bore clear
    return (hub + lever).clean()

def ring_piece(g):   # the gripper cut at z = ring_piece_h: ring, teeth, ramps and 3 mm of wall
    return g & Box(80, 80, P["ring_piece_h"], align=(Align.CENTER, Align.CENTER, Align.MIN))

def beam():
    Lt = P["beam_clamp"] + P["beam_free"] + P["beam_hole_d"] / 2 + 2.5
    bm = Box(Lt, P["beam_w"], P["beam_t"], align=(Align.MIN, Align.CENTER, Align.MIN))
    bm = bm - Cylinder(P["beam_hole_d"] / 2, P["beam_t"], align=(Align.CENTER, Align.CENTER, Align.MIN)).moved(
        Location((P["beam_clamp"] + P["beam_free"], 0, 0)))
    bm = bm - Box(0.6, P["beam_w"], 0.4, align=(Align.CENTER, Align.CENTER, Align.MAX)).moved(
        Location((P["beam_clamp"], 0, P["beam_t"])))       # clamp line, 0.4 mm deep groove on the top face
    return bm

if __name__ == "__main__":
    g = gripper(P["bore_d"]); g5 = gripper(5.0)
    parts = {"gripper": g, "gripper_bore5.00": g5, "pusher": pusher(), "ring_piece": ring_piece(g), "beam": beam()}
    for d in P["hub_test_bores"]:
        parts[f"test_hub_{d:.2f}"] = test_hub(d)
    for n, s in parts.items():
        bb = s.bounding_box()
        print(f"{n}: volume {s.volume:.0f} mm3, solids {len(s.solids())}, "
              f"x {bb.min.X:.2f}..{bb.max.X:.2f} y {bb.min.Y:.2f}..{bb.max.Y:.2f} z {bb.min.Z:.2f}..{bb.max.Z:.2f}")
        export_step(s, f"{OUT}/{n}.step"); export_stl(s, f"{OUT}/{n}.stl")
    print(f"tooth depth {DEPTH:.2f} mm, ramp height {RAMP_H:.2f} mm (ramp top at z {P['ring_h'] + RAMP_H:.2f})")
