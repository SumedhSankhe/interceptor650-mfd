"""Summarize one draw-buffer qualification capture (#34, docs/verification-draw-buffers.md).

Reads a private serial capture from an endurance image built with any of the draw-buffer
options, MFD_RESOURCE_MONITOR, MFD_NVS_STRESS or MFD_FLUSH_TRACE, and prints one JSON object
with numeric fields only (no label text, no host data).

    summarize.py CAPTURE [--partial-stress]     timing, ordinary or instrumentation run
    summarize.py BOOT ... --boot                first-dashboard time of boot-only captures
    summarize.py CAPTURE --dual                 DMA-capable largest-block windows of a dual BLE capture
"""
import argparse
import json
import re
import statistics
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from verify_endurance import read_run  # noqa: E402

FAULT = re.compile(r"Guru Meditation|assert failed|abort\(\) was called|Task watchdog got triggered"
                   r"|DMA TX underflow detected|ESP_ERROR_CHECK failed", re.I)
KV = re.compile(r"(\w+)=(-?\d+)")
STAMP = re.compile(r"[IWE] \((\d+)\) ")
WINDOW_US = 300_000_000  # first and last five minutes
RES_KEYS = ("us", "valid", "cpu0", "cpu1", "cpu", "free", "min", "largest", "dfree", "dmin", "dlargest", "psram",
            "psmin", "st_lvgl", "st_timer", "st_idle0", "st_idle1", "st_res", "st_nvs", "nvs", "nvs_writes",
            "nvs_errors", "nvs_max_us")
TRACE_KEYS = ("flushes", "buf1", "buf2", "other_int", "other_psram", "max_buf_bytes", "max_other_bytes", "tx_psram",
              "bounced", "staged", "stage_max", "flush_us_max", "buf_large", "buf_flush_us_max", "nvs_overlap",
              "dma_largest_min")


def nearest_rank(values, q):
    ordered = sorted(values)
    return ordered[max(0, -(-len(ordered) * q // 100) - 1)]


def distribution(values):
    if not values:
        return None
    return {"n": len(values), "median": statistics.median(values), "p95": nearest_rank(values, 95),
            "max": max(values), "min": min(values)}


def complete_lines(text):
    """Lines of a timed capture, without a final line cut off mid-write."""
    lines = text.splitlines()
    return lines if text.endswith("\n") else lines[:-1]


def records(lines, marker, keys):
    """Parsed key=value records of lines containing marker that carry every expected key."""
    out = []
    for line in lines:
        if marker in line:
            fields = {k: int(v) for k, v in KV.findall(line.split(marker, 1)[1])}
            if all(k in fields for k in keys):
                stamp = STAMP.search(line)
                fields["log_ms"] = int(stamp.group(1)) if stamp else None
                out.append(fields)
    return out


def windows(samples):
    """Lowest value in the first and in the last five minutes of (us, value) samples."""
    if not samples:
        return None
    start, end = samples[0][0], samples[-1][0]
    head = [v for t, v in samples if t - start < WINDOW_US]
    tail = [v for t, v in samples if end - t < WINDOW_US]
    return {"first5_min": min(head), "last5_min": min(tail), "span_s": round((end - start) / 1e6, 1)}


def summarize(path, partial_stress, boot_only=False):
    text = Path(path).read_text(encoding="utf-8", errors="replace")
    lines = complete_lines(text)
    out = {"capture": Path(path).name}
    out["faults"] = len(FAULT.findall(text))
    out["dashboard_boots"] = text.count("first dashboard refresh:")
    first = re.search(r"[IWE] \((\d+)\) example: first dashboard refresh: uptime_us=(\d+) render_ms=(\d+)", text)
    out["first_dashboard_ms"] = round(int(first.group(2)) / 1000, 1) if first else None
    first_log_ms = int(first.group(1)) if first else None
    draw = re.search(r"draw buffers: rows=(\d+) count=(\d+) bytes=(\d+) where=(\w+) psram_tx=([\w-]+) internal_used=(\d+)",
                     text)
    if draw:
        out["draw_buffers"] = {"rows": int(draw.group(1)), "count": int(draw.group(2)), "bytes": int(draw.group(3)),
                               "where": draw.group(4), "psram_tx": draw.group(5), "internal_used": int(draw.group(6))}
    if boot_only:
        return out

    try:
        rows = read_run(Path(path), partial_stress)
        out["verifier"] = "PASS"
    except ValueError as error:
        rows = None
        out["verifier"] = "FAIL: %s" % error
    if rows:
        out["ticks"] = len(rows)
        out["seconds"] = round((rows[-1]["us"] - rows[0]["us"]) / 1e6, 3)
        for key in ("refresh_us", "refresh_ms"):
            if all(key in r for r in rows):
                out[key + "_by_design"] = {str(d): distribution([r[key] for r in rows if r["design"] == d])
                                           for d in range(3)}
                out[key + "_all"] = distribution([r[key] for r in rows])
        out["partial_refresh_us"] = distribution([v for r in rows for v in r.get("partial_us", [])])
        out["partial_refresh_count"] = sum(len(r.get("partial_ms", [])) for r in rows)

    res = records(lines, " res: res=1 ", RES_KEYS)
    valid = [r for r in res if r["valid"] == 1]
    if res:
        out["res_samples"] = len(res)
        # cpu is summed over both cores in per mille of one core (0-2000).
        out["cpu_sum_permille"] = distribution([r["cpu"] for r in valid])
        out["cpu0_permille"] = distribution([r["cpu0"] for r in valid])
        out["cpu1_permille"] = distribution([r["cpu1"] for r in valid])
        out["internal"] = {"free_min_sampled": min(r["free"] for r in res), "lifetime_min": res[-1]["min"],
                           "largest_min": min(r["largest"] for r in res), "largest_last": res[-1]["largest"]}
        out["dma"] = {"free_min_sampled": min(r["dfree"] for r in res), "lifetime_min": res[-1]["dmin"],
                      "largest_min": min(r["dlargest"] for r in res), "largest_last": res[-1]["dlargest"]}
        out["psram"] = {"free_min_sampled": min(r["psram"] for r in res), "lifetime_min": res[-1]["psmin"]}
        out["stack_min_bytes"] = {k: min(r[k] for r in res) for k in
                                  ("st_lvgl", "st_timer", "st_idle0", "st_idle1", "st_res", "st_nvs")}
        out["dma_largest_window"] = windows([(r["us"], r["dlargest"]) for r in res])
        out["nvs"] = {"state": res[-1]["nvs"], "writes": res[-1]["nvs_writes"], "errors": res[-1]["nvs_errors"],
                      "max_us": res[-1]["nvs_max_us"]}

    trace = records(lines, " flush: flushes=", TRACE_KEYS[1:])
    if trace:
        last = trace[-1]
        out["trace"] = {k: last[k] for k in TRACE_KEYS}
        out["trace"]["refreshes"] = len(trace)
        # Counters are cumulative from boot; both ends are in esp_log_timestamp milliseconds.
        if first_log_ms is not None and last["log_ms"]:
            span = (last["log_ms"] - first_log_ms) / 1000
            small = last["buf1"] + last["buf2"] - last["buf_large"]
            out["trace"]["span_s"] = round(span, 3)
            out["trace"]["small_per_s"] = round(small / span, 4)
            out["trace"]["large_per_s"] = round(last["buf_large"] / span, 4)
            out["trace"]["tx_psram_per_s"] = round(last["tx_psram"] / span, 4)
            out["trace"]["bounced_per_s"] = round(last["bounced"] / span, 4)
    return out


def summarize_dual(path):
    """DB7c and DB9 inputs from a dual BLE capture (tools/ble/dual.py JSONL or raw serial log): the
    board's 1 Hz bleq resource lines."""
    text = Path(path).read_text(encoding="utf-8", errors="replace")
    samples = []
    for match in re.finditer(r"res=1 us=(\d+) cpu0=(\d+) cpu1=(\d+) free=(\d+) min=(\d+) largest=(\d+) "
                             r"dfree=(\d+) dmin=(\d+) dlargest=(\d+)", text):
        samples.append(tuple(int(v) for v in match.groups()))
    return {"capture": Path(path).name, "faults": len(FAULT.findall(text)), "samples": len(samples),
            "dma_largest_window": windows([(s[0], s[8]) for s in samples]),
            "internal_free_min_sampled": min((s[3] for s in samples), default=None),
            "dma_free_min_sampled": min((s[6] for s in samples), default=None),
            "internal_lifetime_min": samples[-1][4] if samples else None,
            "dma_lifetime_min": samples[-1][7] if samples else None,
            "internal_largest_min": min((s[5] for s in samples), default=None),
            "dma_largest_min": min((s[8] for s in samples), default=None),
            "cpu_sum_permille": distribution([s[1] + s[2] for s in samples[1:]])}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", nargs="+")
    parser.add_argument("--partial-stress", action="store_true")
    parser.add_argument("--boot", action="store_true", help="boot-only captures: first dashboard time only")
    parser.add_argument("--dual", action="store_true", help="dual BLE capture: resource windows only")
    args = parser.parse_args()
    if args.dual:
        result = [summarize_dual(c) for c in args.capture]
    else:
        result = [summarize(c, args.partial_stress, args.boot) for c in args.capture]
    if args.boot:
        times = [r["first_dashboard_ms"] for r in result if r["first_dashboard_ms"] is not None]
        result = {"boots": result, "first_dashboard_ms": distribution(times),
                  "faults": sum(r["faults"] for r in result)}
    elif len(result) == 1:
        result = result[0]
    print(json.dumps(result, indent=1))


if __name__ == "__main__":
    main()
