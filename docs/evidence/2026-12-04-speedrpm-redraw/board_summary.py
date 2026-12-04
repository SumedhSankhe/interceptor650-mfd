"""Summarize `lvp=refresh` lines (MFD_HEAP_REFRESH_LOG) per mode and page from a board capture.

usage: board_summary.py LOG [LOG ...]
Full-panel refreshes are those with 217,156 pixels; the others are partial. The first 25 s after the first line are
skipped (boot, startup animation). Mode 0 = Telemetry (page 0 Health, 1 Riding, 2 Tuning), 1 = Speed and RPM.
"""
import re
import sys
from collections import defaultdict
from datetime import datetime

FULL = 217156
NAMES = {(0, 0): 'Telemetry Health', (0, 1): 'Telemetry Riding', (0, 2): 'Telemetry Tuning', (1, 0): 'Speed and RPM',
         (2, 0): 'Hybrid', (3, 0): 'Navigation', (4, 0): 'Codes'}


def pct(values, q):
    values = sorted(values)
    return values[min(len(values) - 1, max(0, -(-len(values) * q // 100) - 1))]


for path in sys.argv[1:]:
    rows = defaultdict(list)
    first = None
    for line in open(path, errors='replace'):
        m = re.match(r'(\S+Z) .*lvp=refresh mode=(\d+) page=(\d+) pixels=(\d+) us=(\d+)', line)
        if not m:
            continue
        t = datetime.fromisoformat(m.group(1).replace('Z', '+00:00'))
        first = first or t
        if (t - first).total_seconds() < 25:
            continue
        rows[(int(m.group(2)), int(m.group(3)))].append((int(m.group(4)), int(m.group(5)), t))
    print(path)
    for key in sorted(rows):
        r = rows[key]
        span = (r[-1][2] - r[0][2]).total_seconds() or 1
        full = [us for px, us, _ in r if px == FULL]
        part = [(px, us) for px, us, _ in r if px != FULL]
        out = f'  {NAMES.get(key, key):17s} refreshes={len(r):4d} over {span:5.0f} s ({len(r) / span:.2f}/s) full={len(full):4d}'
        if full:
            out += f' | full us median/p95/max={int(pct(full, 50))}/{pct(full, 95)}/{max(full)}'
        if part:
            px = [p for p, _ in part]; us = [u for _, u in part]
            out += (f' | partial={len(part)} pixels min/median/max={min(px)}/{int(pct(px, 50))}/{max(px)}'
                    f' us median/p95/max={int(pct(us, 50))}/{pct(us, 95)}/{max(us)}')
        print(out)
