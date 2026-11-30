"""Validate and summarize one private BLE bench capture. Frame times come from the board's LVGL monitor."""
import argparse
import json
import statistics
import sys
from collections import defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from verify_endurance import verify_labels  # noqa: E402

from checks import fields as parse  # noqa: E402
from checks import percentile  # noqa: E402

MEMORY = ("free", "min", "largest", "psram", "psmin", "pslargest")
TIMINGS = ("init_us", "off_us", "scan_us", "conn_us", "mtu_us", "disc_us", "pair_us", "sub_us",
           "restart_us", "recover_us", "silent_us", "host_scan_ms", "host_connect_ms",
           "host_pair_ms", "host_release_ms", "rssi")


def spread(values):
    return "n=%d min=%s median=%s p95=%s max=%s" % (
        len(values), min(values), statistics.median(values), percentile(values, 0.95), max(values))


def load(path):
    """Return (frames, events, faults). Frames carry their phase and refresh time."""
    frames, events, faults, last = [], [], 0, None
    for line in path.read_text(encoding="utf8").splitlines():
        record = json.loads(line)
        if record.get("fault"):
            faults += 1
            continue
        phase, tag, text = record["phase"], record["tag"], record["text"]
        head, _, labels = text.partition(" labels=")
        if tag == "bench":
            if not labels and phase == "boot":
                continue  # A partial line from before the intentional reset.
            last = {k: int(v) for k, v in parse(head).items()}
            verify_labels(dict(last, labels=labels))
            last["phase"] = phase
        elif tag == "example":
            fields = parse(head)
            if "uptime_us" in fields:
                print("first dashboard refresh: boot log %d ms, application uptime %s us, render %s ms" % (
                    record["ms"], fields["uptime_us"], fields["render_ms"]))
            if "refresh_ms" in fields and last:
                if int(fields["pixels"]) != 466 ** 2:
                    raise ValueError("incomplete display refresh")
                frames.append(dict(last, refresh=int(fields["refresh_ms"])))
                last = None
        else:
            fields = parse(head)
            if fields:
                events.append((phase, "board" if tag == "bleq" else "host", head.split("=", 1)[0], fields))
    return frames, events, faults


def check_continuity(frames):
    for a, b in zip(frames, frames[1:]):
        if b["tick"] != a["tick"] + 1 or b["us"] <= a["us"] or b["reset"] != a["reset"]:
            raise ValueError("discontinuous dashboard clock, missing refresh or reset at tick %d" % b["tick"])


def dashboard(frames):
    phases = list(dict.fromkeys(f["phase"] for f in frames))
    print("\n== dashboard refresh ms by phase: frames, then median/p95/max for cool, warm, instrument")
    for phase in phases:
        rows = [f for f in frames if f["phase"] == phase]
        faces = []
        for face in range(3):
            values = [f["refresh"] for f in rows if f["design"] == face]
            faces.append("%s/%s/%s" % (statistics.median(values), percentile(values, 0.95), max(values))
                         if values else "-")
        print("%-12s %4d  %s" % (phase, len(rows), "  ".join(faces)))
    print("\n== sampled memory by phase: minimum of each column (bytes)")
    print("%-12s %s" % ("phase", " ".join("%9s" % key for key in MEMORY)))
    for phase in phases:
        rows = [f for f in frames if f["phase"] == phase]
        print("%-12s %s" % (phase, " ".join("%9d" % min(f[key] for f in rows) for key in MEMORY)))
    print("%-12s %s" % ("maximum free", " ".join("%9d" % max(f[key] for f in frames) for key in MEMORY)))


def exchanges(events):
    """Per-batch delivery, rate, round trip and one-way payload throughput.
    Single-operation batches and unbatched host operations are pooled per phase."""
    print("\n== exchanges: phase source op kind bytes ok/attempts rate_hz interval_us "
          "rtt median/p95/max us [first byte median us] payload_Bps")
    pending, pooled, interval = defaultdict(list), defaultdict(list), 0

    def show(phase, source, op, kind, size, ok, attempts, rate, timing, first, throughput):
        print("%-10s %-5s %s %s %4s %6d/%-6d %7s %6d  %-24s %-8s %8s" % (
            phase, source, op, kind, size, ok, attempts, rate, interval, timing, first, throughput))

    def timing_of(times):
        return "%s/%s/%s" % (statistics.median(times), percentile(times, 0.95), max(times))

    for phase, source, event, fields in events:
        if "itvl_us" in fields and fields.get("link") != "0":
            interval = int(fields["itvl_us"]) or interval
        if event in ("op", "host_op"):
            pending[(phase, source, fields[event], fields["kind"])].append((phase, fields))
        elif event in ("batch", "host_batch"):
            ops = pending.pop((phase, source, fields[event], fields["kind"]), [])
            attempts, ok, elapsed = int(fields["attempts"]), int(fields["ok"]), int(fields["elapsed_us"])
            if attempts == 1 and ops:
                pooled[(phase, source, fields[event], fields["kind"], fields["bytes"])] += ops
                continue
            good = [o for _, o in ops if o["ok"] == "1"]
            times = [int(o["rtt_us"]) for o in good]
            if times:
                timing = timing_of(times)
            elif "rtt_p50_us" in fields:
                timing = "%s/%s/%s" % (fields["rtt_p50_us"], fields["rtt_p95_us"], fields["rtt_max_us"])
            else:
                timing = "-/-/%s" % fields.get("rtt_max_us", "-")
            first = [int(o["first_us"]) for o in good if int(o.get("first_us", 0))]
            show(phase, source, fields[event], fields["kind"], fields["bytes"], ok, attempts,
                 "%.1f" % (attempts * 1e6 / max(elapsed, 1)), timing,
                 statistics.median(first) if first else "",
                 "%.0f" % (ok * int(fields["bytes"]) * 1e6 / max(elapsed, 1)))
    for (_, source, op, kind), ops in pending.items():
        for phase, fields in ops:
            pooled[(phase, source, op, kind, fields["size"])].append((phase, fields))
    for (phase, source, op, kind, size), ops in pooled.items():
        good = [o for _, o in ops if o["ok"] == "1"]
        times = [int(o["rtt_us"]) for o in good]
        first = [int(o["first_us"]) for o in good if int(o.get("first_us", 0))]
        show(phase, source, op, kind, size, len(good), len(ops), "pooled",
             timing_of(times) if times else "-/-/-", statistics.median(first) if first else "", "")


def received(events):
    print("\n== received streams: phase receiver kind count bytes missing/duplicate/reordered/corrupt "
          "span_us gap min/max us payload_Bps")
    for phase, source, event, fields in events:
        if event in ("rx", "host_rx"):
            span = int(fields["span_us"])
            print("%-10s %-5s %s %6s %8s %s/%s/%s/%s %10d %7s/%-8s %8.0f" % (
                phase, source, fields[event], fields["count"], fields["bytes"], fields["missing"],
                fields["duplicate"], fields["reordered"], fields["corrupt"], span,
                fields["min_gap_us"], fields["max_gap_us"],
                int(fields["bytes"]) * 1e6 / span if span else 0))
        elif event in ("host_stream", "host_flood", "host_endurance"):
            print("%-10s %-5s %s" % (phase, source, " ".join("%s=%s" % kv for kv in fields.items())))


def link(events):
    print("\n== radio memory samples")
    for phase, _, event, fields in events:
        if event == "state":
            print("%-12s %-12s %s" % (phase, fields["state"], " ".join("%s=%s" % (k, fields[k]) for k in MEMORY)))
    print("\n== link timings and signal")
    values = defaultdict(list)
    for phase, _, event, fields in events:
        for key in TIMINGS:
            if key in fields and not (key == "rssi" and event == "status"):
                name = key
                if key == "pair_us":
                    name += "(initiated=%s,paired=%s)" % (fields.get("initiated"), fields.get("paired"))
                if key in ("scan_us", "rssi") and fields.get("discovered") == "0":
                    name += "(not found)"
                values[name].append(int(fields[key]))
    for name, items in values.items():
        print("%-34s %s" % (name, spread(items)))
    print("\n== link, security and recovery events (count)")
    counts = defaultdict(int)
    for phase, source, event, fields in events:
        if event in ("link", "secured", "updated", "mtu", "tx_octets", "phy_status", "status"):
            keys = [k for k in ("link", "secured", "reason", "status", "stale_key", "itvl_us", "latency",
                                "timeout_ms", "enc", "auth", "bonded", "keysize", "mtu", "tx_octets",
                                "rx_octets", "txphy", "rxphy") if k in fields and not (event == "status" and k == "status")]
            counts[event + ": " + " ".join("%s=%s" % (k, fields[k]) for k in keys)] += 1
        elif event not in ("state", "op", "host_op", "batch", "host_batch", "rx", "host_rx", "done",
                           "host_stream", "host_flood", "discovered", "connected", "service", "paired",
                           "subscribed", "init_us", "off_us", "update_status", "host_found",
                           "host_connected", "host_departed", "advertising", "info_size"):
            counts["%s %s: %s" % (phase, source, " ".join("%s=%s" % kv for kv in fields.items()))] += 1
    for name, count in counts.items():
        print("%4d  %s" % (count, name))


def endurance(frames, events):
    rows = [f for f in frames if f["phase"] == "endurance"]
    if not rows:
        return
    duration = (rows[-1]["us"] - rows[0]["us"]) / 1e6
    print("\n== endurance: %d consecutive full refreshes over %.3f s" % (len(rows), duration))
    coverage = {(r["design"], r["mode"], r["tick"] % 22) for r in rows}
    complete = all((face, mode, scene) in coverage
                   for face in range(3) for mode in range(3) for scene in range(18, 22))
    units = {(r["tick"] // 22) % 2 for r in rows}
    delivered = sum(1 for phase, _, event, fields in events
                    if phase == "endurance" and event in ("op", "host_op") and fields["ok"] == "1")
    failed = sum(1 for phase, _, event, fields in events
                 if phase == "endurance" and event in ("op", "host_op") and fields["ok"] != "1")
    print("fault matrix complete=%s units=%s verified exchanges=%d failed=%d" % (
        complete, sorted(units), delivered, failed))
    for key in ("free", "largest", "psram", "pslargest"):
        deltas = [b[key] - a[key] for a, b in zip(rows, rows[396:])] or [0]
        print("matched workload delta %-9s pairs=%d min=%d median=%s max=%d" % (
            key, len(deltas), min(deltas), statistics.median(deltas), max(deltas)))
    if duration < 600 or not complete or units != {0, 1} or delivered < 600 or failed:
        raise ValueError("endurance duration, coverage or delivery check failed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    args = parser.parse_args()
    frames, events, faults = load(args.log)
    print("faults %d, dashboard frames %d (ticks %d-%d), device clock %.3f s" % (
        faults, len(frames), frames[0]["tick"], frames[-1]["tick"],
        (frames[-1]["us"] - frames[0]["us"]) / 1e6))
    dashboard(frames)
    link(events)
    exchanges(events)
    received(events)
    check_continuity(frames)
    endurance(frames, events)
    if faults:
        raise ValueError("firmware fault in capture")
    print("\ncapture checks passed")


if __name__ == "__main__":
    main()
