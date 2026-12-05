"""Fuel-trim, loop-status and timing analysis of a board log (issue #127). Read-only on the log.

    python3 tools/obd/map_fit.py docs/evidence/2026-12-03-ride/20261203T203131Z-bike.log.gz
    python3 tools/obd/map_fit.py <log.txt> --json out.json

Parses the `OBD param ... q=valid ... raw=<hex>` lines of a console or SD log, decodes each PID from its raw
bytes with the standard SAE J1979 formulas (the same ones as firmware/include/mfd/obd.hpp), aligns the slower
PIDs to the engine-running samples by board time, and prints Markdown tables. It measures; it does not judge
the map. Interpretation belongs in docs/research/ecu-map-fit.md.

Alignment. Every PID is sampled on its own interval (see the poll table in obd_acquisition.hpp), so a trim
sample is paired with the nearest RPM, MAP, load, IAT and throttle samples within MAX_GAP_MS of it. A pair with
a missing partner is dropped from the tables that need it, and the count column always says how many samples
the cell holds.
"""
import argparse
import bisect
import gzip
import json
import math
import re
import statistics
import sys
from collections import Counter, defaultdict

PARAM = re.compile(r"OBD param pid=([0-9A-F]{4}) name=(\S+) q=(\w+) link=(\d+) t=(\d+) age=\d+ raw=([0-9A-F]+|-)")
MAX_GAP_MS = {"010C": 1500, "010B": 4000, "0104": 4000, "010F": 1500, "0111": 4000, "010E": 4000, "010D": 4000,
              "015C": 1500}
RUNNING_RPM = 400  # below this the engine is treated as stopped

RPM_EDGES = [0, 1200, 1600, 2000, 2500, 3000, 4000, 5000, 99999]
MAP_EDGES = [0, 30, 40, 50, 60, 70, 80, 90, 256]
IAT_EDGES = [-50, 15, 20, 25, 30, 35, 40, 99]


def byte(raw, i):
    return int(raw[2 * i:2 * i + 2], 16)


def decode(pid, raw):
    """Value of one PID from raw hex, or None. J1979 formulas; trims may carry a second byte (O2 voltage)."""
    if raw == "-" or len(raw) % 2:
        return None
    n = len(raw) // 2
    a = byte(raw, 0)
    if pid == "010C" and n == 2:
        return (a * 256 + byte(raw, 1)) / 4
    if pid in ("0106", "0107", "0108", "0109"):
        return (a - 128) * 100 / 128
    if pid in ("0105", "010F", "015C"):
        return a - 40
    if pid == "010B" or pid == "010D":
        return a
    if pid == "010E":
        return a / 2 - 64
    if pid in ("0104", "0111"):
        return a * 100 / 255
    return None


def parse(lines):
    """pid -> sorted [(t_ms, value_or_raw)] for valid samples on the only link seen; raw kept for 0103."""
    series = defaultdict(list)
    for line in lines:
        m = PARAM.search(line)
        if not m or m[3] != "valid":
            continue
        pid, raw, t = m[1], m[6], int(m[5])
        if pid == "0103":
            series[pid].append((t, raw))
        else:
            v = decode(pid, raw)
            if v is not None:
                series[pid].append((t, v))
    for pid in series:
        series[pid].sort(key=lambda s: s[0])
    return series


class Aligned:
    def __init__(self, series):
        self.s = series
        self.t = {pid: [x[0] for x in v] for pid, v in series.items()}

    def at(self, pid, t):
        """Nearest sample of `pid` to time t within the PID's gap limit, or None."""
        ts = self.t.get(pid)
        if not ts:
            return None
        i = bisect.bisect_left(ts, t)
        best = None
        for j in (i - 1, i):
            if 0 <= j < len(ts) and (best is None or abs(ts[j] - t) < abs(ts[best] - t)):
                best = j
        if best is None or abs(ts[best] - t) > MAX_GAP_MS.get(pid, 4000):
            return None
        return self.s[pid][best][1]


def edge_label(edges, i, unit=""):
    lo, hi = edges[i], edges[i + 1]
    if i == len(edges) - 2 and hi >= 99:
        return f">={lo}{unit}"
    return f"{lo}-{hi}{unit}"


def bin_of(edges, v):
    i = bisect.bisect_right(edges, v) - 1
    return min(max(i, 0), len(edges) - 2)


def stats(values):
    if not values:
        return None
    return {"n": len(values), "mean": statistics.fmean(values), "min": min(values), "max": max(values),
            "sd": statistics.pstdev(values) if len(values) > 1 else 0.0}


def grid(rows, key_fn, value_fn, row_edges, col_edges, fmt, min_n=1):
    """Markdown grid: rows = row_edges bins, columns = col_edges bins. Cell = fmt(values) once n >= min_n."""
    cells = defaultdict(list)
    for r in rows:
        k = key_fn(r)
        v = value_fn(r)
        if k is None or v is None:
            continue
        cells[k].append(v)
    return cells


def render_grid(cells, row_edges, col_edges, row_unit, col_unit, fmt, min_n=1, row_title="RPM", col_title="MAP"):
    head = "| " + row_title + " \\ " + col_title + " | " + " | ".join(
        edge_label(col_edges, j, col_unit) for j in range(len(col_edges) - 1)) + " |"
    out = [head, "|" + "---|" * (len(col_edges))]
    for i in range(len(row_edges) - 1):
        row = []
        for j in range(len(col_edges) - 1):
            vals = cells.get((i, j), [])
            row.append(fmt(vals) if len(vals) >= min_n else ("." if not vals else f"({len(vals)})"))
        out.append("| " + edge_label(row_edges, i, row_unit) + " | " + " | ".join(row) + " |")
    return "\n".join(out)


def analyse(series):
    al = Aligned(series)
    res = {}
    rpm = series.get("010C", [])
    run_t = [t for t, v in rpm if v >= RUNNING_RPM]
    res["span_s"] = (rpm[-1][0] - rpm[0][0]) / 1000 if rpm else 0
    res["running_samples"] = len(run_t)
    res["counts"] = {pid: len(v) for pid, v in sorted(series.items())}

    # Base rows: one per MAP sample while running (dwell weight = its interval, ~3 s), with aligned partners.
    base = []
    for t, mp in series.get("010B", []):
        r = al.at("010C", t)
        if r is None or r < RUNNING_RPM:
            continue
        base.append({"t": t, "rpm": r, "map": mp, "load": al.at("0104", t), "iat": al.at("010F", t),
                     "tps": al.at("0111", t), "adv": al.at("010E", t), "spd": al.at("010D", t),
                     "oil": al.at("015C", t)})
    res["base"] = base

    # Trim rows: one per STFT sample while running.
    trims = []
    for pid, bank in (("0106", 1), ("0108", 2)):
        for t, v in series.get(pid, []):
            r = al.at("010C", t)
            if r is None or r < RUNNING_RPM:
                continue
            trims.append({"t": t, "bank": bank, "stft": v, "ltft": al.at("0107" if bank == 1 else "0109", t),
                          "rpm": r, "map": al.at("010B", t), "load": al.at("0104", t), "iat": al.at("010F", t),
                          "tps": al.at("0111", t), "adv": al.at("010E", t), "oil": al.at("015C", t)})
    res["trims"] = trims
    return res


def md(res, series):
    out = []
    p = out.append
    base, trims = res["base"], res["trims"]
    al = Aligned(series)
    p("## Samples\n")
    p("| PID | valid samples |\n|---|---|")
    for pid, n in res["counts"].items():
        p(f"| {pid} | {n} |")
    p(f"\nLog span of RPM samples: {res['span_s']/60:.1f} min. Engine-running RPM samples (>= {RUNNING_RPM}): "
      f"{res['running_samples']}.\n")

    for name, vals in (("RPM", [b["rpm"] for b in base]), ("MAP kPa", [b["map"] for b in base]),
                       ("Load %", [b["load"] for b in base if b["load"] is not None]),
                       ("Throttle %", [b["tps"] for b in base if b["tps"] is not None]),
                       ("IAT degC", [b["iat"] for b in base if b["iat"] is not None]),
                       ("Oil degC", [b["oil"] for b in base if b["oil"] is not None]),
                       ("Speed km/h", [b["spd"] for b in base if b["spd"] is not None]),
                       ("Timing advance deg", [b["adv"] for b in base if b["adv"] is not None])):
        s = stats(vals)
        if s:
            p(f"- {name}: n={s['n']} min {s['min']:.1f}, mean {s['mean']:.1f}, max {s['max']:.1f}")
    p("")

    p("## Coverage: seconds spent, RPM x MAP (MAP samples, 3 s each)\n")
    cells = grid(base, lambda b: (bin_of(RPM_EDGES, b["rpm"]), bin_of(MAP_EDGES, b["map"])), lambda b: 3, RPM_EDGES,
                 MAP_EDGES, None)
    p(render_grid(cells, RPM_EDGES, MAP_EDGES, "", "", lambda v: f"{sum(v)}"))
    p("\nCells show seconds; `.` = never visited.\n")

    for bank in (1, 2):
        rows = [t for t in trims if t["bank"] == bank and t["map"] is not None]
        p(f"## Short-term fuel trim, bank {bank}: mean % (n), RPM x MAP\n")
        cells = grid(rows, lambda t: (bin_of(RPM_EDGES, t["rpm"]), bin_of(MAP_EDGES, t["map"])),
                     lambda t: t["stft"], RPM_EDGES, MAP_EDGES, None)
        p(render_grid(cells, RPM_EDGES, MAP_EDGES, "", "",
                      lambda v: f"{statistics.fmean(v):+.1f} ({len(v)})"))
        p("")
        p(f"### Bank {bank}: share of samples at exactly 0.0 % (an open-loop or held trim often reads 0; "
          f"hypothesis only)\n")
        cells = grid(rows, lambda t: (bin_of(RPM_EDGES, t["rpm"]), bin_of(MAP_EDGES, t["map"])),
                     lambda t: 1.0 if t["stft"] == 0 else 0.0, RPM_EDGES, MAP_EDGES, None)
        p(render_grid(cells, RPM_EDGES, MAP_EDGES, "", "",
                      lambda v: f"{100*statistics.fmean(v):.0f}% ({len(v)})"))
        p("")
        vals = [t["stft"] for t in rows]
        s = stats(vals)
        if s:
            q = sorted(vals)
            p(f"Bank {bank} STFT overall: n={s['n']} mean {s['mean']:+.2f} sd {s['sd']:.2f} min {s['min']:+.1f} "
              f"p5 {q[int(0.05*len(q))]:+.1f} p95 {q[int(0.95*len(q))-1]:+.1f} max {s['max']:+.1f}\n")

    p("## Long-term fuel trims\n")
    for pid in ("0107", "0109"):
        c = Counter(round(v, 1) for _, v in series.get(pid, []))
        p(f"- {pid}: " + (", ".join(f"{k:+.1f} % x{n}" for k, n in sorted(c.items())) or "none"))
    p("")

    p("## Fuel system status (0103), raw first byte\n")
    c = Counter(raw for _, raw in series.get("0103", []))
    names = {"0000": "off", "0100": "OL cold", "0200": "CL", "0400": "OL load/fuel cut", "0800": "OL fault",
             "1000": "CL fault"}
    rows3 = []
    for t, raw in series.get("0103", []):
        r = al.at("010C", t)
        mp = al.at("010B", t)
        if r is not None and mp is not None and r >= RUNNING_RPM:
            rows3.append({"rpm": r, "map": mp, "raw": raw})
    p(", ".join(f"`{k}` ({names.get(k, '?')}) x{n}" for k, n in sorted(c.items())) + "\n")
    p("Each 0103 sample with its aligned RPM and MAP (0103 is polled about once a minute, so this is sparse):\n")
    p("| raw | RPM | MAP kPa |\n|---|---|---|")
    for r in rows3:
        if r["raw"] != "0200":
            p(f"| {r['raw']} | {r['rpm']:.0f} | {r['map']:.0f} |")
    closed = sum(1 for r in rows3 if r["raw"] == "0200")
    p(f"\n(plus {closed} samples of `0200` closed loop that are not listed)\n")

    p("## Short-term trim and timing by intake air temperature\n")
    p("| IAT degC | n (MAP rows) | mean STFT1 % | mean STFT2 % | mean timing deg | mean MAP kPa | mean RPM |\n"
      "|---|---|---|---|---|---|---|")
    for i in range(len(IAT_EDGES) - 1):
        sel = [b for b in base if b["iat"] is not None and bin_of(IAT_EDGES, b["iat"]) == i]
        st = {bk: [t["stft"] for t in trims if t["bank"] == bk and t["iat"] is not None and
                   bin_of(IAT_EDGES, t["iat"]) == i] for bk in (1, 2)}
        if not sel and not st[1]:
            continue
        adv = [b["adv"] for b in sel if b["adv"] is not None]
        f = lambda v: f"{statistics.fmean(v):+.2f}" if v else "-"
        p(f"| {edge_label(IAT_EDGES, i)} | {len(sel)} | {f(st[1])} | {f(st[2])} | "
          f"{statistics.fmean(adv):.1f} | {statistics.fmean([b['map'] for b in sel]):.0f} | "
          f"{statistics.fmean([b['rpm'] for b in sel]):.0f} |" if adv else f"| {edge_label(IAT_EDGES, i)} | {len(sel)} | {f(st[1])} | {f(st[2])} | - | - | - |")
    p("")

    p("## Short-term trim by oil temperature (the only temperature the ECU reports; 0105 coolant is unsupported)\n")
    p("| oil degC | n STFT1 | mean STFT1 % | share 0.0 % | n STFT2 | mean STFT2 % | share 0.0 % |\n|---|---|---|---|---|---|---|")
    oil_edges = [-50, 40, 70, 90, 100, 110, 999]
    for i in range(len(oil_edges) - 1):
        cols = []
        for bk in (1, 2):
            v = [t["stft"] for t in trims if t["bank"] == bk and t["oil"] is not None and
                 bin_of(oil_edges, t["oil"]) == i]
            cols += [str(len(v)), f"{statistics.fmean(v):+.2f}" if v else "-",
                     f"{100*sum(1 for x in v if x == 0)/len(v):.0f}%" if v else "-"]
        if cols[0] != "0" or cols[3] != "0":
            p(f"| {edge_label(oil_edges, i)} | " + " | ".join(cols) + " |")
    p("")

    p("## Timing advance (010E), degrees before TDC: mean (min..max) (n), RPM x MAP\n")
    cells = grid(base, lambda b: (bin_of(RPM_EDGES, b["rpm"]), bin_of(MAP_EDGES, b["map"])),
                 lambda b: b["adv"], RPM_EDGES, MAP_EDGES, None)
    p(render_grid(cells, RPM_EDGES, MAP_EDGES, "", "",
                  lambda v: f"{statistics.fmean(v):.1f} ({min(v):.1f}..{max(v):.1f}) ({len(v)})"))
    p("")

    # Spread of timing inside one cell with enough samples: a first look at whether anything varies.
    p("## Timing advance spread inside well-populated cells\n")
    p("| RPM bin | MAP bin | n | min | max | sd |\n|---|---|---|---|---|---|")
    for (i, j), v in sorted(cells.items()):
        if len(v) >= 15:
            s = stats(v)
            p(f"| {edge_label(RPM_EDGES, i)} | {edge_label(MAP_EDGES, j)} | {s['n']} | {s['min']:.1f} | "
              f"{s['max']:.1f} | {s['sd']:.2f} |")
    p("")

    p("## Throttle position (0111) vs MAP: top of the ride\n")
    top = sorted((b for b in base if b["tps"] is not None), key=lambda b: -b["tps"])[:8]
    p("| TPS % | MAP kPa | RPM | load % | timing deg |\n|---|---|---|---|---|")
    for b in top:
        p(f"| {b['tps']:.1f} | {b['map']:.0f} | {b['rpm']:.0f} | "
          f"{b['load'] if b['load'] is None else round(b['load'], 1)} | {b['adv']} |")
    p("")
    return "\n".join(out)


def open_log(path):
    if path.endswith(".gz"):
        return gzip.open(path, "rt", errors="replace")
    return open(path, errors="replace")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("log")
    ap.add_argument("--json", help="also write the aligned rows to this file")
    args = ap.parse_args(argv)
    with open_log(args.log) as f:
        series = parse(f)
    res = analyse(series)
    print(md(res, series))
    if args.json:
        with open(args.json, "w") as f:
            json.dump({"base": res["base"], "trims": res["trims"]}, f)
    return 0


if __name__ == "__main__":
    sys.exit(main())
