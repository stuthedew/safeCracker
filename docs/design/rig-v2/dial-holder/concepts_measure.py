"""Measure Stuart's gripper (the "Dial Mount" body) from his Cracker model.

Rig v2 dial holder, design process step 3. The model is Stuart's Fusion export
`cad/trial/prototype/prototype.step` (8 Dec 2026), which is on his Mac and not
in the repository, so pass its path:

    python docs/design/rig-v2/dial-holder/concepts_measure.py prototype.step

Needs the packages in cad/requirements.txt plus shapely.
"""
import math
import sys
import tempfile

import numpy as np
import trimesh
from build123d import export_stl, import_step
from shapely.geometry import LineString, Point


def main(path):
    model = import_step(path)
    body = [c for c in model.children if c.label == "Dial Mount"][0]
    bb = body.bounding_box()
    print(f"Dial Mount: {bb.size.X:.1f} x {bb.size.Y:.1f} mm across, "
          f"{bb.size.Z:.1f} mm tall, volume {body.volume:.0f} mm3")
    with tempfile.NamedTemporaryFile(suffix=".stl") as f:
        export_stl(body, f.name, tolerance=0.01, angular_tolerance=0.05)
        mesh = trimesh.load(f.name)
    z0 = bb.min.Z

    def section(z):
        path3d = mesh.section(plane_origin=[0, 0, z], plane_normal=[0, 0, 1])
        to2d = np.array([[1, 0, 0, 0], [0, 1, 0, 0], [0, 0, 1, -z], [0, 0, 0, 1]])
        out = path3d.to_2D(to_2D=to2d)
        return (out[0] if isinstance(out, tuple) else out).polygons_full

    # Ring and teeth, 2.2 mm above the ring's bottom face.
    ring = max(section(z0 + 2.2), key=lambda q: q.area)
    outer_r = np.hypot(*np.array(ring.exterior.coords).T).max()
    angles = np.arange(0, 360, 0.05)
    radius = np.array([Point(0, 0).distance(LineString(
        [(0, 0), (40 * math.cos(math.radians(a)), 40 * math.sin(math.radians(a)))]
    ).intersection(ring)) for a in angles])
    tooth = radius < radius.max() - 0.1
    n_teeth = int(np.sum(tooth & ~np.roll(tooth, 1)))

    def tooth_width(r):
        """Width of one tooth along the circle of radius r."""
        pts = [Point(r * math.cos(math.radians(a)), r * math.sin(math.radians(a)))
               for a in np.arange(0, 360, 0.02)]
        inside = np.mean([ring.contains(q) for q in pts])
        return inside * 2 * math.pi * r / n_teeth
    ring_top = max(z for z in np.arange(z0 + 0.05, z0 + 12, 0.05)
                   if len(section(z)) == 1)
    print(f"Ring: outside {2 * outer_r:.1f} mm, inside {2 * radius.max():.1f} mm, "
          f"{ring_top - z0:.1f} mm tall")
    print(f"Teeth: {n_teeth}, tips on a {2 * radius.min():.1f} mm circle, "
          f"{radius.max() - radius.min():.2f} mm deep, "
          f"{tooth_width(radius.min() + 0.05):.2f} mm wide at the tip, "
          f"{tooth_width((radius.min() + radius.max()) / 2):.2f} mm at half depth, "
          f"{tooth_width(radius.max() - 0.05):.2f} mm at the root")

    # Arms, 15 mm above the ring's bottom face: one piece per arm.
    arms = section(z0 + 15.2)
    for q in arms[:1]:
        c = q.centroid
        a = math.atan2(c.y, c.x)
        rot = np.array([[math.cos(-a), -math.sin(-a)], [math.sin(-a), math.cos(-a)]])
        local = np.array(q.exterior.coords) @ rot.T
        print(f"Arms: {len(arms)}, each {np.ptp(local[:, 1]):.1f} mm around the dial "
              f"x {np.ptp(local[:, 0]):.1f} mm radially ({q.area:.0f} mm2)")

    # Spokes of the top plate, cut across at 15 mm from the axis.
    cut = mesh.section(plane_origin=[15, 0, 0], plane_normal=[1, 0, 0]).vertices
    cut = cut[np.abs(cut[:, 1]) < 10]
    print(f"Plate spokes at 15 mm from the axis: {np.ptp(cut[:, 1]):.1f} mm wide "
          f"x {np.ptp(cut[:, 2]):.1f} mm thick")

    # Hub bore, in the top 5 mm.
    top = section(bb.max.Z - 2.5)[0]
    bore_r = [np.hypot(*np.array(i.coords).T).mean() for i in top.interiors]
    def has_bore(z):
        return any(np.hypot(*np.array(i.coords).T).mean() < 3
                   for q in section(z) for i in q.interiors)
    hub = [z for z in np.arange(bb.max.Z - 0.05, z0, -0.05) if has_bore(z)]
    print(f"Bore: {2 * min(bore_r):.2f} mm, {bb.max.Z - min(hub):.1f} mm long; "
          f"its lower end is {min(hub) - z0:.1f} mm above the ring's bottom face")
    vault = [c for c in model.children if c.label == "Challenge Vault"][0]
    knob_top = vault.bounding_box().max.Z
    print(f"Knob top (highest point of the vault): {knob_top - z0:.1f} mm above the "
          f"ring's bottom face, {min(hub) - knob_top:.1f} mm below the bore")

    # Motor and front bearing. The stepper is a sub-assembly, so apply its location.
    stepper = [c for c in model.children if c.label == "Stepper"][0]
    parts = {c.label: c.moved(stepper.location) for c in stepper.children}
    shaft_tip = parts["Shaft"].bounding_box().min.Z
    motor = parts["Body"]
    with tempfile.NamedTemporaryFile(suffix=".stl") as f:
        export_stl(motor, f.name, tolerance=0.05)
        motor_mesh = trimesh.load(f.name)
    zs = np.arange(motor_mesh.bounds[0][2] + 0.05, motor_mesh.bounds[0][2] + 5, 0.05)
    face = min(z for z in zs if np.abs(motor_mesh.section(
        plane_origin=[0, 0, z], plane_normal=[0, 0, 1]).vertices[:, 0]).max() > 15)
    bearing_low = min(c.bounding_box().min.Z for c in model.children
                      if c.label.startswith("6153K69"))
    mount_low = [c for c in model.children
                 if c.label == "Front Mount"][0].bounding_box().min.Z
    print(f"Motor mounting face to knob top: {face - knob_top:.1f} mm; "
          f"front shaft {face - shaft_tip:.1f} mm long from that face")
    print(f"Shaft tip is {abs(shaft_tip - min(hub)):.1f} mm from the bore's lower end")
    print(f"Front bearing's lower face {bearing_low - knob_top:.1f} mm above the knob; "
          f"front mount's lower face {mount_low - knob_top:.1f} mm above the knob")
    print(f"Shaft between its tip and the front mount: {mount_low - shaft_tip:.1f} mm "
          f"(the bore uses {bb.max.Z - min(hub):.1f} mm today)")

    # Centre lines of the motor shaft, the dial and the gripper.
    dial = [c for c in vault.children if c.label == "Dial"][0].moved(vault.location)
    for name, part in [("Motor shaft", parts["Shaft"]), ("Dial", dial),
                       ("Gripper", body)]:
        b = part.bounding_box()
        print(f"{name} centre: x {(b.min.X + b.max.X) / 2:+.3f} mm, "
              f"y {(b.min.Y + b.max.Y) / 2:+.3f} mm")


if __name__ == "__main__":
    main(sys.argv[1])
