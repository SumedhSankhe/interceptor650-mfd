"""Judge draw-buffer candidates against the pre-registered criteria (docs/verification/display/draw-buffers.md).

Reads private captures named after tools/draw_buffers/matrix.py images from one session directory:
    NAME-T.log, NAME-T-boot1.log ... (timing run and boot-only captures), NAME-X.log (instrumentation
    run), NAME-O.log (ordinary run, baselines)
and prints one JSON verdict per configuration. Thresholds are the owner-approved ones of 2026-11-30 as
corrected before testing; they are constants here and must not be edited after results are seen.
Visual integrity, touch, radio and the 30-minute endurance are judged in the record and are UNTESTED here.

Verdicts: PASS, FAIL, UNTESTED (data absent), INVALID (the comparison baseline is unusable, which says
nothing about the candidate), REPORT (measured and reported, not gated).
"""
import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from matrix import CONFIGS  # noqa: E402
from summarize import distribution, summarize  # noqa: E402

VIRTUAL_RATE = 477 / 120     # narrow-region square flushes per second in the virtual study (esp-emu, 120 s)
LARGE_RATE = 1.0             # rows-wide region: one square flush per second (1,000 ms timer)
RATE_TOLERANCE = 0.10        # precondition: within 10 % of the expected rate
MEDIAN_LIMIT, P95_LIMIT, MAX_LIMIT = 1.10, 1.15, 1.20
FIRST_DASHBOARD_LIMIT = 1.10
CPU_LIMIT_PERMILLE = 50      # summed busy over both cores at most 5 points (of one core) above the baseline
RECOVERY_FRACTION = 0.90     # recovery at least 90 % of the expected bytes
NVS_MIN_WRITES = 1000        # the X run's NVS load ran (about 2 per second for 630 s)
NVS_MIN_OVERLAP = 10         # draw-buffer flushes that overlapped an NVS write
NOT_HERE = ("visual_integrity", "touch", "radio", "endurance_30min")


def verdict(ok):
    return "PASS" if ok else "FAIL"


def within(value, expected):
    return expected * (1 - RATE_TOLERANCE) <= value <= expected * (1 + RATE_TOLERANCE)


def load(directory, name, partial_stress=True):
    run = directory / ("%s.log" % name)
    if not run.exists():
        return None
    out = summarize(run, partial_stress)
    boots = sorted(directory.glob("%s-boot*.log" % name))
    out["boots"] = [summarize(b, False, True) for b in boots]
    times = [b["first_dashboard_ms"] for b in out["boots"] if b["first_dashboard_ms"] is not None]
    out["first_dashboard_boots"] = distribution(times)
    out["boot_faults"] = sum(b["faults"] for b in out["boots"]) + sum(b["dashboard_boots"] != 1 for b in out["boots"])
    return out


def precondition(config, x):
    """DB0: the X run exercised the intended path (correction 2), both workload regions ran, and the
    NVS load ran and overlapped draw-buffer flushes."""
    if x is None or "trace" not in x or "span_s" not in x["trace"]:
        return "UNTESTED", "no instrumentation run"
    t = x["trace"]
    options = CONFIGS[config][0]
    from_buffers = t["buf1"] + t["buf2"]
    notes = ["small %.3f/s large %.3f/s from draw buffers %d, tx_psram %d, other_psram %d, bounced %d, staged %d, "
             "max square %d B" % (t["small_per_s"], t["large_per_s"], from_buffers, t["tx_psram"], t["other_psram"],
                                  t["bounced"], t["staged"], t["max_buf_bytes"])]
    workload = within(t["small_per_s"], VIRTUAL_RATE) and within(t["large_per_s"], LARGE_RATE)
    if "-DMFD_PSRAM_TX=bounce" in options:
        path = t["tx_psram"] == 0 and t["bounced"] == from_buffers > 0
    elif "-DMFD_DRAW_BUFFERS=psram" in options:  # direct or driver-staged
        path = t["tx_psram"] > 0 and t["tx_psram"] == from_buffers and t["other_psram"] == 0
    else:  # internal: nothing may come from PSRAM
        path = t["tx_psram"] == 0 and t["bounced"] == 0
    nvs = x.get("nvs") or {}
    nvs_ok = (nvs.get("state") == 1 and nvs.get("errors") == 0 and nvs.get("writes", 0) >= NVS_MIN_WRITES
              and t["nvs_overlap"] >= NVS_MIN_OVERLAP)
    notes.append("nvs state %s writes %s errors %s max %s us, overlapping draw-buffer flushes %d" % (
        nvs.get("state"), nvs.get("writes"), nvs.get("errors"), nvs.get("max_us"), t["nvs_overlap"]))
    return verdict(workload and path and nvs_ok), "; ".join(notes)


def fault_free(run):
    return (run is not None and not run["faults"] and run["dashboard_boots"] == 1 and run["verifier"] == "PASS"
            and not run.get("boot_faults"))


def no_faults(*runs):
    if any(run is None for run in runs):
        return "UNTESTED", "missing run"
    bad = ["%s: faults %d boots %d verifier %s boot faults %s" % (
        r["capture"], r["faults"], r["dashboard_boots"], r["verifier"], r.get("boot_faults"))
        for r in runs if not fault_free(r)]
    return verdict(not bad), "; ".join(bad) or "no fault strings, one boot, verifier PASS"


def timing(c, b):
    notes, ok = [], True
    for design in ("0", "1", "2"):
        cd, bd = c["refresh_us_by_design"][design], b["refresh_us_by_design"][design]
        for key, limit in (("median", MEDIAN_LIMIT), ("p95", P95_LIMIT), ("max", MAX_LIMIT)):
            passed = cd[key] <= bd[key] * limit
            ok &= passed
            notes.append("face %s %s %s/%s us%s" % (design, key, cd[key], bd[key], "" if passed else " FAIL"))
    return verdict(ok), "; ".join(notes)


def first_dashboard(c, b):
    cm, bm = c["first_dashboard_boots"], b["first_dashboard_boots"]
    if not cm or not bm:
        return "UNTESTED", "boot captures missing"
    return verdict(cm["median"] <= bm["median"] * FIRST_DASHBOARD_LIMIT), \
        "median of %d boots %.1f ms vs %.1f ms" % (cm["n"], cm["median"], bm["median"])


def cpu(c, b):
    cm, bm = c["cpu_sum_permille"]["median"], b["cpu_sum_permille"]["median"]
    return verdict(cm <= bm + CPU_LIMIT_PERMILLE), \
        "summed busy median %s vs %s per mille of one core (core0 %s/%s, core1 %s/%s, informational)" % (
            cm, bm, c["cpu0_permille"]["median"], b["cpu0_permille"]["median"],
            c["cpu1_permille"]["median"], b["cpu1_permille"]["median"])


def memory_total(c, b, expected):
    """DB7a: lifetime low-water marks gate; lowest 1 Hz samples are reported."""
    need = RECOVERY_FRACTION * expected
    gated = [("internal lifetime_min", c["internal"]["lifetime_min"], b["internal"]["lifetime_min"]),
             ("dma lifetime_min", c["dma"]["lifetime_min"], b["dma"]["lifetime_min"])]
    reported = [("internal sampled", c["internal"]["free_min_sampled"], b["internal"]["free_min_sampled"]),
                ("dma sampled", c["dma"]["free_min_sampled"], b["dma"]["free_min_sampled"])]
    ok = all(cv - bv >= need for _, cv, bv in gated)
    return verdict(ok), "; ".join("%s %+d B (need %d)" % (n, cv - bv, need) for n, cv, bv in gated) + \
        "; reported: " + "; ".join("%s %+d B" % (n, cv - bv) for n, cv, bv in reported)


def memory_largest(c, b, cx, bx):
    checks = [("internal largest_min", c["internal"]["largest_min"], b["internal"]["largest_min"]),
              ("dma largest_min", c["dma"]["largest_min"], b["dma"]["largest_min"])]
    if cx and bx and "trace" in cx and "trace" in bx:
        checks.append(("trace dma_largest_min", cx["trace"]["dma_largest_min"], bx["trace"]["dma_largest_min"]))
    ok = all(cv >= bv for _, cv, bv in checks)
    return verdict(ok), "; ".join("%s %d vs %d (%+d B)" % (n, cv, bv, cv - bv) for n, cv, bv in checks)


def stability_report(run):
    w = run.get("dma_largest_window") if run else None
    if not w:
        return "UNTESTED", "no window"
    return "REPORT", "DMA largest first 5 min %d, last 5 min %d (%s)" % (
        w["first5_min"], w["last5_min"], "held" if w["last5_min"] >= w["first5_min"] else "decreased")


def judge(directory, config):
    options, baseline, expected = CONFIGS[config]
    c, cx = load(directory, config + "-T"), load(directory, config + "-X")
    result = {"config": config, "baseline": baseline, "expected_recovery": expected}
    result["precondition"] = precondition(config, cx)
    if baseline is None:
        result["no_faults"] = no_faults(c, cx, load(directory, config + "-O", False))
        result["stability"] = stability_report(c)
        return result
    b, bx = load(directory, baseline + "-T"), load(directory, baseline + "-X")
    result["no_faults"] = no_faults(c, cx)
    result["stability"] = stability_report(c)
    base_ok = fault_free(b) and fault_free(bx) and precondition(baseline, bx)[0] == "PASS"
    if not base_ok:
        result["baseline"] = (baseline, "INVALID: baseline run faulted, failed the verifier or its precondition")
        result["instrumented_verdict"] = "INVALID"
        return result

    def guarded(rule, *args, needs=()):
        if c is None or any(key not in run for run in (c, b) for key in needs):
            return "UNTESTED", "run, verifier or monitor data missing (see no_faults)"
        return rule(*args)

    result["refresh_timing"] = guarded(timing, c, b, needs=("refresh_us_by_design",))
    result["first_dashboard"] = guarded(first_dashboard, c, b)
    result["cpu_sum"] = guarded(cpu, c, b, needs=("cpu_sum_permille",))
    result["memory_total_recovery"] = guarded(memory_total, c, b, expected, needs=("internal", "dma"))
    result["memory_largest_block_no_regression"] = guarded(memory_largest, c, b, cx, bx, needs=("internal", "dma"))
    for name in NOT_HERE:
        result[name] = ("UNTESTED", "judged in the verification record")
    gated = [v[0] for k, v in result.items() if isinstance(v, tuple) and k not in NOT_HERE and k != "stability"]
    result["instrumented_verdict"] = "FAIL" if "FAIL" in gated else ("PASS" if set(gated) == {"PASS"} else "INCOMPLETE")
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("config", nargs="+", choices=list(CONFIGS))
    args = parser.parse_args()
    print(json.dumps([judge(args.directory, c) for c in args.config], indent=1))


if __name__ == "__main__":
    main()
