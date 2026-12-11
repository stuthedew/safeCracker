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


# Bambu Lab filament guide: HDT at 0.45 MPa, bending strength and modulus (XY)
FIL = {  # name: (HDT degC, bending strength MPa, bending modulus MPa)
    "PLA": (57, 76, 2750), "PETG": (69, 65, 1670), "ABS": (87, 62, 1880),
    "ASA": (100, 65, 1920), "PC": (117, 108, 2310), "PLA-CF": (55, 89, 3950),
    "PETG-CF": (74, 70, 2910), "PET-CF": (205, 131, 5320),
    "PAHT-CF": (194, 125, 4230), "PA6-CF": (184, 151, 5460),
}

header("1. Shaft temperature bound against filament heat deflection (HDT, 0.45 MPa)")
bounds = {0.84: 50, 1.2: 71, 1.68: 110}  # degC in a 30 degC room, requirements calc 8
print("run current A ->      " + "   ".join(f"{i:4.2f}" for i in bounds))
print("shaft bound degC ->   " + "   ".join(f"{t:4d}" for t in bounds.values()))
for n, (hdt, _, _) in FIL.items():
    marks = ["  ok" if t < hdt else "FAIL" for t in bounds.values()]
    print(f"  {n:8s} HDT {hdt:3d}   " + "   ".join(marks))
print("  Contact pressure at the shaft (section 2) is above 0.45 MPa, so a pass here is a")
print("  screen only; step 4 checks the chosen filament at its real stress and temperature.")

header("2. Printed clamp on the round 5 mm shaft: contact pressure needed for R1")
for mu in (0.20, 0.27):   # 0.27: PETG on steel, static, dry (Stoimenov 2024); 0.20: A, oily shaft
    for L in (10e-3, 15e-3, 20e-3):
        p = 2 * T_R1 / (mu * math.pi * D_SHAFT**2 * L)
        print(f"  mu {mu:.2f}, grip length {L*1e3:2.0f} mm: {p/1e6:4.1f} MPa contact pressure, "
              f"total radial force {p*math.pi*D_SHAFT*L:4.0f} N")
p_need = 2 * T_R1 / (0.20 * math.pi * D_SHAFT**2 * 15e-3)
print("  Against XY bending strength (pressure / strength, lower is better), 15 mm grip, mu 0.20:")
print("   " + ", ".join(f"{n} {p_need/1e6/s:.2f}" for n, (_, s, _) in FIL.items()))
for n in ("PETG", "ASA", "PET-CF"):
    E = FIL[n][2] * 1e6
    D_out = 15e-3
    delta = p_need * D_SHAFT * 2 / (E * (1 - (D_SHAFT / D_out) ** 2))
    print(f"  Interference fit, {n}, 15 mm hub: {delta*1e3:.3f} mm on diameter gives that pressure")
print("  Printed holes vary by more than that (cad/README.md: holes print undersize; drill")
print("  or compensate), so pressure must come from an adjustable clamp, not interference.")

header("3. Dial joint: smooth friction fit against R8, and ribs in the grooves")
T_smooth = F_PULL * R_KNOB
print(f"  Smooth fit: torque before slip ~ pull-off force x radius = {T_smooth:.3f} N.m at 27 N")
print(f"  R1 / that = {T_R1/T_smooth:.2f} (must stay below 1 after weeks on the dial, R14)")
n_eng, rib_l, rib_h = 12, 15e-3, 0.5e-3   # A: 12 ribs engaged, 15 mm long, 0.5 mm bearing depth
for T, name in ((T_R1, "R1"), (T_HAND, "R22")):
    s = T / R_KNOB / (n_eng * rib_l * rib_h)
    print(f"  Ribs in grooves, {name} {T:.3f} N.m: bearing stress {s/1e6:5.2f} MPa "
          f"(PETG strength 65 MPa: ratio {s/65e6:.2f})")

header("4. Printed torsion spring: how much its stiffness may change during a run (R5)")
DRIFT = 0.029   # deg each direction, requirements R5
for k in (40, 50, 63):
    tw = math.degrees(T_RUN / k)
    print(f"  k {k} N.m/rad: running twist {tw:.3f} deg; R5 allows stiffness change of "
          f"{DRIFT/tw*100:.0f} %")

header("5. Side stiffness: once-per-turn side force from runout (R6), guide only")
guide = 1e-3 / (0.2 * 0.004)   # N per mN.m, requirements R6 (unsourced mu 0.2, radius 4 mm)
F_allow = 4.8 * guide
for e in (0.05e-3, 0.1e-3):
    print(f"  runout {e*1e3:.2f} mm (A): side stiffness at most {F_allow/(e*1e3):4.0f} N/mm "
          f"(allowed swing {F_allow:.1f} N)")
