"""S1: torsional stiffness of Stuart's gripper body, knob teeth to bore, in printed PETG.
Bore surface fixed (rigid shaft, perfect press fit); ring's inner surface (teeth) tied to a rigid body
that takes the torque (rigid knob). Material: Bambu PETG Basic TDS V2.0, z = build direction."""
import os
WORK = os.environ.get("LAYOUT_WORK", "/tmp/fea")   # working folder for model files and solver output
import gmsh, subprocess, numpy as np, sys, json
STEP, h, mat, T, tag = sys.argv[1], float(sys.argv[2]), sys.argv[3], float(sys.argv[4]), sys.argv[5]
RB = float(sys.argv[6]) if len(sys.argv) > 6 else 2.65   # bore radius, mm
# Knob contact: "all" ties every tooth surface to the rigid knob (first runs); "flanksN" ties only one side face
# of N teeth spaced evenly around the ring (N = 1: a single tooth carries the torque), with the mesh refined there.
# In that mode the knob pivots on the dial's axis: its centre is held and it cannot tilt (the dial spindle locates it),
# because a free rigid body on one tooth would turn a moment into a twist of that tooth alone.
MODE = sys.argv[7] if len(sys.argv) > 7 else "all"
NFL = int(MODE[6:]) if MODE.startswith("flanks") else 0
R_ROOT, TW = 25.70, 1.05   # tooth root radius and width (concepts_measure)
# Flanks mode options (environment): TOOTH_Z = height of the teeth's top above the ring bottom (5 mm as drawn; more for
# teeth carried up the wall); KNOB_R = 1 ties only the part of each flank that lies inside the knob's groove, i.e. inside
# the knob's outer radius at that height (knob 51.5 mm at its base z -5 to 50.0 mm at its top z 15, straight taper, DH-10).
# CCX_ITER = 1 uses CalculiX's iterative Cholesky solver, which needs far less memory than the default direct solver
# on the largest meshes (checked against a direct-solver run in fea_results.json).
FLANK_H = float(os.environ.get("FLANK_H", "0.2"))   # element size at the loaded teeth, mm (flanks mode)
TOOTH_Z = float(os.environ.get("TOOTH_Z", "5.0")); KNOB_R = os.environ.get("KNOB_R", "0") == "1"
def r_knob(z): return (51.5 - 1.5 * (z + 5.0) / 20.0) / 2.0
gmsh.initialize(); gmsh.option.setNumber("General.Terminal", 0)
gmsh.model.occ.importShapes(STEP); gmsh.model.occ.synchronize()
gmsh.option.setNumber("Mesh.MeshSizeMax", h); gmsh.option.setNumber("Mesh.MeshSizeMin", min(h, 0.35))
gmsh.option.setNumber("Mesh.MeshSizeFromCurvature", 12)
gmsh.option.setNumber("Mesh.ElementOrder", 2); gmsh.option.setNumber("Mesh.SecondOrderLinear", 1); gmsh.option.setNumber("Mesh.Optimize", 1)
if NFL:
    # find the teeth's angular positions from a surface mesh, then refine around the loaded teeth
    gmsh.model.mesh.generate(2)
    _, p2, _ = gmsh.model.mesh.getNodes(); p2 = p2.reshape(-1, 3)
    z2 = p2[:, 2] - p2[:, 2].min(); r2 = np.hypot(p2[:, 0], p2[:, 1])
    a2 = np.arctan2(p2[:, 1], p2[:, 0])[(r2 < R_ROOT - 0.1) & (z2 < 5.0)]
    off = np.angle(np.mean(np.exp(1j * 36 * a2))) / 36          # tooth centre angle modulo 10 degrees
    centres = [off + 2 * np.pi * k / 36 for k in range(0, 36, 36 // NFL)][:NFL]
    gmsh.model.mesh.clear(); fl = []
    zc = list(np.arange(2.5, max(TOOTH_Z - 2.5, 2.5) + 1e-6, 4.0))   # ball centres along each tooth
    for c in centres:
      for zz in zc:
        f = gmsh.model.mesh.field.add("Ball"); fl.append(f)
        for key, val in (("Radius", 3.0), ("Thickness", 3.0), ("VIn", FLANK_H), ("VOut", h),
                         ("XCenter", 25.0 * np.cos(c)), ("YCenter", 25.0 * np.sin(c)), ("ZCenter", p2[:, 2].min() + zz)):
            gmsh.model.mesh.field.setNumber(f, key, val)
    fm = gmsh.model.mesh.field.add("Min"); gmsh.model.mesh.field.setNumbers(fm, "FieldsList", fl)
    gmsh.model.mesh.field.setAsBackgroundMesh(fm)
    gmsh.option.setNumber("Mesh.MeshSizeMin", FLANK_H)
gmsh.model.mesh.generate(3)
tags, xyz, _ = gmsh.model.mesh.getNodes(); xyz = xyz.reshape(-1, 3)
et, etags, enodes = gmsh.model.mesh.getElements(3); k = list(et).index(11)
conn = enodes[k].reshape(-1, 10); eids = etags[k]; gmsh.finalize()
zmin = xyz[:, 2].min(); r = np.hypot(xyz[:, 0], xyz[:, 1]); zl = xyz[:, 2] - zmin
bore = [int(t) for t, rr, zz in zip(tags, r, zl) if rr < RB + 0.05 and zz > 24.9]
if not NFL:
    teeth = [int(t) for t, rr, zz in zip(tags, r, zl) if rr < 25.80 and zz < 5.0 + 1e-6]
else:   # nodes on the +theta side face of each loaded tooth (tangential offset = half the tooth width)
    ang = np.arctan2(xyz[:, 1], xyz[:, 0]); teeth = []
    for c in centres:
        dth = np.angle(np.exp(1j * (ang - c)))
        rlim = np.minimum(R_ROOT - 0.02, r_knob(zl)) if KNOB_R else R_ROOT - 0.02
        tt = r * np.sin(dth); on = (np.abs(dth) < np.radians(4)) & (r < rlim) & (zl < TOOTH_Z + 1e-6)
        tmax = tt[on].max()
        teeth += [int(t) for t, o, q in zip(tags, on, tt) if o and q > tmax - 0.01]
nmax = int(tags.max()); RN, ROT = nmax + 1, nmax + 2
out = ["*NODE"] + [f"{int(t)},{x:.6f},{y:.6f},{z:.6f}" for t, (x, y, z) in zip(tags, xyz)]
out += [f"{RN},0,0,{zmin:.6f}", f"{ROT},0,0,{zmin:.6f}", "*ELEMENT,TYPE=C3D10,ELSET=EALL"]
for e, c in zip(eids, conn):
    c = list(c); c[8], c[9] = c[9], c[8]; out.append(f"{int(e)}," + ",".join(str(int(n)) for n in c))
out += ["*NSET,NSET=BORE"] + [str(n) for n in bore] + ["*NSET,NSET=TEETH"] + [str(n) for n in teeth]
out += ["*NSET,NSET=ROTN", str(ROT), "*MATERIAL,NAME=M"]
E1, E3, nu = 1460.0, 1120.0, 0.36
if mat == "ortho":
    G12 = E1 / (2 * (1 + nu)); G13 = E3 / (2 * (1 + nu))
    out += ["*ELASTIC,TYPE=ENGINEERING CONSTANTS", f"{E1},{E1},{E3},{nu},{nu*E1/E1},{nu},{G12},{G13},", f"{G13},0"]
else:
    out += ["*ELASTIC", f"{float(mat)},{nu}"]
out += ["*SOLID SECTION,ELSET=EALL,MATERIAL=M", f"*RIGID BODY,NSET=TEETH,REF NODE={RN},ROT NODE={ROT}",
        "*BOUNDARY", "BORE,1,3"] + ([f"{RN},1,3", f"{ROT},1,2"] if NFL else []) + [ "*STEP", "*STATIC" + (",SOLVER=ITERATIVE CHOLESKY" if os.environ.get("CCX_ITER") == "1" else ""), "*CLOAD", f"{ROT},3,{T}",
        "*NODE PRINT,NSET=ROTN", "U", "*NODE PRINT,NSET=BORE", "RF", "*EL FILE", "S", "*NODE FILE", "U", "*END STEP"]
open(f"{WORK}/{tag}.inp", "w").write("\n".join(out) + "\n")
p = subprocess.run(["ccx", "-i", tag], cwd=WORK, capture_output=True, text=True)
if p.returncode: print(p.stdout[-2000:]); sys.exit(1)
lines = open(f"{WORK}/{tag}.dat").read().splitlines()
rot = None; Mz = 0.0; pos = {int(t): p for t, p in zip(tags, xyz)}
sect = None
for l in lines:
    if "displacements" in l: sect = "u"
    elif "forces" in l: sect = "rf"
    s = l.split()
    if len(s) == 4 and s[0].isdigit():
        n = int(s[0]); v = list(map(float, s[1:]))
        if sect == "u" and n == ROT: rot = v[2]
        if sect == "rf" and n in pos: Mz += pos[n][0] * v[1] - pos[n][1] * v[0]
kdeg = T / 1000 / np.degrees(rot)
res = dict(tag=tag, h=h, mat=mat, knob=MODE + (f" tooth_z={TOOTH_Z:g}" if TOOTH_Z != 5.0 else "") + (" knob_r" if KNOB_R else "")
           + (" iterative" if os.environ.get("CCX_ITER") == "1" else "") + (f" flank_h={FLANK_H:g}" if FLANK_H != 0.2 else ""), elements=len(eids), nodes=len(tags), bore_nodes=len(bore), teeth_nodes=len(teeth),
           T_Nmm=T, rot_rad=rot, k_Nm_per_deg=round(kdeg, 4), reaction_Mz_Nmm=round(Mz, 3))
print(json.dumps(res)); json.dump(res, open(f"{WORK}/{tag}.json", "w"))
