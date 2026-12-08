"""ECharts options for the reading plot, the live trace and the contact graph.

Debug view decisions (Live sensor debug view doc, approved 28 Nov 2026):
every sample drawn up to 1,024 points, limits drawn with their values,
states marked by line style and words rather than new colours.
"""
from __future__ import annotations

import bisect

import numpy as np

from .. import analysis
from ..protocol import F_BAD
from ..review import OVERVIEW_POINTS, lttb
from ..robot import Reading, Robot

MAX_POINTS = 1024
TRACE_S = 30.0  # live trace window (Foxglove's default, debug view doc)
PHASES = {2: "Contact region", 4: "Mapping", 5: "Narrowing"}
PHASE_NAMES = {**PHASES, 6: "Wheel identification", 0: "Manual"}  # the contact graph draws PHASES only


def _thin(rows: list, limit: int) -> list:
    if len(rows) <= limit:
        return rows
    step = len(rows) / limit
    return [rows[int(i * step)] for i in range(limit)]


def _base_axis(name: str, **kw) -> dict:
    return {"type": "value", "name": name, "nameLocation": "middle", "nameGap": 30, "scale": True, **kw}


def fmt_cp(lap: dict, bp: float) -> str:
    return f"{lap['cp']:.3f}" if lap.get("cp") is not None else f"{bp:.3f}°"


def fmt_robot(r: Reading) -> str:
    return f"{r.robot_cp:.3f}" if r.robot_cp is not None else f"{r.detail['x']:.3f}°"


def x_mapper(robot: Robot, rows: list[tuple]):
    """Angle in degrees to the plot's x: dial numbers when the dial zero is
    known (unwrapped, so a reading over 0 does not jump), else degrees."""
    grad, sign = robot.grad, robot.setting("dial_sign") or 1
    n0 = robot.number(rows[0][3]) if rows else None
    if n0 is None or not grad:
        return (lambda a: a), "Dial angle (°)"
    a0 = rows[0][3]
    return (lambda a: n0 + (a - a0) * sign * grad / 360), "Dial number"


def baseline_counts(rows: list[tuple]) -> float | None:
    """Mean load cell counts over the first 1° of travel (the robot's own
    baseline for a reading's stop rise, firmware/README.md `read`)."""
    if not rows:
        return None
    a0 = rows[0][3]
    first = [r[4] for r in rows if abs(r[3] - a0) <= 1.0]
    return sum(first) / len(first) if first else None


def reading_options(robot: Robot, r: Reading | None) -> dict:
    per = robot.setting("lc_cnt_per_mnm")
    if r is None or not per:
        return {"title": {"text": "No reading chosen", "left": "center", "top": "middle",
                          "textStyle": {"fontSize": 14, "fontWeight": "normal"}},
                "xAxis": {"show": False}, "yAxis": {"show": False}, "series": []}
    rows = robot.samples_between(r.s0, r.s1, r.epoch)
    if not rows:
        return {"title": {"text": "The samples of this reading are no longer kept in memory; "
                                  "they are in samples.csv", "left": "center", "top": "middle",
                          "textStyle": {"fontSize": 13, "fontWeight": "normal"}}, "series": []}
    xmap, xname = x_mapper(robot, rows)
    d = r.detail or {}
    base = d.get("base", baseline_counts(rows) or rows[0][4])  # the robot's own baseline when sent
    shown = _thin(rows, MAX_POINTS)
    pts = [[round(xmap(s[3]), 4), round((s[4] - base) / per, 4)] for s in shown]
    lap = r.laptop or {}
    marks = []
    if "x" in d:
        marks.append({"xAxis": round(xmap(d["x"]), 3), "lineStyle": {"type": "solid"},
                      "label": {"formatter": f"Robot {fmt_robot(r)}", "position": "start"}})
    elif r.robot_cp is not None and xname == "Dial number":
        n0 = pts[0][0]
        cp = r.robot_cp
        cp += round((n0 - cp) / (robot.grad or 100)) * (robot.grad or 100)  # same turn as the plot
        marks.append({"xAxis": round(cp, 3), "lineStyle": {"type": "solid"},
                      "label": {"formatter": f"Robot {r.robot_cp:.3f}", "position": "start"}})
    series = [{"name": "Samples", "type": "line", "data": pts, "showSymbol": True, "symbolSize": 3,
               "lineStyle": {"width": 1}, "animation": False, "z": 2,
               "markLine": {"symbol": "none", "silent": True, "data": marks}}]
    trig_a = next((s[3] for s in rows if s[0] == d.get("trig")), None)
    if "x" in d:
        # The robot's two lines: free-running up to the contact angle, rising
        # from it to the sample that reached the stop rise ('-' breaks the line).
        x, a0 = d["x"], rows[0][3]
        a1 = trig_a if trig_a is not None else rows[-1][3]

        def y(level: int, slope: int, a: float) -> float:
            return round((level + slope * (a - x) - base) / per, 4)
        series.append({"name": "Robot fit", "type": "line", "showSymbol": False, "animation": False, "z": 3,
                       "lineStyle": {"width": 1.5},
                       "data": [[round(xmap(a0), 4), y(d["lf"], d["mf"], a0)],
                                [round(xmap(x), 4), y(d["lf"], d["mf"], x)],
                                [round(xmap(x), 4), "-"],
                                [round(xmap(x), 4), y(d["lr"], d["mr"], x)],
                                [round(xmap(a1), 4), y(d["lr"], d["mr"], a1)]]})
    if trig_a is not None:
        marks.append({"xAxis": round(xmap(trig_a), 3), "lineStyle": {"type": "dotted"},
                      "label": {"formatter": "Stop rise reached", "position": "insideEndTop"}})
    resid = []
    if lap.get("status") == "ok":
        x0, x1, bp = lap["x0"], lap["x1"], lap["bp_deg"]
        line = [[round(xmap(a), 4), round((analysis.line_at(lap, a) - base) / per, 4)] for a in (x0, bp, x1)]
        series.append({"name": "Laptop fit", "type": "line", "data": line, "showSymbol": False,
                       "lineStyle": {"type": "dashed", "width": 1.5}, "animation": False, "z": 3,
                       "markLine": {"symbol": "none", "silent": True, "lineStyle": {"type": "dashed"},
                                    "data": [{"xAxis": round(xmap(bp), 3),
                                              "label": {"formatter": f"Laptop {fmt_cp(lap, bp)}",
                                                        "position": "end"}}]}})
        resid = [[round(xmap(s[3]), 4), round((s[4] - analysis.line_at(lap, s[3])) / per, 4)] for s in shown]
    stop = robot.setting("rd_stop_unm")
    if stop:
        # The robot stops on the size of the change, either way (|raw - base|).
        sign = -1 if pts[-1][1] < 0 else 1
        series[0]["markLine"]["data"].append({"yAxis": sign * stop / 1000, "lineStyle": {"type": "dotted"},
                                              "label": {"formatter": f"Stop rise {stop / 1000:g} mN·m",
                                                        "position": "insideStartTop"}})
    a0 = rows[0][3]
    one = [s[3] for s in rows if abs(s[3] - a0) <= 1.0]
    areas = []
    if one:
        areas.append([{"xAxis": round(xmap(one[0]), 3), "name": "Baseline, first 1°"},
                      {"xAxis": round(xmap(one[-1]), 3)}])
    if trig_a is not None and rows[-1][0] > d["trig"]:
        areas.append([{"xAxis": round(xmap(trig_a), 3), "name": "Confirmation travel",
                       "label": {"position": "insideBottom"}},
                      {"xAxis": round(xmap(rows[-1][3]), 3)}])
    if areas:
        series[0]["markArea"] = {"silent": True, "itemStyle": {"opacity": 0.12}, "data": areas}
    series.append({"name": "Residual", "type": "scatter", "data": resid, "symbolSize": 3, "xAxisIndex": 1,
                   "yAxisIndex": 1, "animation": False})
    return {
        "animation": False,
        "legend": {"top": 0, "data": ["Samples", "Robot fit", "Laptop fit"]},
        "tooltip": {"trigger": "axis", "axisPointer": {"type": "cross"}},
        "grid": [{"left": 64, "right": 24, "top": 32, "height": "58%"},
                 {"left": 64, "right": 24, "top": "76%", "bottom": 44}],
        "xAxis": [_base_axis("", gridIndex=0, axisLabel={"show": False}),
                  _base_axis(xname, gridIndex=1)],
        "yAxis": [_base_axis("Change from baseline (mN·m)", gridIndex=0, nameGap=44),
                  _base_axis("Residual", gridIndex=1, nameGap=44, splitNumber=2)],
        "axisPointer": {"link": [{"xAxisIndex": "all"}]},
        "series": series,
    }


RATE_S = 10.0  # the HX711's sample rate check counts 10 s (docs/firmware/sensors.md, on-target check 1)


def sample_rate_text(window: list) -> str:
    """Samples a second over the newest 10 s, from the robot's sample
    numbers and its clock, and the bad samples among them (flag 4).
    Numbers that never arrived still count, because the chip took them."""
    us_now = window[-1][1]
    recent = [r for r in window if r[1] >= us_now - RATE_S * 1e6]
    bad = sum(1 for r in recent if r[5] & F_BAD)
    span = (recent[-1][1] - recent[0][1]) / 1e6
    if len(recent) < 2 or span <= 0:
        return ""
    rate = (recent[-1][0] - recent[0][0]) / span
    return f"{rate:.1f} samples/s over the last {span:.0f} s, {bad} bad"


def trace_options(robot: Robot) -> dict:
    rows = robot.samples
    if not rows:
        return {"series": []}
    us_now = rows[-1][1]
    lo = bisect.bisect_left([r[1] for r in rows[-int(80 * TRACE_S * 1.2):]], us_now - TRACE_S * 1e6)
    window = rows[-int(80 * TRACE_S * 1.2):][lo:]
    torque, dial = [], []
    use_number = robot.number(window[-1][3]) is not None
    # Before the load cell is calibrated there is no torque to draw, so the
    # trace draws the counts, as the fit table does without a scale. The
    # breadboard checks (docs/breadboard-wiring.md, stage 1) need them.
    counts = robot.torque_mnm(window[-1][4]) is None
    for s in window:
        t = round((s[1] - us_now) / 1e6, 3)
        if counts:
            torque.append([t, s[4]])
            continue
        tq = robot.torque_mnm(s[4])
        torque.append([t, None if tq is None else round(tq, 4)])
        d = robot.number(s[3]) if use_number else s[3]
        dial.append([t, None if d is None else round(d, 3)])
    s_lo = window[0][0]
    marks = []
    for e in list(robot.events)[-80:]:
        s = e.get("s")
        if s is None or s < s_lo:
            continue
        i = bisect.bisect_left(window, (s,))
        if i >= len(window):
            continue
        t = round((window[i][1] - us_now) / 1e6, 3)
        code = e.get("code")
        if code == "fit":  # same sample as its reading's mark
            continue
        text = e.get("name") if code == "state" else (f"{e.get('side', '')} {e.get('fit', '')}".strip()
                                                         if code == "reading" else code)
        marks.append({"xAxis": t, "label": {"formatter": text, "rotate": 90, "fontSize": 10}})
    return {
        "animation": False,
        "title": {"text": sample_rate_text(window), "right": 24, "top": 0,
                  "textStyle": {"fontSize": 12, "fontWeight": "normal"}},
        "tooltip": {"trigger": "axis"},
        "grid": [{"left": 72 if counts else 64, "right": 24, "top": 24, "height": "38%"},
                 {"left": 72 if counts else 64, "right": 24, "top": "60%", "bottom": 40}],
        "xAxis": [{"type": "value", "min": -TRACE_S, "max": 0, "gridIndex": 0, "axisLabel": {"show": False}},
                  {"type": "value", "min": -TRACE_S, "max": 0, "gridIndex": 1, "name": "Seconds before now",
                   "nameLocation": "middle", "nameGap": 26}],
        "yAxis": [_base_axis("Load cell (counts, not calibrated)" if counts else "Torque (mN·m)",
                             gridIndex=0, nameGap=58 if counts else 44),
                  _base_axis("Dial number" if use_number else "Dial angle (°)", gridIndex=1, nameGap=44)],
        "axisPointer": {"link": [{"xAxisIndex": "all"}]},
        "series": [
            {"name": "Torque", "type": "line", "data": torque, "showSymbol": False, "lineStyle": {"width": 1},
             "animation": False, "markLine": {"symbol": "none", "silent": True,
                                              "lineStyle": {"type": "dotted", "opacity": 0.6}, "data": marks}},
            {"name": "Dial", "type": "line", "data": dial, "showSymbol": False, "xAxisIndex": 1, "yAxisIndex": 1,
             "lineStyle": {"width": 1}, "animation": False},
        ],
    }


LEFT = "#9aa5ad"  # mock-up contact graph: neutral grey left, the theme's first chart colour right
SYMBOLS = {2: "diamond", 4: "circle", 5: "triangle"}


def contact_options(robot: Robot, palette: list[str]) -> dict:
    """Contact points by position: colour gives the side, the marker the phase
    (mock-up v25: markers named after the phases). Colours come from the iX
    chart palette; red and amber stay for alarms and holds (HMI rules)."""
    RIGHT, WIDTH = palette[0], palette[2]
    grad = robot.grad or 100
    p_from, lp_from = robot.mapping_from  # the wheel now searched (phase 7 maps again)
    p_to, lp_to = getattr(robot, "mapping_to", (None, None))  # a stored run draws each round apart
    positions, low_points = robot.positions[p_from:p_to], robot.low_points[lp_from:lp_to]
    series = []
    for ph in PHASES:
        pos = [p for p in positions if p.get("ph") == ph]
        if not pos:
            continue
        sym = SYMBOLS[ph]
        for name, key, color in (("Left contact", "left", LEFT), ("Right contact", "right", RIGHT)):
            series.append({"name": name, "type": "line", "data": [[p["pos"], p[key]] for p in pos],
                           "symbol": sym, "symbolSize": 6, "itemStyle": {"color": color},
                           "lineStyle": {"width": 1, "color": color}, "animation": False})
        series.append({"name": "Width", "type": "line", "xAxisIndex": 1, "yAxisIndex": 1, "symbol": sym,
                       "symbolSize": 6, "itemStyle": {"color": WIDTH}, "lineStyle": {"width": 1, "color": WIDTH},
                       "animation": False,
                       "data": [[p["pos"], round(p["right"] - p["left"], 3)] for p in pos]})
    marks = []
    for lp in low_points:
        if lp.get("n") is None:
            continue
        gate = lp.get("ph") == 5
        marks.append({"xAxis": lp["n"], "lineStyle": {"type": "solid" if gate else "dashed"},
                      "label": {"formatter": f"{'Gate' if gate else 'Low point'} {lp['n']}",
                                "position": "end" if gate else "insideStartTop"}})
    # Where the run went on after a resume: the first position read after it.
    for e in robot.resumes:
        i = e["pos_index"]
        if e.get("ok") and p_from <= i < (p_to if p_to is not None else len(robot.positions)):
            marks.append({"xAxis": robot.positions[i]["pos"], "lineStyle": {"type": "dotted"},
                          "label": {"formatter": "Resumed", "position": "insideStartBottom"}})
    high = [lp["high"] for lp in low_points if lp.get("ph") == 4 and lp.get("high") is not None]
    width_series = next((x for x in series if x.get("xAxisIndex") == 1), None)
    if width_series is not None:
        data = [*marks]
        if high:
            data.append({"yAxis": high[-1], "lineStyle": {"type": "dotted"},
                         "label": {"formatter": f"High level {high[-1]}", "position": "insideEndTop"}})
        width_series["markLine"] = {"symbol": "none", "silent": True, "data": data}
    return {
        "animation": False,
        "legend": {"top": 0, "data": ["Left contact", "Right contact", "Width"]},
        "tooltip": {"trigger": "axis"},
        "grid": [{"left": 56, "right": 24, "top": 40, "height": "42%"},
                 {"left": 56, "right": 24, "top": "66%", "bottom": 40}],
        "xAxis": [{"type": "value", "min": 0, "max": grad, "gridIndex": 0, "axisLabel": {"show": False}},
                  {"type": "value", "min": 0, "max": grad, "gridIndex": 1, "name": "Position (number dialed)",
                   "nameLocation": "middle", "nameGap": 26}],
        "yAxis": [_base_axis("Contact point", gridIndex=0, nameGap=40),
                  _base_axis("Width", gridIndex=1, nameGap=40, splitNumber=3)],
        "axisPointer": {"link": [{"xAxisIndex": "all"}]},
        "series": series,
    }


# ---------------------------------------------------------------- stored runs

# A circle with a cross in it: the mock-up's mark for a rejected reading on
# the whole-run overview (v45). ECharts takes an SVG path as a symbol.
REJECTED = ("path://M12,1A11,11,0,1,1,1,12A11,11,0,0,1,12,1ZM12,3A9,9,0,1,0,21,12A9,9,0,0,0,12,3Z"
            "M7.4,6L12,10.6L16.6,6L18,7.4L13.4,12L18,16.6L16.6,18L12,13.4L7.4,18L6,16.6L10.6,12L6,7.4Z")
TRACE_WINDOW_S = TRACE_S  # the detail under the overview: 30 s, as the live trace


def _spans(t, mask) -> list[tuple[float, float]]:
    """Time spans where mask is true, from the first to the last sample."""
    return [(float(t[a]), float(t[b])) for a, b in _spans_idx(mask)]


def _broken(t, y, mask, limit: int) -> list:
    """Points where mask is true, with a break ('-') between spans, thinned."""
    out = []
    for a, b in _spans_idx(mask, t):
        xs, ys = lttb(t[a:b + 1], y[a:b + 1], max(3, limit * (b - a + 1) // max(1, int(mask.sum()))))
        if out:
            out.append([round(float(xs[0]), 3), "-"])
        out += [[round(float(x), 3), round(float(v), 4)] for x, v in zip(xs, ys)]
    return out


GAP_S = 1.0  # no sample for this long: the line breaks (the robot stored none, as in a hold)


def _spans_idx(mask, t=None) -> list[tuple[int, int]]:
    """First and last index of each run of true values; with `t`, a run
    also ends where the time jumps by more than GAP_S between two of them."""
    idx = np.flatnonzero(mask)
    if not len(idx):
        return []
    cut = np.diff(idx) > 1
    if t is not None:
        cut |= np.diff(t[idx]) > GAP_S
    ends = np.flatnonzero(cut)
    starts = np.concatenate(([0], ends + 1))
    stops = np.concatenate((ends, [len(idx) - 1]))
    return [(int(idx[a]), int(idx[b])) for a, b in zip(starts, stops)]


def _mark_lines(marks: list[dict], t0: float, t1: float, rotate: bool) -> list[dict]:
    out = []
    for mk in marks:
        if not t0 <= mk["t"] <= t1:
            continue
        m, code = mk["msg"], mk["code"]
        if code == "fault":
            text, style = f"Fault: {m.get('fault')}", {"type": "solid", "width": 1.5}
        elif code == "boot":
            text, style = "Robot started", {"type": "solid"}
        elif code == "run_resume":
            if not m.get("ok"):
                continue
            text, style = "Resumed", {"type": "dotted"}
        elif code == "state" and rotate:
            text, style = m.get("name"), {"type": "dotted", "opacity": 0.6}
        elif code == "reading" and rotate:
            text, style = f"{m.get('side', '')} {m.get('fit', '')}".strip(), {"type": "dotted", "opacity": 0.6}
        else:
            continue
        lab = {"formatter": text, "fontSize": 10}
        if rotate:
            lab["rotate"] = 90
        out.append({"xAxis": round(mk["t"], 3), "lineStyle": style, "label": lab})
    return out


def overview_options(rv, tl: dict, marks: list[dict], window: tuple[float, float] | None) -> dict:
    """The whole stored run (debug view design, "Replaying stored runs":
    an overview of the whole recording with a box where the detail sits,
    Orlob et al. 2026; mock-up v45): load and dial against robot time,
    thinned to OVERVIEW_POINTS with lttb; the fault window's samples, which
    the robot did not store live, drawn apart; a crossed circle at each
    rejected reading. Click a point to show its 30 s below."""
    t = tl["t"]
    if not len(t):
        return {"title": {"text": "This run file holds no samples", "left": "center", "top": "middle",
                          "textStyle": {"fontSize": 13, "fontWeight": "normal"}}, "series": []}
    live = ~tl["window"]
    series = []
    for grid, key in ((0, "load"), (1, "dial")):
        y = tl[key]
        name = ("Torque" if tl["torque"] else "Load cell") if grid == 0 else "Dial"
        series.append({"name": name, "type": "line", "xAxisIndex": grid, "yAxisIndex": grid, "showSymbol": False,
                       "lineStyle": {"width": 1}, "animation": False, "triggerLineEvent": True,
                       "data": _broken(t, y, live, OVERVIEW_POINTS)})
        if tl["window"].any():
            series.append({"name": "Fault window", "type": "line", "xAxisIndex": grid, "yAxisIndex": grid,
                           "showSymbol": False, "animation": False, "triggerLineEvent": True,
                           "itemStyle": {"color": LEFT}, "lineStyle": {"width": 1.5, "type": "dotted", "color": LEFT},
                           "data": _broken(t, y, tl["window"], OVERVIEW_POINTS // 2)})
    top = series[0]
    top["markLine"] = {"symbol": "none", "silent": True, "data": _mark_lines(marks, 0, float(t[-1]), False)}
    areas = [[{"xAxis": round(a, 3), "name": "Fault window", "label": {"position": "insideTop", "fontSize": 10}},
              {"xAxis": round(b, 3)}] for a, b in _spans(t, tl["window"])]
    if window:
        areas.append([{"xAxis": round(window[0], 3), "name": "Shown below",
                       "label": {"position": "insideBottom", "fontSize": 10}}, {"xAxis": round(window[1], 3)}])
    top["markArea"] = {"silent": True, "itemStyle": {"opacity": 0.12}, "data": areas}
    rej = []
    for r in rv.readings:
        if r.robot_fit == "ok":
            continue
        tr = rv.t_of(tl, r.epoch, r.s1)
        if tr is None:
            continue
        i = int(np.searchsorted(t, tr))
        rej.append({"value": [round(tr, 3), round(float(tl["load"][min(i, len(t) - 1)]), 4)], "reading": r.n})
    if rej:
        series.append({"name": "Rejected reading", "type": "scatter", "symbol": REJECTED, "symbolSize": 12,
                       "data": rej, "z": 4, "animation": False})
    unit = " (mN·m)" if tl["torque"] else " (counts)"
    return {
        "animation": False,
        "legend": {"top": 0, "data": list(dict.fromkeys(s["name"] for s in series if s.get("xAxisIndex", 0) == 0))},
        "tooltip": {"trigger": "axis"},
        "grid": [{"left": 64, "right": 24, "top": 32, "height": "40%"},
                 {"left": 64, "right": 24, "top": "62%", "bottom": 40}],
        "xAxis": [{"type": "value", "min": 0, "max": round(float(t[-1]), 3), "gridIndex": 0,
                   "axisLabel": {"show": False}},
                  {"type": "value", "min": 0, "max": round(float(t[-1]), 3), "gridIndex": 1,
                   "name": "Robot time from the first sample (s)", "nameLocation": "middle", "nameGap": 26}],
        "yAxis": [_base_axis(("Torque" if tl["torque"] else "Load cell") + unit, gridIndex=0, nameGap=44),
                  _base_axis("Dial number" if tl["numbers"] else "Dial angle (°)", gridIndex=1, nameGap=44)],
        "axisPointer": {"link": [{"xAxisIndex": "all"}]},
        "series": series,
    }


def window_trace_options(tl: dict, marks: list[dict], t0: float, t1: float) -> dict:
    """Every sample of [t0, t1] of a stored run, as the live trace draws its
    last 30 s, with the fault window's samples apart."""
    t = tl["t"]
    lo, hi = np.searchsorted(t, [t0, t1 + 1e-9]) if len(t) else (0, 0)
    series = []
    for grid, key in ((0, "load"), (1, "dial")):
        for name, mask in (("Torque" if tl["torque"] else "Load cell", ~tl["window"][lo:hi]),
                           ("Fault window", tl["window"][lo:hi])):
            if grid == 1:
                name = "Dial" if name != "Fault window" else name
            if not mask.any():
                continue
            ts, ys = t[lo:hi], tl[key][lo:hi]
            data = []
            for a, b in _spans_idx(mask, ts):
                if data:
                    data.append([round(float(ts[a]), 3), "-"])
                data += [[round(float(x), 3), round(float(v), 4)] for x, v in zip(ts[a:b + 1], ys[a:b + 1])]
            series.append({"name": name, "type": "line", "xAxisIndex": grid, "yAxisIndex": grid, "data": data,
                           "showSymbol": False, "animation": False,
                           **({"itemStyle": {"color": LEFT},
                               "lineStyle": {"width": 1.5, "type": "dotted", "color": LEFT}}
                              if name == "Fault window" else {"lineStyle": {"width": 1}})})
    if series:
        series[0]["markLine"] = {"symbol": "none", "silent": True, "data": _mark_lines(marks, t0, t1, True)}
    unit = " (mN·m)" if tl["torque"] else " (counts)"
    return {
        "animation": False,
        "legend": {"top": 0, "data": list(dict.fromkeys(s["name"] for s in series if s["xAxisIndex"] == 0))},
        "tooltip": {"trigger": "axis"},
        "grid": [{"left": 64, "right": 24, "top": 32, "height": "38%"},
                 {"left": 64, "right": 24, "top": "62%", "bottom": 40}],
        "xAxis": [{"type": "value", "min": round(t0, 3), "max": round(t1, 3), "gridIndex": 0,
                   "axisLabel": {"show": False}},
                  {"type": "value", "min": round(t0, 3), "max": round(t1, 3), "gridIndex": 1,
                   "name": "Robot time from the first sample (s)", "nameLocation": "middle", "nameGap": 26}],
        "yAxis": [_base_axis(("Torque" if tl["torque"] else "Load cell") + unit, gridIndex=0, nameGap=44),
                  _base_axis("Dial number" if tl["numbers"] else "Dial angle (°)", gridIndex=1, nameGap=44)],
        "axisPointer": {"link": [{"xAxisIndex": "all"}]},
        "series": series,
    }
