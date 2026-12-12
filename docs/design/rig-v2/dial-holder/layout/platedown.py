"""Turn a layout body over so the plate's motor-side face is on the bed (the chosen print orientation) for the print check.
Run: python3 platedown.py in.stl out.stl"""
import sys, numpy as np, trimesh
m = trimesh.load(sys.argv[1])
m.apply_transform(trimesh.transformations.rotation_matrix(np.pi, [1, 0, 0]))
m.apply_translation([0, 0, -m.bounds[0][2]])
m.export(sys.argv[2]); print("wrote", sys.argv[2], "bounds", m.bounds.round(2).tolist())
