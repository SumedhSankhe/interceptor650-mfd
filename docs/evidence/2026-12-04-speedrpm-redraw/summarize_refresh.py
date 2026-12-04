import re, sys, statistics as st
from collections import defaultdict
names = {0: 'Telemetry', 1: 'SpeedRpm', 2: 'Hybrid', 3: 'Navigation', 4: 'Codes'}
for path in sys.argv[1:]:
    mode = None; tick = None
    rows = defaultdict(list)   # mode -> list of (pixels, flushes)
    per_tick = defaultdict(lambda: defaultdict(int))  # mode -> tick -> refreshes
    for line in open(path, errors='replace'):
        m = re.search(r'bench: tick=(\d+) design=\d+ mode=(\d+)', line)
        if m:
            tick, mode = int(m.group(1)), int(m.group(2)); continue
        m = re.search(r'refresh_log pixels=(\d+) flushes=(\d+) box=(\S+) refresh_us=(\d+)', line)
        if m and mode is not None:
            rows[mode].append((int(m.group(1)), int(m.group(2)), m.group(3), int(m.group(4))))
            per_tick[mode][tick] += 1
    print(path)
    for md in sorted(rows):
        r = rows[md]
        px = [x[0] for x in r]; fl = [x[1] for x in r]
        full = sum(1 for p in px if p == 217156)
        zero = sum(1 for p in px if p == 0)
        ticks = len(per_tick[md])
        print(f'  {names.get(md, md):11s} refreshes={len(r):3d} ticks={ticks:3d} refreshes/tick={len(r)/ticks:.2f} '
              f'pixels min/median/max={min(px)}/{int(st.median(px))}/{max(px)} full={full} zero={zero} '
              f'flushes median={int(st.median(fl))} us median={int(st.median(x[3] for x in r))}')
