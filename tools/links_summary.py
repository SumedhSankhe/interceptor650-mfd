"""Summarise parallel-links board logs (docs/verification/radio/parallel-links.md).

  python tools/links_summary.py <log>...

One line per boot log written by tools/ribbon_board_capture.py: the animation line, ribbon, first dashboard refresh,
internal heap lifetime minimum / largest block / PSRAM minimum from the "mfd: step=" lines (every 0.5 s), the first
valid OBD reading and OBD link-up (device uptime, ms), and any fault-looking line. Times are device uptime (the "I (ms)"
prefix or *_us fields), so they are measured from reset, not from the host.

Logs from the unified link lines onward (docs/log-download.md, "Link and bus lines") also give, from the "LINK src=..."
and "LINKSTAT" lines: link_phone_connected_ms and link_obd_ready_ms (first such event, device uptime from the "I (ms)"
prefix), link_disconnects (phone/obd counts of "ev=disconnect" events) and the last LINKSTAT counters. Older logs lack
those lines; their keys are then left out, and everything above is read as before.
"""
import re
import sys

FAULT = re.compile(r"Guru Meditation|abort\(\)|Backtrace|panic|watchdog|WDT|alloc_fail|assert failed|rst:0x", re.I)


def first(rx, text, group=1, cast=int):
    m = re.search(rx, text)
    return cast(m.group(group)) if m else None


def summarize(text):
    """The summary fields of one log text, as a dict."""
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
    ms = lambda rx: (lambda m: int(m[1]) if m else None)(re.search(rx, text))
    phone_up = ms(r"I \((\d+)\) link: LINK src=phone ev=connected\b")
    obd_up = ms(r"I \((\d+)\) link: LINK src=obd ev=ready\b")
    if phone_up is not None:
        r["link_phone_connected_ms"] = phone_up
    if obd_up is not None:
        r["link_obd_ready_ms"] = obd_up
    disc = {src: len(re.findall(rf"LINK src={src} ev=disconnect\b", text)) for src in ("phone", "obd")}
    if any(disc.values()):
        r["link_disconnects"] = f"phone={disc['phone']} obd={disc['obd']}"
    stats = re.findall(r"LINKSTAT (.*)", text)
    if stats:
        last = dict(re.findall(r"(\w+)=(\S+)", stats[-1]))
        r["linkstat"] = " ".join(f"{k}={last[k]}" for k in ("phone", "phone_rx", "phone_disconnects", "obd", "obd_rx",
                                                           "obd_disconnects") if k in last)
    return r


def main(argv):
    for path in argv:
        r = summarize(open(path, errors="replace").read())
        print(f"== {path}")
        print("  " + " ".join(f"{k}={v}" for k, v in r.items()))


if __name__ == "__main__":
    main(sys.argv[1:])
