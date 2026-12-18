#!/usr/bin/env python3
"""Compare a baseline and a candidate 'lvp' capture against the criteria LP0-LP4 of docs/verification/display/lvgl-psram.md.

Usage: lvgl_psram_compare.py <base.log> <candidate.log>
Heap lines are assigned to the mode/page of the latest refresh line. Steady free heap = median of the 1 Hz samples
after the first 60 s of uptime. Refresh figures are for full-panel refreshes (466*466 pixels), render_start_cb to
monitor_cb, in microseconds. Prints raw numbers; the verdict column applies the accepted thresholds.
"""
import re, statistics, sys

FULL = 466 * 466
NAMES = {(0, 0): "Telemetry:Health", (0, 1): "Telemetry:Riding", (0, 2): "Telemetry:Tuning", (1, -1): "SpeedRpm",
         (2, -1): "Hybrid", (3, -1): "Navigation", (4, -1): "Codes"}
R = re.compile(r"lvp=refresh mode=(\d+) page=(\d+) pixels=(\d+) us=(-?\d+)")
H = re.compile(r"lvp=heap (.*)")

def pct(v, p):
    s = sorted(v); return s[min(len(s) - 1, int(round(p / 100 * (len(s) - 1))))]

def load(path):
    g, tag, last = {}, None, {}
    for line in open(path, errors="replace"):
        m = R.search(line)
        if m:
            mode, page, px, us = map(int, m.groups())
            tag = (mode, page if mode == 0 else -1)
            d = g.setdefault(tag, {"us": [], "free": [], "min": [], "largest": [], "dmin": [], "psmin": []})
            if px >= FULL: d["us"].append(us)
            continue
        m = H.search(line)
        if m:
            f = {k: int(v) for k, v in (kv.split("=") for kv in m.group(1).split())}
            last = f
            if tag is None: continue
            d = g.setdefault(tag, {"us": [], "free": [], "min": [], "largest": [], "dmin": [], "psmin": []})
            if f["us"] > 60_000_000: d["free"].append(f["free"])
            d["min"].append(f["min"]); d["largest"].append(f["largest"]); d["dmin"].append(f["dmin"]); d["psmin"].append(f["psmin"])
    return g, last

def main(base, cand):
    gb, lb = load(base); gc, lc = load(cand)
    print(f"base={base}\ncand={cand}")
    print(f"LP0 counters (last heap line): base ps_alloc={lb.get('ps_alloc')} cand ps_alloc={lc.get('ps_alloc')} "
          f"ps_realloc={lc.get('ps_realloc')} fb_alloc={lc.get('fb_alloc')} fb_realloc={lc.get('fb_realloc')}")
    allb, allc = [], []
    print("group | steady free med base/cand (delta) | lifetime min base/cand | largest min b/c | dma min b/c | "
          "full refresh us median b/c (%) p95 b/c (%) max b/c")
    for tag in sorted(set(gb) & set(gc)):
        b, c = gb[tag], gc[tag]
        allb += b["us"]; allc += c["us"]
        if not b["us"] or not c["us"] or not b["free"] or not c["free"]: continue
        mb, mc = statistics.median(b["us"]), statistics.median(c["us"])
        pb, pc = pct(b["us"], 95), pct(c["us"], 95)
        fb, fc = statistics.median(b["free"]), statistics.median(c["free"])
        print(f"{NAMES.get(tag, tag)} | {fb:.0f}/{fc:.0f} ({fc - fb:+.0f}) | {min(b['min'])}/{min(c['min'])} | "
              f"{min(b['largest'])}/{min(c['largest'])} | {min(b['dmin'])}/{min(c['dmin'])} | "
              f"{mb:.0f}/{mc:.0f} ({100 * (mc / mb - 1):+.1f}%) {pb}/{pc} ({100 * (pc / pb - 1):+.1f}%) {max(b['us'])}/{max(c['us'])}")
    mb, mc = statistics.median(allb), statistics.median(allc)
    pb, pc = pct(allb, 95), pct(allc, 95)
    print(f"ALL | refresh median {mb:.0f}/{mc:.0f} ({100 * (mc / mb - 1):+.1f}%) p95 {pb}/{pc} ({100 * (pc / pb - 1):+.1f}%) "
          f"max {max(allb)}/{max(allc)} (2x base max = {2 * max(allb)})")

if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
