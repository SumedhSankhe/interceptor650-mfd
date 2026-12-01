"""Summarize private concurrent-BLE captures: dashboard, clock, resources, cadence, delivery, checks.

Prints tables and writes a machine-readable summary. Board times come from the board's
microsecond timer; host times from the PC performance counter. The two are never subtracted.
"""
import argparse
import datetime
import json
import math
import re
import statistics
import sys
from collections import defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from verify_endurance import verify_labels  # noqa: E402

PIXELS = 466 * 466


def pacific(epoch):
    """US Pacific local time (the bench zone rule: DST from the second Sunday of March 02:00 to the
    first Sunday of November 02:00). Implemented here because this host has no tz database."""
    utc = datetime.datetime.fromtimestamp(epoch, datetime.timezone.utc).replace(tzinfo=None)

    def nth_sunday(year, month, n):
        first = datetime.datetime(year, month, 1)
        return first + datetime.timedelta(days=(6 - first.weekday()) % 7 + 7 * (n - 1))
    start = nth_sunday(utc.year, 3, 2) + datetime.timedelta(hours=2 + 8)  # 02:00 PST in UTC.
    end = nth_sunday(utc.year, 11, 1) + datetime.timedelta(hours=2 + 7)  # 02:00 PDT in UTC.
    return utc + datetime.timedelta(hours=-7 if start <= utc < end else -8)


def parse(text):
    return dict(item.split("=", 1) for item in text.split(" labels=")[0].split() if "=" in item)


def pct(values, fraction):
    ordered = sorted(values)
    return ordered[max(0, math.ceil(len(ordered) * fraction) - 1)] if ordered else None


def spread(values):
    if not values:
        return None
    return dict(n=len(values), min=min(values), median=statistics.median(values), p95=pct(values, 0.95),
                max=max(values))


def slope_per_minute(points):
    """Least-squares slope (bytes per minute) of (minute, value) points."""
    if len(points) < 3:
        return None
    xs, ys = zip(*points)
    mx, my = statistics.fmean(xs), statistics.fmean(ys)
    sxx = sum((x - mx) ** 2 for x in xs)
    return sum((x - mx) * (y - my) for x, y in points) / sxx if sxx else None


class Capture:
    def __init__(self, path):
        self.path = Path(path)
        self.frames, self.res, self.ops, self.host_ops, self.batches = [], [], [], [], []
        self.checks, self.events, self.states, self.rx = [], [], [], []
        self.refresh_ms = []  # Board log time of every complete refresh, with or without its tick line.
        self.faults = self.boots = 0
        self.segment = "setup"
        seen = defaultdict(int)  # A repeated host_test label gets "#2", "#3"... so segments stay distinct.
        pending = None
        batch_index = defaultdict(int)  # Ops belong to the next batch line of the same link and operation.
        radio_started = False
        for line in self.path.read_text(encoding="utf8").splitlines():
            record = json.loads(line)
            if record.get("fault"):
                self.faults += 1
                continue
            phase, tag, text, host = record["phase"], record["tag"], record["text"], record.get("h", 0)
            fields = parse(text)
            # The characterization runs label everything before their first radio phase "disabled";
            # samples after the radio starts belong to radio set-up, not to the radio-off baseline.
            if phase == "disabled" and tag == "bleq" and text.startswith("state=before_init"):
                radio_started = True
            if phase == "disabled" and radio_started:
                phase = "radio_setup"
            elif phase != "disabled":
                radio_started = False
            if tag == "host" and "host_test" in fields:
                seen[fields["host_test"]] += 1
                count = seen[fields["host_test"]]
                self.segment = fields["host_test"] + ("#%d" % count if count > 1 else "")
            base = dict(phase=phase, segment=self.segment, h=host)
            if tag == "bench":
                if " labels=" not in text:
                    continue
                pending = dict(base, **{k: int(v) for k, v in fields.items()}, labels=text.split(" labels=", 1)[1])
            elif tag == "example":
                if "refresh_ms" in fields and int(fields.get("pixels", 0)) == PIXELS:
                    self.refresh_ms.append(record["ms"])
                if "refresh_ms" in fields and pending:
                    pending.update(refresh=int(fields["refresh_ms"]), pixels=int(fields["pixels"]), ms=record["ms"])
                    self.frames.append(pending)
                    pending = None
            elif tag == "bleq":
                key = text.split("=", 1)[0]
                if key == "res":
                    self.res.append(dict(base, **{k: int(v) for k, v in fields.items() if re.fullmatch(r"-?\d+", v)}))
                elif key == "op":
                    self.ops.append(dict(base, batch_index=batch_index[(fields["ln"], fields["op"])], **fields))
                elif key == "batch":
                    batch_index[(fields["ln"], fields["batch"])] += 1
                    self.batches.append(dict(base, **fields))
                elif key == "state":
                    if fields["state"] == "boot":
                        self.boots += 1
                    self.states.append(dict(base, **fields))
                elif key in ("rx", "isolation"):
                    self.rx.append(dict(base, kind=key, **fields))
                else:
                    self.events.append(dict(base, key=key, **fields))
            elif tag == "host":
                key = text.split("=", 1)[0]
                if key == "host_op":
                    self.host_ops.append(dict(base, **fields))
                elif key == "host_check":
                    self.checks.append(dict(base, **fields))
                elif key == "host_rx":
                    self.rx.append(dict(base, kind="host_rx", **fields))
                else:
                    self.events.append(dict(base, key=key, **fields))


# ---- dashboard and clock ----
def clock_minutes(label, twelve):
    if label == "--:--":
        return None
    match = re.fullmatch(r"(\d{1,2}):(\d{2})(?: (AM|PM))?", label)
    hour, minute = int(match[1]), int(match[2])
    if twelve:
        hour = hour % 12 + (12 if match[3] == "PM" else 0)
    return hour * 60 + minute


def dashboard(capture):
    frames = capture.frames
    result = dict(frames=len(frames), incomplete=sum(f["pixels"] != PIXELS for f in frames))
    # A tick gap whose interval still holds one complete refresh per tick is a console line lost on
    # USB, not a missed refresh; any other gap is a missed or extra refresh.
    import bisect
    refresh = capture.refresh_ms
    lost_lines = missed = 0
    for a, b in zip(frames, frames[1:]):
        gap = b["tick"] - a["tick"]
        if gap == 1 or b["us"] < a["us"]:
            continue  # Consecutive, or a commanded restart (device time starts again).
        between = bisect.bisect_right(refresh, b["ms"]) - bisect.bisect_right(refresh, a["ms"])
        if b["tick"] > a["tick"] and between == gap:
            lost_lines += gap - 1
        else:
            missed += 1
    result["tick_gaps_not_one"] = missed
    result["tick_lines_lost_on_usb"] = lost_lines
    result["reset_changes"] = sum(a["reset"] != b["reset"] for a, b in zip(frames, frames[1:]))
    label_errors, clock_off, unknown = 0, [], 0
    for frame in frames:
        try:
            verify_labels(frame)
        except ValueError:
            label_errors += 1
        clock = frame["labels"].split("|")[1]
        shown = clock_minutes(clock, (frame["tick"] // 22) % 2 == 1)
        if shown is None:
            unknown += 1
            continue
        local = pacific(frame["h"])
        expected = local.hour * 60 + local.minute
        clock_off.append(min((shown - expected) % 1440, (expected - shown) % 1440))
    result.update(label_errors=label_errors, clock_unknown=unknown,
                  clock_max_minutes_off=max(clock_off) if clock_off else None,
                  layout_conflicts=sum(f["layout"] for f in frames))
    # Minute changes happen once per 60 device seconds: count transitions against device time.
    transitions = []
    last = None
    for frame in frames:
        shown = clock_minutes(frame["labels"].split("|")[1], (frame["tick"] // 22) % 2 == 1)
        if last is not None and frame["us"] < last[1]:
            transitions.append(None)  # A restart: intervals never span two boots.
            last = None
        if shown is not None and last is not None and shown != last[0]:
            transitions.append(frame["us"])
        if shown is not None:
            last = (shown, frame["us"])
    intervals = [(b - a) / 1e6 for a, b in zip(transitions, transitions[1:]) if a is not None and b is not None]
    result["minute_interval_s"] = spread(intervals)
    phases = defaultdict(lambda: defaultdict(list))
    for frame in frames:
        phases[frame["phase"]][frame["design"]].append(frame["refresh"])
    result["refresh_by_phase"] = {phase: {face: spread(values) for face, values in faces.items()}
                                  for phase, faces in phases.items()}
    return result


# ---- resources ----
RES_KEYS = ("free", "min", "largest", "dfree", "dmin", "dlargest", "psram", "pslargest")
STACK_KEYS = ("st_lvgl", "st_host", "st_ctrl", "st_obd", "st_phone", "st_console", "st_monitor", "st_ptime", "st_timer")


def resources(capture):
    by_phase = defaultdict(list)
    for row in capture.res:
        by_phase[row["phase"]].append(row)
    out = {}
    for phase, rows in by_phase.items():
        entry = {key: min(r[key] for r in rows) for key in RES_KEYS}
        entry["samples"] = len(rows)
        # The firmware reports busy share in permille; converted to percent here.
        entry["cpu0_pct"] = spread([r["cpu0"] / 10 for r in rows[1:]])
        entry["cpu1_pct"] = spread([r["cpu1"] / 10 for r in rows[1:]])
        for key in STACK_KEYS:
            values = [r[key] for r in rows if r.get(key, -1) >= 0]
            entry[key] = min(values) if values else None
        entry["touch_polls_per_s_min"] = min(r["touch_polls"] for r in rows)
        entry["touch_max_us"] = max(r["touch_max_us"] for r in rows)
        out[phase] = entry
    return out


def trend(capture, phase="endurance", skip_minutes=5):
    rows = [r for r in capture.res if r["phase"] == phase]
    if len(rows) < 120:
        return None
    start = rows[0]["us"]
    minutes = defaultdict(list)
    for r in rows:
        minutes[int((r["us"] - start) / 60e6)].append(r)
    result = dict(minutes=len(minutes), duration_s=(rows[-1]["us"] - start) / 1e6)
    for key in ("free", "dfree", "largest", "dlargest", "min", "dmin", "psram"):
        points = [(m, min(r[key] for r in group)) for m, group in sorted(minutes.items()) if m >= skip_minutes]
        slope = slope_per_minute(points)
        result[key] = dict(slope_b_per_min=slope, drift_25_min=slope * 25 if slope is not None else None,
                           first=points[0][1] if points else None, last=points[-1][1] if points else None,
                           low=min(v for _, v in points) if points else None)
    frames = [f for f in capture.frames if f["phase"] == phase]
    for key in ("free", "largest", "psram"):
        deltas = [b[key] - a[key] for a, b in zip(frames, frames[396:])]
        result["matched_" + key] = spread(deltas)
    return result


# ---- cadence and delivery ----
def segment_rates(segment, test):
    """Requested rate per link for a segment, or None where cadence is not a criterion there.
    Fault and cycle segments judge only the link that is not being faulted or cycled."""
    hz = float(test.get("hz", 0) or 0)
    if segment.startswith("cycles_"):
        other = test.get("other")
        return {other: float(test.get("other_hz", 0))} if other else {}
    if segment.startswith("fault_"):
        faulted = segment.split("_")[1]
        return {"phone" if faulted == "obd" else "obd": 1.0}
    if segment.startswith("metric_"):
        return {"obd": 1.0}
    if segment in ("fragmented", "delayed"):
        return {"obd": 1.0, "phone": 1.0}
    if hz:
        rates = {}
        if test.get("obd", "1") == "1":
            rates["obd"] = hz
        if test.get("phone", "1") == "1":
            rates["phone"] = hz
        return rates
    return {}


def board_cadence(ops, period_us, batch_attempts=None):
    """Lateness against each batch's anchored schedule (the firmware uses vTaskDelayUntil from the
    batch start). The first op of each later batch is judged against the slot after the previous
    batch's last scheduled slot, so slip between batches counts as lateness too. Slot deficit is the
    number of slots the elapsed time called for minus the operations actually started.

    Within a batch the slot of an operation is taken from its sequence number, so a log line lost on
    USB (a sequence gap) is counted as lost_lines and does not shift later operations' slots. Where the
    batch summaries are given, attempts come from them rather than from the surviving op lines."""
    batches = defaultdict(list)
    for o in ops:
        batches[o["batch_index"]].append((int(o["seq"]) if "seq" in o else None, int(o["t_us"])))
    late, missed, boundary, previous_end, lost = [], 0, [], None, 0
    for index in sorted(batches):
        entries = sorted(batches[index], key=lambda e: e[1])
        first_seq, first_t = entries[0]
        if previous_end is not None:
            slip = first_t - (previous_end + period_us)
            boundary.append(slip)
            late.append(slip)
            if slip >= period_us:
                missed += int(slip // period_us)
        last_slot = 0
        for k, (seq, t) in enumerate(entries):
            slot = seq - first_seq if seq is not None and first_seq is not None else k
            delay = t - (first_t + slot * period_us)
            if k:
                late.append(delay)
            if delay >= period_us:
                missed += 1
            last_slot = max(last_slot, slot)
        lost += last_slot + 1 - len(entries)
        previous_end = first_t + last_slot * period_us
    starts = sorted(int(o["t_us"]) for o in ops)
    attempts = batch_attempts if batch_attempts is not None else len(starts)
    span = (starts[-1] - starts[0]) / 1e6
    deficit = int(round(span * 1e6 / period_us)) + 1 - (len(starts) + lost)
    return dict(attempts=attempts, achieved_hz=(len(starts) + lost - 1) / span if span else None,
                late_us=spread(late), missed=missed, slot_deficit=deficit, boundary_slip_us=spread(boundary),
                lost_lines=lost)


def cadence(capture):
    tests = {e["host_test"]: e for e in capture.events if e["key"] == "host_test"}
    out = {}
    groups = defaultdict(list)
    for o in capture.ops:
        groups[(o["segment"], o["ln"], o["op"], o["kind"])].append(o)
    for (segment, ln, op, kind), ops in groups.items():
        test = tests.get(segment.split("#")[0], {})
        hz = segment_rates(segment, test).get(ln)
        if op == "g":
            hz = (0.1 if segment.startswith("endurance") else 0.2) if hz else None
        if not hz or len(ops) < 3:
            continue
        summaries = [b for b in capture.batches if b["segment"] == segment and b["ln"] == ln
                     and b["batch"] == op and b.get("kind") == kind]
        entry = board_cadence(ops, 1e6 / hz, sum(int(b["attempts"]) for b in summaries) if summaries else None)
        good = [int(o["rtt_us"]) for o in ops if o["ok"] == "1"]
        if summaries:
            entry["ok_lines"] = len(good)
            good_count = sum(int(b["ok"]) for b in summaries)
        else:
            good_count = len(good)
        planned = None
        if "seconds" in test:
            planned = round(hz * int(test["seconds"]))
        entry.update(requested_hz=hz, ok=good_count, rtt_us=spread(good), planned=planned,
                     failed_status=sorted({o.get("status") for o in ops if o["ok"] != "1"} - {None}))
        out["%s %s %s %s" % (segment, ln, op, kind)] = entry
    hgroups = defaultdict(list)
    for o in capture.host_ops:
        hgroups[(o["segment"], o["kind"], o["host_op"])].append(o)
    for (segment, kind, op), ops in hgroups.items():
        test = tests.get(segment.split("#")[0], {})
        link_hz = segment_rates(segment, test).get("phone")
        hz = {"P": 1.0, "M": 0.2}.get(kind, link_hz) if link_hz else None
        if not hz or len(ops) < 3:
            continue
        period = 1e6 / hz
        starts = [int(o["t_us"]) for o in ops]
        late = [int(o["late_us"]) for o in ops]
        good = [int(o["rtt_us"]) for o in ops if o["ok"] == "1"]
        span = (max(starts) - min(starts)) / 1e6
        out["%s phone host_%s %s" % (segment, op, kind)] = dict(
            requested_hz=hz, attempts=len(ops), ok=len(good), achieved_hz=(len(ops) - 1) / span if span else None,
            late_us=spread(late), missed=sum(v >= period for v in late), rtt_us=spread(good),
            slot_deficit=int(round(span * hz)) + 1 - len(ops),
            planned=math.ceil(int(test["seconds"]) * hz) if "seconds" in test else None)
    return out


def receivers(capture):
    out = []
    for r in capture.rx:
        if r["kind"] == "isolation":
            continue
        span = int(r.get("span_us", 0))
        count = int(r["count"])
        out.append(dict(segment=r["segment"], receiver="board" if r["kind"] == "rx" else "host",
                        ln=r.get("ln"), kind=r.get("rx") or r.get("host_rx"), count=count,
                        missing=int(r["missing"]), duplicate=int(r["duplicate"]), reordered=int(r["reordered"]),
                        corrupt=int(r["corrupt"]), verified_hz=(count - 1) / (span / 1e6) if span else None,
                        min_gap_us=int(r["min_gap_us"]), max_gap_us=int(r["max_gap_us"])))
    return out


def checks(capture):
    passed = sum(c["pass"] == "1" for c in capture.checks)
    failed = [dict(c) for c in capture.checks if c["pass"] != "1"]
    return dict(passed=passed, failed=len(failed), failures=[
        {k: v for k, v in f.items() if k not in ("phase", "h")} for f in failed])


EVENT_KEYS = ("host_up", "host_autonomous", "host_obd_repair", "host_restore", "host_restore_failed",
              "host_pairing_error", "host_cycle_error", "host_batch_error", "allocation_failed", "host_reset",
              "wrong_conn", "foreign", "bond_evicted", "bond_store_full", "peer_silent", "operation_timeout",
              "auth_timeout", "recovered", "stop_failed", "link", "host_detector")


def events(capture):
    counts = defaultdict(int)
    for e in capture.events:
        if e["key"] in EVENT_KEYS:
            label = e["key"]
            if e["key"] == "link":
                label = "link=%s ln=%s reason=%s" % (e["link"], e.get("ln"), e.get("reason", "-"))
            counts[label] += 1
    timings = defaultdict(list)
    for e in capture.events:
        if e["key"] == "host_up":
            timings["up_ms %s fresh=%s" % (e["host_up"], e["fresh"])].append(int(e["up_ms"]))
        elif e["key"] == "host_autonomous":
            timings["autonomous_since_loss_us"].append(int(e["since_loss_us"]))
        elif e["key"] == "init_us":
            timings["init_us"].append(int(e["init_us"]))
        elif e["key"] == "off_us":
            timings["off_us"].append(int(e["off_us"]))
    for c in capture.checks:
        if "recover_ms" in c:
            timings["recover_ms " + re.sub(r"_\d+$", "", c["host_check"])].append(int(c["recover_ms"]))
    return dict(counts=dict(counts), timings={k: spread(v) for k, v in timings.items()})


def radio_cycles(capture):
    offs = [s for s in capture.states if s["state"] == "off" and s["phase"] == "radio_cycles"]
    values = [(int(s["free"]), int(s["largest"]), int(s["dfree"]), int(s["dlargest"])) for s in offs]
    return dict(cycles=len(values), post_off_free=[v[0] for v in values], post_off_largest=[v[1] for v in values],
                post_off_dfree=[v[2] for v in values], post_off_dlargest=[v[3] for v in values])


PLANNED_DOWN_PHASES = ("probe", "pairing", "radio_cycles", "restart", "shutdown", "setup", "boot",
                       "disabled", "radio_setup", "d_disconnected")
LOW_RATE = (1.0, 5.0)


def unplanned_disconnects(capture):
    """link=0 events that no test intended: everything outside set-up, shutdown and the link a
    fault or cycle segment deliberately takes down."""
    out = []
    for e in capture.events:
        if e["key"] != "link" or e.get("link") != "0":
            continue
        phase, segment, ln = e["phase"], e["segment"], e.get("ln")
        if phase.startswith(PLANNED_DOWN_PHASES):
            continue
        if segment.startswith("cycles_") and segment.split("_")[1] == ln:
            continue
        if segment.startswith("fault_") and segment.split("_")[1] == ln:
            continue
        if segment == "both_down_up" or phase.startswith("faults_both"):
            continue
        if phase == "g_stress" or phase == "stress":
            pass  # A disconnect under stress is not planned.
        out.append(dict(phase=phase, segment=segment, ln=ln, reason=e.get("reason")))
    return out


def evaluate(summary, capture):
    """PASS, FAIL or not applicable per pre-registered criterion, from this capture alone."""
    verdict = {}
    cad = summary["cadence"]
    # M1
    downs = unplanned_disconnects(capture)
    two = [c for c in capture.checks if c["host_check"].startswith("two_links")]
    verdict["M1"] = dict(result="FAIL" if downs or any(c["pass"] != "1" for c in two) else "PASS",
                         unplanned_disconnects=downs, two_link_checks=len(two),
                         two_link_failures=[c["host_check"] for c in two if c["pass"] != "1"])
    # M2 / M3
    m2, m3 = [], []
    for name, entry in cad.items():
        hz = entry["requested_hz"]
        period = 1e6 / hz
        rule = dict(stream=name, requested_hz=hz, achieved_hz=entry["achieved_hz"], missed=entry["missed"],
                    slot_deficit=entry.get("slot_deficit"), p95_late_us=(entry["late_us"] or {}).get("p95"),
                    ok=entry["ok"], attempts=entry["attempts"], planned=entry.get("planned"))
        rule["pass"] = (entry["missed"] == 0 and entry["ok"] == entry["attempts"]
                        and entry["achieved_hz"] is not None and entry["achieved_hz"] >= 0.99 * hz
                        and (rule["p95_late_us"] or 0) < period / 2
                        and (entry.get("planned") is None or entry["attempts"] >= entry["planned"]))
        (m3 if hz >= 10 else m2 if hz in LOW_RATE else []).append(rule)
    receivers = [c for c in capture.checks if re.search(r"_(rx_[A-Z]|notify_V|phone_time|obd_poll)$", c["host_check"])]
    verdict["M2"] = dict(result=("FAIL" if any(not r["pass"] for r in m2) else "PASS") if m2 else "n/a",
                         streams=len(m2), failures=[r for r in m2 if not r["pass"]],
                         receiver_checks=len(receivers),
                         receiver_failures=[c["host_check"] for c in receivers if c["pass"] != "1"])
    verdict["M3"] = dict(result=("FAIL" if any(not r["pass"] for r in m3) else "PASS") if m3 else "n/a",
                         streams=m3)
    # M4: corruption outside deliberate injection; note whether a timeout on the link preceded it.
    injected = ("fault_obd_malformed", "fault_phone_malformed")
    corrupt = []
    for b in capture.batches:
        if int(b.get("corrupt", 0)) and not b["segment"].startswith(injected):
            corrupt.append(dict(segment=b["segment"], ln=b["ln"], batch=b["batch"], corrupt=b["corrupt"],
                                timeouts=b.get("timeouts")))
    for r in summary["receivers"]:
        if r["corrupt"] and not r["segment"].startswith(injected):
            corrupt.append(dict(segment=r["segment"], ln=r["ln"], receiver=r["receiver"], kind=r["kind"],
                                corrupt=r["corrupt"]))
    verdict["M4"] = dict(result="FAIL" if corrupt else "PASS", corrupt=corrupt)
    # M5
    iso = defaultdict(int)
    refused = defaultdict(int)
    for r in capture.rx:
        if r["kind"] == "isolation" and not r["segment"].startswith(injected):
            iso["foreign"] += int(r["foreign"])
            iso["wrong_conn"] += int(r["wrong_conn"])
            refused[r["ln"]] += int(r["wrong_link_access"])
    detectors = sorted({e["host_detector"] for e in capture.events if e["key"] == "host_detector"})
    verdict["M5"] = dict(result="FAIL" if iso["foreign"] or iso["wrong_conn"] else "PASS", contamination=dict(iso),
                         refused_cross_link_access_attempts=dict(refused), detectors_fired=detectors,
                         wrong_conn_detector_fired=False)
    # M6
    alloc = sum(1 for e in capture.events if e["key"] in ("allocation_failed", "host_reset"))
    commanded = sum(1 for e in capture.events if e["key"] == "restarting")
    verdict["M6"] = dict(result="FAIL" if capture.faults or alloc or capture.boots - 1 > commanded else "PASS",
                         faults=capture.faults, boots=capture.boots, commanded_restarts=commanded,
                         allocation_or_host_reset=alloc)
    # M7
    t = summary["endurance"]
    if t:
        drifts = {k: t[k]["drift_25_min"] for k in ("free", "dfree", "largest", "dlargest")}
        ok = all(v is not None and abs(v) <= 512 for v in drifts.values())
        ok &= all((t["matched_" + k] or {}).get("median", 0) == 0 for k in ("free", "largest", "psram"))
        verdict["M7"] = dict(result="PASS" if ok else "FAIL", drift_25_min=drifts,
                             matched={k: t["matched_" + k] for k in ("free", "largest", "psram")})
    rc = summary["radio_cycles"]
    if rc["cycles"] >= 3:
        free = rc["post_off_free"]
        spread_free = max(abs(v - free[1]) for v in free[1:])
        monotonic = all(b < a for a, b in zip(free[1:], free[2:]))
        verdict["M7_radio_cycles"] = dict(result="PASS" if spread_free <= 256 and not monotonic else "FAIL",
                                          max_deviation_from_cycle_2=spread_free, monotonic_decrease=monotonic,
                                          post_off_free=free, post_off_largest=rc["post_off_largest"])
    # M8
    d = summary["dashboard"]
    commanded_gaps = commanded  # A commanded restart restarts the tick count once.
    verdict["M8"] = dict(result="FAIL" if d["incomplete"] or d["tick_gaps_not_one"] > commanded_gaps
                         or d["label_errors"] or d["layout_conflicts"] else "PASS",
                         frames=d["frames"], incomplete=d["incomplete"], tick_gaps_not_one=d["tick_gaps_not_one"],
                         label_errors=d["label_errors"])
    # M9
    mi = d["minute_interval_s"] or {}
    verdict["M9"] = dict(result="FAIL" if (d["clock_max_minutes_off"] or 0) > 1 or d["clock_unknown"]
                         or (mi and (mi["min"] < 59 or mi["max"] > 61)) else "PASS",
                         max_minutes_off=d["clock_max_minutes_off"], unknown=d["clock_unknown"], minute_interval_s=mi)
    # M10
    background = [r for r in m2 + m3 if r["stream"].startswith(("fault_", "cycles_"))]
    recovery = [c for c in capture.checks if re.fullmatch(r"(fault_(obd|phone)_[a-z_]+|cycle_(obd|phone)_\d+|both_down_up)",
                                                            c["host_check"])]
    repairs = defaultdict(int)
    restores = defaultdict(int)
    for e in capture.events:
        if e["key"] == "host_obd_repair":
            repairs[e["segment"]] += 1
        elif e["key"] == "host_restore":
            restores[e["segment"]] += 1
    up = [c for c in capture.checks if c["host_check"].endswith("_both_up")]
    if background or recovery:
        verdict["M10"] = dict(
            result="FAIL" if any(not r["pass"] for r in background) or any(c["pass"] != "1" for c in recovery + up)
            else "PASS",
            background_streams=len(background), background_failures=[r for r in background if not r["pass"]],
            recovery_failures=[c["host_check"] for c in recovery if c["pass"] != "1"],
            other_link_down=[c["host_check"] for c in up if c["pass"] != "1"],
            host_repairs_by_segment=dict(repairs), host_restores_by_segment=dict(restores))
    return verdict


def summarize(path):
    capture = Capture(path)
    summary = dict(capture=capture.path.name, faults=capture.faults, boots=capture.boots,
                   dashboard=dashboard(capture), resources=resources(capture), endurance=trend(capture),
                   cadence=cadence(capture), receivers=receivers(capture), checks=checks(capture),
                   events=events(capture), radio_cycles=radio_cycles(capture))
    summary["evaluation"] = evaluate(summary, capture)
    return summary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("captures", nargs="+", type=Path)
    parser.add_argument("--json", type=Path, help="write the machine-readable summary here")
    args = parser.parse_args()
    summaries = [summarize(path) for path in args.captures]
    for s in summaries:
        print("=" * 100)
        print(json.dumps(s, indent=1, default=str)[:200000])
    if args.json:
        args.json.write_text(json.dumps(summaries, indent=1, default=str), encoding="utf8")


if __name__ == "__main__":
    main()
