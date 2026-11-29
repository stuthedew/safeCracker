"""ECharts options for the reading plot, the live trace and the contact graph.

Debug view decisions (Live sensor debug view doc, approved 28 Nov 2026):
every sample drawn up to 1,024 points, limits drawn with their values,
states marked by line style and words rather than new colours.
"""
from __future__ import annotations

import bisect

from .. import analysis
from ..robot import Reading, Robot

MAX_POINTS = 1024
TRACE_S = 30.0  # live trace window (Foxglove's default, debug view doc)
PHASES = {2: "Contact region", 4: "Mapping", 5: "Narrowing"}
PHASE_NAMES = {**PHASES, 6: "Wheel identification"}  # the contact graph draws PHASES only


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


def trace_options(robot: Robot) -> dict:
    rows = robot.samples
    if not rows:
        return {"series": []}
    us_now = rows[-1][1]
    lo = bisect.bisect_left([r[1] for r in rows[-int(80 * TRACE_S * 1.2):]], us_now - TRACE_S * 1e6)
    window = rows[-int(80 * TRACE_S * 1.2):][lo:]
    torque, dial = [], []
    use_number = robot.number(window[-1][3]) is not None
    for s in window:
        t = round((s[1] - us_now) / 1e6, 3)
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
        "tooltip": {"trigger": "axis"},
        "grid": [{"left": 64, "right": 24, "top": 16, "height": "40%"},
                 {"left": 64, "right": 24, "top": "60%", "bottom": 40}],
        "xAxis": [{"type": "value", "min": -TRACE_S, "max": 0, "gridIndex": 0, "axisLabel": {"show": False}},
                  {"type": "value", "min": -TRACE_S, "max": 0, "gridIndex": 1, "name": "Seconds before now",
                   "nameLocation": "middle", "nameGap": 26}],
        "yAxis": [_base_axis("Torque (mN·m)", gridIndex=0, nameGap=44),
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
    positions, low_points = robot.positions[p_from:], robot.low_points[lp_from:]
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
        if e.get("ok") and p_from <= i < len(robot.positions):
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
