"""Dial holder, design step 2: the calculations behind requirements.md.

Run from the repository root:  python docs/design/dial-holder/requirements_calc.py
Python 3 with numpy (as the firmware tools use). Every input carries its source; "TBR" marks an
input still to be resolved, with the best estimate used here.
"""
import importlib.util
import math

DEG = math.pi / 180

# ---------------------------------------------------------------- inputs
# Motor 17HS19-1684D drawing (https://www.omc-stepperonline.com/download/17HS19-1684D.pdf)
T_HOLD_RATED = 0.44      # N.m holding torque at 1.68 A
I_RATED = 1.68           # A per phase
J_ROTOR = 68e-7          # kg.m2 (68 g.cm2)
STEP = 1.8 * DEG         # full step angle
RISE_MAX = 80.0          # degC temperature rise, standstill, 2 phases energized
# Jones, Stepping Motor Physics: T = -h sin(((pi/2)/S) theta)
#   https://homepage.cs.uiowa.edu/~dwjones/step/physics.html
# Run current guideline 50-100 % of nominal (Trinamic AN001, Table 1, as quoted
#   in docs/firmware-architecture.md, "SpreadCycle settings and motor current")
I_RUN_RANGE = (0.84, 1.2, 1.68)
# 1.68 A: the highest run current the firmware accepts, the motor's rating
#   (firmware-architecture.md, "SpreadCycle settings and motor current", PR 198)
# FF-L-2937 (31 Jan 2005) 3.12.1: wheel centers resist slippage at 5 lbf.in
#   (0.575 N.m); 3.12.3: wheel-pack torque 16-24 ozf.in (0.1136-0.1704 N.m).
#   Federal-lock test values. The Sparrows vault's own values are unpublished.
T_LIMIT_PRINTED = 0.575  # N.m as printed in 3.12.1
T_LIMIT_LOCK = 5 * 4.4482216 * 0.0254   # 5 lbf.in = 0.565 N.m: the correct conversion
T_RUN = 0.1704           # N.m, TBR: Sparrows running torque; federal upper value
# Firmware: samples skipped until 1 deg after a reversal; contact-point SD
#   target 0.13 deg (R6); load noise budget 0.11 mN.m; stop rise ~2 mN.m
#   (docs/firmware-architecture.md, "Backlash at reversals", "What ends a reading")
REV_ZONE = 1.0           # deg
SD_TARGET = 0.13         # deg
NOISE = 0.11e-3          # N.m
FEED = 0.75 * 3.6        # deg/s measurement feed rate (speed_limits.py)
# Room range: brief A2 (assumed), 15-30 degC
T_ROOM_MAX = 30.0
# FAA HFDS ch. 14 (2009), Exhibit 14.5.2.1: thumb-finger grip, momentary hold,
#   48 N (5th percentile male design value, already 80 % of maximum);
#   14.5.2.1: limits should use the 5th percentile female population;
#   14.5.2.3a: female upper-extremity strength = 56.5 % of male.
#   https://hf.tc.faa.gov/hfds/download-hfds/hfds_pdfs/Ch14_Anthropometry_and_biomechanics_Oct2009.pdf
F_PINCH_M5 = 48.0
FEMALE_UPPER = 0.565
# TAL221 500 g on the 82 mm arm: safe overload 150 % FS, ultimate 200 % FS
#   (https://cdn.components.ru/media/PDF/2459570.pdf; arm: breadboard-wiring.md)
LC_FS = 0.5 * 9.80665 * 0.082   # N.m full scale


def header(text):
    print("\n" + text + "\n" + "-" * len(text))


# ------------------------------------------- 1. torque the holder must carry
header("1. Torque the holder must carry without slip")
hold_max = T_HOLD_RATED * I_RUN_RANGE[-1] / I_RATED
print(f"Motor stall torque at the highest current the firmware accepts, 1.68 A: {hold_max:.3f} N.m")
print(f"FF-L-2937 3.12.1 prints {T_LIMIT_PRINTED} N.m for 5 lbf.in; 5 lbf.in = {T_LIMIT_LOCK:.3f} N.m")
print(f"Required no-slip torque = larger of the two:          {max(hold_max, T_LIMIT_LOCK):.3f} N.m")
print(f"Load cell safe overload {1.5*LC_FS:.3f} N.m > motor stall {hold_max:.3f} N.m: "
      "twisting the holder through the rotor cannot overload the load cell")


# ------------------------------------------- 2-3. hard stop and speed ceiling
# The firmware's own model, firmware/tools/hard_stop_check.py (function
# hard_stop): rotor on the motor's torque-angle curve (Jones), holder as a
# spring already carrying T_run, every impact until stall detection has
# switched the driver off, no damping (the working upper bound: damping is
# unknown, and 0.05 raised one case in the tool's own comparison).
_spec2 = importlib.util.spec_from_file_location(
    "hsc", __file__.rsplit("docs/", 1)[0] + "firmware/tools/hard_stop_check.py")
_hsc = importlib.util.module_from_spec(_spec2)
_spec2.loader.exec_module(_hsc)
J_HOLDER_EST = 80e-7    # TBR, judgment: Cracker holder 10.4 cm3, ~13 g, mass at 25 mm

header("2. Peak holder torque at a hard stop, 1.68 A (N.m)")
print("  k N.m/rad  rev/s   T_run + w*sqrt(kJ)   first impact   all impacts")
for k in (40, 63, 100, 200):
    for v in (1.0, 2.4):
        w = 2 * math.pi * v
        f = _hsc.hard_stop(v, k, T_HOLD_RATED, first_only=True)[0]
        a_ = _hsc.hard_stop(v, k, T_HOLD_RATED)[0]
        print(f"  {k:6d}     {v:4.1f}     {T_RUN + w*math.sqrt(k*J_ROTOR):5.3f}             {f:5.3f}          {a_:5.3f}")

header(f"3. Fastest dial speed with every impact under {T_LIMIT_LOCK:.3f} N.m (rev/s)")
print("  The holder's rotor-side inertia adds to the rotor's. The tool's rotor inertia")
print("  is replaced for the second column.")
print("  k N.m/rad   current   rotor only   rotor + 80 g.cm2 holder")
_jr = _hsc.J_R
for k in (40, 50, 63, 80, 100, 200):
    for i in (1.2, 1.68):
        th_ = T_HOLD_RATED * i / I_RATED
        _hsc.J_R = _jr
        c0 = _hsc.ceiling(k, th_, False)
        _hsc.J_R = _jr + J_HOLDER_EST
        c1 = _hsc.ceiling(k, th_, False)
        _hsc.J_R = _jr
        print(f"  {k:6d}      {i:4.2f} A     {c0:4.1f}         {c1:4.1f}")


# ------------------------------------------- 4. lost motion and stiffness floor
header("4. Lost motion at a reversal, and the stiffness it implies")
alloc = 0.5   # deg, TBR: holder share of the 1 deg zone (requirements.md R4)
print(f"Holder share of the {REV_ZONE:.1f} deg reversal zone (TBR): {alloc:.2f} deg")
for play in (0.0, 0.1, 0.2, 0.3, 0.4):
    k_min = 2 * T_RUN / ((alloc - play) * DEG)
    print(f"  play {play:.1f} deg -> torsional stiffness >= {k_min:6.0f} N.m/rad "
          f"(twist change 2*T_run/k at T_run {T_RUN} N.m)")
readings = 153 * 2 * 5 + 49 * 2   # approx. readings per run (full_run_time.py shape)
print(f"Cost of widening the zone instead: {readings} readings x 1 deg / "
      f"{FEED:.1f} deg/s = {readings / FEED / 60:.0f} min per extra degree per run")


# ------------------------------------------- 5. drift of the offset in a run
header("5. Drift of the rotor-to-dial offset during a run")
print("Twist at running torque = T_run/k. A fractional change f in stiffness (warming)")
print("or in running torque moves it by about f x twist. f is illustrative here;")
print("step 4 takes it from material data at temperature.")
DRIFT_MAX = math.sqrt(SD_TARGET ** 2 - 0.10 ** 2) / math.sqrt(2) / 2
#   per direction: the R4 share of the scatter left after load noise (see 6),
#   halved because the left-right spread moves twice the shift
for k in (40, 63, 200, 1000):
    twist = T_RUN / k / DEG
    row = "  ".join(f"f {f:.1f}: {f*twist:.3f}" for f in (0.1, 0.2, 0.3))
    print(f"  k {k:5.0f}: twist {twist:.3f} deg;  shift  {row} deg")
print(f"Limit per direction {DRIFT_MAX:.3f} deg (the spread moves twice the shift)")


# ------------------------------------------- 6. false torque from the holder
# The firmware's own fit (every split tried, two least-squares lines), from
# firmware/tools/reading_stop_check.py. A reading: free-running line of 3, 5
# or 8 deg (rd_bo_lo/rd_bo/rd_bo_hi), baseline = its first 1 deg, stop at
# 2 mN.m rise, contact slope 0.55 mN.m/deg, samples 0.034 deg apart
# (0.75 number/s at 80/s). docs/firmware/dialing-procedure.md, short back-off.
import importlib.util
import numpy as np
_spec = importlib.util.spec_from_file_location(
    "rsc", __file__.rsplit("docs/", 1)[0] + "firmware/tools/reading_stop_check.py")
_rsc = importlib.util.module_from_spec(_spec)
import contextlib, io
with contextlib.redirect_stdout(io.StringIO()):   # the tool prints its own table
    _spec.loader.exec_module(_rsc)

SLOPE, RISE, DX = 0.55, 2.0, 2.7 / 80     # mN.m/deg, mN.m, deg
# Scatter budget (R6 0.13 deg) already used by load noise: about 0.10 deg
#   (firmware-architecture.md, sample-rate simulation, white noise, 80/s).
#   What is left, sqrt(0.13^2 - 0.10^2), is split equally (root-sum-square)
#   between holder drift (R4) and holder-made torque ripple (R5): Claude's split.
LEFT = math.sqrt(SD_TARGET ** 2 - 0.10 ** 2)
SHARE = LEFT / math.sqrt(2)


def ripple_shift(amp, n, free, phases=24):
    """RMS over ripple phase of the contact-point shift, noise-free, deg."""
    shifts = []
    for ph in np.linspace(0, 2 * np.pi, phases, endpoint=False):
        x = np.arange(-free, RISE / SLOPE + 2.0, DX)
        y = np.where(x > 0, SLOPE * x, 0.0) + amp * np.sin(2 * np.pi * n * x / 360 + ph)
        nb = int(round(1.0 / DX))
        base = y[:nb].mean()
        over = np.nonzero(y[nb:] - base >= RISE)[0]
        if len(over) == 0 or over[0] < 3:
            return float("inf")          # no proper reading: fails
        stop = nb + over[0] + 1
        shifts.append(_rsc.fit_breakpoint(x[:stop], y[:stop]))
    return float(np.sqrt(np.mean(np.square(shifts))))


header("6. Holder-made torque ripple: largest amplitude per waves per turn")
print(f"Scatter left after load noise: {LEFT:.3f} deg; share for ripple (R5): {SHARE:.3f} deg")
print("  waves/turn   amplitude limit mN.m (free-running line 3 / 5 / 8 deg)   binding")
for n in (1, 2, 4, 8, 36):
    lims = []
    for free in (3.0, 5.0, 8.0):
        lo, hi = 0.0, 20.0
        for _ in range(30):
            mid = (lo + hi) / 2
            if ripple_shift(mid, n, free) > SHARE:
                hi = mid
            else:
                lo = mid
        lims.append(lo)
    print(f"  {n:6d}      {lims[0]:7.3f} / {lims[1]:7.3f} / {lims[2]:7.3f}             {min(lims):7.3f}")
mu, r = 0.2, 0.004    # TBR: dial spindle bearing friction coefficient, radius (m)
print(f"Side-force guide only (unsourced mu {mu}, spindle radius {r*1e3:.0f} mm): "
      f"1 mN.m of ripple = {1e-3/(mu*r):.2f} N of side-force swing")


# ------------------------------------------- 7. counts per run and life
header("7. Counts per run, and life counts")
turns = 153 * (4 + 0.5 + 10 * 2 * 8 / 360) + 49 * (4.5 + 3.5 + 2.5 + 0.5 + 0.15) + 6
revs = 153 * (5 * 2 * 2 + 2) + 49 * 4
print(f"Per full run: about {turns:.0f} dial turns, {revs:.0f} torque reversals, 1.95 h,")
print("  one hard stop at the feed rate if the lock opens (each trial's Final turn ends")
print("  on a stop rise or at the stop; firmware-architecture.md, Final turn)")
print("Stuart's touchstone counts on/off cycles: 3 a week for 2 years:", 3 * 52 * 2)
for label, onoff, runs in (("demand (Claude)", 100, 100), ("x2 life test", 200, 200)):
    print(f"  {label:16s} {onoff} on/off; {runs} runs = {runs*turns/1e3:.0f} k turns, "
          f"{runs*revs/1e6:.2f} M reversals, {runs*1.95:.0f} h if run as full runs")
t_rev = 2 * 10 / (2.4 * 360) + 0.05   # 10 deg out and back at rapid speed + dwell
print(f"  Accelerated: reversals as 10 deg swings at 2.4 rev/s take about "
      f"{200*revs*t_rev/3600:.0f} h for the x2 count")
n_ok = 10
print(f"Success-run: {n_ok} passes, no failure -> reliability >= {0.05**(1/n_ok):.2f} at 95 % confidence")


# ------------------------------------------- 8. shaft temperature
header("8. Front shaft temperature bound")
for i in I_RUN_RANGE:
    rise = RISE_MAX * (i / I_RATED) ** 2
    print(f"  run current {i:.2f} A: winding rise <= {rise:4.0f} degC -> "
          f"<= {T_ROOM_MAX + rise:4.0f} degC in a {T_ROOM_MAX:.0f} degC room "
          "(copper loss scales with current squared)")


# ------------------------------------------- 9. hand force
header("9. Push-on and pull-off force by hand")
f_lim = F_PINCH_M5 * FEMALE_UPPER
print(f"Thumb-finger grip design value {F_PINCH_M5:.0f} N x {FEMALE_UPPER} = {f_lim:.0f} N")
