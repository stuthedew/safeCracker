"""Step 4 first-order calculations for the rig v2 gripper (dial holder). Every input carries its source.
Run: python3 layout_calcs.py   (prints the numbers quoted in ../layout.md as "calc §n")."""
import math

# ---------------- inputs ----------------
T_HOLD = 0.44        # N*m, DH-3: motor holding torque at 1.68 A (StepperOnline 17HS19-1684D drawing)
T_RUN = 0.169        # N*m, top of the running load case (requirements section 4)
T_IMPACT = 2.7       # N*m, top of the fault-impact bound (requirements calc §4)
K_REQ = 1.26         # N*m/deg, DH-2, knob to motor shaft, shaft twist included
DH4_D, DH4_W = 0.87, 0.57   # deg, DH-4 demand and wish
d = 5.0              # mm, shaft diameter (DH-11: 5 mm, 0 to -0.012 mm)
SHAFT_TOL = 0.012    # mm
# Room (concepts_measure_output.txt, gripper coordinates, z = 0 at the ring's bottom face):
Z_TIP, Z_FRONT_MOUNT, Z_MOTOR_FACE = 25.0, 39.0, 49.0
GAP_FRONT = 2.0      # mm left under the front mount (moving-part clearance 0.3 mm Prusa, 0.5 mm UZH; cad/README)
# PETG Basic, Bambu TDS V2.0 (printed, 100 % infill, annealed specimens):
E_XY, E_Z, SIG_XY, SIG_Z = 1460.0, 1120.0, 48.0, 39.0   # MPa
NU_LO, NU_HI = 0.35, 0.38   # PET-G Poisson's ratio range used in practice (Materials 2025, 18(5):1086)
EPS_YIELD = (0.033, 0.040)  # PETG yield strain: 48/1460 from the TDS; 4.0 % Eastar 6763 data sheet (ASTM D882)
CAP = 0.20                  # Ticona "Designing With Plastic", 3.5.4: fixed-strain limit 20 % of yield strain (initial design)
MU = 0.27                   # static friction, PETG on steel, dry: 8 N at 30 N (Stoimenov et al. 2024, Tribol. Ind. 46(1))
RELAX = 0.94                # stress kept long-term at <= 20 MPa: quasi-static/applied 94-96 % (Cui 2022 thesis, Fig. 3-4d, 3-5d);
                            # the quasi-static stress is the time-independent branch of a model fitted to 10,000 s relaxation stages
RELAX_LO = 18.0 / 28.0      # pessimistic: unaged PECT copolyester (a PETG), 1.5 % strain, 30 C, about 28 -> 18 MPa after 1e5 s (28 h),
                            # still falling (Weyhe et al. 2023, Mater. Today Commun. 37:107241, Fig. 5B and 8C, read from the plot +-1 MPa)
ALPHA_PETG = 51e-6          # 1/K, Eastar 6763 CLTE (-30 to 40 C)
ALPHA_STEEL = (9.9e-6, 17.3e-6)   # 1/K, Engineering ToolBox: stainless 410 to 304; carbon steel 10.8-12.5
DT = 32.0 - 9.0             # K, DH-13 room range, assembled at one end and used at the other
G_STEEL = (75e3, 79.3e3)    # MPa, Engineering ToolBox modulus of rigidity: cold-rolled steel 75 to structural 79.3
MARGIN_SLIP = 2.0           # my choice inside DH-9's "generous margin" (no source sets one); the fit is pressed once, so
                            # the one-third loss on a second press (Jovanovic Pesic 2025) is context, not the basis
# Layout body chosen (layout_body.py arguments 5 4 20 5): wall 5 mm (as thick as the ring), plate 4 mm, hub 20 mm OD
HUB_OD, BORE_LEN = 20.0, Z_FRONT_MOUNT - GAP_FRONT - Z_TIP
T_RUN_LO = 0.113     # N*m, bottom of the running load case (requirements section 4)
# Stiffness of each body, knob to bore, N*m/deg (CalculiX, layout_fea.py; every run in fea_results.json).
# "all": every tooth surface tied to a rigid knob. n: one side face of n evenly spaced teeth tied, only the part inside the
# knob's groove (KNOB_R=1), with the knob pivoting on the dial's axis. All at mesh 1.4 mm, orthotropic PETG.
K_BODIES = {
    "closed cup, 5 mm wall": {1: 1.156, 2: 3.747, 4: 5.965, "all": 6.69},   # runs w5c1k, w5c2k, w5c4k, w5 (_h14)
    "closed cup, 3 mm wall": {2: 2.796, 4: 5.734, "all": 6.54},              # runs c2k, c4k, c (_h14)
    "arms and windows kept": {2: 2.046, 4: 3.858, "all": 4.57},             # runs o2k_h14, o4k_h14, open_a20_s16
    "Stuart's gripper as drawn": {2: 0.656, "all": 0.969},                  # runs g2k_h14, g_h07
}
K_GRIPPER = K_BODIES["closed cup, 5 mm wall"]["all"]
FEA_ERR = (0.09, 0.25)      # printed-part stiffness models: within about 9 % at full density (Gonabadi 2022), up to 25 % too
                            # stiff with infill (Martulli 2021), as cited in step-4 item 11; the gripper prints solid
R_TIP = 49.1 / 2            # mm, tooth tips (concepts_measure)
SCATTER = (0.03, 0.04)      # mm, range of chordal tooth thickness on FFF-printed spur gears, SD 0.008-0.009 mm
                            # (Bakardzhiev et al. 2026, Materials 19(11):2297, Tables 18 and 20; Nylon CF15, 0.01 mm caliper)

def sec(n, title): print(f"\n§{n} {title}")

sec(1, "Bore length the room allows")
print(f"shaft from tip ({Z_TIP}) to front mount ({Z_FRONT_MOUNT}): {Z_FRONT_MOUNT-Z_TIP:.1f} mm; "
      f"bore length with a {GAP_FRONT} mm gap: {BORE_LEN:.1f} mm (today 5.0 mm)")

sec(2, "Shaft twist and the stiffness the gripper needs (DH-2)")
J = math.pi * d**4 / 32
free = Z_MOTOR_FACE - (Z_TIP + BORE_LEN)
print(f"J = {J:.2f} mm^4; free shaft between bore and motor face {free:.1f} mm; bore length {BORE_LEN:.1f} mm counted in full (conservative)")
KS = {}
for L_int in (0.0, 10.0, 23.0):
    L = free + BORE_LEN + L_int
    KS[L_int] = ks = G_STEEL[0] * J / L / 1000 / math.degrees(1)
    need = 1 / (1 / K_REQ - 1 / ks)
    print(f"  shaft inside motor {L_int:4.1f} mm: shaft {ks:.2f} N*m/deg; the gripper needs {need:.2f} N*m/deg "
          f"({need/(1-FEA_ERR[0]):.2f} if the model is 9 % too stiff, {need/(1-FEA_ERR[1]):.2f} if 25 %)")
def path(kg, ks): return 1 / (1 / ks + 1 / kg)
def inside_max(kg):        # mm of shaft that may twist inside the motor before DH-2 is missed
    if kg <= K_REQ: return -1.0
    ks_need = 1 / (1 / K_REQ - 1 / kg)
    return G_STEEL[0] * J / (ks_need * 1000 * math.degrees(1)) - free - BORE_LEN

sec(3, "Press fit: strain cap, pressure, holding torque, press force (hub OD %.0f mm)" % HUB_OD)
G = (1 + (d / HUB_OD)**2) / (1 - (d / HUB_OD)**2)
print(f"geometry factor Gamma = {G:.4f} (Ticona Fig. 7.11, D/d = {HUB_OD/d:.1f})")
d_alpha = (ALPHA_PETG - ALPHA_STEEL[0]) * DT * d
print(f"heat: interference change over {DT:.0f} K = {d_alpha*1000:.1f} um (PETG {ALPHA_PETG*1e6:.0f}e-6 vs steel {ALPHA_STEEL[0]*1e6:.1f}e-6 /K)")
for ey in EPS_YIELD:
    eps = CAP * ey; i = eps * d
    p = eps * E_XY / (G + NU_HI)
    sig = eps * E_XY * G / (G + NU_LO)
    T_new = MU * p * math.pi * d**2 * BORE_LEN / 2 / 1000
    T_worst = MU * (eps - d_alpha / d) * E_XY / (G + NU_HI) * math.pi * d**2 * BORE_LEN / 2 / 1000 * RELAX
    F = 2 * T_new * 1000 / d
    print(f"  yield strain {ey*100:.1f} %: cap {eps*100:.2f} % -> interference {i*1000:.0f} um, pressure {p:.1f} MPa, "
          f"hoop stress {sig:.1f} MPa ({sig/SIG_XY*100:.0f} % of X-Y strength); holding torque new {T_new:.2f} N*m, "
          f"hot and relaxed {T_worst:.2f} N*m (target {MARGIN_SLIP*T_HOLD:.2f}); press force {F:.0f} N")
for T_need in (MARGIN_SLIP * T_HOLD,):
    for L in (5.0, BORE_LEN):
        eps_need = T_need * 1000 * 2 * (G + NU_HI) / (MU * E_XY * math.pi * d**2 * L * RELAX) + d_alpha / d
        print(f"  strain needed to hold {T_need:.2f} N*m hot and relaxed with a {L:.0f} mm bore: {eps_need*100:.2f} % "
              f"(interference {eps_need*d*1000:.0f} um; hoop stress {eps_need*E_XY*G/(G+NU_LO):.1f} MPa)")
print(f"press force for any fit holding T: F = 2T/d = {2/d*1000:.0f} N per N*m (independent of friction and length)")
print(f"  0.88 N*m fit: {2*0.88/d*1000:.0f} N; a comparable 42 mm stepper permits 15 N axial load on its shaft (Oriental PKP catalog p. 43)")
sh = SHAFT_TOL / d
print(f"shaft tolerance band {SHAFT_TOL*1000:.0f} um = {sh*100:.2f} % strain spread from shaft size alone")

sec(4, "Teeth: how many bear, the whole path against DH-2, and DH-4")
clear = 1.2 - 1.05     # groove width DH-10; tooth width (concepts_measure)
b_deg = math.degrees(clear / R_TIP)
print(f"side play {clear:.2f} mm at the tooth tips (r {R_TIP:.2f} mm): backlash {b_deg:.2f} deg; only the teeth that touch first carry torque")
print("whole path, knob to motor, N*m/deg, with 0 / 10 / 23 mm of shaft twisting inside the motor (DH-2 needs 1.26):")
for body, cases in K_BODIES.items():
    for n, kg in cases.items():
        p = [path(kg, KS[L]) for L in (0.0, 10.0, 23.0)]
        lim = [inside_max(kg * (1 - e)) for e in (0.0, FEA_ERR[0], FEA_ERR[1])]
        say = lambda x: "never met" if x < 0 else ("met however much" if x >= 48 else f"met up to {x:.0f} mm")
        nb = "1 tooth" if n == 1 else f"{n} teeth"
        print(f"  {body}, {nb} bearing: body {kg:.2f}; path {p[0]:.2f} / {p[1]:.2f} / {p[2]:.2f}; shaft inside the motor: DH-2 "
              f"{say(lim[0])} ({say(lim[1])} if the model is 9 % too stiff, {say(lim[2])} if 25 %)")
print("How many teeth bear. Practice: metal splines are sized as if half the teeth carry load because of spacing errors,")
print("  a third when accuracy is poor (Dudley 1957, 'When splines need stress control', Product Engineering, p. 318).")
kw = K_BODIES["closed cup, 5 mm wall"]
for T in (T_RUN_LO, T_RUN):
    print(f"  at {T} N*m one tooth alone (5 mm wall cup) would move {T/kw[1]*math.pi/180*R_TIP*1000:.0f} um along the circle; "
          f"printed teeth vary over {SCATTER[0]*1000:.0f} to {SCATTER[1]*1000:.0f} um")
# My estimate, not a published method: gaps spread evenly over a range R; with n teeth bearing the ring turns T/k(n), moving
# every tooth delta along the circle, and each tooth whose gap is within delta of the first one's also bears. k(n) is
# interpolated on log(n) between the runs above ("all" taken as 36). R = 0.08 mm allows the knob's grooves to scatter as much.
ns = sorted(n for n in kw if n != "all") + [36]
ks_n = [kw[n] for n in ns[:-1]] + [kw["all"]]
def k_of(n):
    x = math.log(n)
    for (n0, k0), (n1, k1) in zip(zip(ns, ks_n), zip(ns[1:], ks_n[1:])):
        if n <= n1: return k0 + (k1 - k0) * (x - math.log(n0)) / (math.log(n1) - math.log(n0))
    return ks_n[-1]
for R in SCATTER + (0.08,):
    out = []
    for T in (T_RUN_LO, T_RUN):
        n = 1.0
        for _ in range(300):
            delta = T / k_of(n) * math.pi / 180 * R_TIP
            n = 0.5 * n + 0.5 * min(36.0, 1 + 35 * delta / R)
        out.append(f"{T} N*m: about {n:.0f} teeth, body {k_of(n):.2f}")
    print(f"  my estimate, gaps spread over {R*1000:.0f} um: " + "; ".join(out))
print("DH-4 fixed offset: backlash plus the running twist both ways, 5 mm wall cup:")
for n in (4, 2):
    tw = [2 * T_RUN / path(kw[n], KS[L]) for L in (0.0, 23.0)]
    print(f"  {n} teeth bearing: {b_deg:.2f} + {tw[0]:.2f} to {tw[1]:.2f} = {b_deg+tw[0]:.2f} to {b_deg+tw[1]:.2f} deg "
          f"vs demand {DH4_D} / wish {DH4_W}")
# Bearing on the loaded tooth faces: engaged depth = knob radius at that height minus the tooth tip radius (straight taper,
# DH-10, as in the clearance check below), averaged over the ring's 5 mm.
eng = sum((51.5 - 1.5 * (z + 5.0) / 20.0) / 2 - R_TIP for z in (0.0, 5.0)) / 2
for n in (2, 4):
    print(f"  bearing at {T_HOLD} N*m on {n} teeth: {T_HOLD*1000/R_TIP/n:.1f} N per tooth on {eng:.2f} x 5 mm = "
          f"{T_HOLD*1000/R_TIP/n/(eng*5):.1f} MPa; root bending {6*T_HOLD*1000/R_TIP/n*1.16/(5*1.05**2):.1f} MPa")
F_t = T_IMPACT * 1000 / R_TIP
print(f"impact {T_IMPACT} N*m on one tooth alone: {F_t:.0f} N; root bending {6*F_t*1.16/(5*1.05**2):.0f} MPa vs X-Y {SIG_XY} "
      f"(along layers); on 4 teeth {6*F_t/4*1.16/(5*1.05**2):.0f} MPa; at {T_HOLD} N*m on 4 teeth {6*T_HOLD*1000/R_TIP/4*1.16/(5*1.05**2):.1f} MPa")

# Radial clearance where the ring sits on the knob (constraint check, item 3). Knob (DH-10): 51.5 mm at its base,
# about 50.0 mm at its top, 20 mm tall, top at z 15 (so base at z -5); grooves 1.4 mm deep at the base, 0.8 mm at the top;
# a straight taper between is assumed. Ring (concepts_measure): inside 51.4 mm, tooth tips on 49.1 mm, z 0 to 5.
for z in (0.0, 5.0):
    f = (z + 5.0) / 20.0
    D_knob = 51.5 - 1.5 * f; depth = 1.4 - 0.6 * f
    print(f"  ring at z {z:.0f} mm: knob {D_knob:.2f} mm -> ring clearance {(51.4 - D_knob)/2:.2f} mm radial; "
          f"groove bottom {D_knob - 2*depth:.2f} mm -> tooth-tip clearance {(49.1 - (D_knob - 2*depth))/2:.2f} mm radial")

sec(5, "Hub torsion across the layers (plate-down print: torque runs along z)")
Jh = math.pi * (HUB_OD**4 - d**4) / 32
for TT in (T_HOLD, T_IMPACT):
    print(f"  {TT} N*m: hub shear on layer planes {TT*1000*HUB_OD/2/Jh:.2f} MPa vs estimated layer shear strength {SIG_Z/math.sqrt(3):.1f} MPa")

sec(6, "Fit test piece: pass level, lever and weight (printable-part-design step 8)")
d_th = (ALPHA_PETG - ALPHA_STEEL[0]) * DT * d * 1000          # um lost from cold to hot
def interference_for(T):     # um of interference that holds T new (Lame + friction), 12 mm bore
    return T * 1000 * 2 * (G + NU_HI) * d / (MU * E_XY * math.pi * d**2 * BORE_LEN) * 1000
T_target = MARGIN_SLIP * T_HOLD                                 # hot and relaxed, on the motor shaft
i_target = interference_for(T_target / RELAX) + d_th            # um needed new, cold
T_new_motor = T_target * i_target / (i_target - d_th) / RELAX   # what that fit holds new, cold, on the motor shaft
i_shank = i_target + SHAFT_TOL * 1000                           # same hub on a shank up to 12 um bigger than the smallest motor shaft
T_pass = T_new_motor * i_shank / i_target
print(f"target {T_target:.2f} N*m hot and relaxed; needs {i_target:.0f} um new and cold ({i_target/d/10:.2f} % strain), "
      f"which holds {T_new_motor:.2f} N*m new on the smallest motor shaft")
print(f"on a test shank up to {SHAFT_TOL*1000:.0f} um bigger the same hub holds {T_pass:.2f} N*m -> pass level: holds at least {T_pass:.2f} N*m")
L_lever, m = 0.100, 1.5
print(f"lever {L_lever*1000:.0f} mm with a full 1.5 L water bottle ({m} kg): {m*9.81*L_lever:.2f} N*m")
b_l, h_l = 12.0, 8.0; M_l = m * 9.81 * L_lever * 1000
print(f"lever arm {b_l:.0f} x {h_l:.0f} mm printed flat: bending {6*M_l/(b_l*h_l**2):.1f} MPa at the hub vs X-Y {SIG_XY} MPa (along the layers)")
T_test = m * 9.81 * L_lever
# what the motor-shaft fit keeps when the test piece just passes on a shank 12 um bigger than the smallest motor shaft:
# the motor fit then has interference i_target (not i_target - 12), so it holds T_pass * i_target / i_shank new and cold
T_motor_new = T_pass * i_target / i_shank
for R, lab in ((RELAX, "Cui 2022 equilibrium"), (RELAX_LO, "Weyhe 2023, 28 h at 30 C")):
    T_serv = T_motor_new * (i_target - d_th) / i_target * R
    print(f"  just-passing test, shank {SHAFT_TOL*1000:.0f} um big, hot, relaxation {R:.2f} ({lab}): {T_serv:.2f} N*m "
          f"= x{T_serv/T_HOLD:.2f} of {T_HOLD}")
R_min = T_HOLD / (T_motor_new * (i_target - d_th) / i_target)
print(f"  DH-3 ({T_HOLD} N*m) holds in that case while the fit keeps at least {R_min*100:.0f} % of its grip")
F_hold_new = 2 * T_motor_new / d * 1000
print(f"pressing force: friction alone {F_hold_new:.0f} N for the design fit new, {2*T_test/d*1000:.0f} N for a fit holding the test weight; "
      f"printed PETG fits took about twice their pull-out force to press in (about 600 vs 300 N, Jovanovic Pesic 2025), "
      f"so plan for up to {2*F_hold_new:.0f} to {4*T_test/d*1000:.0f} N")
print(f"feasibility: {T_test:.2f} N*m signal vs reading a pen line across hub and shank; any slip of 0.5 mm at r 2.5 mm is {math.degrees(0.5/2.5):.0f} deg, easy to see")

sec(7, "Calibration beam (step-4 item 11): one per filament and settings")
Lb, bb, hb, mb = 80.0, 10.0, 3.0, 0.200
Ib = bb * hb**3 / 12; Fb = mb * 9.81
for E, lab in ((E_XY, "data sheet X-Y"),):
    delta = Fb * Lb**3 / (3 * E * Ib)
    print(f"cantilever {Lb:.0f} x {bb:.0f} x {hb:.0f} mm printed flat, {mb*1000:.0f} g at {Lb:.0f} mm: deflection {delta:.1f} mm ({lab} {E:.0f} MPa); "
          f"stress {Fb*Lb*hb/2/Ib:.1f} MPa ({Fb*Lb*hb/2/Ib/SIG_XY*100:.0f} % of strength, linear range)")
    print(f"  reading a ruler to 0.5 mm: {0.5/delta*100:.0f} % of the signal, against the 15 % comparison band")

sec(8, "Hand estimate of the closed cup's stiffness (step-4 item 11)")
# Springs in series, each a closed-form torsion case; ring and teeth taken as rigid (as in the model).
G12, G13 = E_XY / (2 * (1 + 0.36)), E_Z / (2 * (1 + 0.36))   # same assumption as layout_fea.py
deg = math.degrees(1)
def k_annulus(ra, rb, t, Gx):   # torque crossing an annulus radially (disc in torsion): theta = T/(4 pi G t) (1/ra^2 - 1/rb^2)
    return 4 * math.pi * Gx * t / (1 / ra**2 - 1 / rb**2) / 1000 / deg
def k_tube(Do, Di, L, Gx):
    return Gx * math.pi * (Do**4 - Di**4) / 32 / L / 1000 / deg
k_hub_tube = k_tube(HUB_OD, d, BORE_LEN / 2, G13)        # (a) hub as a tube twisting over half the bore length
k_hub_rad = k_annulus(d / 2, HUB_OD / 2, BORE_LEN, G12)  # (b) bore held along its whole length: torque crosses the hub radially (shear in the layers)
for W, k_sim in ((3.0, K_BODIES["closed cup, 3 mm wall"]["all"]), (5.0, K_BODIES["closed cup, 5 mm wall"]["all"])):
    k_plate = k_annulus(HUB_OD / 2, 30.7 - W, 4.0, G12)       # plate, hub to wall
    k_wall = k_tube(61.4, 61.4 - 2 * W, 33.0 - 5.0, G13)      # wall, ring (z 5) to plate (z 33)
    for lab, kh in (("(a) hub as a tube", k_hub_tube), ("(b) hub sheared radially", k_hub_rad)):
        ke = 1 / (1 / kh + 1 / k_plate + 1 / k_wall)
        print(f"{W:.0f} mm wall, {lab}: hub {kh:.1f}, plate {k_plate:.1f}, wall {k_wall:.1f} N*m/deg in series "
              f"-> {ke:.2f} N*m/deg; simulation, all teeth tied, {k_sim} ({(k_sim/ke-1)*100:+.0f} %)")
