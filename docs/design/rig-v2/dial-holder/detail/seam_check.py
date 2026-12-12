"""Where do the seams land on the toothed inner contour? Reads a sliced Bambu Studio .3mf.

Usage: python3 -I seam_check.py <plate.3mf> [object name, default ring_piece.stl]

For the named object, finds the start of every outer-wall loop on the toothed inner contour (the seam) and
prints its radius from the part's axis and its distance along the contour from the nearest tooth's centre.
In G-code path coordinates the outer wall runs half a line width (0.21 mm) inside the material, so on this
part a seam at radius about 24.76 mm is on a tooth tip and about 25.9 mm is on the root circle (root 25.70 mm).
The tooth flanks, which bear on the knob, lie between those radii.
"""
import json, re, sys, zipfile
import numpy as np

path = sys.argv[1]
name = sys.argv[2] if len(sys.argv) > 2 else "ring_piece.stl"
z = zipfile.ZipFile(path)
plate = json.loads(z.read("Metadata/plate_1.json"))
box = next(o["bbox"] for o in plate["bbox_objects"] if o["name"] == name)   # x0, y0, x1, y1 on the bed
want = np.array([(box[0] + box[2]) / 2, (box[1] + box[3]) / 2])

segs = {}          # G-code label id -> extrusion moves (layer, z, x0, y0, x1, y1, feature)
cur = feat = None; layer = -1; zh = 0.0; x = y = 0.0
for ln in z.read("Metadata/plate_1.gcode").decode(errors="replace").splitlines():
    if ln.startswith("; CHANGE_LAYER"):
        layer += 1
    elif ln.startswith("; Z_HEIGHT:"):
        zh = float(ln.split(":")[1])
    elif ln.startswith("; start printing object, unique label id:"):
        cur = int(ln.split(":")[1])
    elif ln.startswith("; stop printing object"):
        cur = None
    elif ln.startswith("; FEATURE:"):
        feat = ln.split(":", 1)[1].strip()
    elif ln[:3] in ("G0 ", "G1 ", "G2 ", "G3 "):
        mx, my, me = (re.search(k + r"([-\d.]+)", ln) for k in ("X", "Y", "E"))
        nx = float(mx.group(1)) if mx else x
        ny = float(my.group(1)) if my else y
        if cur is not None and me and float(me.group(1)) > 0 and (mx or my):
            segs.setdefault(cur, []).append((layer, zh, x, y, nx, ny, feat))
        x, y = nx, ny

def centre(s):
    a = np.array([(p[4], p[5]) for p in s]); return (a.min(0) + a.max(0)) / 2
label = min(segs, key=lambda k: np.linalg.norm(centre(segs[k]) - want))
P = segs[label]

ow = np.array([(p[4], p[5]) for p in P if p[6] == "Outer wall"])
c0 = centre(P)
o = ow[np.hypot(*(ow - c0).T) > 29]                     # outer cylinder points: fit the axis
A = np.c_[2 * o, np.ones(len(o))]; sol = np.linalg.lstsq(A, (o ** 2).sum(1), rcond=None)[0]; cx, cy = sol[:2]

starts, prev = [], None
for p in P:
    if p[6] == "Outer wall" and (prev is None or prev[6] != "Outer wall" or prev[0] != p[0]
                                 or abs(prev[4] - p[2]) > 1e-3 or abs(prev[5] - p[3]) > 1e-3):
        starts.append(p)
    prev = p

inner = [p for p in P if p[6] == "Outer wall" and np.hypot(p[4] - cx, p[5] - cy) < 29]
zt = max(p[1] for p in inner)                             # a layer through the teeth: the top one
q = np.array([(p[4], p[5]) for p in inner if p[1] == zt]); r = np.hypot(q[:, 0] - cx, q[:, 1] - cy)
th = np.sort(np.degrees(np.arctan2(q[r < 24.9, 1] - cy, q[r < 24.9, 0] - cx)) % 360)
groups = np.split(th, np.where(np.diff(th) > 3)[0] + 1)
teeth = np.array([g.mean() for g in groups])

print(f"{path}: object {name} (G-code label {label}), axis at x {cx:.2f}, y {cy:.2f}, {len(teeth)} teeth found")
print("layer z (mm)  seam radius (mm)  along contour from nearest tooth centre (mm)  where")
for p in starts:
    rad = np.hypot(p[2] - cx, p[3] - cy)
    if rad > 29:
        continue
    a = np.degrees(np.arctan2(p[3] - cy, p[2] - cx)) % 360
    d = (a - teeth + 180) % 360 - 180; i = np.argmin(abs(d))
    where = "tooth tip" if rad < 24.9 else ("root circle" if rad > 25.8 else "tooth flank or ramp")
    print(f"{p[1]:6.2f}  {rad:8.3f}  {np.radians(d[i]) * rad:8.3f}  {where}")
