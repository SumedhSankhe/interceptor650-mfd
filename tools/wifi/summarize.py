"""Summarize sanitized captures. Frame times come from the board's LVGL monitor."""
import argparse
from collections import Counter, defaultdict
import json
import math
from pathlib import Path
import statistics
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from verify_endurance import verify_labels


def percentile(values, fraction):
    return sorted(values)[math.ceil(len(values) * fraction) - 1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    args = parser.parse_args()
    frames = []
    transfers = defaultdict(list)
    batches = defaultdict(list)
    faults = 0
    last = None
    for line in args.log.read_text(encoding="utf8").splitlines():
        record = json.loads(line)
        if record.get("fault"):
            faults += 1
            continue
        phase, text = record["phase"], record["text"]
        fields, _, labels = text.partition(" labels=")
        if "=" not in fields or any("=" not in item for item in fields.split()):
            continue
        fields = dict(item.split("=", 1) for item in fields.split())
        if "tick" in fields and not labels and phase == "boot":
            # USB may carry a partial line from the previous image before reset.
            continue
        if "tick" in fields:
            last = {k: int(v) for k, v in fields.items()}
            verify_labels(dict(last, labels=labels))
            last["phase"] = phase
        elif "refresh_ms" in fields and last:
            if int(fields["pixels"]) != 466**2:
                raise ValueError("incomplete display refresh")
            frames.append(dict(last, refresh=int(fields["refresh_ms"])))
            last = None
        elif "rtt_us" in fields:
            transfers[(phase, fields["kind"])].append(fields)
        elif "batch" in fields:
            batches[(phase,fields["batch"],fields["bytes"])].append(fields)
        elif any(k in fields for k in ("state","assoc_us","scan_us","init_us","connect_failed")):
            print(phase, text)
    print("faults", faults)
    print("frames", Counter(r["phase"] for r in frames))
    for key, items in transfers.items():
        times = [int(v["rtt_us"]) for v in items if v["ok"] == "1"]
        if times:
            print("rtt_us", key, len(times), len(items), statistics.median(times), percentile(times,.95), max(times))
    for key, items in batches.items():
        each_way = sum(int(v["ok"]) * int(v["bytes"]) for v in items)
        duration = sum(int(v["elapsed_us"]) for v in items)
        print("payload_Bps_each_way", key, round(each_way * 1e6 / duration))
    rows = [r for r in frames if r["phase"] == "endurance"]
    if not rows:
        return
    duration = (rows[-1]["us"]-rows[0]["us"])/1e6
    print("endurance_seconds", duration)
    for k in ("free","min","largest","psram","psmin","pslargest"):
        print(k, min(r[k] for r in rows), max(r[k] for r in rows))
    for face in range(3):
        values = [r["refresh"] for r in rows if r["design"] == face]
        print("refresh_ms", face, len(values), statistics.median(values), percentile(values,.95), max(values))
    if faults or duration < 600 or rows[-1]["tick"]-rows[0]["tick"]+1 != len(rows):
        raise ValueError("endurance duration, continuity or fault check failed")
    if any(b["tick"] != a["tick"]+1 or b["us"] <= a["us"] or b["reset"] != a["reset"]
           for a,b in zip(rows,rows[1:])):
        raise ValueError("discontinuous dashboard clock or reset")
    fixture_coverage = {(r["design"],r["mode"],r["tick"]%22) for r in rows}
    if any((face,mode,scene) not in fixture_coverage
           for face in range(3) for mode in range(3) for scene in range(18,22)):
        raise ValueError("incomplete face, mode or fault coverage")
    delivered = [v for (phase,kind),items in transfers.items() if phase == "endurance"
                 for v in items if int(v["ok"])]
    if len(delivered) < 600 or len({int(v["seq"]) for v in delivered}) != len(delivered):
        raise ValueError("insufficient verified periodic exchanges or repeated sequence")
    for k in ("free","largest","psram"):
        deltas = [b[k]-a[k] for a,b in zip(rows,rows[396:])]
        print("matched_workload_delta", k, min(deltas), max(deltas))


if __name__ == "__main__":
    main()
