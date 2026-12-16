"""Side-by-side bench figures of live-nav captures (memory pass, #210): memory, refresh timing, map video, CPU, SD, motion, faults.

    python3 tools/bike/nav_ab.py <log A> [<log B> ...] [--names A,B]

Reads console captures ("I (<ms>) tag: ...", optionally prefixed with a host timestamp) of one boot each. Per log:
  memory    steady internal free (median of the LOAD lines with no phone joined), streaming internal free (median while a phone
            is joined), lifetime internal low (last int_min), DMA-capable low and largest block (VGATE mem), PSRAM low
  refresh   every "refresh_big" line (MFD_REFRESH_TIMING variants): count, p50, p95, max in ms, all, inside the bench driver's swipe
            routine (between its "HOST swipe routine start/end" lines) and full-screen (>= 200,000 px; Nav++ map redraws count here)
  start-up  the ribbon summary (refresh_us_max, frames) and the startup animation line (late, dropped)
  video     the 60 s NAV video windows with pictures: shown per second (conv_n / 60) p50, decode and conversion means, P-frame max
  cpu       LOAD core0 / core1 while a phone is joined: p50, p95, max
  link      the last NAV stat: RTP packets, lost (and %), decoded, decode_fail
  motion    imu_log dropped_total (last), imu status samples
  sd        health sd_wslow_ms max, sd_werr last
  faults    counts of task watchdog reports, Guru Meditation, alloc_fail and restarts (App version lines)
Logged values only, no thresholds; percent changes are against the first log. Keep logs private.
"""
import argparse
import re
import statistics
import sys

ESP = re.compile(r"[IWE] \((\d+)\) ")
KV = re.compile(r"(\w+)=(-?\d+)")


def pct(values, p):
    if not values:
        return None
    v = sorted(values)
    k = (len(v) - 1) * p / 100
    lo, hi = int(k), min(int(k) + 1, len(v) - 1)
    return v[lo] + (v[hi] - v[lo]) * (k - lo)


def kv(line):
    return {k: int(v) for k, v in KV.findall(line)}


def summarize(lines):
    joined = False
    swiping = False
    r = {"swipe": [], "load_idle": [], "load_join": [], "core0": [], "core1": [], "refresh": [], "refresh_full": [], "video": [],
         "dma_min": None, "dma_largest_min": None, "int_min": None, "psram_min": None, "wslow": [], "werr": None,
         "stat": None, "imu_dropped": None, "imu_samples": None, "ribbon": None, "anim": None,
         "wdt": 0, "guru": 0, "alloc_fail": 0, "boots": 0}
    for line in lines:
        if "App version" in line:
            r["boots"] += 1
        if "task_wdt" in line:
            r["wdt"] += 1
        if "Guru Meditation" in line:
            r["guru"] += 1
        if "alloc_fail" in line:
            r["alloc_fail"] += 1
        if "HOST swipe routine start" in line:
            swiping = True
        elif "HOST swipe routine end" in line:
            swiping = False
        if "NAV wifi ev=station_join" in line:
            joined = True
        elif "NAV wifi ev=station_leave" in line:
            joined = False
        if " LOAD t_s=" in line:
            d = kv(line)
            (r["load_join"] if joined else r["load_idle"]).append(d.get("int_free"))
            if joined:
                r["core0"].append(d.get("core0"))
                r["core1"].append(d.get("core1"))
            r["int_min"] = d.get("int_min", r["int_min"])
            if "psram_min" in d:
                r["psram_min"] = d["psram_min"]
        elif "VGATE mem" in line:
            d = kv(line)
            r["dma_min"] = d.get("dma_min", r["dma_min"])
            if "dma_largest" in d:
                r["dma_largest_min"] = d["dma_largest"] if r["dma_largest_min"] is None else min(r["dma_largest_min"], d["dma_largest"])
        elif "refresh_big" in line:
            d = kv(line)
            r["refresh"].append(d["us"] / 1000)
            if swiping:
                r["swipe"].append(d["us"] / 1000)
            if d.get("pixels", 0) >= 200000:
                r["refresh_full"].append(d["us"] / 1000)
        elif "NAV video" in line:
            d = kv(line)
            if d.get("conv_n", 0) > 0:
                r["video"].append(d)
        elif "NAV stat t_s=" in line:
            r["stat"] = kv(line)
        elif "imu_log: status" in line:
            r["imu_dropped"] = kv(line).get("dropped_total")
        elif "imu: status" in line:
            r["imu_samples"] = kv(line).get("samples")
        elif "health uptime_ms" in line:
            d = kv(line)
            if "sd_wslow_ms" in d:
                r["wslow"].append(d["sd_wslow_ms"])
            r["werr"] = d.get("sd_werr", r["werr"])
        elif "startup: ribbon:" in line:
            r["ribbon"] = kv(line)
        elif "startup animation:" in line:
            r["anim"] = kv(line)
    return r


def rows(r):
    v, s = r["video"], r["stat"] or {}
    med = lambda xs: statistics.median([x for x in xs if x is not None]) if [x for x in xs if x is not None] else None
    mean = lambda key: statistics.mean([w[key] for w in v]) if v else None
    lost = s.get("rtp_lost")
    pk = s.get("rtp_pkts")
    return [
        ("internal free, no phone (median B)", med(r["load_idle"])),
        ("internal free, phone joined (median B)", med(r["load_join"])),
        ("internal lifetime low (B)", r["int_min"]),
        ("DMA-capable low (B)", r["dma_min"]),
        ("DMA largest block, lowest seen (B)", r["dma_largest_min"]),
        ("PSRAM low (B)", r["psram_min"]),
        ("refresh_big count", len(r["refresh"])),
        ("refresh p50 (ms)", pct(r["refresh"], 50)),
        ("refresh p95 (ms)", pct(r["refresh"], 95)),
        ("refresh max (ms)", max(r["refresh"]) if r["refresh"] else None),
        ("swipe-window refresh count", len(r["swipe"])),
        ("swipe-window p50 (ms)", pct(r["swipe"], 50)),
        ("swipe-window p95 (ms)", pct(r["swipe"], 95)),
        ("swipe-window max (ms)", max(r["swipe"]) if r["swipe"] else None),
        ("full-screen refresh count", len(r["refresh_full"])),
        ("full-screen p50 (ms)", pct(r["refresh_full"], 50)),
        ("full-screen p95 (ms)", pct(r["refresh_full"], 95)),
        ("full-screen max (ms)", max(r["refresh_full"]) if r["refresh_full"] else None),
        ("ribbon refresh max (ms)", r["ribbon"]["refresh_us_max"] / 1000 if r["ribbon"] else None),
        ("ribbon frames", r["ribbon"]["frames"] if r["ribbon"] else None),
        ("startup animation late / dropped", f'{r["anim"]["late"]}/{r["anim"]["dropped"]}' if r["anim"] else None),
        ("video windows (60 s)", len(v)),
        ("map shown per s, p50", pct([w["conv_n"] / 60 for w in v], 50)),
        ("decode keyframe mean (ms)", mean("idr_ms")),
        ("decode P mean (ms)", mean("p_ms")),
        ("decode P max (ms)", max(w["p_max_ms"] for w in v) if v else None),
        ("conversion mean (ms)", mean("conv_ms")),
        ("core0 joined p50/p95/max (%)", f'{pct(r["core0"], 50)}/{pct(r["core0"], 95)}/{max(r["core0"])}' if r["core0"] else None),
        ("core1 joined p50/p95/max (%)", f'{pct(r["core1"], 50)}/{pct(r["core1"], 95)}/{max(r["core1"])}' if r["core1"] else None),
        ("RTP packets / lost (%)", f"{pk}/{lost} ({100 * lost / pk:.2f}%)" if pk else None),
        ("decoded / decode_fail", f'{s.get("decoded")}/{s.get("decode_fail")}' if s else None),
        ("IMU dropped_total", r["imu_dropped"]),
        ("SD slow write p95 / max (ms) / errors", f'{pct(r["wslow"], 95):.0f}/{max(r["wslow"])}/{r["werr"]}' if r["wslow"] else None),
        ("task watchdog / panic / alloc_fail / boots", f'{r["wdt"]}/{r["guru"]}/{r["alloc_fail"]}/{r["boots"]}'),
    ]


def fmt(x):
    if x is None:
        return "-"
    if isinstance(x, float):
        return f"{x:.1f}"
    return str(x)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("logs", nargs="+")
    ap.add_argument("--names")
    a = ap.parse_args(argv)
    names = a.names.split(",") if a.names else [f"log{i + 1}" for i in range(len(a.logs))]
    tables = []
    for path in a.logs:
        with open(path, encoding="utf-8", errors="replace") as f:
            tables.append(rows(summarize(f)))
    width = max(len(k) for k, _ in tables[0])
    print(" " * width + "  " + "  ".join(f"{n:>22s}" for n in names))
    for i, (key, first) in enumerate(tables[0]):
        cells = []
        for t in tables:
            val = t[i][1]
            cell = fmt(val)
            if t is not tables[0] and isinstance(val, (int, float)) and isinstance(first, (int, float)) and first:
                cell += f" ({100 * (val - first) / first:+.1f}%)"
            cells.append(f"{cell:>22s}")
        print(f"{key:<{width}s}  " + "  ".join(cells))
    return 0


if __name__ == "__main__":
    sys.exit(main())
