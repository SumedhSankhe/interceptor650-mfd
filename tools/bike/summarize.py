"""Summarize a board log captured with tools/bike/session.sh (or tools/cts/bench.py).

    python3 tools/bike/summarize.py ~/mfd-private/live/<log>

Prints a plain-text report for the on-bike stationary session (#15, #6, ADR-016, ADR-018):
boots and crashes, the OBD link and its counters, telemetry values by metric, trouble-code reads,
the battery-voltage check against the notes typed during the session, and the Royal Enfield app
link (pod) with its navigation frames and clock. The report may contain values only; it prints no
device address. Keep the log and the report private.

Each log line is "<host UTC stamp> <board line>"; HOST lines are the capture tool's own.
"""
import re
import sys
from collections import Counter, defaultdict
from datetime import datetime

STAMP = re.compile(r"^(\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}\.\d{3})Z (.*)$")
KV = re.compile(r"(\w+)=(\S+)")
NUMBER = re.compile(r"(-?\d+(?:\.\d+)?)")
ALERTS = ("Guru Meditation", "abort()", "assert failed", "Backtrace", "E (")
WINDOW_S = 20  # a voltage reading counts for a note within this many seconds


def parse(path):
    """Yield (datetime, text) for every stamped line."""
    with open(path, encoding="utf-8", errors="replace") as f:
        for raw in f:
            m = STAMP.match(raw.rstrip("\n"))
            if m:
                yield datetime.fromisoformat(m.group(1)), m.group(2)


def fields(text):
    return dict(KV.findall(text))


def body(text, marker):
    """The part of a line after a marker such as 'OBD status ', or None."""
    i = text.find(marker)
    return text[i + len(marker):] if i >= 0 else None


def as_float(value):
    try:
        return float(value)
    except (TypeError, ValueError):
        return None


def summarize(lines):
    report = []
    first = last = None
    boots = alerts = 0
    alert_samples = []
    notes = []
    status = []
    link_up = link_down = 0
    events = defaultdict(list)    # metric -> [(t, value, quality, source)]
    readings = defaultdict(list)  # displayed snapshot values
    params = Counter()
    dtc = []
    pod_states = Counter()
    pod_times = []
    nav = Counter()
    nav_icons = Counter()
    heap_min = None

    for t, text in lines:
        first = first or t
        last = t
        if text.startswith("HOST note "):
            notes.append((t, text[len("HOST note "):]))
            continue
        if "CTS boot" in text or "rst:" in text:
            boots += 1
        if any(a in text for a in ALERTS):
            alerts += 1
            if len(alert_samples) < 5:
                alert_samples.append(f"{t:%H:%M:%S} {text[:140]}")
        if (b := body(text, "OBD status ")) is not None:
            status.append((t, fields(b)))
        elif "OBD link up" in text:
            link_up += 1
        elif "OBD link down" in text:
            link_down += 1
        elif (b := body(text, "OBD ev ")) is not None:
            f = fields(b)
            v = as_float(f.get("v"))
            if v is not None and v >= 0:
                events[f.get("m", "?")].append((t, v, f.get("q"), f.get("src")))
        elif (b := body(text, "OBD reading ")) is not None:
            f = fields(b)
            v = as_float(f.get("v"))
            if v is not None and v >= 0:
                readings[f.get("m", "?")].append((t, v, f.get("q")))
        elif (b := body(text, "OBD param ")) is not None:
            params[b.split()[0] if b.split() else "?"] += 1
        elif (b := body(text, "OBD dtc ")) is not None:
            dtc.append((t, b[:160]))
        elif (b := body(text, "POD state ")) is not None:
            f = fields(b)
            pod_states[f.get("what", "?")] += 1
            if f.get("what") == "time":
                pod_times.append((t, f.get("detail")))
        elif (b := body(text, "POD nav ")) is not None:
            f = fields(b)
            nav[f.get("applied", "?")] += 1
            nav_icons[f.get("icon", "?")] += 1
        m = re.search(r"\bfree=(\d+)\b.*\bmin=(\d+)\b", text)
        if m and " mfd: " in text:
            low = int(m.group(2))
            heap_min = low if heap_min is None else min(heap_min, low)

    if first is None:
        return "No stamped lines found. Is this a log from tools/bike/session.sh?"

    report.append(f"Session  {first:%Y-%m-%d %H:%M:%S} to {last:%H:%M:%S} UTC ({(last - first).total_seconds() / 60:.1f} min)")
    report.append(f"Boots seen {boots}; error/crash lines {alerts}")
    report += [f"  ! {s}" for s in alert_samples]

    report.append("\nNotes")
    report += [f"  {t:%H:%M:%S}  {n}" for t, n in notes] or ["  (none typed)"]

    report.append("\nOBD link")
    report.append(f"  link up {link_up}, link down {link_down}, status lines {len(status)}")
    if status:
        lastf = status[-1][1]
        keys = ("acq", "link", "ecu", "timeouts", "desyncs", "late", "failed_links", "connects", "ble_drops",
                "conn_fail", "stuck", "write_fail", "ev_dropped", "internal")
        report.append("  last: " + " ".join(f"{k}={lastf.get(k)}" for k in keys if k in lastf))
        hwm = [int(f["stack_hwm"]) for _, f in status if f.get("stack_hwm", "").isdigit()]
        if hwm:
            report.append(f"  OBD task stack high-water mark: min {min(hwm)} (lower = less headroom)")
        linked = sum(1 for _, f in status if f.get("link", "0") != "0")
        report.append(f"  status lines with an ECU link (link != 0): {linked} of {len(status)}")
    if heap_min is not None:
        report.append(f"  lowest internal-heap minimum seen: {heap_min} B")

    report.append("\nTelemetry (OBD ev: values as acquired)")
    for metric in sorted(events):
        vals = [v for _, v, _, _ in events[metric]]
        q = Counter(qq for _, _, qq, _ in events[metric])
        span = (events[metric][-1][0] - events[metric][0][0]).total_seconds()
        rate = (len(vals) - 1) / span if span > 0 and len(vals) > 1 else 0
        report.append(f"  {metric:8} n={len(vals):5}  min {min(vals):8.2f}  max {max(vals):8.2f}  "
                      f"last {vals[-1]:8.2f}  ~{rate:.2f}/s  quality {dict(q)}")
    if not events:
        report.append("  (no OBD values: was the Vgate linked and the ignition on?)")
    if params:
        report.append(f"  other parameters: {len(params)} PIDs, {sum(params.values())} values")

    report.append("\nTrouble codes")
    report += [f"  {t:%H:%M:%S}  {d}" for t, d in dtc[:10]] or ["  (no trouble-code read logged)"]

    report.append("\nBattery check (ADR-016: displayed = ATRV + 1.0 V; gate +/-0.2 V against the meter)")
    battery = [(t, n) for t, n in notes if "batt" in n.lower() and NUMBER.search(n)]
    if not battery:
        report.append("  (no 'note battery <volts>' found)")
    for t, n in battery:
        meter = float(NUMBER.search(n).group(1))
        near_ev = [(abs((tt - t).total_seconds()), v) for tt, v, _, _ in events.get("voltage", [])
                   if abs((tt - t).total_seconds()) <= WINDOW_S]
        near_rd = [(abs((tt - t).total_seconds()), v) for tt, v, _ in readings.get("voltage", [])
                   if abs((tt - t).total_seconds()) <= WINDOW_S]
        line = f"  {t:%H:%M:%S}  meter {meter:.2f} V"
        if near_ev:
            ev = min(near_ev)[1]
            line += f" | acquired {ev:.2f} V (diff {ev - meter:+.2f})"
        if near_rd:
            rd = min(near_rd)[1]
            verdict = "PASS" if abs(rd - meter) <= 0.2 else "FAIL"
            line += f" | displayed {rd:.2f} V (diff {rd - meter:+.2f}, {verdict})"
        if not near_ev and not near_rd:
            line += f" | no voltage logged within {WINDOW_S} s"
        report.append(line)

    report.append("\nRoyal Enfield app (Tripper pod)")
    report.append(f"  states: {dict(pod_states)}")
    report += [f"  clock set {t:%H:%M:%S} UTC -> board {d}" for t, d in pod_times[:5]]
    report.append(f"  navigation frames: {sum(nav.values())}, applied {dict(nav)}")
    if nav_icons:
        report.append(f"  icons seen: {dict(nav_icons)}")
    return "\n".join(report)


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    if len(argv) != 1:
        print(__doc__)
        return 2
    print(summarize(parse(argv[0])))
    return 0


if __name__ == "__main__":
    sys.exit(main())
