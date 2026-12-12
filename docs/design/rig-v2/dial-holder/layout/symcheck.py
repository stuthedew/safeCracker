"""Is Stuart's gripper mirror-symmetric (about a vertical plane)? Compare sections with their mirror images."""
import os
WORK = os.environ.get("LAYOUT_WORK", "/tmp/fea")   # working folder for model files and solver output
import trimesh, numpy as np
from shapely.affinity import scale, rotate
from shapely.ops import unary_union
m=trimesh.load(f"{WORK}/dm.stl")
best=None
for z in (22.0, 30.0, 36.0, 44.0, 47.5):
    s=m.section(plane_origin=[0,0,z],plane_normal=[0,0,1])
    p,_=s.to_2D(to_2D=np.array([[1,0,0,0],[0,1,0,0],[0,0,1,-z],[0,0,0,1]]))
    P=unary_union(p.polygons_full)
    res=[]
    for ang in np.arange(0,90,0.5):   # mirror about a line at angle ang through the axis
        R=rotate(P,-ang,origin=(0,0)); M=rotate(scale(R,1,-1,origin=(0,0)),ang,origin=(0,0))
        res.append((P.symmetric_difference(M).area/P.area,ang))
    r=min(res); print(f"z={z}: section area {P.area:.1f} mm2, best mirror line {r[1]:.1f} deg, mismatch {r[0]*100:.2f}% of area")
