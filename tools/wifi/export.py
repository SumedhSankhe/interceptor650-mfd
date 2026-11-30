"""Export numeric evidence and allowlisted categorical fields from private USB logs."""
import argparse
import csv
import json
from pathlib import Path
import re

FIELDS = {
    "dashboard": "tick design mode us free min largest psram psmin pslargest reset refresh_ms pixels",
    "radio": "state us free min largest psram psmin pslargest init_us discovered auth scan_us assoc_us dhcp_us rssi connect_failed associated reason link ip",
    "exchange": "kind seq size ok rtt_us",
    "batch": "batch bytes attempts ok corrupt elapsed_us",
}
PHASES = set("boot disabled initialized bad_auth scanning cycles idle transport faults recovery dhcp_fault reinit endurance stress softap shutdown".split())
STATES = set("before_init initialized disconnected connected off ap_started".split())
NUMBER = re.compile(r"-?\d+")


def records(path):
    current = None
    for line in path.read_text(encoding="utf8").splitlines():
        item = json.loads(line)
        if item.get("phase") not in PHASES or "text" not in item:
            continue
        fields = dict(t.split("=",1) for t in item["text"].split(" labels=")[0].split() if "=" in t)
        if item["tag"] == "bench":
            if " labels=" not in item["text"] and item["phase"] == "boot":
                # Discard a partial USB line from before the intentional hard reset.
                current = None
                continue
            current = (item["phase"], item["ms"], fields)
            continue
        if item["tag"] == "example" and item["text"].startswith("refresh_ms=") and current:
            phase, ms, frame = current
            current = None
            if int(fields["pixels"]) != 466**2 or not NUMBER.fullmatch(frame.get("us","")):
                continue
            yield "dashboard", phase, ms, frame | fields
        elif item["tag"] == "wifiq":
            group = "batch" if "batch" in fields else "exchange" if "kind" in fields else "radio"
            if any(k in fields for k in FIELDS[group].split()):
                yield group, item["phase"], item["ms"], fields


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("runs", nargs="+", help="public run label=private log path")
    args = parser.parse_args()
    args.directory.mkdir(parents=True, exist_ok=True)
    from contextlib import ExitStack
    with ExitStack() as files:
        writers = {}
        for group, names in FIELDS.items():
            stream = files.enter_context((args.directory / (group + ".csv")).open("w",newline="",encoding="ascii"))
            writer = csv.DictWriter(stream, ["run","phase","ms",*names.split()], lineterminator="\n")
            writer.writeheader()
            writers[group] = writer
        for arg in args.runs:
            name, path = arg.split("=",1)
            if not re.fullmatch(r"[a-z_]+",name):
                raise ValueError("use a descriptive public run label")
            for group, phase, ms, fields in records(Path(path)):
                row = {"run":name, "phase":phase, "ms":int(ms)}
                for key in FIELDS[group].split():
                    if key not in fields:
                        continue
                    value = fields[key]
                    allowed = STATES if key == "state" else {"T","U","H"} if key in ("kind","batch") else None
                    if not (value in allowed if allowed else NUMBER.fullmatch(value)):
                        raise ValueError("unexpected value in " + key)
                    row[key] = value
                writers[group].writerow(row)


if __name__ == "__main__":
    main()
