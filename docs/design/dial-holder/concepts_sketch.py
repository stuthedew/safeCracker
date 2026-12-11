import matplotlib; matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.patches import Rectangle, Polygon, FancyBboxPatch
fig, axs = plt.subplots(2, 2, figsize=(11, 7.5))
def base(ax, title):
    ax.set_title(title, fontsize=11, loc="left")
    ax.set_xlim(-5, 75); ax.set_ylim(-38, 38); ax.set_aspect("equal"); ax.axis("off")
    ax.add_patch(Rectangle((-5, -21), 7, 42, fc="#bbbbbb", ec="k"))      # motor face
    ax.text(-4, 24, "motor", fontsize=8)
    ax.add_patch(Rectangle((2, -2.5), 24, 5, fc="#888888", ec="k"))       # shaft
    ax.text(8, -6, "Ø5 shaft", fontsize=7)
    ax.add_patch(Polygon([[48, -25.75], [67.5, -25], [67.5, 25], [48, 25.75]], fc="#dddddd", ec="k"))  # knob
    ax.add_patch(Polygon([[67.5, -39.5], [75, -39.5], [75, 39.5], [67.5, 39.5]], fc="#eeeeee", ec="k"))
    ax.text(52, -3, "dial knob", fontsize=8)
def hub(ax, kind):
    if kind == "collet":
        ax.add_patch(Polygon([[6, -7], [24, -5], [24, 5], [6, 7]], fc="#4a90d9", ec="k"))
        ax.add_patch(Rectangle((6, -11), 8, 22, fc="#2a5d9f", ec="k"))
        ax.text(3, 13, "printed nut on\nprinted collet", fontsize=7)
    else:
        ax.add_patch(Rectangle((6, -7), 18, 14, fc="#4a90d9", ec="k"))
        ax.text(3, 10, "printed hub,\ncrush-rib press fit", fontsize=7)
def cup(ax, ribs):
    ax.add_patch(Polygon([[44, -29], [68, -29], [68, -26], [47, -26.2], [47, 26.2], [68, 26], [68, 29], [44, 29]], fc="#4a90d9", ec="k"))
    if ribs:
        for x in range(50, 67, 4):
            ax.plot([x, x+2], [-26.1, -26.1], "k", lw=3); ax.plot([x, x+2], [26.1, 26.1], "k", lw=3)
        ax.text(50, -35, "ribs in the knob's grooves", fontsize=7)
    else:
        ax.text(50, -35, "smooth press fit on the knob", fontsize=7)
a = axs[0][0]; base(a, "A  Stuart's: firmer shaft end, arms shaped by\n    calculation, press fit on the knob")
hub(a, "press"); cup(a, False)
for s in (1, -1):
    a.plot([24, 34, 44], [s*6, s*24, s*27], color="#4a90d9", lw=3)
a.text(28, 30, "4 arms: size and\nshape set in step 4", fontsize=7)
b = axs[0][1]; base(b, "B  As A, ribbed cup (fingers snap ribs\n    into the knob's grooves)")
hub(b, "collet"); cup(b, True)
for s in (1, -1):
    b.plot([24, 34, 44], [s*6, s*24, s*27], color="#4a90d9", lw=3)
c = axs[1][0]; base(c, "C  Two flat spoke discs folded together,\n    ribbed cup")
hub(c, "collet"); cup(c, True)
for x in (28, 40):
    c.add_patch(Rectangle((x, -22), 2, 44, fc="#4a90d9", ec="k"))
c.add_patch(Rectangle((28, 20), 14, 2, fc="#4a90d9", ec="k")); c.add_patch(Rectangle((24, -2), 18, 4, fc="#4a90d9", ec="k"))
c.text(24, 29, "disc 1 / sleeve / disc 2\n(spokes bend in their plane)", fontsize=7)
d = axs[1][1]; base(d, "D  Stiff printed body: solid rod about\n    12 mm across, press-fit cup")
hub(d, "press"); cup(d, False)
d.add_patch(Rectangle((24, -6), 23, 12, fc="#4a90d9", ec="k")); d.text(27, 9, "solid rod", fontsize=7)
fig.text(0.01, 0.01, "Rough side views, not to scale. Blue = printed. All PETG unless a number or a print failure says otherwise.", fontsize=8)
plt.tight_layout(rect=(0, 0.03, 1, 1))
plt.savefig("docs/design/dial-holder/concepts_sketch.png", dpi=110)
