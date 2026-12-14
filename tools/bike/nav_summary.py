"""Summarize the TripperDash++ navigation lines of a ride log (image `live-nav`, MFD_MAPNAV, #210).

    python3 tools/bike/nav_summary.py <path to LOGnnnnn.TXT>

Reads the SD card ride log (lines stamped "+<uptime s>.<ms>") or a console capture ("I (<ms>) tag: ..."). Reports the start-up
order (NAV start step), the K1G link spans (NAV link), the navigation state changes (NAV state), the last counters (NAV stat), the
per-core load and memory extremes (LOAD) and the stack high-water marks (NAV stack). Logged values only: no limit is applied and
no route text is in the log (the next-stop text is never logged). Standalone, so tools/bike/summarize.py is unchanged. Keep logs and
reports private.
"""
import re
import sys
from collections import Counter

CARD = re.compile(r"^\+(\d+)\.(\d{3}) (.*)$")
ESP = re.compile(r"\((\d+)\) ")
KV = re.compile(r"(\w+)=(\S+)")
LOAD_TASKS = re.compile(r"\| (.*)$")


def stamp(line):
    """(uptime seconds or None, text without the card stamp)."""
    m = CARD.match(line)
    if m:
        return int(m.group(1)) + int(m.group(2)) / 1000, m.group(3)
    m = ESP.search(line)
    return (int(m.group(1)) / 1000 if m else None), line


def fields(text):
    return dict(KV.findall(text))


def num(value, default=None):
    try:
        return int(value.rstrip("%"))
    except (ValueError, AttributeError):
        return default


def summarize(lines):
    r = {"start": [], "wifi": [], "link": [], "states": Counter(), "state_lines": 0, "stat": None, "stat_count": 0, "load": [], "stack": None}
    for raw in lines:
        t, text = stamp(raw.rstrip("\r\n"))
        if "NAV start step=" in text:
            f = fields(text)
            r["start"].append({"step": f.get("step"), "t_ms": num(f.get("t_ms")), "int_free": num(f.get("int_free")),
                               "int_min": num(f.get("int_min")), "int_largest": num(f.get("int_largest")), "stack_hwm": num(f.get("stack_hwm")), "dma_min": num(f.get("dma_min")), "dma_largest": num(f.get("dma_largest"))})
        elif "NAV wifi ev=" in text:
            f = fields(text)
            r["wifi"].append({"t": t, "ev": f.get("ev"), "stations": num(f.get("stations"))})
        elif "NAV link ev=" in text:
            f = fields(text)
            r["link"].append({"t": t, "ev": f.get("ev"), "session": num(f.get("session")), "reason": f.get("reason")})
        elif "NAV state state=" in text:
            f = fields(text)
            r["states"][f.get("state")] += 1
            r["state_lines"] += 1
        elif "NAV stat t_s=" in text:
            r["stat"] = fields(text)
            r["stat_count"] += 1
        elif "NAV stack " in text:
            r["stack"] = fields(text)
        elif "LOAD t_s=" in text:
            f = fields(text)
            tasks = LOAD_TASKS.search(text)
            r["load"].append({"core0": num(f.get("core0")), "core1": num(f.get("core1")), "int_free": num(f.get("int_free")),
                              "int_min": num(f.get("int_min")), "int_largest": num(f.get("int_largest")),
                              "psram_min": num(f.get("psram_min")), "tasks": tasks.group(1) if tasks else ""})
    return r


def spans(events):
    """Pairs of (up time, down time or None, down reason) from the NAV link events."""
    out, up = [], None
    for e in events:
        if e["ev"] == "up":
            if up is not None:
                out.append((up, e["t"], "new session"))
            up = e["t"]
        elif e["ev"] == "down" and up is not None:
            out.append((up, e["t"], e["reason"] or "-"))
            up = None
    if up is not None:
        out.append((up, None, "-"))
    return out


def report(r):
    out = ["Start-up order (NAV start step)"]
    if not r["start"]:
        out.append("  (none: not a live-nav log)")
    for s in r["start"]:
        out.append(f"  {s['step']:<16} t_ms={s['t_ms']} int_free={s['int_free']} int_min={s['int_min']} int_largest={s['int_largest']} dma_min={s['dma_min']} dma_largest={s['dma_largest']} stack_hwm={s['stack_hwm']}")
    joins = sum(1 for w in r["wifi"] if w["ev"] == "station_join")
    leaves = sum(1 for w in r["wifi"] if w["ev"] == "station_leave")
    out.append(f"\nWi-Fi stations (NAV wifi): {joins} joined, {leaves} left")
    out.append("\nK1G link (NAV link)")
    sp = spans(r["link"])
    if not sp:
        out.append("  (no link event: no phone session in this log)")
    for up, down, why in sp:
        dur = f"{down - up:.1f} s" if up is not None and down is not None else "to the end of the log"
        out.append(f"  up at {up if up is not None else '?'} s, {dur}, ended: {why}")
    out.append(f"\nNavigation states (NAV state lines: {r['state_lines']})")
    for k, v in r["states"].most_common():
        out.append(f"  {k}: {v}")
    out.append("\nLast counters (NAV stat)")
    if r["stat"]:
        s = r["stat"]
        keys = ("t_s", "sessions", "key_limited", "pkts", "records", "incomplete", "unsupported", "rtp_pkts", "rtp_frames", "rtp_lost", "rtp_dropped",
                "rtp_waiting", "decoded", "decode_fail", "drain_limit", "decode_ms", "convert_ms", "au_max", "map")
        out.append("  " + " ".join(f"{k}={s.get(k)}" for k in keys))
        pk, fr, lo = num(s.get("rtp_pkts")), num(s.get("rtp_frames")), num(s.get("rtp_lost"))
        if pk and lo is not None:
            out.append(f"  video packets lost while decoding: {lo} (assembled pictures {fr}); packets are counted on every screen, assembly only on Nav++")
    else:
        out.append("  (none)")
    out.append("\nLoad and memory (LOAD)")
    if r["load"]:
        for core in ("core0", "core1"):
            v = [x[core] for x in r["load"] if x[core] is not None]
            if v:
                out.append(f"  {core}: mean {sum(v) / len(v):.0f} %  max {max(v)} %  ({len(v)} samples)")
        for k in ("int_free", "int_min", "int_largest", "psram_min"):
            v = [x[k] for x in r["load"] if x[k] is not None]
            if v:
                out.append(f"  {k}: lowest {min(v)}  last {v[-1]}")
        busiest = max(r["load"], key=lambda x: x["core1"] or 0)
        out.append(f"  busiest core 1 sample: core1={busiest['core1']} % | {busiest['tasks']}")
    else:
        out.append("  (none)")
    if r["stack"]:
        out.append("\nStack high-water marks, bytes left (NAV stack): " + " ".join(f"{k}={v}" for k, v in r["stack"].items()))
    return "\n".join(out)


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    if len(argv) != 1:
        print(__doc__)
        return 2
    with open(argv[0], encoding="utf-8", errors="replace") as f:
        print(report(summarize(f)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
