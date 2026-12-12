"""Picture summary for the step-4 stiffness runs: mesh, exaggerated twist, stress map, convergence."""
import os
WORK = os.environ.get("LAYOUT_WORK", "/tmp/fea")   # working folder for model files and solver output
import numpy as np, json, sys, trimesh, matplotlib
matplotlib.use("Agg"); import matplotlib.pyplot as plt
from scipy.spatial import cKDTree
from mpl_toolkits.mplot3d.art3d import Poly3DCollection
def frd(tag):
    xyz = {}; U = {}; S = {}; mode = None
    for l in open(f"{WORK}/{tag}.frd"):
        if l.startswith("    2C"): mode = "n"; continue
        if l.startswith(" -4  DISP"): mode = "u"; continue
        if l.startswith(" -4  STRESS"): mode = "s"; continue
        if l.startswith(" -3"): mode = None; continue
        if l.startswith(" -1") and mode:
            n = int(l[3:13]); k = 3 if mode in "nu" else 6
            v = [float(l[13+12*i:25+12*i]) for i in range(k)]
            {"n": xyz, "u": U, "s": S}[mode][n] = v
    ids = sorted(set(xyz) & set(U) & set(S))
    return np.array([xyz[i] for i in ids]), np.array([U[i] for i in ids]), np.array([S[i] for i in ids])
def vm(s):
    sx, sy, sz, txy, tyz, tzx = s.T
    return np.sqrt(0.5*((sx-sy)**2+(sy-sz)**2+(sz-sx)**2)+3*(txy**2+tyz**2+tzx**2))
def panel(ax, stl, tag, kind, title, scale=1500):
    m = trimesh.load(stl); P, U, S = frd(tag)
    z0 = m.bounds[0][2]; P = P - [0, 0, z0]; m.apply_translation([0, 0, -z0])
    m = m.slice_plane([0, 0, 0], [0, 1, 0], cap=True)   # cut away the front half to show the inside
    tree = cKDTree(P); _, idx = tree.query(m.vertices)
    V = m.vertices.copy()
    if kind == "def":
        scale = 3.0 / np.linalg.norm(U, axis=1).max(); V = V + scale * U[idx]
        title = title.replace("1500", f"{scale:.0f}")
    val = {"mesh": None, "def": np.linalg.norm(U[idx], axis=1), "vm": vm(S)[idx]}[kind]
    tris = V[m.faces]
    pc = Poly3DCollection(tris, linewidths=0.05 if kind == "mesh" else 0, edgecolors="k" if kind == "mesh" else None)
    if val is None: pc.set_facecolor((0.75, 0.8, 0.9))
    else:
        fv = val[m.faces].mean(axis=1); vmax = np.percentile(fv, 99.5)
        cols = plt.cm.viridis(np.clip(fv / vmax, 0, 1)); pc.set_facecolor(cols)
        sm = plt.cm.ScalarMappable(cmap="viridis", norm=plt.Normalize(0, vmax))
        plt.colorbar(sm, ax=ax, shrink=0.6, label=("displacement, mm" if kind == "def" else "von Mises stress, MPa"))
        if kind == "vm":
            j = np.argmax(fv); c = tris[j].mean(axis=0); ax.scatter(*c, color="r", s=40)
    ax.add_collection3d(pc); lim = 33
    ax.set_xlim(-lim, lim); ax.set_ylim(-lim, lim); ax.set_zlim(-5, 45); ax.set_box_aspect((1, 1, 0.8))
    ax.view_init(elev=15, azim=-70); ax.set_title(title, fontsize=9); ax.set_axis_off()
out, stl, tag, label = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4]
fig = plt.figure(figsize=(12, 10))
panel(fig.add_subplot(221, projection="3d"), stl, tag, "mesh", f"{label}: shape, front half cut away (dial side at the bottom)")
panel(fig.add_subplot(222, projection="3d"), stl, tag, "def", "Twist under 0.44 N*m, drawn 1500 times larger (front half cut away)")
panel(fig.add_subplot(223, projection="3d"), stl, tag, "vm", "Stress under 0.44 N*m, front half cut away (red dot: highest)")
ax = fig.add_subplot(224)
series = (("Stuart's gripper as drawn", [f"g_h{h}" for h in ("30", "20", "14", "10", "07")]),
          ("closed cup, 3 mm wall (first sizing)", [f"c_h{h}" for h in ("20", "14", "10")]),
          ("closed cup, 5 mm wall (recommended)", [f"w5_h{h}" for h in ("20", "14", "10")]),
          ("5 mm wall, two teeth bearing", ["w5c2ki_h20", "w5c2k_h14", "w5c2ki_h20_f15"]),
          ("arms and windows kept, resized", ["open_a20_s16", "open_a20_s16_h10"]))
for lab, tags in series:
    pts = []
    for t in tags:
        try: r = json.load(open(f"{WORK}/{t}.json")); pts.append((r["elements"], r["k_Nm_per_deg"]))
        except FileNotFoundError: pass
    pts.sort(); ax.plot([p[0] for p in pts], [p[1] for p in pts], "o-", label=lab)
ax.axhline(1.26, color="r", ls="--", label="DH-2 demand, whole path incl. shaft (1.26)")
ax.set_xscale("log"); ax.set_xlabel("elements"); ax.set_ylabel("stiffness, N*m per degree"); ax.set_ylim(0, 8)
ax.set_title("Mesh convergence: the answer stops changing as the mesh gets finer", fontsize=9); ax.legend(fontsize=8)
fig.tight_layout(); fig.savefig(out, dpi=110); print("wrote", out)
