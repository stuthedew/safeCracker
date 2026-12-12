"""Known-answer check before the gripper run: torsion of a round tube, fixed at one end,
moment applied through a CalculiX *RIGID BODY on the other end face. Theory k = G*J/L.
Run twice: isotropic, and with the orthotropic constants layout_fea.py uses (torsion about z is
carried by the shear modulus in planes containing z, G13 = G23, so theory uses G13)."""
import os
WORK = os.environ.get("LAYOUT_WORK", "/tmp/fea")   # working folder for model files and solver output
import gmsh, subprocess, numpy as np, sys
Do, Di, L, T = 20.0, 10.0, 40.0, 1000.0      # mm, mm, mm, N*mm
E, nu = 1460.0, 0.36
def run(h, mat):
    gmsh.initialize(); gmsh.option.setNumber("General.Terminal", 0)
    o = gmsh.model.occ.addCylinder(0,0,0,0,0,L,Do/2); i = gmsh.model.occ.addCylinder(0,0,0,0,0,L,Di/2)
    gmsh.model.occ.cut([(3,o)],[(3,i)]); gmsh.model.occ.synchronize()
    gmsh.option.setNumber("Mesh.MeshSizeMax", h); gmsh.option.setNumber("Mesh.ElementOrder", 2)
    gmsh.model.mesh.generate(3)
    tags, xyz, _ = gmsh.model.mesh.getNodes(); xyz = xyz.reshape(-1,3)
    et, etags, enodes = gmsh.model.mesh.getElements(3); k = list(et).index(11)
    conn = enodes[k].reshape(-1,10); eids = etags[k]; gmsh.finalize()
    nmax = int(tags.max())
    out = ["*NODE"] + [f"{int(t)},{x:.6f},{y:.6f},{z:.6f}" for t,(x,y,z) in zip(tags,xyz)]
    out += [f"{nmax+1},0,0,{L}", f"{nmax+2},0,0,{L}"]
    out += ["*ELEMENT,TYPE=C3D10,ELSET=EALL"]
    for e,c in zip(eids,conn):
        c=list(c); c[8],c[9]=c[9],c[8]; out.append(f"{int(e)},"+",".join(str(int(n)) for n in c))
    fix=[int(t) for t,p in zip(tags,xyz) if p[2]<1e-6]; top=[int(t) for t,p in zip(tags,xyz) if p[2]>L-1e-6]
    out += ["*NSET,NSET=FIX"]+[str(n) for n in fix]+["*NSET,NSET=TOP"]+[str(n) for n in top]
    if mat == "ortho":   # same constants and card as layout_fea.py
        E1, E3 = 1460.0, 1120.0; G12 = E1 / (2 * (1 + nu)); G13 = E3 / (2 * (1 + nu))
        el = ["*ELASTIC,TYPE=ENGINEERING CONSTANTS", f"{E1},{E1},{E3},{nu},{nu},{nu},{G12},{G13},", f"{G13},0"]
    else:
        el = ["*ELASTIC", f"{E},{nu}"]
    out += ["*MATERIAL,NAME=M"] + el + ["*SOLID SECTION,ELSET=EALL,MATERIAL=M",
            f"*RIGID BODY,NSET=TOP,REF NODE={nmax+1},ROT NODE={nmax+2}",
            "*BOUNDARY","FIX,1,3","*STEP","*STATIC","*CLOAD",f"{nmax+2},3,{T}",
            "*NODE PRINT,NSET=RN","U","*NODE PRINT,NSET=FIX,TOTALS=ONLY","RF","*END STEP"]
    out.insert(out.index("*MATERIAL,NAME=M"), f"*NSET,NSET=RN\n{nmax+2}")
    open(f"{WORK}/tors.inp","w").write("\n".join(out)+"\n")
    subprocess.run(["ccx","-i","tors"],cwd=WORK,capture_output=True,check=True)
    lines=open(f"{WORK}/tors.dat").read().splitlines()
    rot=None; rf=None
    for j,l in enumerate(lines):
        s=l.split()
        if s and s[0]==str(nmax+2): rot=float(s[3])
    return rot, len(eids), "\n".join(lines[-4:])
J=np.pi*(Do**4-Di**4)/32
for mat, G in (("iso", E/(2*(1+nu))), ("ortho", 1120.0/(2*(1+nu)))):
    theory=T*L/(G*J)
    for h in (4.0,2.5,1.5):
        rot,n,tail=run(h, mat); print(f"{mat}: h={h} mm, {n} elements: rotation {rot:.6e} rad, theory {theory:.6e} rad (G {G:.0f} MPa), error {(rot/theory-1)*100:+.2f}%")
