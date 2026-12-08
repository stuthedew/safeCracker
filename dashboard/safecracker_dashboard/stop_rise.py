"""The Final-turn stop rise, `fin_stop_unm`, from the turns the robot logged.

The rule is docs/firmware/dialing-procedure.md, "How large the rise is: the
rule once turns are logged" (PR #112, decided by Stuart on 29 Nov 2026):

1. The data. Every Final turn that met no stop sends `peak_unm` in its
   `trial` event: its highest rise above its own baseline. Only turns with
   the same watch speed, graduations and run current go into one sample
   (the motor's stiffness and the feed rate set how the load rises), and
   only turns on one lock: give this tool the runs of one lock.
2. Normal or not. The upper tolerance limit below assumes normal data
   (NIST e-Handbook 7.2.6.4). ISO 5479:1997 says to draw a normal
   probability plot first (4.2), with the plotting positions
   (k - 3/8)/(n + 1/4) (5.2), and to fix the test's level before the data
   are seen (4.8). The test is Shapiro-Wilk ("This test has done very well
   in comparison studies with other goodness of fit tests", NIST 7.2.1.3)
   at 0.05. When it rejects, the Box-Cox transformation whose normal
   probability plot is most nearly straight is taken (NIST 1.3.3.6, the
   Box-Cox normality plot), tested again, and the limit worked out on the
   transformed values; ISO 5479 1.5 allows the test on "functions of them,
   such as the logarithm". A transformation that rises with the value keeps
   the share of values below a limit, so the limit is transformed back.
3. The limit. Y_U = mean + k1 x standard deviation, with k1 exact from the
   noncentral t distribution, k1 = t'(gamma; N - 1, z_p sqrt(N)) / sqrt(N):
   NIST 7.2.6.3 gives it beside Natrella's approximation and says it "may
   give more accurate results for small values of N". Its own example
   (N 43, p 0.90, gamma 0.99) gives 1.8740 and N 6 gives 4.4111; the tests
   check both. For this rule's p the approximation is slightly low
   (4.537 against 4.563 at N 20), on the side that lets more turns end early.
4. The coverage. A run makes at most 96 Final turns; one false "opened" in
   20 runs gives p = 0.95^(1/96) per turn, at confidence gamma 0.95.
5. The ceiling. The stop overshoots by the load the motor adds while the
   stop is seen: its stiffness, (pi/2)(h/S) at small angles (Jones,
   Stepping Motor Physics, https://homepage.cs.uiowa.edu/~dwjones/step/physics.html),
   in proportion to the run current, times the watch speed, times one
   sample period plus the load cell's latency. Baseline + Y_U + that
   overshoot must stay below the torque limit. Each `trial` event carries
   `base_unm`, how far its turn's baseline lay from the reference tare
   value; the largest one logged is used.

Run as a program it reads every run under a folder (the dashboard's run
folders and the robot's copies in robot-runs/) and prints the result:

  python -m safecracker_dashboard.stop_rise ~/safecracker-runs
  python -m safecracker_dashboard.stop_rise robot-runs/run-3-1a2b3c4d.scr ... --out OUT_DIR

With --out it also writes turns.csv and, for each group, the normal
probability plot as a PNG.
"""
from __future__ import annotations

import argparse
import csv
import json
import math
import sys
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np
from scipy import special, stats

from . import runfile

FINAL_TURNS_PER_RUN = 96  # 16 trial combinations of the run's list + 80 in phase 8 (two passes of 40)
RUN_RISK = 0.05  # one run in 20 may end with a false "opened" (Currie's 5%, as the wheel count)
COVERAGE = (1 - RUN_RISK) ** (1 / FINAL_TURNS_PER_RUN)  # p, per turn: 0.99947
CONFIDENCE = 0.95  # gamma
MIN_TURNS = 20  # the rule's first limit (on-target check 4); ISO 5479 1.6 needs at least 8 for any test
NORMAL_ALPHA = 0.05  # level of the normality test, fixed before the data (ISO 5479 4.8)

# The motor, as motor_model.h (kMotor17Hs19OnTmc2209) gives it from the maker's
# data sheet: 0.44 N·m holding torque at the rated 1.68 A, 1.8° full steps.
HOLDING_UNM = 440_000
RATED_MA = 1680
STEP_DEG = 1.8
SAMPLE_S = 0.0125  # the HX711 at 80 samples a second


def motor_stiffness_unm_per_deg(run_cur_ma: int | None) -> float:
    """(pi/2)(h/S) at small angles (Jones), h scaled by the run current: µN·m per degree."""
    h = HOLDING_UNM * ((run_cur_ma or RATED_MA) / RATED_MA)
    return (math.pi / 2) * h / STEP_DEG


def k1_factor(n: int, p: float = COVERAGE, gamma: float = CONFIDENCE) -> float:
    """One-sided upper tolerance factor from the noncentral t (NIST 7.2.6.3)."""
    if n < 2:
        raise ValueError("needs 2 or more values")
    delta = stats.norm.ppf(p) * math.sqrt(n)
    return float(stats.nct.ppf(gamma, n - 1, delta) / math.sqrt(n))


def k1_natrella(n: int, p: float = COVERAGE, gamma: float = CONFIDENCE) -> float:
    """Natrella's approximation (NIST 7.2.6.3), for comparison only."""
    zp, zg = stats.norm.ppf(p), stats.norm.ppf(gamma)
    a = 1 - zg ** 2 / (2 * (n - 1))
    b = zp ** 2 - zg ** 2 / n
    return float((zp + math.sqrt(zp * zp - a * b)) / a)


def plotting_positions(n: int) -> np.ndarray:
    """ISO 5479 5.2: P_k = (k - 3/8)/(n + 1/4), as normal quantiles."""
    k = np.arange(1, n + 1)
    return stats.norm.ppf((k - 3 / 8) / (n + 1 / 4))


# ------------------------------------------------------------------ the turns


@dataclass(frozen=True)
class Group:
    """Turns that belong in one sample: the same watch speed, graduations and run current."""
    watch_mnps: int | None
    grad: int | None
    run_cur_ma: int | None

    def text(self) -> str:
        speed = "–" if self.watch_mnps is None else f"{self.watch_mnps / 1000:g} number/s"
        grad = "–" if self.grad is None else f"{self.grad}"
        cur = "not set" if self.run_cur_ma is None else f"{self.run_cur_ma} mA"
        return f"watch speed {speed}, {grad} graduations, run current {cur}"


@dataclass
class Turn:
    source: str  # the file or folder it came from
    run: int | None  # the robot's run number, when known
    s: int | None  # the trial event's sample number
    ph: int | None
    n: tuple
    opened: bool
    peak_unm: int | None  # sent only by a turn that met no stop
    base_unm: int | None  # firmware after 7 Dec 2026
    group: Group
    torque_lim_unm: int | None
    lc_latency_us: int | None

    def key(self) -> tuple:
        """The same turn seen twice, live in a run folder and in the robot's copy."""
        return (self.s, self.ph, self.n, self.opened, self.peak_unm, self.base_unm)


def _int(v) -> int | None:
    if isinstance(v, bool):
        return None
    if isinstance(v, int):
        return v
    if isinstance(v, str) and v.lstrip("-").isdigit():
        return int(v)
    return None


def _turn(m: dict, settings: dict, source: str, run: int | None) -> Turn:
    watch = _int(settings.get("fin_mnps"))
    if watch is None:
        watch = _int(settings.get("feed_mnps"))  # not set: the measurement feed rate
    return Turn(source=source, run=run, s=_int(m.get("s")), ph=_int(m.get("ph")),
                n=tuple(m.get("n") or ()), opened=bool(m.get("opened")),
                peak_unm=_int(m.get("peak_unm")), base_unm=_int(m.get("base_unm")),
                group=Group(watch, _int(settings.get("grad")), _int(settings.get("run_cur_ma"))),
                torque_lim_unm=_int(settings.get("torque_lim_unm")),
                lc_latency_us=_int(settings.get("lc_latency_us")))


def turns_from_runfile(path: Path) -> list[Turn]:
    """Trial events of a run the robot stored. The settings are the run's at Start,
    from the file's Info chunk; they cannot change during a run (set is accepted
    in Idle only)."""
    rf = runfile.read(path)
    settings = {k[4:]: v for k, v in rf.info.items() if k.startswith("set.")}
    out = []
    for ln in rf.lines:
        m = ln.msg
        if ln.source == runfile.LINE_SENT and m and m.get("t") == "evt" and m.get("code") == "trial":
            out.append(_turn(m, settings, str(path), rf.run_id))
    return out


def turns_from_folder(folder: Path) -> list[Turn]:
    """Trial events of a dashboard run folder (wire.jsonl), each with the
    settings the robot had last reported (`set` lines) before it."""
    settings: dict = {}
    run = None
    out = []
    with open(folder / "wire.jsonl", encoding="utf-8") as f:
        for line in f:
            try:
                e = json.loads(line)
            except ValueError:
                continue  # a line cut by a crash
            m = e.get("msg")
            if e.get("dir") != "rx" or not isinstance(m, dict):
                continue
            if m.get("t") == "set" and isinstance(m.get("k"), str):
                settings[m["k"]] = m.get("v")
            elif m.get("t") == "evt" and m.get("code") == "run_file":
                run = _int(m.get("run"))
            elif m.get("t") == "evt" and m.get("code") == "trial":
                out.append(_turn(m, settings, str(folder), run))
    return out


def collect(paths: list[Path]) -> tuple[list[Turn], list[str]]:
    """Every trial turn under the paths, each once, and the files that could not be read.
    A path is a run file (.scr), a run folder (with wire.jsonl), or a folder
    holding either, at any depth."""
    files: list[Path] = []
    for p in paths:
        p = Path(p).expanduser()
        if p.is_file():
            files.append(p)
        elif (p / "wire.jsonl").is_file():
            files.append(p)
        elif p.is_dir():
            files += sorted(p.rglob("*.scr"))
            files += sorted(w.parent for w in p.rglob("wire.jsonl"))
    seen: set = set()
    turns: list[Turn] = []
    problems: list[str] = []
    for f in files:
        try:
            got = turns_from_runfile(f) if f.is_file() else turns_from_folder(f)
        except (OSError, ValueError) as e:  # RunFileError is a ValueError
            problems.append(f"{f}: {e}")
            continue
        for t in got:
            if t.key() not in seen:
                seen.add(t.key())
                turns.append(t)
    return turns, problems


# ---------------------------------------------------------------- the limit


@dataclass
class Result:
    group: Group
    n: int  # turns that met no stop, with peak_unm
    opened: int  # turns that met the stop
    peaks_unm: list[int] = field(default_factory=list)
    shapiro_p: float | None = None  # on the values the limit uses
    shapiro_p_raw: float | None = None
    box_cox: float | None = None  # lambda, when the values were transformed
    mean: float | None = None  # on the scale the limit uses
    sd: float | None = None
    k1: float | None = None
    limit_unm: int | None = None  # fin_stop_unm, rounded up
    why_none: str | None = None  # why there is no limit
    base_unm: int | None = None  # the largest logged baseline distance
    torque_lim_unm: int | None = None
    overshoot_unm: float | None = None
    ceiling_ok: bool | None = None  # None: not checked
    ceiling_why: str | None = None
    fastest_mnps: int | None = None  # the watch speed that would fit, when it does not

    def normal_text(self) -> str:
        if self.shapiro_p is None:
            return "not tested"
        if self.box_cox is None:
            return f"normal (Shapiro-Wilk p = {self.shapiro_p:.3f}, at least {NORMAL_ALPHA} needed)"
        return (f"not normal as logged (Shapiro-Wilk p = {self.shapiro_p_raw:.3f}); "
                f"normal after the Box-Cox transformation with lambda {self.box_cox:.2f} (p = {self.shapiro_p:.3f})")


# The lambdas searched: -2 to 2, the range of the NIST e-Handbook's Box-Cox
# plots, which holds the reciprocal (-1), the log (0), the square root (0.5)
# and the square (2). No source fixes a range; this one is judgment. A best
# lambda at either end means no member of the family straightens the plot.
BOX_COX_LAMBDAS = np.round(np.arange(-2, 2.0005, 0.001), 3)


def ppcc(v: np.ndarray) -> float:
    """Correlation of the sorted values with their normal quantiles: how straight
    the normal probability plot is (NIST 1.3.3.6)."""
    return float(np.corrcoef(np.sort(v), plotting_positions(len(v)))[0, 1])


def geometric_mean(x: np.ndarray) -> float:
    return math.exp(float(np.log(x).mean()))


def box_cox_lambda(x: np.ndarray) -> float:
    """The Box-Cox normality plot (NIST 1.3.3.6): the lambda whose transformed
    values give the straightest normal probability plot. The values are
    divided by their geometric mean first. That changes the transformed values
    only by a straight-line map, so neither the plot's straightness nor the
    Shapiro-Wilk test, and it keeps the transformed values apart in floating
    point when the spread is small beside the level."""
    z = x / geometric_mean(x)
    best = max(BOX_COX_LAMBDAS, key=lambda lam: ppcc(special.boxcox(z, lam)))
    return float(best)


def _box_cox_inverse(y: float, lam: float) -> float | None:
    if lam == 0:
        return math.exp(y)
    v = lam * y + 1
    if v <= 0:
        return None  # beyond what the transformation can reach: no finite limit
    return v ** (1 / lam)


def upper_limit(peaks: list[int] | np.ndarray, result: Result | None = None) -> Result:
    """The rule's steps 2 and 3 on one group's peaks, in µN·m."""
    r = result or Result(Group(None, None, None), len(peaks), 0)
    x = np.asarray(peaks, dtype=float)
    r.n = len(x)
    r.peaks_unm = [int(v) for v in x]
    if r.n < MIN_TURNS:
        r.why_none = f"{r.n} turns that met no stop are logged; the rule needs {MIN_TURNS}"
        return r
    if np.ptp(x) == 0:
        r.why_none = "every logged rise is the same: no spread to work from"
        return r
    p_raw = float(stats.shapiro(x).pvalue)
    r.shapiro_p_raw = r.shapiro_p = p_raw
    y = x
    lam = None
    if p_raw < NORMAL_ALPHA:
        if x.min() <= 0:
            r.why_none = (f"the rises are not normal (Shapiro-Wilk p = {p_raw:.3f}) and one is 0, "
                          "so the Box-Cox transformation cannot be used")
            return r
        lam = box_cox_lambda(x)
        gm = geometric_mean(x)
        y = special.boxcox(x / gm, lam)
        r.box_cox = lam
        if lam in (BOX_COX_LAMBDAS[0], BOX_COX_LAMBDAS[-1]):
            r.why_none = (f"the rises are not normal (Shapiro-Wilk p = {p_raw:.3f}), and the straightest "
                          f"Box-Cox plot lies at the end of the range searched (lambda {lam:g}): no power "
                          "transformation makes them normal. Look at the normal probability plot for two "
                          "groups of turns or an odd one")
            return r
        r.shapiro_p = float(stats.shapiro(y).pvalue)
        if r.shapiro_p < NORMAL_ALPHA:
            r.why_none = (f"the rises are not normal (Shapiro-Wilk p = {p_raw:.3f}), and not after the "
                          f"Box-Cox transformation either (lambda {lam:.2f}, p = {r.shapiro_p:.3f}): "
                          "look at the normal probability plot for two groups of turns or an odd one")
            return r
    r.mean, r.sd = float(y.mean()), float(y.std(ddof=1))
    r.k1 = k1_factor(r.n)
    yu = r.mean + r.k1 * r.sd
    if lam is not None:
        back = _box_cox_inverse(yu, lam)
        if back is None:
            r.why_none = "the limit lies beyond the reach of the Box-Cox transformation: log more turns"
            return r
        yu = back * gm
    r.limit_unm = int(math.ceil(yu - 1e-9))  # rounded up to a whole µN·m
    return r


def ceiling(r: Result, base_unm: int | None, torque_lim_unm: int | None, latency_us: int | None) -> Result:
    """Rule step 5: baseline + limit + overshoot within the torque limit."""
    r.base_unm, r.torque_lim_unm = base_unm, torque_lim_unm
    if r.limit_unm is None:
        return r
    g = r.group
    if base_unm is None:
        r.ceiling_why = "not checked: the trial events carry no base_unm (firmware before 7 Dec 2026)"
        return r
    if torque_lim_unm is None or g.watch_mnps is None or not g.grad:
        r.ceiling_why = "not checked: the torque limit, the watch speed or the graduations are not in the log"
        return r
    k = motor_stiffness_unm_per_deg(g.run_cur_ma)  # µN·m per degree
    t = SAMPLE_S + (latency_us or 0) / 1e6
    deg_s = g.watch_mnps / 1000 * 360 / g.grad
    r.overshoot_unm = k * deg_s * t
    room = torque_lim_unm - base_unm - r.limit_unm
    r.ceiling_ok = room >= r.overshoot_unm
    if r.ceiling_ok:
        r.ceiling_why = (f"the baseline ({base_unm / 1000:.1f}) + the limit ({r.limit_unm / 1000:.2f}) + the "
                         f"overshoot ({r.overshoot_unm / 1000:.1f}) is {(base_unm + r.limit_unm + r.overshoot_unm) / 1000:.1f} "
                         f"of the torque limit's {torque_lim_unm / 1000:.1f} mN·m")
    else:
        fastest = room / (k * t) * g.grad / 360 * 1000 if room > 0 else 0
        r.fastest_mnps = int(fastest)
        r.ceiling_why = (f"no room for the overshoot: the baseline ({base_unm / 1000:.1f}) + the limit "
                         f"({r.limit_unm / 1000:.2f}) + the overshoot ({r.overshoot_unm / 1000:.1f}) passes the torque "
                         f"limit of {torque_lim_unm / 1000:.1f} mN·m. Lower the watch speed (fin_mnps) to "
                         f"{r.fastest_mnps} or less, or raise the torque limit within the damage limit (design R11)")
    return r


def analyse(turns: list[Turn]) -> list[Result]:
    """One result for each group, the group with the most turns first."""
    groups: dict[Group, list[Turn]] = {}
    for t in turns:
        groups.setdefault(t.group, []).append(t)
    out = []
    for g, ts in groups.items():
        peaks = [t.peak_unm for t in ts if not t.opened and t.peak_unm is not None]
        r = upper_limit(peaks, Result(g, len(peaks), sum(t.opened for t in ts)))
        bases = [t.base_unm for t in ts if t.base_unm is not None]
        lims = [t.torque_lim_unm for t in ts if t.torque_lim_unm is not None]
        lats = [t.lc_latency_us for t in ts if t.lc_latency_us is not None]
        ceiling(r, max(bases) if bases else None, min(lims) if lims else None, max(lats) if lats else None)
        out.append(r)
    out.sort(key=lambda r: -r.n)
    return out


# ------------------------------------------------------------------ output


def report(results: list[Result], problems: list[str] = ()) -> str:
    lines = []
    if not results:
        lines.append("No trial combinations in these runs.")
    for r in results:
        lines.append(f"Final-turn stop rise, {r.group.text()}:")
        lines.append(f"  {r.n} turns met no stop, {r.opened} met the stop.")
        if r.limit_unm is None:
            lines.append(f"  No limit: {r.why_none}. fin_stop_unm stays as it is.")
            continue
        unit = "µN·m" if r.box_cox is None else "on the transformed scale (rise ÷ its geometric mean)"
        lines.append(f"  Normal: {r.normal_text()}.")
        lines.append(f"  Mean {r.mean:.4g}, standard deviation {r.sd:.4g} {unit}; k1 {r.k1:.3f} "
                     f"(N {r.n}, coverage {COVERAGE:.5f}, confidence {CONFIDENCE}).")
        lines.append(f"  Upper tolerance limit: {r.limit_unm / 1000:.3f} mN·m. Set fin_stop_unm to {r.limit_unm}.")
        if r.ceiling_ok is False:
            lines.append(f"  Do not set it yet: {r.ceiling_why}.")
        else:
            lines.append(f"  Room below the torque limit: {r.ceiling_why}.")
        lines.append("  Check the normal probability plot before you set it (ISO 5479 4.2).")
    for p in problems:
        lines.append(f"Not read: {p}")
    return "\n".join(lines)


def write_turns(turns: list[Turn], path: Path) -> None:
    with open(path, "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["source", "run", "s", "ph", "n", "opened", "peak_unm", "base_unm", "watch_mnps", "grad",
                    "run_cur_ma", "torque_lim_unm", "lc_latency_us"])
        for t in turns:
            w.writerow([t.source, t.run, t.s, t.ph, " ".join(str(x) for x in t.n), int(t.opened), t.peak_unm,
                        t.base_unm, t.group.watch_mnps, t.group.grad, t.group.run_cur_ma, t.torque_lim_unm,
                        t.lc_latency_us])


def plot(r: Result, path: Path) -> None:
    """The normal probability plot of one group (ISO 5479 5.2), with the
    Box-Cox values beside it when the limit used them."""
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    x = np.sort(np.asarray(r.peaks_unm, dtype=float))
    q = plotting_positions(len(x))
    panels = [("Logged rises", x / 1000, "Rise above the baseline, mN·m")]
    if r.box_cox is not None:
        panels.append((f"Box-Cox, lambda {r.box_cox:.2f}", np.sort(special.boxcox(x / geometric_mean(x), r.box_cox)),
                       "Transformed rise"))
    fig, axes = plt.subplots(1, len(panels), figsize=(5 * len(panels), 4), squeeze=False)
    for ax, (title, v, label) in zip(axes[0], panels):
        ax.plot(v, q, "o", ms=4)
        slope, icept = np.polyfit(v, q, 1)
        ax.plot(v, slope * v + icept, "-", lw=1)
        ax.set_title(title)
        ax.set_xlabel(label)
        ax.set_ylabel("Normal quantile")
    if r.limit_unm is not None:
        axes[0][0].axvline(r.limit_unm / 1000, ls="--", lw=1, color="k")
        axes[0][0].annotate(f"limit {r.limit_unm / 1000:.2f}", (r.limit_unm / 1000, q[0]), rotation=90,
                            va="bottom", ha="right", fontsize=8)
    fig.suptitle(r.group.text(), fontsize=9)
    fig.tight_layout()
    fig.savefig(path, dpi=150)
    plt.close(fig)


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser(prog="python -m safecracker_dashboard.stop_rise",
                                description="Final-turn stop rise (fin_stop_unm) from logged Final turns")
    p.add_argument("paths", nargs="*", default=["~/safecracker-runs"],
                   help="run files, run folders or folders holding them (default ~/safecracker-runs): the runs of one lock")
    p.add_argument("--out", help="folder for turns.csv and the normal probability plots")
    a = p.parse_args(argv)
    turns, problems = collect([Path(x) for x in a.paths])
    results = analyse(turns)
    print(report(results, problems))
    if a.out:
        out = Path(a.out).expanduser()
        out.mkdir(parents=True, exist_ok=True)
        write_turns(turns, out / "turns.csv")
        for i, r in enumerate(results, 1):
            if r.peaks_unm:
                plot(r, out / f"normal-plot-{i}.png")
        print(f"Wrote {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
