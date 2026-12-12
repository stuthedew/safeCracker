"""Rig v2 dial holder (gripper), step 2: calculations behind docs/design/rig-v2/dial-holder/requirements.md.

Run: python requirements_calcs.py
Every input names its source. "TBR" marks an input still to be resolved; the
script uses the stated best estimate.
"""
import math

DEG = math.pi / 180.0
G = 9.81  # m/s^2

# ---------------------------------------------------------------- inputs
R6_SD_DEG = 0.13          # contact-point SD target, docs/firmware-architecture.md line 54
AS5600_BITS = 12          # AS5600 datasheet (ams v1-00, 2014), Figure 12, RES
AS5600_NOISE_SLOW = 0.015 # deg RMS, same table, ON_SLOW (TBR-2: filter setting)
AS5600_NOISE_FAST = 0.043 # deg RMS, same table, ON_FAST
AS5600_INL = 1.0          # deg, same table, INL_BL, with no magnet displacement
AS5600_PULLUP = 4.7e3     # ohm, optional I2C pull-up, datasheet p. 33 (TBR-15: actual board)
DIAL_PER_SAMPLE_MAX = 0.045  # deg per load cell sample at 1 number/s, firmware line 238

HOLD_TORQUE = 0.44        # N·m at 1.68 A, motor drawing 17HS19-1684D
RATED_A = 1.68            # A, motor drawing; firmware caps run current here (line 694)
R_PHASE = 1.65            # ohm ±10 % at 25 °C, motor drawing
TEMP_RISE = 80.0          # K max, standstill, 2 phases energised, motor drawing
AMBIENT_MAX_DRAWING = 50.0  # °C, motor drawing
INSULATION_B = 130.0      # °C, motor drawing
ROTOR_J = 68e-7           # kg·m² (68 g·cm²), motor drawing
MOTOR_MASS = 0.390        # kg, StepperOnline product page
OM_WINDING_TO_CASE = 30.0 # K, Oriental Motor FAQ (class B steppers; another maker, TBR-14)

RUNNING_T_FFL2937 = 0.169 # N·m (24 ozf·in), firmware line 694 citing FF-L-2937 3.12.3
WHEEL_T_FFL2740 = (0.113, 0.141)  # N·m, FF-L-2740A 3.4.10 and FF-L-2740B 3.5.9
RETRACT_MAX = 0.225       # N·m, FF-L-2740A 3.4.7 and FF-L-2740B 3.5.6
OPEN_STOP_TEST = 0.353    # N·m, same paragraphs: a pass test (a floor), NOT a damage limit
DIAL_WITHSTAND = 50 * 0.1129848  # N·m (50 lbf·in), FF-L-2740B 3.6.2.1: installed dial must withstand
                          # it; also a floor. No published break torque found.

GRADUATIONS = 100         # firmware line 236 (lock-profile setting)
FEED_NUM_PER_S = (0.5, 1.0)  # dial numbers per second, F1 (firmware line 73)
SPEEDS_REV_S = {"FF-L-2740B dialing test": 0.8,   # 48 rpm, FF-L-2740B 4.6.2
                "F1 top step rate": 1.0,          # firmware line 73
                "F2 maximum dial speed": 4.0}     # firmware line 74

WINDOW_GRAD = 0.75        # graduations either side: Blaze 2004 p. 5 (lower end of ±0.75 to ±1.25)
KNOB_RADIUS = 0.02575     # m, half of 51.5 mm, prototype.step

VAULT_WIDTH = 0.1495      # m, prototype.step (measured from Stuart's vault)
ROOM = (9.0, 32.0)        # °C: ends of NREL Figures 1 and 16 histograms (48 to 90 °F)

I2C_CB_MAX = 400e-12      # F, I2C-bus spec v2.1 (2000), Table 5, Fast-mode
I2C_TR_MAX = 300e-9       # s, same table, Fast-mode rise time
CONTACT_SLOPE_LEAD = 0.55e-3  # N·m/deg, TBR-1: lead from the project memory index, unconfirmed
DRAG_CHANGE_EST = WHEEL_T_FFL2740[1] - WHEEL_T_FFL2740[0]  # N·m, TBR-12 conservative estimate

BURN_METAL_1MIN = 51.0    # °C, CENELEC Guide 29 Table A.1 (EN ISO 13732-1)
BURN_PLASTIC_1MIN = 60.0  # °C, same table


def section(title):
    print("\n== " + title)


def solve(f, lo, hi):
    """Bisection for f(e) = 0 on [lo, hi]."""
    for _ in range(100):
        mid = (lo + hi) / 2
        if f(lo) * f(mid) <= 0:
            hi = mid
        else:
            lo = mid
    return (lo + hi) / 2


# ---------------------------------------------------------- 1 angle budget
section("1. Contact-point error budget (SD, degrees of dial)")
q = 360.0 / 2 ** AS5600_BITS
a = math.hypot(q / math.sqrt(12.0), AS5600_NOISE_SLOW)
s = DIAL_PER_SAMPLE_MAX / math.sqrt(12.0)
print(f"known: angle sensor {a:.4f} (count {q:.4f}, slow filter); sampling {s:.4f}")
# unknown equal shares: lock's own scatter, torque electronics, rig (angle and torque paths summed)
n = 3
lin = (R6_SD_DEG - a - s) / n
rss = math.sqrt((R6_SD_DEG ** 2 - a ** 2 - s ** 2) / n)
avg = solve(lambda e: (a + s + n * e + math.sqrt(a * a + s * s + n * e * e)) / 2 - R6_SD_DEG, 0, 0.13)
print(f"each of {n} unknown shares: linear {lin:.4f}, Slocum average {avg:.4f}, root sum square {rss:.4f}")
print(f"rig total (angle path + torque path, added): demand {avg:.3f}, wish {lin:.3f}")
print(f"even split for guidance: angle path {avg/2:.4f}, torque path {avg/2:.4f}")
print(f"dial holder share (the angle path, dial to motor shaft): demand {avg/2:.3f}, wish {lin/2:.3f}")
for slope in (CONTACT_SLOPE_LEAD, 2e-3, 5e-3):
    print(f"  torque path share at {slope*1e3:.2f} mN·m/deg: {avg/2*slope*1e6:.1f} µN·m (slow changes)")
k_min = DRAG_CHANGE_EST / (avg / 2)
print(f"angle path stiffness for a drag change of {DRAG_CHANGE_EST*1e3:.0f} mN·m between readings: "
      f"at least {k_min:.2f} N·m/deg")

# ---------------------------------------------------------- 2 dialing budget
section("2. Dialing (systematic) budget, degrees of dial")
grad = 360.0 / GRADUATIONS
window = WINDOW_GRAD * grad
print(f"one graduation {grad:.2f} deg; window ±{window:.2f} deg (Blaze best estimate, TBR-5)")
# shares: gate-centre error, Set zero alignment, rig; angle sensor INL is known
n = 3
lin = (window - AS5600_INL) / n
avg = solve(lambda e: (AS5600_INL + n * e + math.sqrt(AS5600_INL ** 2 + n * e * e)) / 2 - window, 0, window)
print(f"angle sensor non-linearity ±{AS5600_INL} deg taken first; each of 3 other shares: "
      f"Slocum average {avg:.3f} (demand), linear {lin:.3f} (wish)")

# ---------------------------------------------------------- 3 torques
section("3. Torques at the dial (N·m)")
print(f"holding torque at 1.68 A: {HOLD_TORQUE}")
print(f"running torque: FF-L-2937 max {RUNNING_T_FFL2937}; FF-L-2740A/B {WHEEL_T_FFL2740}; "
      f"bolt retraction at most {RETRACT_MAX}")
print(f"federal floors (pass tests, not damage limits): open stop {OPEN_STOP_TEST}; "
      f"installed dial {DIAL_WITHSTAND:.2f}, which is {DIAL_WITHSTAND/HOLD_TORQUE:.1f} x the holding torque")
print(f"pinch force at the knob rim from the holding torque: {HOLD_TORQUE/KNOB_RADIUS:.1f} N")

# ---------------------------------------------------------- 4 impact
section("4. Hard-stop impact in a fault: rotor energy and peak torque (upper bound)")
print("upper bound: the motor at holding torque Td throughout and a torsional spring k to the stop:")
print("T = Td + sqrt(Td^2 + 2Ek). Real peaks are lower: torque falls with speed and the rotor slips")
print("poles once it lags by more than a step.")
speeds = {f"measurement feed rate {x} number/s": x / GRADUATIONS for x in FEED_NUM_PER_S}
speeds.update(SPEEDS_REV_S)
for name, rps in speeds.items():
    e = 0.5 * ROTOR_J * (2 * math.pi * rps) ** 2
    peaks = ", ".join(f"{HOLD_TORQUE + math.sqrt(HOLD_TORQUE**2 + 2*e*kd/DEG):.2f}"
                      for kd in (1.26, 8.1, 20.0))
    k_dial = ((DIAL_WITHSTAND - HOLD_TORQUE) ** 2 - HOLD_TORQUE ** 2) / (2 * e) * DEG if e > 0 else float("inf")
    print(f"{name:>36}: {rps:6.3f} rev/s, energy {e*1e3:9.5f} mJ, peak at k = 1.26, 8.1, 20 N·m/deg: "
          f"{peaks} N·m; k to reach the dial floor {k_dial:,.0f} N·m/deg")

# ---------------------------------------------------------- 7 cycles
section("7. Cycles per opening, Sparrows manual pp. 2-6 (TBR-11: firmware count)")
positions = int(100 / 2.5)
for graphs in (2, 3):
    print(f"{graphs} graphs: {graphs*positions*2} contact readings, ~{graphs*positions*3} torque reversals, "
          f"1 hard stop")

