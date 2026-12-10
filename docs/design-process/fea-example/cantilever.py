"""Feasibility check: CalculiX cantilever vs beam theory, isotropic and orthotropic."""
import gmsh, subprocess, numpy as np, sys, os
L, b, h, P = 100.0, 10.0, 10.0, 10.0   # mm, mm, mm, N
E, nu = 2000.0, 0.38                    # MPa
gmsh.initialize(); gmsh.option.setNumber("General.Terminal", 0)
gmsh.model.occ.addBox(0, 0, 0, L, b, h); gmsh.model.occ.synchronize()
gmsh.option.setNumber("Mesh.MeshSizeMax", float(sys.argv[1]) if len(sys.argv) > 1 else 2.5)
gmsh.option.setNumber("Mesh.ElementOrder", 2)
gmsh.model.mesh.generate(3)
tags, xyz, _ = gmsh.model.mesh.getNodes(); xyz = xyz.reshape(-1, 3)
et, etags, enodes = gmsh.model.mesh.getElements(3)
i = list(et).index(11)  # 10-node tet
conn = enodes[i].reshape(-1, 10); eids = etags[i]
gmsh.finalize()
def deck(mat):
    out = ["*NODE"] + [f"{int(t)},{x:.6f},{y:.6f},{z:.6f}" for t, (x, y, z) in zip(tags, xyz)]
    out += ["*ELEMENT,TYPE=C3D10,ELSET=EALL"]
    # gmsh 10-node order matches C3D10 except nodes 9,10 swapped
    for e, c in zip(eids, conn):
        c = list(c); c[8], c[9] = c[9], c[8]
        out.append(f"{int(e)}," + ",".join(str(int(n)) for n in c))
    fix = [int(t) for t, p in zip(tags, xyz) if p[0] < 1e-6]
    tip = [int(t) for t, p in zip(tags, xyz) if p[0] > L - 1e-6]
    out += ["*NSET,NSET=FIX"] + [str(n) for n in fix]
    out += ["*NSET,NSET=TIP"] + [str(n) for n in tip]
    out += ["*MATERIAL,NAME=M"] + mat + ["*SOLID SECTION,ELSET=EALL,MATERIAL=M",
            "*BOUNDARY", "FIX,1,3", "*STEP", "*STATIC", "*CLOAD"]
    out += [f"{n},3,{-P/len(tip):.8f}" for n in tip]  # uniform nodal split: fine for resultant
    out += ["*NODE PRINT,NSET=TIP", "U", "*END STEP"]
    return "\n".join(out) + "\n"
def run(name, mat):
    open(f"/tmp/fea/{name}.inp", "w").write(deck(mat))
    subprocess.run(["ccx", "-i", name], cwd="/tmp/fea", capture_output=True, check=True)
    uz = [float(l.split()[3]) for l in open(f"/tmp/fea/{name}.dat") if l.strip() and l.split()[0].isdigit()]
    return np.mean(uz)
I = b * h**3 / 12; G = E / (2 * (1 + nu))
bend = P * L**3 / (3 * E * I); shear = P * L / ((5/6) * G * b * h)
print(f"beam theory: bending {bend:.4f} mm + shear {shear:.4f} mm = {bend+shear:.4f} mm")
iso = run("iso", ["*ELASTIC", f"{E},{nu}"])
print(f"CalculiX isotropic: {-iso:.4f} mm  ({(-iso/(bend+shear)-1)*100:+.1f}%)")
# orthotropic: E1=E (x, along beam), E2=E, E3=0.8E (layer direction z): bending along x governed by E1
Ez = 0.8 * E; Gs = E / (2 * (1 + nu))
ortho = run("ortho", ["*ELASTIC,TYPE=ENGINEERING CONSTANTS",
                      f"{E},{E},{Ez},{nu},{nu},{nu},{Gs},{Gs},", f"{Gs},0"])
print(f"CalculiX orthotropic (E_z = 0.8 E): {-ortho:.4f} mm")
