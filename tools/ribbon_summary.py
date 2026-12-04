"""Summarise ribbon-emu / ribbon-emu-base console logs (emulator, MFD_STARTUP_HANDOFF_LOG).

  python tools/ribbon_summary.py <log>...

Per log: frames, queued area and per-frame refresh statistics from the "ribbon frame=" lines, the hand-off line
(hold end to first full dashboard frame) and the heap lines. Emulator timing is informational."""
import re
import statistics
import sys


def pct(v, p):
    v = sorted(v)
    return v[min(len(v) - 1, int(p * len(v)))]


for path in sys.argv[1:]:
    text = open(path, errors="replace").read()
    rows = re.findall(r"ribbon frame=(\d+) t_us=(\d+) inv_px=(\d+) refresh_us=(\d+)", text)
    drawn = [(int(i), int(r)) for _, _, i, r in rows if int(i) > 0]
    gaps = [int(rows[k + 1][1]) - int(rows[k][1]) for k in range(len(rows) - 1)]
    h = re.search(r"hold_end_to_dashboard_us=(\d+) final_full_refresh_us=(\d+)", text)
    print(f"== {path}")
    if rows and drawn:
        print(f" frames={len(rows)} frames_with_pixels={len(drawn)} inv_px_total={sum(i for i, _ in drawn)} "
              f"inv_px_max={max(i for i, _ in drawn)} inv_px_median={int(statistics.median(i for i, _ in drawn))}")
        r = [x for _, x in drawn]
        print(f" refresh_us(drawn frames): median={int(statistics.median(r))} p95={pct(r, .95)} max={max(r)}; "
              f"frame_gap_us: median={int(statistics.median(gaps))} max={max(gaps)}")
    if h:
        print(f" hold_end_to_first_full_dashboard_us={h.group(1)} final_full_refresh_us={h.group(2)}")
    for m in re.finditer(r"handoff mem=(\w+) us=\d+ int_free=(\d+) int_min=(\d+) ps_free=(\d+) ps_min=(\d+)", text):
        print(f" mem {m.group(1)}: int_free={m.group(2)} int_min={m.group(3)} ps_free={m.group(4)} ps_min={m.group(5)}")
