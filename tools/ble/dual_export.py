"""Export sanitized, machine-readable evidence from private concurrent-BLE captures.

Only numeric fields and allowlisted categorical values are written. Dashboard label text, host
wall-clock times, device names, addresses, keys, passkeys and service identifiers never appear in
the captures' exported form. Unknown categorical values raise instead of being written.
"""
import argparse
import csv
import re
from contextlib import ExitStack
from pathlib import Path

from dual_summary import Capture, clock_minutes, pacific

NUMBER = re.compile(r"-?\d+(\.\d+)?")
NAME = re.compile(r"[a-z][A-Za-z0-9_]{0,79}")
CATEGORICAL = {
    "ln": {"obd", "phone", "ptime"},
    "op": set("wncremtg"),
    "host_op": {"w", "n"},
    "kind": set("ABCDEFGHIJKLMNOPQRSTUVWXYZ"),
    "batch": set("wncremtg"),
    "state": {"boot", "before_init", "initialized", "before_off", "off", "sample"},
    "error": {"none", "RuntimeError", "TimeoutError", "OSError", "CancelledError", "SerialTimeoutException"},
    "reason": {"retained_key_refused"},
    "status": {"PAIRED", "ALREADY_PAIRED", "FAILED", "AUTHENTICATION_FAILURE", "AUTHENTICATION_TIMEOUT",
               "CONNECTION_REJECTED", "REJECTED_BY_HANDLER", "PAIRING_CANCELED",
               "PROTECTION_LEVEL_COULD_NOT_BE_MET", "ACCESS_DENIED"},
}
FIELDS = {
    "dashboard": "tick design mode us rtc layout free min largest psram psmin pslargest reset refresh pixels "
                 "clock_minutes clock_offset_minutes".split(),
    "resources": "us cpu0_permille cpu1_permille free min largest dfree dmin dlargest psram pslargest st_lvgl st_host st_ctrl st_obd "
                 "st_phone st_console st_monitor st_ptime st_timer touch_polls touch_pressed touch_max_us obd phone".split(),
    "ops": "source ln op kind seq size metric ok t_us rtt_us late_us first_us status".split(),
    "batches": "ln batch kind bytes attempts ok corrupt timeouts elapsed_us rtt_min_us rtt_max_us".split(),
    "receivers": "receiver ln kind count bytes missing duplicate reordered corrupt span_us min_gap_us max_gap_us".split(),
    "memory_states": "state us free min largest dfree dmin dlargest psram psmin pslargest".split(),
    "checks": "check field value".split(),
    "events": "event item field value".split(),
}


def clean(key, value):
    if key == "status" and NUMBER.fullmatch(str(value)):
        return value  # Board operation status codes are numeric; pairing statuses are categorical.
    if key in CATEGORICAL:
        if value not in CATEGORICAL[key]:
            raise ValueError("unexpected %s value" % key)
        return value
    if key in ("check", "field", "event", "segment", "source", "receiver"):
        value = re.sub(r"#(\d+)$", r"_repeat\1", value)  # Repeated segments are numbered by the summary.
        if not NAME.fullmatch(value):
            raise ValueError("unexpected %s value" % key)
        return value
    if not NUMBER.fullmatch(str(value)):
        raise ValueError("non-numeric %s" % key)
    return value


def rows(capture):
    for f in capture.frames:
        clock = f["labels"].split("|")[1]
        shown = clock_minutes(clock, (f["tick"] // 22) % 2 == 1)
        row = {k: f[k] for k in FIELDS["dashboard"] if k in f}
        if shown is not None:
            local = pacific(f["h"])
            expected = local.hour * 60 + local.minute
            row.update(clock_minutes=shown, clock_offset_minutes=(shown - expected + 720) % 1440 - 720)
        yield "dashboard", f, row
    for r in capture.res:
        row = {k: r[k] for k in FIELDS["resources"] if k in r}
        row.update(cpu0_permille=r["cpu0"], cpu1_permille=r["cpu1"])
        yield "resources", r, row
    for o in capture.ops:
        yield "ops", o, dict({k: o[k] for k in FIELDS["ops"] if k in o}, source="board")
    for o in capture.host_ops:
        row = {k: o[k] for k in FIELDS["ops"] if k in o and k != "op"}
        yield "ops", o, dict(row, source="host", op=o["host_op"])
    for b in capture.batches:
        yield "batches", b, {k: b[k] for k in FIELDS["batches"] if k in b}
    for r in capture.rx:
        if r["kind"] == "isolation":
            for key in ("foreign", "wrong_conn", "unexpected_notify", "wrong_link_access"):
                yield "receivers", r, dict(receiver="board_isolation", ln=r["ln"], kind="Z", count=r[key],
                                           bytes=0, missing=0, duplicate=0, reordered=0, corrupt=0,
                                           span_us=0, min_gap_us=0, max_gap_us=0, field=key)
            continue
        row = {k: r[k] for k in FIELDS["receivers"] if k in r}
        row.update(receiver="board" if r["kind"] == "rx" else "host", kind=r.get("rx") or r.get("host_rx"))
        yield "receivers", r, row
    for s in capture.states:
        yield "memory_states", s, {k: s[k] for k in FIELDS["memory_states"] if k in s}
    for c in capture.checks:
        for key, value in c.items():
            if key in ("phase", "segment", "h", "host_check"):
                continue
            yield "checks", c, dict(check=c["host_check"], field=key, value=value)
    for index, e in enumerate(capture.events):
        if e["key"] in ("host_test", "done"):
            continue
        for key, value in e.items():
            if key in ("phase", "segment", "h", "key"):
                continue
            if NUMBER.fullmatch(str(value)) or (key in CATEGORICAL and value in CATEGORICAL[key]):
                yield "events", e, dict(event=e["key"], item=index, field=key, value=value)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("runs", nargs="+", help="public run label=private capture path")
    args = parser.parse_args()
    args.directory.mkdir(parents=True, exist_ok=True)
    with ExitStack() as stack:
        writers = {}
        for group, names in FIELDS.items():
            stream = stack.enter_context((args.directory / (group + ".csv")).open("w", newline="", encoding="ascii"))
            extra = ["run", "phase", "segment"]
            writers[group] = csv.DictWriter(stream, extra + names + (["field"] if group == "receivers" else []),
                                            lineterminator="\n", extrasaction="raise")
            writers[group].writeheader()
        for argument in args.runs:
            label, path = argument.split("=", 1)
            if not NAME.fullmatch(label):
                raise ValueError("use a descriptive public run label")
            capture = Capture(path)
            for group, source, row in rows(capture):
                out = {"run": label, "phase": clean("segment", source["phase"]),
                       "segment": clean("segment", source["segment"])}
                for key, value in row.items():
                    if key == "value" and group == "checks" and not NUMBER.fullmatch(str(value)):
                        out[key] = clean("error", value)
                    elif key == "value" and group == "events" and not NUMBER.fullmatch(str(value)):
                        out[key] = value  # Already checked against the categorical allowlist.
                    elif key == "field":
                        out[key] = clean("field", value)
                    else:
                        out[key] = clean(key, str(value))
                writers[group].writerow(out)


if __name__ == "__main__":
    main()
