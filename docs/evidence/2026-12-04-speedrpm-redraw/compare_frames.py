import re, sys
names = {0: 'Telemetry', 1: 'SpeedRpm', 2: 'Hybrid', 3: 'Navigation', 4: 'Codes'}

def load(path):
    """tick -> (mode, labels, crc of the last refresh before the next tick's bench line, refresh count)"""
    ticks = {}; cur = None; last_crc = None
    for line in open(path, errors='replace'):
        m = re.search(r'bench: tick=(\d+) design=\d+ mode=(\d+) .*labels=(.*)', line)
        if m:
            cur = int(m.group(1))
            ticks[cur] = {'mode': int(m.group(2)), 'labels': m.group(3).strip(), 'crc': last_crc, 'n': 0}
            continue
        m = re.search(r'refresh_log pixels=(\d+) .* crc=([0-9a-f]+)', line)
        if m and cur is not None:
            last_crc = m.group(2)
            ticks[cur]['crc'] = last_crc
            ticks[cur]['n'] += 1
    return ticks

a, b = load(sys.argv[1]), load(sys.argv[2])
stats = {}
bad = []
for t in sorted(set(a) & set(b)):
    x, y = a[t], b[t]
    if x['mode'] != y['mode'] or x['labels'] != y['labels']:
        k = (x['mode'], 'inputs differ')
    elif x['crc'] == y['crc']:
        k = (x['mode'], 'same frame')
    else:
        k = (x['mode'], 'FRAME DIFFERS')
        bad.append((t, x, y))
    stats[k] = stats.get(k, 0) + 1
for (md, what), n in sorted(stats.items()):
    print(f'{names.get(md, md):11s} {what:14s} {n}')
for t, x, y in bad[:10]:
    print('differs at tick', t, x['mode'], x['labels'], x['crc'], y['crc'])
