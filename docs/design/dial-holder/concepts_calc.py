"""First-order screening calculations for dial holder concepts (design step 3).

Run from the repository root: python3 docs/design/dial-holder/concepts_calc.py
Inputs are sourced in concepts.md; A = assumption, named where used.
"""
import math

T_R1 = 5 * 4.4482216 * 0.0254          # N.m, FF-L-2937 3.12.1, 5 lbf.in (requirements calc 1)
T_RUN = 0.17                           # N.m, FF-L-2937 3.12.3 upper value (requirements R2)
T_HAND = 10.0                          # N.m, requirements R22
F_PULL = 27.0                          # N, requirements R8
D_SHAFT = 5e-3                         # m, motor drawing
R_KNOB = 25.4e-3                       # m, mean knob radius, Fusion vault model (R17, TBR)
SHAFT_FREE = 22e-3                     # m of shaft beyond the boss (R16)


def header(t):
    print("\n" + t + "\n" + "-" * len(t))


FIL = {  # name: (HDT degC, bending strength MPa, bending modulus MPa); Bambu Lab filament guide
    "PLA": (57, 76, 2750), "PETG": (69, 65, 1670), "ABS": (87, 62, 1880),
    "ASA": (100, 65, 1920), "PC": (117, 108, 2310), "PLA-CF": (55, 89, 3950),
    "PETG-CF": (74, 70, 2910), "PET-CF": (205, 131, 5320),
    "PAHT-CF": (194, 125, 4230), "PA6-CF": (184, 151, 5460),
}

header("1. Printed clamp on the round 5 mm shaft: contact pressure needed for R1")
for mu in (0.20, 0.27):   # 0.27: PETG on steel, static, dry (Stoimenov 2024); 0.20: A, oily shaft
    for L in (10e-3, 15e-3, 20e-3):
        p = 2 * T_R1 / (mu * math.pi * D_SHAFT**2 * L)
        print(f"  mu {mu:.2f}, grip length {L*1e3:2.0f} mm: {p/1e6:4.1f} MPa contact pressure, "
              f"total radial force {p*math.pi*D_SHAFT*L:4.0f} N")
p_need = 2 * T_R1 / (0.20 * math.pi * D_SHAFT**2 * 15e-3)
print("  Against XY bending strength (pressure / strength, lower is better), 15 mm grip, mu 0.20:")
print("   " + ", ".join(f"{n} {p_need/1e6/s:.2f}" for n, (_, s, _) in FIL.items()))
NU = 0.38   # A: Poisson's ratio of printed PETG (no Bambu value)
for n in ("PETG", "ASA", "PET-CF"):
    E = FIL[n][2] * 1e6
    D_out = 15e-3
    for p in (2 * T_R1 / (0.27 * math.pi * D_SHAFT**2 * 15e-3), p_need):
        delta = p * D_SHAFT / E * ((D_out**2 + D_SHAFT**2) / (D_out**2 - D_SHAFT**2) + NU)
        print(f"  Press fit, {n}, 15 mm hub, {p/1e6:.1f} MPa: at least {delta*1e3:.3f} mm "
              "interference on the diameter (Lame, rigid shaft)")
print("  That is a minimum: a hole printed undersize grips harder, up to yield. Crush ribs or a")
print("  polygon hole are the usual printed press fit (cad/README.md, Make press-fit tips).")
print(f"  Pulling such a fit off takes about 2T/d = {2*T_R1/D_SHAFT:.0f} N if friction is the same")
print("  along and around the shaft: a press, not a hand. The shaft end does not come off at")
print("  lever changes (brief S4 is the dial end), so a pressed-on shaft end is allowed.")


header("2. Dial joint: smooth friction fit against R8, and ribs in the grooves")
T_smooth = F_PULL * R_KNOB
print(f"  Smooth fit: torque before slip ~ pull-off force x radius = {T_smooth:.3f} N.m at 27 N")
print(f"  That is an upper bound. R1 at the dial needs a pull-off force of at least "
      f"{T_R1/R_KNOB:.1f} N and R8 allows at most 27 N,")
print("  still true after weeks on the dial (R14): margin at most 1.21 before any relaxation.")
n_eng, rib_l, rib_h = 12, 15e-3, 0.5e-3   # A: 12 ribs engaged, 15 mm long, 0.5 mm bearing depth
for T, name in ((T_R1, "R1"), (T_HAND, "R22")):
    s = T / R_KNOB / (n_eng * rib_l * rib_h)
    print(f"  Ribs in grooves, {name} {T:.3f} N.m: bearing stress {s/1e6:5.2f} MPa "
          f"(PETG strength 65 MPa: ratio {s/65e6:.2f})")

header("3. Printed torsion spring: how much its stiffness may change during a run (R5)")
DRIFT = 0.029   # deg each direction, requirements R5
for k in (40, 50, 63):
    tw = math.degrees(T_RUN / k)
    print(f"  k {k} N.m/rad: running twist {tw:.3f} deg; R5 allows stiffness change of "
          f"{DRIFT/tw*100:.0f} %")

header("4. Printed collet and printed nut: can a hand make the clamp force?")
HALF_ANGLE = math.radians(8)      # A: collet taper half-angle, a common choice to be set in step 4
D_NUT = 16e-3                     # A: printed M16 nut thread
for K_NUT in (0.2, 0.3):           # 0.2: Engineering Toolbox, dry steel; 0.3: A, printed threads
  for mu in (0.20, 0.27):
    N = 2 * T_R1 / (mu * D_SHAFT)                  # total radial force for R1
    F_ax = N * math.tan(HALF_ANGLE + math.atan(mu))  # wedge: axial push to make it
    T_nut = K_NUT * F_ax * D_NUT
    print(f"  K {K_NUT}, mu {mu:.2f}: radial {N:4.0f} N -> axial {F_ax:3.0f} N -> nut torque {T_nut:.2f} N.m")
print("  Hand twisting torque on a 51 mm handle: men 6.9, women 2.8 N.m (Seo 2008); a smaller")
print("  knob gives less, so step 4 sizes the nut's grip diameter. Printed-collet preload relaxes")
print("  like any printed grip; evidence mixed (requirements R14).")

header("5. Stiff printed body (concept D): what section gives 50 N.m/rad")
E_PETG = FIL["PETG"][2] * 1e6
G = E_PETG / (2 * (1 + NU))
L_T = 25e-3     # A: free length between hub and cup
J = 50 * L_T / G
print(f"  G = {G/1e6:.0f} MPa; J needed = {J*1e12:.0f} mm^4 over {L_T*1e3:.0f} mm "
      f"-> solid rod {(32*J/math.pi)**0.25*1e3:.1f} mm across")

header("6. Holder's share of the lost-motion budget (R2: 0.5 deg)")
for k in (40, 50, 60):
    print(f"  k {k} N.m/rad: twist change at a reversal 2 T_run / k = "
          f"{math.degrees(2*T_RUN/k):.2f} deg, plus any play (none with a clamp or press fit)")
