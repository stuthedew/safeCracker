#!/usr/bin/env python3
"""Monte Carlo of the dial slip check (slip_check.h) on modelled runs.

Answers two questions for docs/firmware/dialing-procedure.md, "Dial slip
check":
  1. How often does a run with no slip hold for one (false alarms)?
  2. How large a slip does the check catch, and how soon?

A run, three wheels: phase 2 (1 position), wheel 1 Mapping (40), Narrowing
(11), Wheel identification (3), wheel 2 Mapping (40), Narrowing (11),
Wheel identification (2): 108 positions. Phase 8 reads no positions.

Lock model (all angles in dial degrees):
  - read-to-read scatter of one contact point, `sigma`: 0.09 from the
    twist-check simulation (load cell noise alone, so a lower bound), and
    0.27 (three times that) as a stand-in until the vault's runs give it;
  - a gate narrows the region by up to 1.35 degrees (the simulator's model:
    7 numbers wide, 6.25 at the gate), on both sides (Sparrows p. 5) or on
    the left alone (Blaze p. 26: some locks show no change on the right);
  - with wheel 1 on its gate, the second Mapping reads 0.3 degrees narrower
    throughout (the fence rests lower; an assumed size);
  - out-of-round wheels move the region smoothly round the dial, `ecc`.

Rule as coded: the reference of each side is the median of the first 41
positions, its scatter 1.4826 x MAD of the same, floored at 0.032 degree;
a position stands out when both sides have a modified Z-score beyond 3.5
in the same direction. When the reference is set the first 41 are checked
too. Run: python3 firmware/tools/slip_check_sim.py
"""
import numpy as np

KREF, Z, FLOOR = 41, 3.5, 0.032


def layout():
    s = [("p2", 0.0, 0)]
    s += [("m1", 1.0 if abs(i - 24) <= 1 else (0.5 if abs(i - 24) == 2 else 0.0), i) for i in range(40)]
    s += [("n1", max(0.0, 1 - abs(i - 5) / 4), 19 + i) for i in range(11)]
    s += [("t1", 1.0 if i != 1 else 0.0, 24) for i in range(3)]
    s += [("m2", 1.0 if abs(i - 10) <= 1 else 0.0, i) for i in range(40)]
    s += [("n2", max(0.0, 1 - abs(i - 5) / 4), 5 + i) for i in range(11)]
    s += [("t2", 1.0 if i == 0 else 0.0, 10) for i in range(2)]
    return s


SEQ = layout()


def run(rng, sig, ecc=0.0, slip_at=None, slip=0.0, both=True, inward=1.35, wheel2=0.3):
    left, right, off = [], [], 0.0
    for k, (ph, gate, pos) in enumerate(SEQ):
        if slip_at is not None and k == slip_at:
            off += slip
        a = gate * inward + (wheel2 if ph[1] == "2" else 0.0)
        e = ecc * np.sin(2 * np.pi * pos / 40 + 0.7)
        left.append(a - e + off + rng.normal(0, sig))
        right.append(30 - (a if both else 0.0) + e + off + rng.normal(0, sig))
    return np.array(left), np.array(right)


def check(left, right):
    ref = [np.median(left[:KREF]), np.median(right[:KREF])]
    sc = [max(1.4826 * np.median(np.abs(v[:KREF] - r)), FLOOR) for v, r in ((left, ref[0]), (right, ref[1]))]
    for j in range(len(left)):
        zl, zr = (left[j] - ref[0]) / sc[0], (right[j] - ref[1]) / sc[1]
        if (zl > Z and zr > Z) or (zl < -Z and zr < -Z):
            return max(j, KREF - 1)
    return None


def main():
    rng = np.random.default_rng(11)
    n = 2000
    print("1. False alarms per run (no slip)")
    for sig in (0.09, 0.27):
        for ecc in (0.0, 0.2, 0.5):
            for both in (True, False):
                fa = sum(check(*run(rng, sig, ecc, both=both)) is not None for _ in range(n)) / n
                side = "both sides move at a gate" if both else "left side alone moves"
                print(f"   scatter {sig:.2f} deg, out-of-round {ecc:.1f} deg, {side}: {fa:.1%}")
    print("2. Slips caught (left side alone moves at a gate, out-of-round 0.2 deg)")
    for sig in (0.09, 0.27):
        for slip in (0.5, 1.0, 2.0, 3.6):
            for at in (10, 30, 60):
                d = [check(*run(rng, sig, 0.2, slip_at=at, slip=slip, both=False)) for _ in range(400)]
                ok = [x for x in d if x is not None and x >= at]
                when = f"median at position {np.median(ok):.0f}" if ok else "never"
                print(f"   scatter {sig:.2f}, slip {slip:.1f} deg before position {at}: "
                      f"{len(ok) / len(d):.0%} caught, {when}")


if __name__ == "__main__":
    main()
