"""Take the 'Dial Mount' solid (Stuart's gripper) out of his Cracker model and save it for the layout scripts.
Run: python3 extract_dial_mount.py /path/to/prototype.step   (his Mac: cad/trial/prototype/prototype.step)
Writes $LAYOUT_WORK/dial_mount.step and dm.stl (default /tmp/fea). Model files stay out of the repository."""
import os, sys
from build123d import import_step, export_step, export_stl
WORK = os.environ.get("LAYOUT_WORK", "/tmp/fea"); os.makedirs(WORK, exist_ok=True)
c = import_step(sys.argv[1])
s = [ch for ch in c.children if ch.label == "Dial Mount"][0].solids()[0]
export_step(s, f"{WORK}/dial_mount.step"); export_stl(s, f"{WORK}/dm.stl")
bb = s.bounding_box(); print("Dial Mount bbox", bb.min, bb.max, "volume", round(s.volume, 1))
