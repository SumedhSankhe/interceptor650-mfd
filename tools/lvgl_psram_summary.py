#!/usr/bin/env python3
"""Summarise 'lvp' log lines (firmware MFD_HEAP_REFRESH_LOG, docs/verification/display/lvgl-psram.md) per gen3 mode and page.

Usage: lvgl_psram_summary.py <log>... [--csv out.csv]
Each heap line is tagged with the mode and page of the most recent refresh line before it. The heap minima are the
firmware's lifetime minima (they never rise), so the per-group figure is the smallest lifetime minimum seen in the
group, and 'largest' is the smallest largest-block seen. Refresh times are render_start_cb to monitor_cb, in us.
A full-panel refresh is 466*466 = 217,156 pixels.
"""
import re, statistics, sys, csv

FULL = 466 * 466
MODES = ["Telemetry", "SpeedRpm", "Hybrid", "Navigation", "Codes"]
PAGES = ["Health", "Riding", "Tuning"]
REFRESH = re.compile(r"lvp=refresh mode=(\d+) page=(\d+) pixels=(\d+) us=(-?\d+)")
HEAP = re.compile(r"lvp=heap (.*)")

def pct(v, p):
    s = sorted(v)
    return s[min(len(s) - 1, int(round(p / 100 * (len(s) - 1))))]

def summarise(path):
    groups = {}
    tag = None
    for line in open(path, errors="replace"):
        m = REFRESH.search(line)
        if m:
            mode, page, pixels, us = map(int, m.groups())
            tag = (mode, page if mode == 0 else -1)
            g = groups.setdefault(tag, {"all": [], "full": [], "heap": []})
            g["all"].append(us)
            if pixels >= FULL:
                g["full"].append(us)
            continue
        m = HEAP.search(line)
        if m and tag is not None:
            g = groups.setdefault(tag, {"all": [], "full": [], "heap": []})
            g["heap"].append({k: int(v) for k, v in (kv.split("=") for kv in m.group(1).split())})
    rows = []
    for (mode, page), g in sorted(groups.items()):
        h = g["heap"]
        name = MODES[mode] + (":" + PAGES[page] if page >= 0 else "")
        def lo(key):
            return min(x[key] for x in h) if h else ""
        full = g["full"]
        rows.append({
            "log": path, "group": name, "refreshes": len(g["all"]), "full_refreshes": len(full), "heap_lines": len(h),
            "internal_free_min": lo("free"), "internal_free_max": max((x["free"] for x in h), default=""), "internal_min": lo("min"), "internal_largest_min": lo("largest"), "dma_min": lo("dmin"),
            "psram_free_min": lo("psfree"), "psram_min": lo("psmin"),
            "full_us_median": int(statistics.median(full)) if full else "", "full_us_p95": pct(full, 95) if full else "",
            "full_us_max": max(full) if full else "",
            "all_us_median": int(statistics.median(g["all"])), "all_us_max": max(g["all"]),
        })
    return rows

if __name__ == "__main__":
    args = sys.argv[1:]
    out = None
    if "--csv" in args:
        i = args.index("--csv"); out = args[i + 1]; del args[i:i + 2]
    allrows = [r for p in args for r in summarise(p)]
    for r in allrows:
        print(" ".join(f"{k}={v}" for k, v in r.items()))
    if out:
        with open(out, "w", newline="") as f:
            w = csv.DictWriter(f, fieldnames=list(allrows[0])); w.writeheader(); w.writerows(allrows)
