"""Draw the breadboard layout plan and the build stages as SVG.

Run from the repository root: python docs/breadboard/draw_breadboard.py
It writes layout.svg and stage1.svg next to this file; then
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
# the USB end. With the USB connector at the top and the parts facing up,
# JP1 is on the left and JP2 on the right (photo of 8 Dec 2026, turned 180°).
NANO_LEFT = ["D13", "3V3", "B0", "A0", "A1", "A2", "A3", "A4", "A5", "A6", "A7",
             "VBUS", "B1", "GND", "VIN"]
NANO_RIGHT = ["D12", "D11", "D10", "D9", "D8", "D7", "D6", "D5", "D4", "D3", "D2",
              "GND", "RST", "D0/RX", "D1/TX"]
NANO_ROW1 = 8
HX_ROW1 = 14  # HX711 header: GND, DT, SCK, VCC in rows 14 to 17
DRV_ROW1 = 12  # TMC2209: EN and VM in row 12


def hx(strip, col):
    return STRIP_X0[strip] + COL_OFF[col]


def rail_x(rail, sign):
    return RAILS[rail][0 if sign == "+" else 1]


def rail_rows():
    """Rail holes: 50 per line (j-tron listing: 10 bus lines of 50 points),
    drawn as 10 groups of 5 spread over rows 1 to 63; positions approximate."""
    return [1 + g * 6.3 + k for g in range(10) for k in range(5)]


class Svg:
    def __init__(self, x0, y0, x1, y1, unit, title):
        self.x0, self.y0, self.x1, self.y1, self.u = x0, y0, x1, y1, unit
        self.items = []
        self.title = title

    def p(self, x, y):
        return (x - self.x0) * self.u, (y - self.y0) * self.u

    def add(self, s):
        self.items.append(s)

    def rect(self, x, y, w, h, fill, stroke="none", sw=1, rx=0, opacity=1, dash=None):
        px, py = self.p(x, y)
        d = f' stroke-dasharray="{dash}"' if dash else ""
        self.add(f'<rect x="{px:.1f}" y="{py:.1f}" width="{w * self.u:.1f}" '
                 f'height="{h * self.u:.1f}" rx="{rx * self.u:.1f}" fill="{fill}" '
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


def draw_board(s, row_hi):
    """Rows 1 to row_hi of the board: top rails, four vertical rails, three strips."""
    top, bot = -0.2, row_hi + 0.9
    s.rect(-4.5, -4.6, 65, bot + 4.6 + 0.4, BOARD, "#c9c3b5", 1, rx=0.4)
    s.line(-3, -3.7, 59, -3.7, RED, 1.5, opacity=0.5)
    s.line(-3, -2.5, 59, -2.5, BLUE, 1.5, opacity=0.5)
    s.text(-3.5, -3.1, "top rails: not used", 10, "#888", "start", halo=BOARD)
    for name, (xp, xm) in RAILS.items():
        s.line(xp - 0.6, top, xp - 0.6, bot, RED, 2)
        s.line(xm + 0.6, top, xm + 0.6, bot, BLUE, 2)
        for r in rail_rows():
            if r <= row_hi + 0.5:
                s.hole(xp, r)
                s.hole(xm, r)
        s.text(xp, -1.2, "+", 14, RED, weight="bold")
        s.text(xm, -1.2, "−", 16, BLUE, weight="bold")
    for st, x0 in STRIP_X0.items():
        for col, off in COL_OFF.items():
            s.text(x0 + off, -1.2, col, 11, "#555")
            s.text(x0 + off, row_hi + 1.0, col, 11, "#555")
            for r in range(1, row_hi + 1):
                s.hole(x0 + off, r)
        for r in range(1, row_hi + 1):
            if r == 1 or r % 5 == 0:
                s.text(x0 - 0.9, r, str(r), 10, "#666", "end")
    lab_y = row_hi + 2.6
    for st, x0 in STRIP_X0.items():
        s.text(x0 + 5.5, lab_y, f"Strip {st}", 14, "#333", weight="bold")
    for name, (xp, xm) in RAILS.items():
        s.text((xp + xm) / 2, lab_y, f"Rail {name}", 13, "#333", weight="bold")
    s.text(28, row_hi + 4.2, f"Rows {row_hi + 1} to 63 not shown: nothing goes there.",
           11, "#666")


def draw_psu(s):
    """Adafruit 184 breadboard power supply across strip 3: output (Vo)
    header in rail C, input (Vi) header in rail D. Outline approximate."""
    xl, xr = rail_x("C", "+") - 1.2, rail_x("D", "-") + 1.2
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
    for rail, lab in (("C", "Vo"), ("D", "Vi")):
        for sign in "+-":
            s.dot(rail_x(rail, sign), 6.4, "#c8c8c8", 0.3)
        s.text((RAILS[rail][0] + RAILS[rail][1]) / 2, 5.1, lab, 12, "#fff", weight="bold")


def draw_nano_body(s):
    xl, xr = hx(2, "d"), hx(2, "h")
    xm = (xl + xr) / 2
    y1 = NANO_ROW1
    s.line(xm, y1 - 3.4, xm, -4.4, "#9a9a9a", 7)
    s.rect(xm - 1.5, y1 - 3.4, 3.0, 2.0, "#bdbdbd", "#777", 1, rx=0.3)  # USB-C
    s.text(xm + 1.9, y1 - 5.3, "USB-C to laptop", 11, "#333", "start", halo=BOARD)
    s.rect(xl - 0.55, y1 - 1.8, xr - xl + 1.1, 17.6, "#0f5a8a", "#083a5a", 1.5, rx=0.4,
           opacity=0.96)
    s.rect(xm - 2.0, y1 + 11.8, 4.0, 3.4, "#dfe6ea", rx=0.2, opacity=0.9)
    s.text(xm, y1 + 13.5, "antenna", 9.5, "#555")
    for k in range(15):
        s.dot(xl, y1 + k, "#d4af37", 0.22)
        s.dot(xr, y1 + k, "#d4af37", 0.22)


def draw_nano_labels(s):
    xl, xr = hx(2, "d"), hx(2, "h")
    for k, (a, b) in enumerate(zip(NANO_LEFT, NANO_RIGHT)):
        r = NANO_ROW1 + k
        s.text(xl + 0.6, r, a, 10, "#fff", "start", halo="#0f5a8a")
        s.text(xr - 0.6, r, b, 10, "#fff", "end", halo="#0f5a8a")
    s.text((xl + xr) / 2, NANO_ROW1 + 8.5, "Nano ESP32", 13, "#fff", weight="bold",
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
    for k, col in enumerate([RED, "#222", "#c8c8c8", C_SCK]):
        s.line(x, HX_ROW1 - 1.2 + 1.9 * k, x_end, HX_ROW1 - 1.2 + 1.9 * k, col, 4)


def draw_driver(s):
    """BTT TMC2209 V1.3: logic pins EN to DIR in strip 3 column d, power pins
    VM to GND in column g, EN and VM in row 12 (silkscreen, photo of 8 Dec)."""
    xl, xr = hx(3, "d"), hx(3, "g")
    y1 = DRV_ROW1
    s.rect(xl - 0.5, y1 - 0.5, xr - xl + 1.0, 8.0, "#202020", "#000", 1.5, rx=0.2,
           opacity=0.85, dash="6 4")
    s.text((xl + xr) / 2, y1 + 3.5, "TMC2209", 12, "#9ec5ff", weight="bold", rot=-90)
    for k, (a, b) in enumerate(zip(["EN", "MS1", "MS2", "PDN", "PDN", "CLK", "STEP", "DIR"],
                                   ["VM", "GND", "A2", "A1", "B1", "B2", "VIO", "GND"])):
        s.dot(xl, y1 + k, "#d4af37", 0.2)
        s.dot(xr, y1 + k, "#d4af37", 0.2)
        s.text(xl - 0.5, y1 + k, a, 9.5, "#111", "end", halo=BOARD)
        s.text(xr + 0.5, y1 + k, b, 9.5, "#111", "start", halo=BOARD)


def zone(s, x, y, w, h, color, label, sub=None):
    s.rect(x, y, w, h, color, "none", 0, rx=0.4, opacity=0.16)
    s.rect(x, y, w, h, "none", color, 2, rx=0.4, dash="8 5")
    s.text(x + w / 2, y + h / 2 - (0.75 if sub else 0), label, 12, "#111", weight="bold",
           halo=BOARD)
    if sub:
        s.text(x + w / 2, y + h / 2 + 0.85, sub, 10.5, "#222", halo=BOARD)


def layout():
    rows = 38
    s = Svg(-7, -10.5, 62, rows + 8.5, 15, "Breadboard layout plan")
    s.text(27.5, -8.8, "Layout plan for the whole build", 21, "#111", weight="bold")
    s.text(27.5, -6.9, "Load cell on the left edge, motor on the right edge, Nano between.",
           13, "#444")
    draw_board(s, rows)
    draw_psu(s)
    draw_nano_body(s)
    draw_nano_labels(s)
    draw_hx711(s)
    draw_driver(s)
    zone(s, 39.8, 8.4, 13.4, 2.8, C_3V3, "driver 3.3 V row")
    zone(s, 39.8, 20.6, 13.4, 3.4, "#8e44ad", "motor-supply sense", "100 kΩ, wire to A0")
    zone(s, 4.0, 26.5, 12.0, 8.0, C_SCK, "Stage 3: AS5600", "cable, 2.2 kΩ pull-ups")
    zone(s, 22.0, 28.0, 12.0, 7.0, "#7f8c8d", "Optional: FRAM", "10 mm below antenna")
    zone(s, 39.8, 26.5, 13.4, 8.0, RED, "Later: Stop button", "contacts in VM and EN")
    load_cell_wires(s, -7)
    s.text(-6.8, HX_ROW1 - 3.4, "load cell", 12, "#111", "start", "bold", halo="#fff")
    s.wire([(hx(3, "j"), 15.5), (62, 15.5)], "#555", 6)
    s.text(61.5, 17.0, "motor cable", 12, "#111", "end", "bold", halo="#fff")
    s.wire([(hx(1, "a"), 30.5), (-7, 30.5)], "#8a8a8a", 4)
    s.text(-6.8, 29.0, "AS5600 cable", 11, "#111", "start", "bold", halo="#fff")
    y = rows + 5.8
    s.text(-6.5, y, "Rail B: Nano 3.3 V (+) and ground (−)  ·  Rail C: tape over + "
           "(module's 3.3 V output, not used); − is ground  ·  Rail D: 12 V (+) and ground (−)",
           11.5, "#222", "start")
    s.text(-6.5, y + 1.6, "Solid outlines: stage 1. Dashed: later stages. Module outlines are "
           "approximate; strip, row and column of every pin are exact.", 11.5, "#222", "start")
    s.write("layout.svg")


def stage1():
    rows = 26
    s = Svg(-7.5, -10.5, 62, rows + 9.0, 17, "Stage 1 wiring")
    s.text(27, -8.8, "Stage 1: power supply module, Nano ESP32, HX711", 21, "#111",
           weight="bold")
    s.text(27, -6.9, "Numbers match the wire list. Wire colours are suggestions.", 13, "#444")
    draw_board(s, rows)
    draw_psu(s)
    draw_hx711(s)
    draw_nano_body(s)
    # Tape over rail C +, the module's unused 3.3 V output.
    s.rect(rail_x("C", "+") - 0.45, 8.2, 0.9, 18.6, "#f7d774", "#b89a2a", 1, opacity=0.95)
    s.text(rail_x("C", "+"), 17.5, "TAPE: not used", 10.5, "#5a4a00", weight="bold", rot=-90)

    # 1: Nano 3V3 to rail B +; 2: Nano GND to rail B -
    s.wire([(hx(2, "a"), 9), (rail_x("B", "+"), 7.3)], C_3V3)
    s.wire([(hx(2, "a"), 21), (rail_x("B", "-"), 20.9)], C_GND)
    # 3: HX711 VCC to rail B +; 4: HX711 GND to rail B -
    s.wire([(hx(1, "j"), HX_ROW1 + 3), (rail_x("B", "+"), 17.6)], C_3V3)
    s.wire([(hx(1, "j"), HX_ROW1), (rail_x("B", "-"), 11.3)], C_GND)
    # 5: DT to D6 (row 14), 6: SCK to D7 (row 13), both over the Nano
    s.wire([(hx(1, "h"), HX_ROW1 + 1), (hx(2, "j"), 14)], C_DT)
    s.wire([(hx(1, "h"), HX_ROW1 + 2), (hx(2, "j"), 13)], C_SCK)
    # 7: 10 kOhm A0 to rail B -; 8: 100 nF A0 to rail B -
    for (x1, y1), (x2, y2), kind in (((hx(2, "a"), 11), (rail_x("B", "-"), 10.3), "R"),
                                     ((hx(2, "b"), 11), (rail_x("B", "-"), 13.6), "C")):
        s.line(x1, y1, x2, y2, "#666", 2.2)
        mx, my = s.p((x1 + x2) / 2, (y1 + y2) / 2)
        if kind == "R":
            s.add(f'<rect x="{mx - 14:.1f}" y="{my - 6:.1f}" width="28" height="12" rx="5" '
                  f'fill="#d9c08a" stroke="#7a6a3a" transform="rotate(16 {mx:.1f} {my:.1f})"/>')
        else:
            s.add(f'<ellipse cx="{mx:.1f}" cy="{my:.1f}" rx="9" ry="7" fill="#e0a030" '
                  f'stroke="#8a5a10"/>')
        s.dot(x1, y1, "#666", 0.2)
        s.dot(x2, y2, "#666", 0.2)
    load_cell_wires(s, -7.5)
    s.text(-7.2, HX_ROW1 - 3.4, "load cell", 12, "#111", "start", "bold", halo="#fff")
    draw_nano_labels(s)
    # number tags, drawn last
    s.tag(20.6, 8.28, "1", C_3V3)
    s.tag(21.3, 20.95, "2", C_GND)
    s.tag(16.8, 17.32, "3", C_3V3)
    s.tag(16.8, 13.0, "4", C_GND)
    s.tag(16.3, 14.86, "5", C_DT)
    s.tag(19.3, 15.16, "6", C_SCK)
    s.tag(21.6, 9.6, "7", "#7a6a3a")
    s.tag(23.0, 12.9, "8", "#8a5a10")
    y = rows + 6.0
    s.text(-7.0, y, "1 and 3: 3.3 V  ·  2 and 4: ground  ·  5: DT to D6  ·  6: SCK to D7  ·  "
           "7: 10 kΩ, A0 to ground  ·  8: 100 nF, A0 to ground", 12.5, "#222", "start")
    s.text(-7.0, y + 1.7, "Rail holes are drawn approximately: any hole on the named line works.",
           12.5, "#222", "start")
    s.write("stage1.svg")


if __name__ == "__main__":
    layout()
    stage1()
