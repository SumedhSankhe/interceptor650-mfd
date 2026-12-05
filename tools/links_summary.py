"""Summarise parallel-links board logs (docs/verification-parallel-links.md).

  python tools/links_summary.py <log>...

One line per boot log written by tools/ribbon_board_capture.py: the animation line, ribbon, first dashboard refresh,
internal heap lifetime minimum / largest block / PSRAM minimum from the "mfd: step=" lines (every 0.5 s), the first
valid OBD reading and OBD link-up (device uptime, ms), and any fault-looking line. Times are device uptime (the "I (ms)"
prefix or *_us fields), so they are measured from reset, not from the host.
"""
import re
import sys

FAULT = re.compile(r"Guru Meditation|abort\(\)|Backtrace|panic|watchdog|WDT|alloc_fail|assert failed|rst:0x", re.I)


def first(rx, text, group=1, cast=int):
    m = re.search(rx, text)
    return cast(m.group(group)) if m else None


for path in sys.argv[1:]:
    text = open(path, errors="replace").read()
    r = {}
    m = re.search(r"startup animation: complete=(\d) frames=(\d+)/(\d+) late=(\d+) slip_us=(-?\d+) total_us=(\d+)", text)
    if m:
        r.update(complete=int(m[1]), frames=f"{m[2]}/{m[3]}", late=int(m[4]), slip_ms=int(m[5]) // 1000,
                 anim_total_ms=int(m[6]) // 1000)
    rib = re.search(r"ribbon: strips=\d+ frames=(\d+) duration_us=(\d+)", text)
    if rib:
        r["ribbon_ms"] = int(rib[2]) // 1000
    r["first_dash_ms"] = first(r"first dashboard refresh: uptime_us=(\d+)", text, cast=lambda v: int(v) // 1000)
    lk = re.search(r"links: started during playback begin_us=(\d+) took_us=(\d+) stack_hwm=(\d+) int_min=(\d+)", text)
    if lk:
        r.update(links_begin_ms=int(lk[1]) // 1000, links_took_ms=int(lk[2]) // 1000, links_stack_hwm=int(lk[3]),
                 links_int_min=int(lk[4]))
    steps = [(int(a), int(b), int(c), int(d)) for a, b, c, d in
             re.findall(r"mfd: step=\d+ mode=\d+ uptime_us=(\d+) free=(\d+) min=(\d+) largest=(\d+)", text)]
    if steps:
        r["int_min_final"] = min(s[2] for s in steps)
        r["largest_min_sampled"] = min(s[3] for s in steps)
    mem = re.findall(r"handoff mem=(\w+) us=\d+ int_free=(\d+) int_min=(\d+) ps_free=(\d+) ps_min=(\d+)", text)
    for tag, f, mn, pf, pm in mem:
        r[f"mem_{tag}"] = f"free={f} min={mn} ps_free={pf} ps_min={pm}"
    ps = re.findall(r"psram_free=(\d+) psram_min=(\d+)", text)
    if ps:
        r["psram_min"] = min(int(b) for _, b in ps)
    lvp = re.findall(r"lvp=heap us=\d+ free=\d+ min=(\d+) largest=(\d+) dfree=\d+ dmin=(\d+) dlargest=(\d+) psfree=\d+ psmin=(\d+)", text)
    if lvp:
        r.update(lvp_min=min(int(x[0]) for x in lvp), lvp_largest=min(int(x[1]) for x in lvp),
                 lvp_dmin=min(int(x[2]) for x in lvp), lvp_psmin=min(int(x[4]) for x in lvp))
    ok = re.search(r"I \((\d+)\) obd: OBD (?:reading|ev) m=\w+ q=valid", text)
    r["obd_first_valid_ms"] = int(ok[1]) if ok else None
    up = re.search(r"I \((\d+)\) obd: OBD link up", text)
    r["obd_link_up_ms"] = int(up[1]) if up else None
    adv = re.search(r"POD state t_us=(\d+) what=adv", text)
    r["pod_adv_ms"] = int(adv[1]) // 1000 if adv else None
    # Any "POD state" other than adv: the phone link (needs a phone; the simulator-only runs have none).
    pod = re.search(r"POD state t_us=(\d+) what=(?!adv|error)\w+", text)
    r["pod_link_ms"] = int(pod[1]) // 1000 if pod else None
    r["faults"] = [l.strip()[:120] for l in text.splitlines() if FAULT.search(l)][:3]
    print(f"== {path}")
    print("  " + " ".join(f"{k}={v}" for k, v in r.items()))
