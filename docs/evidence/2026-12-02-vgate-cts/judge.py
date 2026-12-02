"""Parse one private board log against the Vgate+CTS bench criteria. Usage: judge.py LOG [FROM_UTC] [TO_UTC]"""
import re, sys, json
log = sys.argv[1]; lo = sys.argv[2] if len(sys.argv) > 2 else ""; hi = sys.argv[3] if len(sys.argv) > 3 else "9"
r = dict(atrv=0, gaps=[], frames=0, frames_eq=0, frames_ne=[], frames_stale=0, timeouts=0, mismatch_lines=0, bad=0,
         enomem=0, alloc_fail=0, resets=0, vgate_drops=0, cts_drops=0, jump_ms=[], int_free_min=None, dma_largest_min=None,
         bench_free_min=None, sets=0, refused=0, security=0, last_status=None, cts_status=None)
latest = None; prev_us = None
def mn(k, v): r[k] = v if r[k] is None else min(r[k], v)
for line in open(log, encoding="utf-8", errors="replace"):
    ts = line[:24]
    if ts < lo or ts > hi: continue
    if "rst:" in line or "Guru" in line or "abort()" in line: r["resets"] += 1
    if "ENOMEM" in line or "rc=6 " in line and "write_rc" in line: r["enomem"] += 1
    if "alloc_fail" in line: r["alloc_fail"] += 1
    if "store-refused" in line: r["refused"] += 1
    if "security_refused" in line or "enc_change" in line: r["security"] += 1
    m = re.search(r"rx cmd=ATRV volts=([\d.]+) ms=\d+ us=(\d+)", line)
    if m:
        r["atrv"] += 1; latest = round(float(m.group(1)), 1); us = int(m.group(2))
        if prev_us: r["gaps"].append((us - prev_us) / 1000)
        prev_us = us; continue
    if "rx event=timeout" in line: r["timeouts"] += 1
    if "rx event=mismatch" in line or "rx event=bad" in line: r["mismatch_lines"] += 1
    if "VGATE link event=disconnect" in line or "link state=idle" in line: r["vgate_drops"] += 1; prev_us = None
    if " CTS link=0" in line: r["cts_drops"] += 1
    m = re.search(r"CTS auto action=(\w+).*jump_ms=(-?\d+)", line)
    if m and "reference" not in line:
        if m.group(1) in ("skip", "set") and m.group(2) != "0" or m.group(1) == "skip": r["jump_ms"].append(int(m.group(2)))
    if "CTS auto set" in line: r["sets"] += 1
    m = re.search(r"VGATE mem .*int_free=(\d+).*dma_largest=(\d+)", line)
    if m: mn("int_free_min", int(m.group(1))); mn("dma_largest_min", int(m.group(2)))
    if "VGATE status" in line: r["last_status"] = line[line.find("t_s="):].strip()[:260]
    if " CTS status" in line: r["cts_status"] = line[line.find("CTS status"):].strip()
    m = re.search(r"bench: tick=\d+ .* free=(\d+) .*labels=(.*)", line)
    if m:
        mn("bench_free_min", int(m.group(1)))
        v = re.search(r"\|VOLTAGE\|([^|]*)\|([^|]*)", m.group(2))
        if v and latest is not None:
            if v.group(1).endswith("V"):
                r["frames"] += 1
                if abs(float(v.group(1)[:-1]) - latest) < 1e-9: r["frames_eq"] += 1
                else: r["frames_ne"].append((ts, v.group(1), latest))
            else: r["frames_stale"] += 1
g = r.pop("gaps")
r["gap_ms"] = dict(n=len(g), min=min(g) if g else None, max=max(g) if g else None, out_0p9_1p1=sum(1 for x in g if x < 900 or x > 1100))
print(json.dumps(r, indent=1))
