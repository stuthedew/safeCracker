"""Draw the breadboard layout plan and the build stages as SVG.

Run from the repository root: python docs/breadboard/draw_breadboard.py
It writes layout.svg and stage1.svg to stage3.svg next to this file; then
node docs/breadboard/render.js renders them to PNG.

Geometry is in units of 0.1 inch, one hole pitch. Rows run down the page,
1 to 63, as printed on the Elenco 9438. Columns inside a terminal strip are
at 0.1 inch with a 0.3 inch channel between e and f. The pitch from one strip
to the next (1.8 inch, column a to column a) was measured on Stuart's photo of
8 Dec 2026. Rail positions and module outlines are approximate. Every
connection is named by strip, row and column, which the board prints, so the
drawing's small errors do not change the wiring.
"""

from pathlib import Path

HERE = Path(__file__).resolve().parent

STRIP_X0 = {1: 4.5, 2: 22.5, 3: 40.5}
COL_OFF = dict(a=0, b=1, c=2, d=3, e=4, f=7, g=8, h=9, i=10, j=11)
# x of each rail's + line and - line. The red (+) line is on the left of
# every pair on this board (photo).
RAILS = {"A": (0.0, 2.0), "B": (18.0, 20.0), "C": (36.0, 38.0), "D": (54.0, 56.0)}

BOARD = "#f4f1ea"
RED = "#d0021b"
BLUE = "#2a62c9"
C_3V3 = "#e67e00"
C_GND = "#222222"
C_DT = "#1f6fd1"
C_SCK = "#2e9e44"
FONT = "Helvetica, Arial, sans-serif"

# Pin order, Nano ESP32 datasheet ABX00083 section 12 (JP1, JP2), pin 1 at
# the USB end. With the USB connector at the bottom and the parts facing up,
# JP2 (D1/TX to D12) is on the left and JP1 (VIN to D13) on the right, read
# from the top (Stuart's photo IMG_4008 of 8 Dec 2026).
NANO_LEFT = ["D1/TX", "D0/RX", "RST", "GND", "D2", "D3", "D4", "D5", "D6", "D7", "D8",
             "D9", "D10", "D11", "D12"]
NANO_RIGHT = ["VIN", "GND", "B1", "VBUS", "A7", "A6", "A5", "A4", "A3", "A2", "A1", "A0",
              "B0", "3V3", "D13"]
NANO_ROW1 = 48  # rows 48 to 62, USB connector at the bottom edge
HX_ROW1 = 55  # HX711 header: GND, DT, SCK, VCC in rows 55 to 58
DRV_ROW1 = 46  # TMC2209: EN and VM in row 46, PDN in 49 (D0), STEP 52 (D2), DIR 53 (D3)
CUT = (12.6, 42.4)  # rows 13 to 42 are empty in every stage and are not drawn
GAP = 2.2


def hx(strip, col):
    return STRIP_X0[strip] + COL_OFF[col]


def rail_x(rail, sign):
    return RAILS[rail][0 if sign == "+" else 1]


def rail_rows():
    """Rail holes: 50 per line (j-tron listing: 10 bus lines of 50 points),
    drawn as 10 groups of 5 spread over rows 1 to 63; positions approximate."""
    return [1 + g * 6.3 + k for g in range(10) for k in range(5)]



def ymap(y):
    """Board row to drawing row: rows inside CUT are left out and replaced by
    a gap of GAP rows."""
    c0, c1 = CUT
    if y <= c0:
        return y
    if y >= c1:
        return y - (c1 - c0) + GAP
    return c0 + GAP * (y - c0) / (c1 - c0)


def in_cut(y):
    return CUT[0] < y < CUT[1]


class Svg:
    def __init__(self, x0, y0, x1, y1, unit, title):
        self.x0, self.y0, self.x1, self.y1, self.u = x0, ymap(y0), x1, ymap(y1), unit
        self.items = []
        self.title = title

    def p(self, x, y):
        return (x - self.x0) * self.u, (ymap(y) - self.y0) * self.u

    def add(self, s):
        self.items.append(s)

    def rect(self, x, y, w, h, fill, stroke="none", sw=1, rx=0, opacity=1, dash=None):
        px, py = self.p(x, y)
        _, py2 = self.p(x, y + h)
        d = f' stroke-dasharray="{dash}"' if dash else ""
        self.add(f'<rect x="{px:.1f}" y="{py:.1f}" width="{w * self.u:.1f}" '
                 f'height="{py2 - py:.1f}" rx="{rx * self.u:.1f}" fill="{fill}" '
                 f'stroke="{stroke}" stroke-width="{sw}" opacity="{opacity}"{d}/>')

    def line(self, x1, y1, x2, y2, color, sw=2, dash=None, opacity=1):
        a, b = self.p(x1, y1)
        c, d = self.p(x2, y2)
        ds = f' stroke-dasharray="{dash}"' if dash else ""
        self.add(f'<line x1="{a:.1f}" y1="{b:.1f}" x2="{c:.1f}" y2="{d:.1f}" '
                 f'stroke="{color}" stroke-width="{sw}" stroke-linecap="round" '
                 f'opacity="{opacity}"{ds}/>')

    def text(self, x, y, s, size=11, fill="#222", anchor="middle", weight="normal",
             rot=0, halo=None):
        px, py = self.p(x, y)
        r = f' transform="rotate({rot} {px:.1f} {py:.1f})"' if rot else ""
        h = (f' paint-order="stroke" stroke="{halo}" stroke-width="3.5" '
             f'stroke-linejoin="round"') if halo else ""
        self.add(f'<text x="{px:.1f}" y="{py:.1f}" font-size="{size}" fill="{fill}" '
                 f'text-anchor="{anchor}" font-weight="{weight}" font-family="{FONT}" '
                 f'dominant-baseline="central"{h}{r}>{s}</text>')

    def hole(self, x, y, r=0.16):
        px, py = self.p(x, y)
        self.add(f'<rect x="{px - r * self.u:.1f}" y="{py - r * self.u:.1f}" '
                 f'width="{2 * r * self.u:.1f}" height="{2 * r * self.u:.1f}" fill="#a3a3a3"/>')

    def dot(self, x, y, color, r=0.27):
        px, py = self.p(x, y)
        self.add(f'<circle cx="{px:.1f}" cy="{py:.1f}" r="{r * self.u:.1f}" fill="{color}" '
                 f'stroke="#fff" stroke-width="1.5"/>')

    def path(self, pts):
        return " ".join(("M" if k == 0 else "L") +
                        "{:.1f},{:.1f}".format(*self.p(x, y)) for k, (x, y) in enumerate(pts))

    def wire(self, pts, color, sw=5):
        d = self.path(pts)
        self.add(f'<path d="{d}" fill="none" stroke="#fff" stroke-width="{sw + 3}" '
                 f'stroke-linejoin="round" stroke-linecap="round"/>')
        self.add(f'<path d="{d}" fill="none" stroke="{color}" stroke-width="{sw}" '
                 f'stroke-linejoin="round" stroke-linecap="round"/>')
        for x, y in (pts[0], pts[-1]):
            self.dot(x, y, color)

    def tag(self, x, y, s, color, size=13):
        px, py = self.p(x, y)
        w = max(22, 10 + 7.6 * len(s))
        self.add(f'<rect x="{px - w / 2:.1f}" y="{py - 11:.1f}" width="{w:.1f}" height="22" '
                 f'rx="11" fill="{color}" stroke="#fff" stroke-width="2"/>')
        self.add(f'<text x="{px:.1f}" y="{py:.1f}" font-size="{size}" fill="#fff" '
                 f'font-weight="bold" text-anchor="middle" dominant-baseline="central" '
                 f'font-family="{FONT}">{s}</text>')

    def write(self, name):
        w = (self.x1 - self.x0) * self.u
        h = (self.y1 - self.y0) * self.u
        body = "\n".join(self.items)
        (HERE / name).write_text(
            f'<svg xmlns="http://www.w3.org/2000/svg" width="{w:.0f}" height="{h:.0f}" '
            f'viewBox="0 0 {w:.0f} {h:.0f}">\n<title>{self.title}</title>\n'
            f'<rect width="100%" height="100%" fill="#ffffff"/>\n{body}\n</svg>\n')


ROW_HI = 63
BOARD_BOTTOM = 64.0


def draw_board(s):
    """The whole board: top rails, four vertical rails, three strips. Rows
    inside CUT are replaced by a band."""
    top, bot = -0.2, ROW_HI + 0.9
    s.rect(-4.5, -4.6, 65, BOARD_BOTTOM + 4.6, BOARD, "#c9c3b5", 1, rx=0.4)
    s.line(-3, -3.7, 59, -3.7, RED, 1.5, opacity=0.5)
    s.line(-3, -2.5, 59, -2.5, BLUE, 1.5, opacity=0.5)
    s.text(-3.5, -3.1, "top rails: not used", 10, "#888", "start", halo=BOARD)
    for name, (xp, xm) in RAILS.items():
        s.line(xp - 0.6, top, xp - 0.6, bot, RED, 2)
        s.line(xm + 0.6, top, xm + 0.6, bot, BLUE, 2)
        for r in rail_rows():
            if not in_cut(r):
                s.hole(xp, r)
                s.hole(xm, r)
        s.text(xp, -1.2, "+", 14, RED, weight="bold")
        s.text(xm, -1.2, "−", 16, BLUE, weight="bold")
    for st, x0 in STRIP_X0.items():
        for col, off in COL_OFF.items():
            s.text(x0 + off, -1.2, col, 11, "#555")
            s.text(x0 + off, ROW_HI + 1.0, col, 11, "#555")
            for r in range(1, ROW_HI + 1):
                if not in_cut(r):
                    s.hole(x0 + off, r)
        for r in range(1, ROW_HI + 1):
            if not in_cut(r) and (r == 1 or r % 5 == 0 or r in (12, 43, 63)):
                s.text(x0 - 0.9, r, str(r), 10, "#666", "end")
    # the band that stands for rows 13 to 42
    ya, yb = ymap(CUT[0]) + 0.25, ymap(CUT[1]) - 0.25
    px0, pya = (-4.5 - s.x0) * s.u, (ya - s.y0) * s.u
    pyb = (yb - s.y0) * s.u
    s.add(f'<rect x="{px0:.1f}" y="{pya:.1f}" width="{65 * s.u:.1f}" height="{pyb - pya:.1f}" '
          f'fill="#e6e1d4" stroke="#b9b2a2" stroke-dasharray="6 4"/>')
    s.text((max(s.x0, -4.5) + min(s.x1, 60.5)) / 2, (CUT[0] + CUT[1]) / 2,
           "Rows 13 to 42: nothing goes here (not drawn)", 11, "#666", halo="#e6e1d4")
    lab_y = ROW_HI + 3.1

    def inside(x):
        return s.x0 + 2.0 <= x <= s.x1 - 2.0

    for st, x0 in STRIP_X0.items():
        if inside(x0 + 5.5):
            s.text(x0 + 5.5, lab_y, f"Strip {st}", 14, "#333", weight="bold")
    for name, (xp, xm) in RAILS.items():
        if inside((xp + xm) / 2):
            s.text((xp + xm) / 2, lab_y, f"Rail {name}", 13, "#333", weight="bold")


def draw_psu(s):
    """Adafruit 184 breadboard power supply across strip 1: output (Vo)
    header in rail A, input (Vi) header in rail B. Outline approximate."""
    xl, xr = rail_x("A", "+") - 1.2, rail_x("B", "-") + 1.2
    xm = (xl + xr) / 2
    s.rect(xl, -2.0, xr - xl, 9.6, "#1b2a6b", "#0d1640", 1.5, rx=0.3, opacity=0.95)
    s.rect(xr - 4.0, -4.4, 3.2, 4.2, "#111", rx=0.3)
    s.text(xr - 2.4, -2.3, "12 V", 11, "#fff", weight="bold")
    s.text(xm, 0.2, "Breadboard power supply", 13, "#fff", weight="bold")
    s.text(xm, 1.7, "Adafruit 184", 11, "#cfd6ff")
    s.rect(xm - 4.2, 2.8, 4.6, 1.6, "#e6e6e6", rx=0.2)
    s.text(xm - 1.9, 3.6, "output 3.3 V", 10.5, "#111", weight="bold")
    s.rect(xm + 1.4, 2.8, 3.4, 1.6, "#e6e6e6", rx=0.2)
    s.text(xm + 3.1, 3.6, "ON/OFF", 10.5, "#111", weight="bold")
    for rail, lab in (("A", "Vo"), ("B", "Vi")):
        for sign in "+-":
            s.dot(rail_x(rail, sign), 6.4, "#c8c8c8", 0.3)
        s.text((RAILS[rail][0] + RAILS[rail][1]) / 2, 5.1, lab, 12, "#fff", weight="bold")


def draw_nano_body(s):
    """Nano ESP32 turned so the USB connector is at the bottom edge."""
    xl, xr = hx(2, "d"), hx(2, "h")
    xm = (xl + xr) / 2
    y1, y2 = NANO_ROW1, NANO_ROW1 + 14
    s.line(xm, y2 + 1.6, xm, BOARD_BOTTOM + 1.6, "#9a9a9a", 7)
    s.rect(xl - 0.55, y1 - 1.8, xr - xl + 1.1, 17.6, "#0f5a8a", "#083a5a", 1.5, rx=0.4,
           opacity=0.96)
    s.rect(xm - 1.5, y2 + 0.4, 3.0, 2.0, "#bdbdbd", "#777", 1, rx=0.3)  # USB-C
    s.text(xm + 0.8, BOARD_BOTTOM + 1.2, "USB-C to laptop", 11, "#333", "start", halo="#fff")
    s.rect(xm - 2.0, y1 - 1.65, 4.0, 1.2, "#7fb88f", rx=0.2, opacity=0.9)
    s.text(xm, y1 - 1.05, "antenna", 9.5, "#123")
    s.rect(xm - 0.6, y1 + 10.6, 1.2, 1.0, "#e8e8e8", "#777", 1, rx=0.2)  # reset button
    for k in range(15):
        s.dot(xl, y1 + k, "#d4af37", 0.22)
        s.dot(xr, y1 + k, "#d4af37", 0.22)


def draw_nano_labels(s):
    xl, xr = hx(2, "d"), hx(2, "h")
    for k, (a, b) in enumerate(zip(NANO_LEFT, NANO_RIGHT)):
        r = NANO_ROW1 + k
        s.text(xl + 0.6, r, a, 10, "#fff", "start", halo="#0f5a8a")
        s.text(xr - 0.6, r, b, 10, "#fff", "end", halo="#0f5a8a")
    s.text((xl + xr) / 2, NANO_ROW1 + 6.0, "Nano ESP32", 13, "#fff", weight="bold",
           rot=-90, halo="#0f5a8a")


def draw_hx711(s):
    """XFW-HX711: header GND, DT, SCK, VCC in strip 1 column f, body over
    the left edge, screw terminals at the far left. Outline approximate."""
    x = hx(1, "f")
    y1 = HX_ROW1
    s.rect(x - 13.0, y1 - 2.6, 13.6, 8.4, "#1e7a4a", "#0e4a2a", 1.5, rx=0.3, opacity=0.95)
    s.rect(x - 13.6, y1 - 2.2, 3.0, 7.6, "#3fae5a", "#1f6e3a", 1, rx=0.2)
    for k, lab in enumerate(["E+", "E−", "A−", "A+"]):
        s.text(x - 12.1, y1 - 1.2 + 1.9 * k, lab, 11, "#fff", weight="bold")
    s.text(x - 5.4, y1 + 4.6, "XFW-HX711", 12, "#fff", weight="bold")
    for k, lab in enumerate(["GND", "DT", "SCK", "VCC"]):
        s.dot(x, y1 + k, "#d4af37", 0.22)
        s.text(x - 0.7, y1 + k, lab, 10.5, "#fff", "end")


def load_cell_wires(s, x_end):
    x = hx(1, "f") - 13.6
    for k, col in enumerate([RED, None, "#c8c8c8", C_SCK]):
        if col:
            s.line(x, HX_ROW1 - 1.2 + 1.9 * k, x_end, HX_ROW1 - 1.2 + 1.9 * k, col, 4)
    # The black (E-) wire goes into S1-47a, the excitation sense row, and
    # reaches the HX711's E- terminal through the 22 Ohm resistor (5a).
    s.line(x_end, SENSE_ROW, hx(1, "a"), SENSE_ROW, "#222", 4)
    s.dot(hx(1, "a"), SENSE_ROW, "#222")
    # Open-wire pull resistors, 10 MOhm each, in the screw terminals beside
    # the load cell wires: A+ to E+ and A- to E-.
    y = [HX_ROW1 - 1.2 + 1.9 * k for k in range(4)]  # E+, E-, A-, A+
    part(s, (x - 0.9, y[1]), (x - 0.9, y[2]), "R")
    part(s, (x - 2.3, y[0]), (x - 2.3, y[3]), "R")
    s.text(x - 1.6, y[3] + 1.0, "2 × 10 MΩ", 10, "#111", halo="#fff")


DRV_J1 = ["EN", "MS1", "MS2", "PDN", "PDN", "CLK", "STEP", "DIR"]
DRV_J2 = ["VM", "GND", "A2", "A1", "B1", "B2", "VIO", "GND"]


def draw_driver(s, dashed=True):
    """BTT TMC2209 V1.3: logic pins EN to DIR in strip 3 column d, power pins
    VM to GND in column g, potentiometer end up, EN and VM in row 46."""
    xl, xr = hx(3, "d"), hx(3, "g")
    y1 = DRV_ROW1
    s.rect(xl - 0.5, y1 - 0.5, xr - xl + 1.0, 8.0, "#202020", "#000", 1.5, rx=0.2,
           opacity=0.85 if dashed else 0.95, dash="6 4" if dashed else None)
    s.text((xl + xr) / 2, y1 + 3.5, "TMC2209", 12, "#9ec5ff", weight="bold", rot=-90)
    for k in range(8):
        s.dot(xl, y1 + k, "#d4af37", 0.2)
        s.dot(xr, y1 + k, "#d4af37", 0.2)
    if dashed:
        draw_driver_labels(s)


def draw_driver_labels(s):
    xl, xr = hx(3, "d"), hx(3, "g")
    for k, (a, b) in enumerate(zip(DRV_J1, DRV_J2)):
        s.text(xl + 0.45, DRV_ROW1 + k, a, 9, "#fff", "start", halo="#202020")
        s.text(xr - 0.45, DRV_ROW1 + k, b, 9, "#fff", "end", halo="#202020")


def zone(s, x, y, w, h, color, label, sub=None):
    s.rect(x, y, w, h, color, "none", 0, rx=0.4, opacity=0.16)
    s.rect(x, y, w, h, "none", color, 2, rx=0.4, dash="8 5")
    s.text(x + w / 2, y + h / 2 - (0.75 if sub else 0), label, 12, "#111", weight="bold",
           halo=BOARD)
    if sub:
        s.text(x + w / 2, y + h / 2 + 0.85, sub, 10.5, "#222", halo=BOARD)


C_12V = "#d0021b"
C_EN = "#8e44ad"
C_STEP = "#c2185b"
C_DIR = "#0097a7"
C_UART = "#00897b"
C_SENSE = "#6d4c41"
C_I2C_D = "#1565c0"
C_I2C_C = "#43a047"
C_RES = "#7a6a3a"


def part(s, a, b, kind):
    """A resistor (R), ceramic capacitor (C) or electrolytic capacitor (E)
    between holes a and b."""
    import math
    (x1, y1), (x2, y2) = a, b
    s.line(x1, y1, x2, y2, "#666", 2.2)
    (px1, py1), (px2, py2) = s.p(x1, y1), s.p(x2, y2)
    mx, my = (px1 + px2) / 2, (py1 + py2) / 2
    ang = math.degrees(math.atan2(py2 - py1, px2 - px1))
    if kind == "R":
        s.add(f'<rect x="{mx - 14:.1f}" y="{my - 6:.1f}" width="28" height="12" rx="5" '
              f'fill="#d9c08a" stroke="#7a6a3a" transform="rotate({ang:.0f} {mx:.1f} {my:.1f})"/>')
    elif kind == "C":
        s.add(f'<ellipse cx="{mx:.1f}" cy="{my:.1f}" rx="9" ry="7" fill="#e0a030" '
              f'stroke="#8a5a10"/>')
    else:
        s.add(f'<circle cx="{mx:.1f}" cy="{my:.1f}" r="13" fill="#24408e" stroke="#0d1d4a" '
              f'stroke-width="1.5"/>')
        s.add(f'<text x="{mx:.1f}" y="{my:.1f}" font-size="9" fill="#fff" text-anchor="middle" '
              f'dominant-baseline="central" font-family="{FONT}">100µF</text>')
    s.dot(x1, y1, "#666", 0.2)
    s.dot(x2, y2, "#666", 0.2)


TAPE_TOP = 10.6


def tape(s):
    """Tape over rail A + (module output, not used) and over rail B + (12 V)
    below the hole wire 6 uses."""
    for x, y0 in ((rail_x("A", "+"), 8.0), (rail_x("B", "+"), TAPE_TOP)):
        s.rect(x - 0.45, y0, 0.9, ROW_HI + 0.6 - y0, "#f7d774", "#b89a2a", 1, opacity=0.95)
        s.text(x, 44.6, "TAPE", 10.5, "#5a4a00", weight="bold", rot=-90)


# Rail hole rows used below (rail_rows(): 1 + 6.3 g + k)
def rr(g, k):
    return 1 + g * 6.3 + k


SENSE_ROW = 47
C_EXC = "#795548"


def stage1_wires(s):
    term_x = hx(1, "f") - 13.6
    part(s, (term_x, HX_ROW1 + 0.7), (hx(1, "b"), SENSE_ROW), "R")             # 5a
    s.wire([(hx(1, "e"), SENSE_ROW), (hx(2, "j"), 58)], C_EXC)                # 5b
    s.wire([(hx(2, "a"), 51), (rail_x("B", "-"), rr(8, 0))], C_GND)            # 1
    s.wire([(hx(2, "i"), 61), (hx(1, "j"), HX_ROW1 + 3)], C_3V3)               # 2
    s.wire([(hx(1, "j"), HX_ROW1), (rail_x("B", "-"), rr(8, 4))], C_GND)       # 3
    s.wire([(hx(1, "j"), HX_ROW1 + 1), (hx(2, "a"), 56)], C_DT)                # 4
    s.wire([(hx(1, "j"), HX_ROW1 + 2), (hx(2, "a"), 57)], C_SCK)               # 5


def stage1_tags(s):
    s.tag(19.4, 50.3, "1", C_GND)
    s.tag(27.5, 60.2, "2", C_3V3)
    s.tag(17.0, 54.6, "3", C_GND)
    s.tag(17.0, 55.8, "4", C_DT)
    s.tag(17.0, 57.8, "5", C_SCK)
    s.tag(3.6, 50.0, "5a", "#7a6a3a")
    s.tag(14.0, 49.4, "5b", C_EXC)


def stage2_wires(s):
    a3, c3 = hx(3, "a"), hx(3, "c")
    # 12 V and ground across the top
    s.wire([(rail_x("B", "+"), rr(1, 2)), (rail_x("D", "+"), rr(1, 2))], C_12V)         # 6
    s.wire([(rail_x("B", "-"), rr(1, 3)), (rail_x("C", "-"), rr(1, 3))], C_GND)         # 7
    s.wire([(rail_x("C", "-"), rr(1, 4)), (rail_x("D", "-"), rr(1, 4))], C_GND)         # 8
    s.wire([(hx(2, "j"), 61), (rail_x("C", "+"), rr(9, 4))], C_3V3)                     # 9
    # driver power
    s.wire([(hx(3, "j"), 46), (rail_x("D", "+"), rr(7, 1))], C_12V)                     # 10
    s.wire([(hx(3, "j"), 47), (rail_x("D", "-"), rr(7, 2))], C_GND)                     # 11
    s.wire([(hx(3, "j"), 53), (rail_x("D", "-"), rr(8, 2))], C_GND)                     # 12
    part(s, (hx(3, "i"), 46), (hx(3, "i"), 47), "E")                                    # 13
    # driver logic supply
    s.wire([(rail_x("C", "+"), rr(7, 0)), (a3, 45)], C_3V3)                             # 14
    s.wire([(hx(3, "e"), 45), (hx(3, "f"), 45)], C_3V3)                                 # 15
    s.wire([(hx(3, "h"), 45), (hx(3, "h"), 52)], C_3V3)                                 # 16
    part(s, (a3, 46), (rail_x("C", "+"), rr(7, 1)), "R")                                # 17
    s.wire([(a3, 47), (rail_x("C", "+"), rr(7, 2))], C_3V3)                             # 18
    s.wire([(a3, 48), (rail_x("C", "+"), rr(7, 3))], C_3V3)                             # 19
    s.wire([(a3, 51), (rail_x("C", "-"), rr(8, 0))], C_GND)                             # 20
    # signals across the Nano
    s.wire([(hx(2, "c"), 49), (a3, 49)], C_UART)                                        # 21
    part(s, (hx(2, "b"), 48), (hx(2, "b"), 49), "R")                                    # 22
    s.wire([(hx(2, "c"), 52), (a3, 52)], C_STEP)                                        # 23
    s.wire([(hx(2, "c"), 53), (a3, 53)], C_DIR)                                         # 24
    s.wire([(hx(2, "b"), 54), (hx(2, "b"), 58)], C_EN, 4)                               # 25
    s.wire([(hx(2, "c"), 58), (a3, 58)], C_EN)                                          # 26
    s.wire([(c3, 58), (c3, 46)], C_EN, 4)                                               # 27
    # motor-supply sense
    s.wire([(hx(2, "j"), 59), (a3, 59)], C_SENSE)                                       # 28
    part(s, (hx(2, "i"), 59), (rail_x("C", "-"), rr(9, 4)), "C")                        # 29
    part(s, (hx(3, "b"), 59), (rail_x("C", "-"), rr(9, 3)), "R")                        # 30
    part(s, (hx(3, "e"), 59), (hx(3, "f"), 59), "R")                                    # 31
    s.wire([(rail_x("D", "+"), rr(9, 2)), (hx(3, "j"), 59)], C_12V)                     # 32
    # motor
    for k, col in enumerate(["#222", C_SCK, RED, BLUE]):                                # 33
        s.line(hx(3, "j"), 48 + k, 63, 48 + k, col, 4)
        s.dot(hx(3, "j"), 48 + k, col)


def stage2_tags(s):
    s.tag(27.0, rr(1, 2) - 0.6, "6", C_12V)
    s.tag(29.0, rr(1, 3) + 0.05, "7", C_GND)
    s.tag(47.0, rr(1, 4) + 0.05, "8", C_GND)
    s.tag(34.8, 62.2, "9", C_3V3)
    s.tag(53.0, 45.0, "10", C_12V)
    s.tag(57.6, 47.2, "11", C_GND)
    s.tag(57.6, 53.6, "12", C_GND)
    s.tag(50.9, 44.6, "13", "#24408e")
    s.tag(37.2, 44.0, "14", C_3V3)
    s.tag(46.0, 44.0, "15", C_3V3)
    s.tag(49.5, 53.2, "16", C_3V3)
    s.tag(34.4, 46.0, "17", C_RES)
    s.tag(39.2, 47.0, "18", C_3V3)
    s.tag(39.2, 48.0, "19", C_3V3)
    s.tag(39.6, 51.1, "20", C_GND)
    s.tag(34.8, 49.0, "21", C_UART)
    s.tag(21.0, 48.5, "22", C_RES)
    s.tag(34.8, 52.0, "23", C_STEP)
    s.tag(34.8, 53.0, "24", C_DIR)
    s.tag(21.3, 55.0, "25", C_EN)
    s.tag(34.8, 58.0, "26", C_EN)
    s.tag(42.5, 56.5, "27", C_EN)
    s.tag(37.0, 59.0, "28", C_SENSE)
    s.tag(34.3, 60.3, "29", "#8a5a10")
    s.tag(41.6, 60.6, "30", C_RES)
    s.tag(46.0, 60.2, "31", C_RES)
    s.tag(52.8, 60.8, "32", C_12V)
    s.tag(60.0, 49.5, "33", "#555")


AS_X = 63.5  # where the AS5600 cable leaves the drawing


def stage3_wires(s):
    a3, e3 = hx(3, "a"), hx(3, "e")
    s.wire([(AS_X, 54), (e3, 54)], C_I2C_C)                                             # 34 SCL
    s.wire([(AS_X, 55), (e3, 55)], C_I2C_D)                                             # 35 SDA
    s.wire([(AS_X, 56), (e3, 56)], C_3V3)                                               # 36 VCC
    s.wire([(AS_X, rr(9, 0)), (rail_x("D", "-"), rr(9, 0))], C_GND)                     # 37 GND
    s.wire([(AS_X, rr(9, 1)), (rail_x("D", "-"), rr(9, 1))], C_GND)                     # 38 DIR
    s.wire([(a3, 54), (hx(2, "j"), 54)], C_I2C_C)                                       # 39
    s.wire([(a3, 55), (hx(2, "j"), 55)], C_I2C_D)                                       # 40
    s.wire([(a3, 56), (rail_x("C", "+"), rr(8, 4))], C_3V3)                             # 41
    part(s, (hx(3, "b"), 54), (hx(3, "b"), 56), "R")                                    # 42
    part(s, (hx(3, "d"), 55), (hx(3, "d"), 56), "R")                                    # 43


def stage3_tags(s):
    s.tag(60.0, 53.2, "34", C_I2C_C)
    s.tag(61.6, 54.4, "35", C_I2C_D)
    s.tag(60.0, 56.0, "36", C_3V3)
    s.tag(60.0, rr(9, 0), "37", C_GND)
    s.tag(62.2, rr(9, 1), "38", C_GND)
    s.tag(38.0, 54.0, "39", C_I2C_C)
    s.tag(34.9, 55.0, "40", C_I2C_D)
    s.tag(38.0, 56.9, "41", C_3V3)
    s.tag(41.5, 53.0, "42", C_RES)
    s.tag(43.6, 57.2, "43", C_RES)


def faded(s, fn):
    s.add('<g opacity="0.28">')
    fn(s)
    s.add('</g>')


def frame(s, title, sub, hx_faded=False):
    xc = (s.x0 + s.x1) / 2
    s.text(xc, -8.8, title, 21, "#111", weight="bold")
    s.text(xc, -6.9, sub, 13, "#444")
    draw_board(s)
    draw_psu(s)
    tape(s)
    if hx_faded:
        faded(s, draw_hx711)
    else:
        draw_hx711(s)
    draw_nano_body(s)


def footer(s, y, lines, size=12.5):
    for k, line in enumerate(lines):
        s.add(f'<text x="{0.5 * s.u:.1f}" y="{(ymap(y) - s.y0) * s.u + k * 20:.1f}" '
              f'font-size="{size}" fill="#222" font-family="{FONT}" '
              f'dominant-baseline="central">{line}</text>')


def layout():
    s = Svg(-7.5, -10.5, 64, 75.0, 15, "Breadboard layout plan")
    s.text(28.25, -8.8, "Layout plan for the whole build", 21, "#111", weight="bold")
    s.text(28.25, -6.9, "Nano at the bottom with USB down; load cell on the left edge, motor "
           "on the right edge.", 13, "#444")
    draw_board(s)
    draw_psu(s)
    tape(s)
    draw_nano_body(s)
    draw_nano_labels(s)
    draw_hx711(s)
    draw_driver(s)
    zone(s, 39.8, 53.6, 6.0, 3.0, C_SCK, "Stage 3", "AS5600")
    zone(s, 39.8, 58.0, 13.0, 2.0, C_SENSE, "Stage 2: motor-supply sense")
    zone(s, 21.0, 7.6, 36.0, 4.4, RED, "Stage 2: 12 V and ground jumpers",
         "Stop button goes in the 12 V one later")
    load_cell_wires(s, -7.5)
    s.text(-7.2, HX_ROW1 - 3.4, "load cell", 12, "#111", "start", "bold", halo="#fff")
    s.wire([(hx(3, "j"), 49.5), (63.5, 49.5)], "#555", 6)
    s.text(63.2, 48.2, "motor cable", 12, "#111", "end", "bold", halo="#fff")
    s.wire([(hx(3, "e"), 55.5), (63.5, 55.5)], "#8a8a8a", 4)
    s.text(63.2, 54.3, "AS5600 cable", 11, "#111", "start" if False else "end", "bold",
           halo="#fff")
    footer(s, 69.4, [
        "Rail A: module's regulated output, not used (tape over +)  ·  Rail B: 12 V from the module "
        "(tape over + below row 10); − is ground",
        "Rail C: Nano 3.3 V (+) and ground (−)  ·  Rail D: 12 V for the driver (+) and ground (−), "
        "fed from rail B by jumpers across the top",
        "Solid outlines: stage 1. Dashed: later stages. Module outlines are approximate; strip, row "
        "and column of every pin are exact."], 11.5)
    s.write("layout.svg")


def stage1():
    s = Svg(-7.5, -10.5, 37.0, 72.5, 19, "Stage 1 wiring")
    frame(s, "Stage 1: power supply module, Nano ESP32, HX711",
          "Numbers match the wire list. Wire colours are suggestions.")
    load_cell_wires(s, -7.5)
    s.text(-7.2, HX_ROW1 - 3.4, "load cell", 12, "#111", "start", "bold", halo="#fff")
    stage1_wires(s)
    draw_nano_labels(s)
    stage1_tags(s)
    footer(s, 69.0, [
        "1, 3: ground  ·  2: 3.3 V to the HX711, over the Nano  ·  4: DT to D6  ·  5: SCK to D7",
        "5a: 22 Ω from E− to the load cell's black wire  ·  5b: excitation sense to A1  ·  "
        "2 × 10 MΩ: open-wire pull resistors",
        "Rail holes are drawn approximately: any hole on the named line works."], 13)
    s.write("stage1.svg")


def stage2():
    s = Svg(14.0, -10.5, 64.5, 72.5, 22, "Stage 2 wiring")
    frame(s, "Stage 2: motor driver, 12 V, motor-supply sense",
          "Stage 1 shown faded. Numbers continue the wire list.")
    draw_driver(s, dashed=False)
    faded(s, stage1_wires)
    stage2_wires(s)
    draw_nano_labels(s)
    draw_driver_labels(s)
    stage2_tags(s)
    s.text(64.2, 47.0, "to motor", 13, "#111", "end", "bold", halo="#fff")
    footer(s, 68.6, [
        "6: 12 V to rail D  ·  7, 8: ground  ·  9: 3.3 V to rail C  ·  10–12: driver power  ·  "
        "13: 100 µF",
        "14–16: 3.3 V to VIO  ·  17: 1 kΩ EN pull-up  ·  18, 19: MS1, MS2  ·  20: CLK to ground",
        "21: UART  ·  22: 1 kΩ, D1 to D0  ·  23: STEP  ·  24: DIR  ·  25–27: EN (D4, D8)",
        "28: sense wire to A0  ·  29: 100 nF  ·  30: 10 kΩ  ·  31: 100 kΩ  ·  32: 12 V tap  ·  "
        "33: motor"], 13.5)
    s.write("stage2.svg")


def stage3():
    s = Svg(20.0, -10.5, 64.5, 72.0, 24, "Stage 3 wiring")
    frame(s, "Stage 3: AS5600 dial angle sensor",
          "Stages 1 and 2 shown faded. Numbers continue the wire list.", hx_faded=True)
    draw_driver(s, dashed=False)
    faded(s, stage1_wires)
    faded(s, stage2_wires)
    stage3_wires(s)
    draw_nano_labels(s)
    draw_driver_labels(s)
    stage3_tags(s)
    s.text(64.2, 62.2, "cable to the AS5600 on the motor's rear shaft", 12, "#111", "end",
           "bold", halo="#fff")
    footer(s, 68.4, [
        "34–36: AS5600 SCL, SDA, VCC  ·  37, 38: AS5600 GND and DIR to ground  ·  39: SCL to A5",
        "40: SDA to A4  ·  41: 3.3 V  ·  42, 43: pull-ups, 2.2 kΩ if the AS5600 board has none",
        "Rail holes are approximate."], 14)
    s.write("stage3.svg")


if __name__ == "__main__":
    layout()
    stage1()
    stage2()
    stage3()
