"""Where does the twist happen? Mean rotation about the axis vs height and radius, from the CalculiX .frd."""
import os
WORK = os.environ.get("LAYOUT_WORK", "/tmp/fea")   # working folder for model files and solver output
import numpy as np, sys
tag=sys.argv[1]; L=open(f"{WORK}/{tag}.frd").read().splitlines()
xyz={}; U={}; mode=None
for l in L:
    if l.startswith("    2C"): mode="n"; continue
    if l.startswith(" -4  DISP"): mode="u"; continue
    if l.startswith(" -3"): mode=None; continue
    if l.startswith(" -1") and mode in ("n","u"):
        n=int(l[3:13]); v=[float(l[13+12*i:25+12*i]) for i in range(3)]
        (xyz if mode=="n" else U)[n]=v
ids=[n for n in U if n in xyz]; P=np.array([xyz[n] for n in ids]); D=np.array([U[n] for n in ids])
r=np.hypot(P[:,0],P[:,1]); z=P[:,2]-P[:,2].min()
th=(P[:,0]*D[:,1]-P[:,1]*D[:,0])/np.maximum(r,1e-9)**2
tot=np.degrees(th[(z<5)].mean())
print(f"ring mean rotation {tot:.4f} deg (at 0.44 N*m)")
for z0 in [0,2.5,5,7.5,10,12.5,15,17.5,20,22,23,24,25,26,27,28,29]:
    s=(z>=z0)&(z<z0+1)
    if s.sum(): print(f"z {z0:5.1f}-{z0+1:4.1f} mm: mean rotation {np.degrees(th[s].mean()):.4f} deg ({th[s].mean()/np.radians(tot)*100:5.1f}% of ring), r {r[s].min():.1f}-{r[s].max():.1f}")
s=(z>=24.0)
for r0 in [2.5,4,6,8,10,12,14,16,18,20,22,24]:
    q=s&(r>=r0)&(r<r0+2)
    if q.sum(): print(f"plate z>=24, r {r0}-{r0+2}: {np.degrees(th[q].mean()):.4f} deg ({th[q].mean()/np.radians(tot)*100:5.1f}%)")
