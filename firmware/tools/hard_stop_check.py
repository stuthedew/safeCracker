"""Peak torque when the dial meets a hard stop at speed, and the dial speed
ceiling it sets. Written 10 Dec 2026 for docs/firmware-architecture.md,
"Torque limit", and the dial speeds document, limit 4.

Run from the repository root:  python3 firmware/tools/hard_stop_check.py
Section 3 runs only with a peak torque limit:  ... --limit <N.m>

What it models (sources beside each input):
  - The stepper motor's rotor (inertia J_R) driven by its torque-angle curve
    T = T_h sin((pi/2)/S * lag), S the full-step angle (D. W. Jones,
    "Stepping Motor Physics", https://homepage.cs.uiowa.edu/~dwjones/step/physics.html).
    The commanded angle keeps advancing at the move's speed until stall
    detection switches the driver off.
  - The dial holder as a torsion spring k_h. It already carries the running
    torque T_run when the dial meets the stop, because the wheel pack's drag
    has been holding it twisted.
  - Optionally the dial side: the dial, the holder's dial end and the spindle
    as one inertia J_d, held by the lock side (spindle, cam, lever, bolt) as a
    second spring k_L that also starts at T_run.
  - Stall detection: following error checked every 1 ms against a limit of
    3.6 deg at rest rising 1.15 deg per rev/s (firmware-architecture.md,
    "Following error", values ferr_min_mdeg 3600, ferr_lim_mdeg 8200 at
    4 rev/s). Once tripped, the driver is off and the motor torque decays with
    the coil's L/R time constant (2.8 mH / (1.65 + 0.34) ohm, motor drawing and
    TMC2209 datasheet p. 1), which is slower than a real switch-off: on the
    safe side.
  - No damping unless asked. Without damping the model gives an upper bound;
    the damping of the printed holder and of the motor is not known.

Checks of the model:
  - With T_run = 0 and the motor removed it reduces to the energy balance
    0.5 J w^2 = 0.5 T^2 / k, peak T = w sqrt(k J): the formula the dial speeds
    document used.
  - With T_run it gives T_run + w sqrt(k J) for the first impact within
    0.02 N.m, because over a sub-millisecond impact the motor's own stiffness
    is small beside the holder's.

Limit: the lock sets none. Stuart decided on 11 Dec 2026 that the robot cannot
damage the lock, and every published lock torque figure is a pass level, a
floor, not a damage limit (docs/lock-torque.md). Until 12 Dec this script used
FF-L-2937 3.12.1, a wheel-center slip test with the wheel held still. The limit
is the peak torque the rig's parts survive, which rig v2 design sets; pass it
with --limit to get section 3's speed ceilings.
"""
import argparse
import math

DEG = math.pi / 180
J_R = 68e-7                    # kg.m2, rotor, 17HS19-1684D drawing
STEP = 1.8 * DEG               # full-step angle
KQ = (math.pi / 2) / STEP
T_HOLD_RATED, I_RATED = 0.44, 1.68   # N.m at A, 17HS19-1684D drawing
TAU_OFF = 2.8e-3 / (1.65 + 0.34)     # s, coil L/R with the driver's two MOSFETs
T_RUN = 0.17                   # N.m, FF-L-2937 3.12.3 upper value, 24 ozf.in


def ferr_limit(rev_s):
    return (3.6 + 1.15 * min(rev_s, 4.0)) * DEG


def hard_stop(rev_s, k_h, t_hold, j_d=0.0, k_l=None, zeta=0.0, t_run=T_RUN,
              first_only=False, dt=2e-7, t_end=0.04):
    """Peak torque (holder, lock side) after the dial meets a hard stop.

    j_d = 0: the dial side is rigid and the stop meets the holder directly.
    first_only: stop at the end of the first impact. Otherwise run until the
    driver is off and the motor torque has died away."""
    w = 2 * math.pi * rev_s
    lag = math.asin(min(1.0, t_run / t_hold)) / KQ
    two = j_d > 0
    th_c, th_r, w_r, th_d, w_d = lag, 0.0, w, 0.0, w
    j_pair = J_R * j_d / (J_R + j_d) if two else J_R
    c_h = 2 * zeta * math.sqrt(k_h * j_pair)
    c_l = 2 * zeta * math.sqrt(k_l * j_d) if two else 0.0
    peak_h = peak_l = 0.0
    t, t_trip, next_check, amp = 0.0, None, 1e-3, 1.0
    while t < t_end:
        if two:
            t_h = t_run + k_h * (th_r - th_d) + c_h * (w_r - w_d)
            spring_l = t_run + k_l * th_d
            t_l = spring_l + c_l * w_d if spring_l > 0 else 0.0   # contact only
        else:
            spring = t_run + k_h * th_r
            t_h = spring + c_h * w_r if spring > 0 else 0.0
            t_l = t_h
        peak_h, peak_l = max(peak_h, t_h), max(peak_l, t_l)
        if t_trip is not None:
            amp = math.exp(-(t - t_trip) / TAU_OFF)
        t_m = amp * t_hold * math.sin(KQ * (th_c - th_r))
        w_r += (t_m - t_h) / J_R * dt
        th_r += w_r * dt
        if two:
            w_d += (t_h - t_l) / j_d * dt
            th_d += w_d * dt
        if t_trip is None:
            th_c += w * dt
        t += dt
        if first_only and w_r < 0 and (not two or w_d < 0):
            break
        if t_trip is None and t >= next_check:
            if th_c - th_r > ferr_limit(rev_s):
                t_trip = t
            next_check += 1e-3
        if t_trip is not None and amp < 0.01 and abs(w_r) < 1e-3:
            break
    return peak_h, peak_l


def ceiling(k_h, t_hold, first_only, limit, step=0.1, top=4.0, **kw):
    """Fastest speed, in `step` rev/s, with every slower speed under the limit.
    Returns 0 if even the slowest step fails."""
    v = step
    while v <= top + 1e-9:
        peaks = hard_stop(v, k_h, t_hold, first_only=first_only, dt=5e-7, **kw)
        if max(peaks) > limit:
            return round(v - step, 2)
        v += step
    return top


def header(text):
    print("\n" + text + "\n" + "-" * len(text))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--limit", type=float, metavar="N.m",
                        help="peak torque the rig's parts survive; enables section 3")
    limit = parser.parse_args().limit
    t_h = T_HOLD_RATED
    header("1. First impact, rotor and holder only, 1.68 A (N.m)")
    print("  k N.m/rad  rev/s   old w*sqrt(kJ)   T_run + w*sqrt(kJ)   model")
    for k in (40, 63, 100, 200):
        for v in (1.0, 2.4, 4.0):
            f = 2 * math.pi * v * math.sqrt(k * J_R)
            m = hard_stop(v, k, t_h, first_only=True)[0]
            print(f"  {k:6d}     {v:4.1f}      {f:5.3f}            {T_RUN + f:5.3f}          {m:5.3f}")

    header("2. Every impact until the driver is off, rotor and holder only (N.m)")
    print("  Damping ratio 0 (upper bound) and 0.05 (for comparison only)")
    print("  k N.m/rad  rev/s   first   all, 0   all, 0.05")
    for k in (40, 63, 100, 200):
        for v in (0.1, 1.0, 2.4, 4.0):
            f = hard_stop(v, k, t_h, first_only=True)[0]
            a0 = hard_stop(v, k, t_h)[0]
            a5 = hard_stop(v, k, t_h, zeta=0.05)[0]
            print(f"  {k:6d}     {v:4.1f}    {f:5.3f}   {a0:5.3f}    {a5:5.3f}")

    if limit is None:
        header("3. Speed ceiling: skipped, no --limit given")
        print("  The lock sets no limit (docs/lock-torque.md). Rig v2 design sets the")
        print("  peak torque the rig's parts survive; rerun with --limit <N.m>.")
    else:
        header(f"3. Speed ceiling: every impact under {limit:.3f} N.m, no damping (rev/s)")
        print("  Rotor and holder only. Run current sets the motor's peak torque.")
        print("  k N.m/rad   first impact 1.68 A   all impacts 1.68 A   1.2 A   0.9 A")
        for k in (40, 63, 100, 200):
            c_first = ceiling(k, t_h, True, limit)
            c_all = [ceiling(k, T_HOLD_RATED * i / I_RATED, False, limit)
                     for i in (1.68, 1.2, 0.9)]
            print(f"  {k:6d}         {c_first:4.1f}                 "
                  f"{c_all[0]:4.1f}           {c_all[1]:4.1f}    {c_all[2]:4.1f}")
        print("  0 means even 0.1 rev/s goes over: the motor's stall torque plus the")
        print("  ringing it starts is too high at that current and stiffness.")

    header("4. Dial side: peak torque on the lock side, holder 63 N.m/rad, 1.68 A (N.m)")
    print("  J_d = dial + holder dial end + spindle; k_L = spindle, cam, lever, bolt.")
    print("  Neither is known. T_run + w*sqrt(k_L*J_d) is the dial side's own first impact.")
    print("  J_d g.cm2   k_L N.m/rad   rev/s   T_run+w*sqrt(k_L J_d)   model, all impacts")
    for j_d in (20e-7, 100e-7, 300e-7):
        for k_l in (200, 1000):
            for v in (1.0, 2.4, 4.0):
                f = T_RUN + 2 * math.pi * v * math.sqrt(k_l * j_d)
                m = hard_stop(v, 63, t_h, j_d=j_d, k_l=k_l)[1]
                print(f"  {j_d*1e7:6.0f}       {k_l:6d}       {v:4.1f}          {f:5.3f}               {m:5.3f}")

    header("5. Run current and winding temperature rise")
    for i in (0.9, 1.2, 1.68, 1.795):
        print(f"  {i:5.3f} A: stall torque {T_HOLD_RATED*i/I_RATED:5.3f} N.m, "
              f"winding rise <= {80*(i/I_RATED)**2:4.0f} degC (80 degC at 1.68 A, drawing; I^2 scaling)")
