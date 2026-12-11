"""Summarize a board log captured with tools/bike/session.sh (or tools/cts/bench.py), or a ride log
written by the board to its SD card (LOGS/LOGnnnnn.TXT).

    python3 tools/bike/summarize.py ~/mfd-private/live/<log>
    python3 tools/bike/summarize.py /Volumes/<card>/LOGS/LOG00012.TXT

Prints a plain-text report for the on-bike stationary session (#15, #6, ADR-016, ADR-018):
boots and crashes, the OBD link and its counters, telemetry values by metric, trouble-code reads,
the battery-voltage check against the notes typed during the session, the Royal Enfield app
link (pod) with its navigation frames and clock, the unified link lines (LINK, LINKSTAT) and the shared
I2C bus counters (I2CSTAT; line reference: docs/log-download.md, "Link and bus lines"). Logs from before those
lines existed still parse; their sections say so. The report may contain values only; it prints no
device address. Keep the log and the report private.

Each log line is "<host UTC stamp> <board line>"; HOST lines are the capture tool's own.

A text log LOGnnnnn.TXT may have a sidecar LOGnnnnn.IMU beside it (ADR-019: one session is the files LOGnnnnn.* of one
boot). When it does, the report gains an "IMU sidecar" section read through tools/imu/decode_imu_log.py: samples,
measured rate, lost samples, sensor-timestamp jumps, damage, the board time covered, and whether the boot id in the
sidecar header matches the one on the text log's reset-reason line. The section also summarises the "imu_digest" lines
in the text log, which need no decoder.
"""
import re
import sys
from collections import Counter, defaultdict
from datetime import datetime, timedelta
from pathlib import Path

STAMP = re.compile(r"^(\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}\.\d{3})Z (.*)$")
UPTIME = re.compile(r"^\+(\d+)\.(\d{3}) (.*)$")  # SD card log: "+<uptime s>.<ms> <line>"
TIME_SET = re.compile(r"what=time detail=(\d{2}):(\d{2})")
KV = re.compile(r"(\w+)=(\S+)")
NUMBER = re.compile(r"(-?\d+(?:\.\d+)?)")
ALERTS = ("Guru Meditation", "abort()", "assert failed", "Backtrace", "E (")
WINDOW_S = 20  # a voltage reading counts for a note within this many seconds
# NimBLE disconnect reasons seen on the phone link (BLE_HS_HCI_ERR = 0x200 + HCI reason).
REASONS = {520: "radio lost (supervision timeout)", 531: "phone ended the link", 534: "board ended the link",
           574: "connection failed to establish"}
LINK_ERRORS = ("what=error", "discovery service=absent", "start_rc=", "ble_att_clt", "no-phone-service")


def phone_links(lines):
    """One entry per phone-link connection: timing of the ID reply, directions, errors, and how it ended."""
    links, cur = [], None
    for t, text in lines:
        if "CTS link=1" in text:
            prev_end = links[-1]["end"] if links else None
            cur = {"start": t, "gap": (t - prev_end).total_seconds() if prev_end else None, "id": None,
                   "nav": None, "errors": [], "stale": 0, "end": None, "reason": None, "frames": 0}
            links.append(cur)
        elif "CTS link=0" in text:
            if cur is not None:
                cur["end"] = t
                cur["reason"] = int(fields(text).get("reason", "0") or 0)
            cur = None
        elif cur is not None:
            if "POD tx" in text and "hex=30" in text and cur["id"] is None:
                cur["id"] = (t - cur["start"]).total_seconds()
            elif "POD nav" in text:
                cur["frames"] += 1
                if cur["nav"] is None:
                    cur["nav"] = (t - cur["start"]).total_seconds()
            elif "stale-callback" in text:
                cur["stale"] += 1
            elif any(e in text for e in LINK_ERRORS):
                cur["errors"].append(text.split(" ", 1)[-1][:60] if text.startswith("E ") else text[:60])
    return links


def parse(path):
    """Yield (datetime, text) for every stamped line.

    Host-stamped logs carry UTC. SD card logs carry board uptime; they are mapped to the board's local time from the
    first Royal Enfield app time set in the file (minute resolution), otherwise shown as time since boot."""
    host, card = [], []
    with open(path, encoding="utf-8", errors="replace") as f:
        for raw in f:
            line = raw.rstrip("\r\n")
            m = STAMP.match(line)
            if m:
                host.append((datetime.fromisoformat(m.group(1)), m.group(2)))
                continue
            m = UPTIME.match(line)
            if m:
                card.append((int(m.group(1)) + int(m.group(2)) / 1000, m.group(3)))
    if host:
        yield from host
        return
    base = datetime(2000, 1, 1)
    offset = 0.0
    for up, text in card:
        t = TIME_SET.search(text)
        if t:
            offset = int(t.group(1)) * 3600 + int(t.group(2)) * 60 - up
            break
    for up, text in card:
        yield base + timedelta(seconds=up + offset), text


def fields(text):
    return dict(KV.findall(text))


HEALTH_KEYS = ("int_free", "int_min", "int_big", "psram_free", "psram_min", "psram_big", "chip_temp_c", "sd_werr",
               "sd_wslow_ms", "sd_free_kb", "obd_disc", "obd_rssi", "phone_disc", "phone_rssi")


def health_report(resets, samples):
    """Lines for the 'Board health' section (issue #151) from the 'health reset_reason=' and 'health uptime_ms='
    lines. A value of '-' in the log is a value the board could not read: it is counted as missing, never as 0."""
    out = []
    for t, f in resets:
        out.append(f"  boot reset: {f.get('reset_name', '?')} (esp_reset_reason {f.get('reset_reason', '?')}) "
                   f"at {t:%H:%M:%S}" + (f", boot id {f['boot_id']}" if f.get("boot_id") else ""))
    if not resets:
        out.append("  (no reset-reason line: image without MFD_HEALTH_LOG)")
    if not samples:
        return out
    out.append(f"  health lines: {len(samples)}")

    def numbers(key):
        vals = []
        for _, f in samples:
            v = as_float(f.get(key))
            if v is not None:
                vals.append(v)
        return vals

    def span(key, unit, fmt="{:.0f}"):
        vals = numbers(key)
        missing = len(samples) - len(vals)
        if not vals:
            return f"{key}: never read ({missing} of {len(samples)} lines '-')"
        text = f"{key}: min {fmt.format(min(vals))} max {fmt.format(max(vals))} last {fmt.format(vals[-1])}{unit}"
        return text + (f"; missing on {missing} of {len(samples)} lines" if missing else "")

    out.append("  " + span("int_min", " B (internal heap, lifetime minimum)"))
    out.append("  " + span("int_big", " B (largest internal block)"))
    out.append("  " + span("psram_min", " B (PSRAM, lifetime minimum)"))
    out.append("  " + span("chip_temp_c", " C (chip, not ambient)", "{:.1f}"))
    out.append("  " + span("sd_wslow_ms", " ms (slowest card write per interval)"))
    werr = numbers("sd_werr")
    out.append("  sd_werr (card write errors, cumulative): " + (f"last {werr[-1]:.0f}" if werr else "never read"))
    states = Counter(f.get("sd", "?") for _, f in samples)
    out.append(f"  card state per line: {dict(states)}")
    for name in ("obd", "phone"):
        up = Counter(f.get(name, "?") for _, f in samples)
        disc = numbers(f"{name}_disc")
        rssi = numbers(f"{name}_rssi")
        line = f"  {name} link per line: {dict(up)}; disconnects since boot: " + (f"{disc[-1]:.0f}" if disc else "-")
        if rssi:
            line += f"; RSSI {min(rssi):.0f} to {max(rssi):.0f} dBm over {len(rssi)} lines"
        out.append(line)
    return out


def reason_text(value):
    """A disconnect reason as logged by the unified link lines (0x208) or the older CTS line (520), in words."""
    try:
        code = int(value, 0)
    except (TypeError, ValueError):
        return str(value)
    return f"{REASONS[code]} ({value})" if code in REASONS else f"reason {value}"


def stat_fields(f, *names):
    """Integer values of the named fields; a field that is missing or '-' is left out."""
    out = {}
    for name in names:
        v = f.get(name)
        if v is not None and re.fullmatch(r"-?\d+", v):
            out[name] = int(v)
    return out


def link_report(events, stats):
    """Lines for the 'Links' section from 'LINK src=... ev=...' events [(time, fields)] and 'LINKSTAT' lines
    [(time, fields)]. Ages and counters are the board's; nothing is inferred beyond what is labelled."""
    out = []
    if not events and not stats:
        return ["  (no LINK or LINKSTAT lines: a log from before the unified link lines, or an image without them)"]
    for src in ("phone", "obd"):
        evs = [(t, f) for t, f in events if f.get("src") == src]
        counts = Counter(f.get("ev", "?") for _, f in evs)
        out.append(f"  {src}: {len(evs)} events {dict(counts)}")
        for t, f in evs:
            if f.get("ev") == "disconnect":
                out.append(f"    {t:%H:%M:%S} disconnect: {reason_text(f.get('reason'))}")
    if stats:
        last = stats[-1][1]
        out.append(f"  LINKSTAT lines: {len(stats)} (every 5 s on the board)")
        for src in ("phone", "obd"):
            states = Counter(f.get(src, "?") for _, f in stats)
            ages = [v for _, f in stats if (v := stat_fields(f, f"{src}_age_ms").get(f"{src}_age_ms")) is not None]
            line = f"  {src}: state per line {dict(states)}"
            if ages:
                up_ages = [v for _, f in stats if f.get(src) == "up" and
                           (v := stat_fields(f, f"{src}_age_ms").get(f"{src}_age_ms")) is not None]
                line += f"; age of last {'frame' if src == 'phone' else 'ECU reply'}: max {max(ages)} ms"
                if up_ages:
                    line += f" (max {max(up_ages)} ms while up)"
            else:
                line += "; no frame/reply seen in any line"
            out.append(line)
            keys = [f"{src}_{k}" for k in (("rx", "bad") if src == "phone" else ("rx",))] + \
                   [f"{src}_connects", f"{src}_disconnects", f"{src}_last_reason"]
            if src == "obd":
                keys.insert(1, "obd_adapter_age_ms")
            out.append("    last: " + " ".join(f"{k}={last.get(k)}" for k in keys if k in last))
            lr = last.get(f"{src}_last_reason")
            if lr and lr != "-":
                out.append(f"    last disconnect reason: {reason_text(lr)}")
    return out


def i2c_report(samples):
    """Lines for the 'I2C bus' section from 'I2CSTAT' lines [(time, fields)]. Counters are cumulative since boot (the
    last line is the total); the two max fields are per interval, so the report takes their maximum over all lines."""
    if not samples:
        return ["  (no I2CSTAT lines: an image without MFD_IMU, or a log from before the counters)"]
    out = [f"  I2CSTAT lines: {len(samples)}"]
    last = samples[-1][1]
    for dev in ("imu", "touch", "rtc"):
        maxes = [stat_fields(f, f"{dev}_max_us").get(f"{dev}_max_us") for _, f in samples]
        waits = [stat_fields(f, f"{dev}_wait_max_us").get(f"{dev}_wait_max_us") for _, f in samples]
        maxes = [v for v in maxes if v is not None]
        waits = [v for v in waits if v is not None]
        out.append(f"  {dev}: n={last.get(dev + '_n', '?')} err={last.get(dev + '_err', '?')} "
                   f"tmo={last.get(dev + '_tmo', '?')} lockfail={last.get(dev + '_lockfail', '?')}; "
                   f"longest transfer {max(maxes) if maxes else '?'} us, longest lock wait {max(waits) if waits else '?'} us")
    if any(last.get(f"touch_{k}") == "-" for k in ("err", "tmo")):
        out.append("  touch err and tmo are '-': the touch driver call hides its error code, so they cannot be counted")
    values = [f.get("int_st", "?") for _, f in samples]
    shown = Counter(values)
    out.append(f"  int_st (I2C port 0 interrupt status) per line: {dict(shown)}")
    stuck, run, best = None, 0, 0
    for v in values:
        run = run + 1 if v not in ("0x0", "-", "?") and v == stuck else (1 if v not in ("0x0", "-", "?") else 0)
        stuck = v if run else None
        best = max(best, run)
    out.append("  longest run of identical non-zero int_st lines: " + (f"{best}" if best else "none"))
    return out


def body(text, marker):
    """The part of a line after a marker such as 'OBD status ', or None."""
    i = text.find(marker)
    return text[i + len(marker):] if i >= 0 else None


def as_float(value):
    try:
        return float(value)
    except (TypeError, ValueError):
        return None


def load_decoder():
    """tools/imu/decode_imu_log.py, imported from its place in the repository (this file is in tools/bike/)."""
    here = Path(__file__).resolve().parent.parent / "imu"
    if str(here) not in sys.path:
        sys.path.insert(0, str(here))
    import decode_imu_log
    return decode_imu_log


def sidecar_for(log_path):
    """The LOGnnnnn.IMU beside LOGnnnnn.TXT (same stem, either case of the extension), or None."""
    p = Path(log_path)
    for ext in (".IMU", ".imu"):
        candidate = p.with_suffix(ext)
        if candidate.is_file():
            return candidate
    return None


def imu_report(sidecar, text_log_name, text_boot_ids, digests):
    """Lines for the 'IMU sidecar' section (ADR-019). `sidecar` is a path or None; `text_log_name` the text log's file
    name or None; `text_boot_ids` the boot ids on the text log's reset-reason lines; `digests` the parsed 'imu_digest'
    lines [(time, fields)]. Values come from the file and the log; nothing is inferred beyond what is labelled."""
    out = []
    if sidecar is not None:
        decoder = load_decoder()
        try:
            log = decoder.parse(Path(sidecar).read_bytes())
        except decoder.FormatError as e:
            out.append(f"  {Path(sidecar).name}: not readable ({e})")
            log = None
        if log is not None:
            out.append(f"  sidecar {Path(sidecar).name}: {len(log.blocks)} blocks, {log.samples} samples, "
                       f"app {log.header.get('app')}")
            rate = log.measured_rate
            if rate is not None:
                out.append(f"  measured rate {rate:.2f} sets/s from board time (header declares "
                           f"{float(log.header['odr_hz']):g} Hz, the configured value)")
            if log.blocks:
                first, last = log.blocks[0].host_ms / 1000, log.blocks[-1].host_ms / 1000
                out.append(f"  board time covered {first:.1f} s to {last:.1f} s of uptime "
                           f"({log.host_span_ms / 1000:.1f} s between the first and last block)")
            out.append(f"  samples dropped by the board (lost) {log.lost_samples}; damaged regions {log.bad_regions} "
                       f"({log.bad_bytes} bytes: CRC failures or a torn tail); block-number gaps {log.seq_gaps} "
                       f"({log.missing_blocks} blocks missing)")
            if log.blocks:
                out += [line if line.startswith("  ") else "  " + line for line in decoder.jump_lines(log)]
            ids = sorted(set(text_boot_ids))
            if log.boot_id and ids:
                verdict = "match" if ids == [log.boot_id] else f"MISMATCH (text log {', '.join(ids)})"
                out.append(f"  boot id: sidecar header {log.boot_id}, text log reset line {ids[0]}: {verdict}")
            elif log.boot_id:
                out.append(f"  boot id: sidecar header {log.boot_id}; the text log has none to compare "
                           "(no reset-reason line with boot_id)")
            else:
                out.append("  boot id: not in the sidecar header (written before ADR-019)")
            if log.text_log and text_log_name:
                stem = log.text_log.upper().rsplit(".", 1)[0]
                name = text_log_name.upper()
                same = name == log.text_log.upper() or name.startswith(stem + "-")  # a fetch collision copy
                out.append(f"  text_log in the header: {log.text_log} (this log: {text_log_name}) "
                           + ("match" if same else "MISMATCH"))
    if digests:
        def num(key):
            vals = [as_float(f.get(key)) for _, f in digests]
            return [v for v in vals if v is not None]
        rates = num("sets_per_s")
        out.append(f"  digest lines in the text log: {len(digests)} (file {digests[-1][1].get('file', '?')}, "
                   f"last block range {digests[-1][1].get('blocks', '?')})")
        out.append(f"    samples {sum(num('samples')):.0f}, lost {sum(num('lost')):.0f}, missed {sum(num('missed')):.0f}, "
                   f"repeated {sum(num('repeated')):.0f} (sums over the digests; missed = sensor timestamp steps "
                   "skipped, assuming 1 count per set)")
        if rates:
            out.append(f"    sets_per_s per digest: min {min(rates):.2f} max {max(rates):.2f}")
    elif sidecar is not None:
        out.append("  no 'imu_digest' lines in the text log (a build before ADR-019, or the log ended early)")
    if sidecar is None and digests:
        out.append("  the sidecar file was not found beside this log (fetch it with tools/bike/fetch.py)")
    return out


# SAE J1979 PID 03 fuel system status: the defined single-bit values. Anything else is reported as undefined.
FUEL_SYSTEM = {"00": "motor off", "01": "open loop, cold", "02": "closed loop", "04": "open loop, load or fuel cut",
               "08": "open loop, system failure", "10": "closed loop, feedback fault"}


def bike_status_report(monitor, fuel, changes):
    """0101 and 0103 as logged on arrival ('OBD param'), and the face's status line ('OBD bikestatus', when it
    changes). Logged values only: nothing is inferred from them."""
    out = []
    valid = [raw for q, raw in monitor if q == "valid" and len(raw) >= 2]
    other = Counter(q for q, raw in monitor if not (q == "valid" and len(raw) >= 2))
    if monitor:
        lamp_on = sum(1 for raw in valid if int(raw[:2], 16) & 0x80)
        counts = Counter(int(raw[:2], 16) & 0x7F for raw in valid)
        out.append(f"  0101 reads: {len(valid)} valid ({lamp_on} with the warning light on), others {dict(other)}; "
                   f"stored-code counts {dict(sorted(counts.items()))}")
    else:
        out.append("  (no 0101 read logged)")
    fvalid = [raw for q, raw in fuel if q == "valid" and len(raw) >= 2]
    if fuel:
        system1 = Counter(raw[:2].upper() for raw in fvalid)
        parts = [f"{v} {FUEL_SYSTEM.get(v, 'UNDEFINED')} x{n}" for v, n in sorted(system1.items())]
        out.append(f"  0103 fuel system 1: {'; '.join(parts) or 'no valid read'}; "
                   f"others {dict(Counter(q for q, raw in fuel if not (q == 'valid' and len(raw) >= 2)))}")
    else:
        out.append("  (no 0103 read logged)")
    out.append(f"  status line changes ('OBD bikestatus'): {len(changes)}")
    out += [f"  {t:%H:%M:%S}  {b[:200]}" for t, b in changes[:10]]
    if len(changes) > 10:
        out.append(f"  ... and {len(changes) - 10} more; last: {changes[-1][1][:200]}")
    return out


def summarize(lines, sidecar=None, text_log_name=None):
    report = []
    lines = list(lines)
    links = phone_links(lines)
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
    monitor, fuel, status_changes = [], [], []
    pod_states = Counter()
    pod_times = []
    nav = Counter()
    nav_icons = Counter()
    heap_min = None
    health_resets, health_samples = [], []
    imu_digests = []
    link_events, link_stats, i2c_stats = [], [], []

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
        elif (b := body(text, "imu_digest ")) is not None:
            imu_digests.append((t, fields(b)))
        elif (b := body(text, "LINKSTAT ")) is not None:
            link_stats.append((t, fields(b)))
        elif (b := body(text, "LINK src=")) is not None:
            link_events.append((t, fields("src=" + b)))
        elif (b := body(text, "I2CSTAT ")) is not None:
            i2c_stats.append((t, fields(b)))
        elif body(text, "health reset_reason=") is not None:
            health_resets.append((t, fields(text)))
        elif body(text, "health uptime_ms=") is not None:
            health_samples.append((t, fields(text)))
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
            f = fields(b)
            if f.get("pid") in ("0101", "0103"):
                (monitor if f["pid"] == "0101" else fuel).append((f.get("q", "?"), f.get("raw", "-")))
        elif (b := body(text, "OBD bikestatus ")) is not None:
            status_changes.append((t, b))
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

    minutes = (last - first).total_seconds() / 60
    if first.year == 2000:  # SD card log: board clock from the Royal Enfield app, or time since boot
        report.append(f"Session  {first:%H:%M:%S} to {last:%H:%M:%S} board time ({minutes:.1f} min)")
    else:
        report.append(f"Session  {first:%Y-%m-%d %H:%M:%S} to {last:%H:%M:%S} UTC ({minutes:.1f} min)")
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

    report.append("\nBoard health (issue #151; logged values only, no limits applied)")
    report += health_report(health_resets, health_samples)

    report.append("\nLinks (LINK and LINKSTAT lines; logged values only, no limits applied)")
    report += link_report(link_events, link_stats)

    report.append("\nI2C bus (I2CSTAT lines; logged values only, no limits applied)")
    report += i2c_report(i2c_stats)

    if sidecar is not None or imu_digests:
        report.append("\nIMU sidecar (ADR-019; logged values and the decoded file, no limits applied)")
        report += imu_report(sidecar, text_log_name, [f["boot_id"] for _, f in health_resets if f.get("boot_id")],
                             imu_digests)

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

    report.append("\nBike status (warning light 0101, fuel system 0103, the face's status line)")
    report += bike_status_report(monitor, fuel, status_changes)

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

    report.append("\nPhone link (Royal Enfield app), one line per connection")
    if not links:
        report.append("  (no phone link)")
    for i, k in enumerate(links, 1):
        gap = f"after {k['gap']:.0f} s" if k["gap"] is not None else "first"
        idr = f"ID reply +{k['id']:.1f} s" if k["id"] is not None else "NO ID REPLY"
        dirs = f"directions +{k['nav']:.1f} s ({k['frames']} frames)" if k["nav"] is not None else "no directions"
        if k["end"] is not None:
            dur = (k["end"] - k["start"]).total_seconds()
            end = f"up {dur:.0f} s, ended: {REASONS.get(k['reason'], 'reason ' + str(k['reason']))}"
        else:
            end = "still up at the end of the log"
        extra = ""
        if k["stale"]:
            extra += f"; stale callbacks ignored {k['stale']}"
        if k["errors"]:
            extra += f"; ERRORS {len(k['errors'])}: {k['errors'][0]}"
        report.append(f"  {i:2}. {k['start']:%H:%M:%S} ({gap}) {idr}; {dirs}; {end}{extra}")
    if links:
        radio = sum(1 for k in links if k["reason"] == 520)
        no_id = sum(1 for k in links if k["id"] is None)
        report.append(f"  connections {len(links)}; radio-lost drops {radio}; connections without an ID reply {no_id}")

    report.append("\nRoyal Enfield app (Tripper pod)")
    report.append(f"  states: {dict(pod_states)}")
    # Host-stamped logs carry UTC; SD card logs carry the board clock, which the app sets to the phone's local time.
    report += [f"  clock set {t:%H:%M:%S} {'board time' if t.year == 2000 else 'UTC'} -> board {d}"
               for t, d in pod_times[:5]]
    report.append(f"  navigation frames: {sum(nav.values())}, applied {dict(nav)}")
    if nav_icons:
        report.append(f"  icons seen: {dict(nav_icons)}")
    return "\n".join(report)


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    if len(argv) != 1:
        print(__doc__)
        return 2
    sidecar = sidecar_for(argv[0]) if argv[0].lower().endswith(".txt") else None
    print(summarize(parse(argv[0]), sidecar, Path(argv[0]).name))
    return 0


if __name__ == "__main__":
    sys.exit(main())
