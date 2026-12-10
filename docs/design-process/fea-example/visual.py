"""Picture summary of the CalculiX cantilever run: mesh, deformed shape, von Mises stress, convergence."""
import subprocess, re, sys, numpy as np, matplotlib
matplotlib.use("Agg"); import matplotlib.pyplot as plt
from mpl_toolkits.mplot3d.art3d import Poly3DCollection
sys.argv = ["x", "2.5"]; exec(open("/tmp/fea/cantilever.py").read().split("I = b * h**3")[0])  # mesh + deck()
inp = deck(["*ELASTIC", f"{E},{nu}"]).replace("*END STEP", "*NODE FILE\nU\n*EL FILE\nS\n*END STEP")
open("/tmp/fea/vis.inp", "w").write(inp)
subprocess.run(["ccx", "-i", "vis"], cwd="/tmp/fea", capture_output=True, check=True)
def block(name, ncomp):
    out, on = {}, False
    for line in open("/tmp/fea/vis.frd"):
        if line.startswith(" -4") and name in line: on = True; continue
        if on and line.startswith(" -3"): break
        if on and line.startswith(" -1"):
            n = int(line[3:13]); v = [float(line[13+12*i:25+12*i]) for i in range(ncomp)]
            out[n] = v
    return out
U = block("DISP", 3); S = block("STRESS", 6)
idx = {int(t): i for i, t in enumerate(tags)}
vm = np.zeros(len(tags))
for n, (sx, sy, sz, txy, tyz, tzx) in S.items():
    vm[idx[n]] = np.sqrt(0.5*((sx-sy)**2+(sy-sz)**2+(sz-sx)**2)+3*(txy**2+tyz**2+tzx**2))
disp = np.array([U[int(t)] for t in tags])
faces = {}
for c in conn[:, :4]:
    for f in ([0,1,2],[0,1,3],[0,2,3],[1,2,3]):
        k = tuple(sorted(int(c[i]) for i in f)); faces[k] = faces.get(k, 0) + 1
surf = [k for k, v in faces.items() if v == 1]
def draw(ax, xyzp, color=None, title=""):
    polys = [[xyzp[idx[n]] for n in f] for f in surf]
    if color is None:
        pc = Poly3DCollection(polys, facecolor="#d9d9d9", edgecolor="#555", linewidth=0.2)
    else:
        vals = np.array([color[[idx[n] for n in f]].mean() for f in surf])
        cmap = plt.get_cmap("turbo"); norm = plt.Normalize(0, vals.max())
        pc = Poly3DCollection(polys, facecolor=cmap(norm(vals)), edgecolor="none")
        plt.colorbar(plt.cm.ScalarMappable(norm=norm, cmap=cmap), ax=ax, shrink=0.6, label="von Mises stress (MPa)")
    ax.add_collection3d(pc); ax.set_xlim(0, 100); ax.set_ylim(-20, 30); ax.set_zlim(-15, 15)
    ax.set_box_aspect((100, 50, 30), zoom=1.4); ax.view_init(20, -60); ax.set_axis_off(); ax.set_title(title, fontsize=10)
fig = plt.figure(figsize=(12, 9))
draw(fig.add_subplot(2, 2, 1, projection="3d"), xyz, title="1. Mesh: the bar split into small tetrahedra.\nLeft face held fixed; 10 N pushes the right end down.")
scale = 5
draw(fig.add_subplot(2, 2, 2, projection="3d"), xyz + scale*disp, title=f"2. Deformed shape, bending exaggerated {scale}x.\nTip moves {-disp[:,2].min():.2f} mm; beam theory says 2.02 mm.")
draw(fig.add_subplot(2, 2, 3, projection="3d"), xyz + scale*disp, color=vm,
     title=f"3. Stress: highest ({vm.max():.0f} MPa) at the top and bottom\nof the fixed end, where bending is largest. Beam theory: 6.0 MPa.")
ax = fig.add_subplot(2, 2, 4)
sizes = [5, 2.5, 1.5]; tip = [1.9844, 1.9894, 1.9921]
ax.plot(sizes, tip, "o-"); ax.axhline(2.0166, ls="--", c="gray", label="beam theory 2.017 mm")
ax.invert_xaxis(); ax.set_xlabel("element size (mm), finer to the right"); ax.set_ylabel("tip deflection (mm)")
ax.set_title("4. Convergence: answers settle as the mesh gets finer,\nso the mesh is not driving the result.", fontsize=10); ax.legend()
fig.suptitle("CalculiX test run: 100 x 10 x 10 mm bar, PETG-like stiffness (E = 2,000 MPa)", fontsize=12)
fig.tight_layout(); fig.savefig("/mnt/project-files/design-process/fea-feasibility/cantilever-summary.png", dpi=110)
print("max vm", vm.max(), "tip", disp[:,2].min())
