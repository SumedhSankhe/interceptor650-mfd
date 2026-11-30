"""Export numeric evidence and allowlisted categorical fields from private BLE bench captures."""
import argparse
import csv
import json
import re
from contextlib import ExitStack
from pathlib import Path

NUMBER = re.compile(r"-?\d+")
MEMORY = "state us free min largest psram psmin pslargest".split()
EXCHANGE = "op kind seq size ok rtt_us first_us".split()
BATCH = ("record op kind bytes attempts ok corrupt timeouts elapsed_us rtt_min_us rtt_max_us "
         "rtt_p50_us rtt_p95_us count missing duplicate reordered span_us min_gap_us max_gap_us "
         "hertz sent accepted delivered queue_us").split()
FIELDS = {
    "dashboard": "tick design mode us free min largest psram psmin pslargest reset refresh_ms pixels".split(),
    "memory": MEMORY,
    "link": "source event item field value".split(),
    "exchange": ["source"] + EXCHANGE,
    "batch": ["source"] + BATCH,
}
PHASES = set("boot disabled initialized scanning advertising cycles idle workload endurance stress "
             "faults recovery stale_bond reinit rejected autonomous absent shutdown".split())
STATES = set("before_init initialized before_off off".split())
PAIR_STATUS = set("PAIRED ALREADY_PAIRED FAILED AUTHENTICATION_FAILURE AUTHENTICATION_TIMEOUT "
                  "CONNECTION_REJECTED REJECTED_BY_HANDLER PAIRING_CANCELED "
                  "PROTECTION_LEVEL_COULD_NOT_BE_MET ACCESS_DENIED".split())
# Events whose every field is an integer measurement, flag or status code.
LINK_EVENTS = set(
    "init_us off_us link secured updated update_status mtu tx_octets phy_status discovered "
    "connected connect_failed service paired subscribed subscribe_failed advertising peer_silent "
    "recovery_attempt recovered operation_timeout auth_timeout pairing_refused not_subscribed "
    "info_size status allocation_failed host_reset control_timeout host_found host_connected "
    "host_departed host_endurance host_service_absent host_subscribe_failed".split())
CATEGORICAL_EVENTS = {"host_pair": PAIR_STATUS, "host_wrong_passkey": PAIR_STATUS}
LETTER = re.compile(r"[A-Za-z]")


def parse(text):
    return dict(item.split("=", 1) for item in text.split(" labels=")[0].split() if "=" in item)


def records(path):
    """Yield (group, phase, ms, row) from one capture, discarding everything not allowlisted."""
    frame, item_number = None, 0
    for line in path.read_text(encoding="utf8").splitlines():
        item = json.loads(line)
        if item.get("phase") not in PHASES or "text" not in item:
            continue
        phase, ms, tag, text = item["phase"], item["ms"], item["tag"], item["text"]
        fields = parse(text)
        if tag == "bench":
            # A partial USB line may precede the intentional hard reset.
            frame = None if " labels=" not in text and phase == "boot" else (phase, ms, fields)
        elif tag == "example":
            if text.startswith("refresh_ms=") and frame:
                (frame_phase, frame_ms, row), frame = frame, None
                if int(fields["pixels"]) == 466 ** 2 and NUMBER.fullmatch(row.get("us", "")):
                    yield "dashboard", frame_phase, frame_ms, row | fields
        elif tag in ("bleq", "host") and fields:
            source = "board" if tag == "bleq" else "host"
            event = text.split("=", 1)[0]
            if event == "state":
                yield "memory", phase, ms, fields
            elif event in ("op", "host_op"):
                yield "exchange", phase, ms, dict(fields, source=source, op=fields[event])
            elif event in ("batch", "host_batch"):
                yield "batch", phase, ms, dict(fields, source=source, record="batch", op=fields[event])
            elif event in ("rx", "host_rx"):
                yield "batch", phase, ms, dict(fields, source=source, record="received", kind=fields[event])
            elif event in ("host_stream", "host_flood"):
                yield "batch", phase, ms, dict(fields, source=source, record=event[5:], kind=fields[event])
            elif event in LINK_EVENTS or event in CATEGORICAL_EVENTS:
                item_number += 1  # Groups the fields of one logged event.
                for key, value in fields.items():
                    yield "link", phase, ms, dict(source=source, event=event, item=str(item_number),
                                                  field=key, value=value)


def clean(group, key, value):
    """Return the value when it is allowlisted for this column, otherwise raise."""
    if key in ("source", "record"):
        allowed = value in ("board", "host", "batch", "received", "stream", "flood")
    elif key == "state":
        allowed = value in STATES
    elif key in ("op", "kind"):
        allowed = bool(LETTER.fullmatch(value))
    elif key in ("event", "field"):
        allowed = bool(re.fullmatch(r"[a-z_0-9]+", value))
    elif group == "link" and key == "value":
        allowed = bool(NUMBER.fullmatch(value)) or value in PAIR_STATUS
    else:
        allowed = bool(NUMBER.fullmatch(value))
    if not allowed:
        raise ValueError("unexpected value in " + key)
    return value


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("runs", nargs="+", help="public run label=private capture path")
    args = parser.parse_args()
    args.directory.mkdir(parents=True, exist_ok=True)
    with ExitStack() as files:
        writers = {}
        for group, names in FIELDS.items():
            stream = files.enter_context(
                (args.directory / (group + ".csv")).open("w", newline="", encoding="ascii"))
            writers[group] = csv.DictWriter(stream, ["run", "phase", "ms", *names], lineterminator="\n")
            writers[group].writeheader()
        for argument in args.runs:
            name, path = argument.split("=", 1)
            if not re.fullmatch(r"[a-z_0-9]+", name):
                raise ValueError("use a descriptive public run label")
            for group, phase, ms, fields in records(Path(path)):
                row = {"run": name, "phase": phase, "ms": int(ms)}
                for key in FIELDS[group]:
                    if key in fields:
                        row[key] = clean(group, key, fields[key])
                writers[group].writerow(row)


if __name__ == "__main__":
    main()
