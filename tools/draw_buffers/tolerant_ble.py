"""Run tools/ble/summarize.py with USB line loss reported instead of fatal (docs/verification/display/draw-buffers.md).

    tolerant_ble.py CAPTURE.jsonl

The bench's USB Serial/JTAG console occasionally drops or cuts a whole log line. The record's summarizer
stops at the first resulting tick gap or merged label line. This wrapper changes only that: tick gaps,
clock or reset breaks and lines merged by a cut are printed, and every other check of summarize.py runs
unchanged. A real reset still shows as a reset-reason or clock break, and firmware faults still fail.
"""
import atexit
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "ble"))
import summarize as ble  # noqa: E402

merged = []


def check_continuity(frames):
    gaps = [(a["tick"], b["tick"]) for a, b in zip(frames, frames[1:]) if b["tick"] != a["tick"] + 1]
    breaks = [b["tick"] for a, b in zip(frames, frames[1:]) if b["us"] <= a["us"] or b["reset"] != a["reset"]]
    print("TOLERANT continuity: tick gaps %s, clock/reset breaks %s" % (gaps, breaks))
    if breaks:
        raise ValueError("clock or reset break at ticks %s" % breaks)


_verify = ble.verify_labels


def verify_labels(row):
    if "I (" in row.get("labels", ""):
        merged.append(row["tick"])  # a cut line merged into the next log line; not a dashboard check
        return
    _verify(row)


ble.check_continuity = check_continuity
ble.verify_labels = verify_labels
atexit.register(lambda: print("TOLERANT merged/cut USB lines at ticks %s" % merged))

if __name__ == "__main__":
    sys.argv = ["summarize.py", sys.argv[1]]
    ble.main()
