"""Replay a private Vgate pids JSONL offline. Run from the repository root."""
import argparse
import datetime as dt
import difflib
import json
import os
import subprocess
import sys


def replay(path, binary):
    if not os.path.exists(binary) and os.path.exists(binary + ".exe"):
        binary = os.path.normpath(binary + ".exe")  # Windows builds
    commands, summary = [], None
    start = None
    with open(path, encoding="utf-8") as src:
        for line in src:
            rec = json.loads(line)
            stamp = dt.datetime.fromisoformat(rec["utc"])
            if start is None:
                start = stamp
            delta = stamp - start
            ms = delta // dt.timedelta(milliseconds=1)
            event = rec["event"]
            if event == "tx":
                op = "tx " + rec["text"]
                if not rec["text"].isalnum() and rec["text"] != "AT@1":
                    raise ValueError("invalid command spelling")
            elif event == "rx":
                op = "rx " + bytes.fromhex(rec["hex"]).hex().upper()
            elif event == "reply":
                cmd = rec["command"]
                if not cmd.isalnum() and cmd != "AT@1":
                    raise ValueError("invalid reply command")
                op = f"reply {cmd} {int(not rec['timed_out'])}"
            elif event == "link_lost":
                op = "lost"
            else:
                op = "summary" if event == "summary" else "time"
            commands.append(f"{ms} {op}\n")
            if event == "summary":
                summary = rec
    result = subprocess.run([binary], input="".join(commands), text=True, capture_output=True, check=True)
    print(result.stdout, end="")
    if summary is None:
        print("Summary missing. Comparison unavailable.")
        return 2
    # Compare decoded Mode 01 support, attempted priority outcomes and responder values.
    actual = {}
    for line in result.stdout.splitlines():
        fields = line.split()
        if fields[0] in ("supported", "range"):
            actual[tuple(fields)] = True
        elif fields[0] == "status":
            actual[tuple(fields[:2])] = fields[2]
        elif fields[0] == "value":
            actual[tuple(fields[:3])] = [float(fields[3]), " ".join(fields[4:])]
        elif fields[0] == "frame" and fields[1] in summary["priority"]:
            actual[("value", *fields[1:3])] = fields[3]
    expected = {}
    for header, responder in summary["responders"].items():
        for bitmap in responder["bitmaps_read"]:
            expected[("range", header, str(int(bitmap[2:], 16)))] = True
        for pid in responder["supported"]:
            expected[("supported", header, str(int(pid[2:], 16)))] = True
    for cmd, rec in summary["priority"].items():
        pid = int(cmd[2:], 16)
        if ("status", cmd) not in actual:
            advertised = any(k[0] == "supported" and k[2] == str(pid) for k in actual)
            read = any(k[0] == "range" and k[2] == str((pid - 1) // 32 * 32) for k in actual)
            actual[("status", cmd)] = "missing" if advertised else "unsupported" if read else "range_not_read"
        expected[("status", cmd)] = rec["status"]
        for h, v in rec.get("values", {}).items():
            expected[("value", cmd, h)] = [float(v["value"]), v["unit"]] if v["status"] == "ok" else v["status"]

    def lines(items):
        return [f"{' '.join(k)} {items[k]}" for k in sorted(items)]

    diff = list(difflib.unified_diff(lines(expected), lines(actual), "Python summary", "C++ replay", lineterm=""))
    print("\n".join(diff) if diff else "Mode 01 summary diff: none")
    return int(bool(diff))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture")
    parser.add_argument("--binary", default="simulator/build/obd_replay")
    args = parser.parse_args()
    sys.exit(replay(args.capture, args.binary))
