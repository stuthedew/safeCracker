"""Stresses from a CalculiX .frd: largest stress across the layers (SZZ), largest shear on layer planes
sqrt(SXZ^2+SYZ^2), largest in-plane principal stress, and a Tsai-Hill index across layers, per N*m of torque."""
import os
WORK = os.environ.get("LAYOUT_WORK", "/tmp/fea")   # working folder for model files and solver output
import numpy as np, sys
tag, T = sys.argv[1], float(sys.argv[2])   # T in N*mm used in the run
L = open(f"{WORK}/{tag}.frd").read().splitlines(); S = {}; mode = None
for l in L:
    if l.startswith(" -4  STRESS"): mode = "s"; continue
    if l.startswith(" -3"): mode = None; continue
    if mode == "s" and l.startswith(" -1"):
        n = int(l[3:13]); S[n] = [float(l[13+12*i:25+12*i]) for i in range(6)]
A = np.array(list(S.values()))   # SXX SYY SZZ SXY SYZ SZX
szz = A[:, 2]; tl = np.hypot(A[:, 4], A[:, 5])
sxx, syy, sxy = A[:, 0], A[:, 1], A[:, 3]
p1 = (sxx + syy) / 2 + np.sqrt(((sxx - syy) / 2) ** 2 + sxy ** 2)
Z, S_il = 39.0, 39.0 / np.sqrt(3)   # TDS Z strength; layer-plane shear strength estimated as Z/sqrt(3) (labelled)
th = (szz.clip(min=0) / Z) ** 2 + (tl / S_il) ** 2
k = 1000.0 / T   # scale to 1 N*m
print(f"{tag}: per 1 N*m: max SZZ tension {szz.max()*k:.2f} MPa, max layer-plane shear {tl.max()*k:.2f} MPa, "
      f"max in-plane principal {p1.max()*k:.2f} MPa, max Tsai-Hill index {th.max()*k*k:.4f} (failure at 1)")
for TT in (0.44, 2.7):
    print(f"  at {TT} N*m: SZZ {szz.max()*k*TT:.2f} MPa, layer shear {tl.max()*k*TT:.2f} MPa, in-plane {p1.max()*k*TT:.2f} MPa, "
          f"Tsai-Hill {th.max()*(k*TT)**2:.4f}, reserve factor {1/np.sqrt(th.max()*(k*TT)**2):.1f}")
