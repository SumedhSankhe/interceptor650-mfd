"""Internal-memory profile of TripperDash++ connect / stream / disconnect cycles (image `live-nav`, MFD_MAPNAV, #210).

    python3 tools/bike/nav_mem_cycles.py <log> [--settle S] [--pre S] [--anchor station|link]

Reads a console capture ("I (<ms>) tag: ...") or an SD card ride log ("+<s>.<ms> ..."). A cycle runs from a
`NAV wifi ev=station_join` to the next `NAV wifi ev=station_leave`, or with --anchor link from `NAV link ev=up` to `ev=down`. For each cycle it reports, from the LOAD lines (10 s) and the
VGATE mem lines (5 s):

  pre     the last sample at most --pre seconds before the join (default 30 s)
  during  the lowest values between the join and the leave
  post    the first sample at least --settle seconds after the leave (default 120 s), so every cycle is read after the same pause

Values: internal free and largest block, DMA-capable free and largest block, PSRAM free; the change of each post value against
the first cycle's pre value; and a least-squares slope of the post internal free over the cycles. Logged values only: the
classification hint (one-time, bounded, progressive, fragmentation) is a reading for review, not a verdict. Keep logs private.
"""
import argparse
import re
import sys

CARD = re.compile(r"^\+(\d+)\.(\d{3}) (.*)$")
ESP = re.compile(r"\((\d+)\) ")
KV = re.compile(r"(\w+)=(-?\d+)")
KEYS = ("int_free", "int_largest", "dma_free", "dma_largest", "psram_free")


def stamp(line):
    m = CARD.match(line)
    if m:
        return int(m.group(1)) + int(m.group(2)) / 1000
    m = ESP.search(line)
    return int(m.group(1)) / 1000 if m else None


def parse(lines):
    """(samples, events). A sample is (t, {key: value}); LOAD and VGATE mem lines are merged by keeping each key's latest value."""
    samples, events, last = [], [], {}
    for line in lines:
        t = stamp(line)
        if t is None:
            continue
        if "NAV wifi ev=station_join" in line:
            events.append((t, "join"))
        elif "NAV wifi ev=station_leave" in line:
            events.append((t, "leave"))
        elif "NAV link ev=up" in line:
            events.append((t, "up"))
        elif "NAV link ev=down" in line:
            events.append((t, "down"))
        elif " LOAD t_s=" in line or "VGATE mem" in line:
            kv = {k: int(v) for k, v in KV.findall(line)}
            for k in KEYS:
                if k in kv:
                    last[k] = kv[k]
            if all(k in last for k in KEYS):
                samples.append((t, dict(last)))
    return samples, events


def cycles(events, anchor="station"):
    """(start, end) pairs: station join to leave, or with anchor="link" K1G session up to down (the phone's station can stay
    associated for minutes after the app is closed, so the next join may follow its leave within seconds)."""
    start_kind, end_kind = ("join", "leave") if anchor == "station" else ("up", "down")
    out, start = [], None
    for t, kind in events:
        if kind == start_kind and start is None:
            start = t
        elif kind == end_kind and start is not None:
            out.append((start, t))
            start = None
    return out


def profile(samples, spans, pre_s=30.0, settle_s=120.0):
    rows = []
    for i, (join, leave) in enumerate(spans):
        nxt = spans[i + 1][0] if i + 1 < len(spans) else float("inf")  # the post sample must come before the next join
        pre = [s for t, s in samples if join - pre_s <= t < join]
        during = [s for t, s in samples if join <= t <= leave]
        post = [s for t, s in samples if leave + settle_s <= t < nxt]
        rows.append({
            "join": join, "leave": leave,
            "pre": pre[-1] if pre else None,
            "during": {k: min(s[k] for s in during) for k in KEYS} if during else None,
            "post": post[0] if post else None,
        })
    return rows


def slope(values):
    n = len(values)
    if n < 2:
        return None
    mx, my = (n - 1) / 2, sum(values) / n
    den = sum((i - mx) ** 2 for i in range(n))
    return sum((i - mx) * (v - my) for i, v in enumerate(values)) / den


def classify(rows):
    posts = [r["post"]["int_free"] for r in rows if r["post"]]
    larg = [r["post"]["int_largest"] for r in rows if r["post"]]
    if len(posts) < 3 or not rows[0]["pre"]:
        return "not enough complete cycles"
    base = rows[0]["pre"]["int_free"]
    first_loss = base - posts[0]
    later = posts[1:]
    s = slope(later)
    if s is not None and s < -64 and later[-1] < later[0] - 256:
        return f"progressive: post free falls {-s:.0f} B per cycle after the first"
    if larg and larg[-1] < larg[0] - 1024 and abs(later[-1] - later[0]) <= 256:
        return "fragmentation: total stable, largest block shrinking"
    if first_loss > 256 and max(later) - min(later) <= 256:
        return f"one-time: {first_loss} B kept after the first cycle, flat afterwards"
    if max(posts) - min(posts) <= 1024:
        return f"bounded: post free within {max(posts) - min(posts)} B over the cycles"
    return "unclassified: review the table"


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("log")
    ap.add_argument("--settle", type=float, default=120.0)
    ap.add_argument("--pre", type=float, default=30.0)
    ap.add_argument("--anchor", choices=("station", "link"), default="station",
                    help="cycle boundaries: station join/leave (default) or K1G link up/down")
    a = ap.parse_args(argv)
    with open(a.log, encoding="utf-8", errors="replace") as f:
        samples, events = parse(f)
    rows = profile(samples, cycles(events, a.anchor), a.pre, a.settle)
    if not rows:
        print("no complete join/leave cycle")
        return 1
    base = rows[0]["pre"]
    hdr = "cyc  join_s  leave_s  phase   int_free int_larg dma_free dma_larg psram_free  d_int_free"
    print(hdr)
    for i, r in enumerate(rows, 1):
        for name in ("pre", "during", "post"):
            s = r[name]
            if s is None:
                print(f"{i:3d} {r['join']:7.0f} {r['leave']:8.0f}  {name:6s}  (no sample)")
                continue
            d = s["int_free"] - base["int_free"] if base and name == "post" else ""
            print(f"{i:3d} {r['join']:7.0f} {r['leave']:8.0f}  {name:6s} {s['int_free']:9d} {s['int_largest']:8d} {s['dma_free']:8d} "
                  f"{s['dma_largest']:8d} {s['psram_free']:10d}  {d}")
    posts = [r["post"]["int_free"] for r in rows if r["post"]]
    s = slope(posts)
    print(f"cycles={len(rows)} complete_post={len(posts)} slope_int_free_B_per_cycle={s:.1f}" if s is not None else f"cycles={len(rows)}")
    print("reading:", classify(rows))
    return 0


if __name__ == "__main__":
    sys.exit(main())
