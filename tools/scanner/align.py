"""Align the owner's timed scenario notes with the scanner's identifier values and flag identifiers that change at a step (#130).

The scanner image (docs/research/did-scanner.md) logs real time on every record, set by the RE app. The owner notes the
time of each step on a phone. This script reads the scanner's session logs (SCnnnnn.LOG) and those notes, and for each
service 0x22 identifier that answered, reports whether its value changed at a step boundary, and how much it changes
inside a step (its noise).

    python tools/scanner/align.py --notes NOTES.TXT --tz=-08:00 LOG [LOG...]
    python tools/scanner/align.py --selftest-format        print the record format's check value

Records logged before the RE app set the board's clock carry no real time; they are stamped from the boot-relative
offset of the later ones (retro_stamp), so the RE app may connect after the Vgate link and the first records.

Notes file: one step per line, "TIME  label". Blank lines and lines starting with '#' are ignored. TIME is one of
    HH:MM:SS or HH:MM         on --date (default: the date of the first log record, in --tz)
    YYYY-MM-DD HH:MM:SS       a date and time, no zone: --tz applies
    an ISO 8601 time with a zone such as 2026-12-05T14:03:09-08:00
The label is free text ("S2 side stand up"). The step runs from its time to the next step's time (the last runs
--last-step-s seconds). `--tz` is the phone's UTC offset, written `--tz=-08:00` (the equals sign keeps the minus from being read as an option) or `--tz UTC-08:00`.

Output: a table of the identifiers that changed at one or more step boundaries, then the quiet ones that changed only at
boundaries first. Raw logs are private; do not commit them or this script's output if it contains identifier values.
Nothing here claims what an identifier means: it flags candidates for the owner to check against the scenario.
"""
import argparse
import datetime
import re
import statistics
import sys
import zlib
from collections import defaultdict
from pathlib import Path


# ---- records (firmware/include/mfd/uds_scan.hpp: format_record / parse_record) -----------------------------------------
class Record:
    __slots__ = ("kind", "seq", "mono_ms", "unix_ms", "body", "file")

    def __init__(self, kind, seq, mono_ms, unix_ms, body, file=""):
        self.kind, self.seq, self.mono_ms, self.unix_ms, self.body, self.file = kind, seq, mono_ms, unix_ms, body, file


def parse_record(line, file=""):
    """KIND,SEQ,MONO_MS,UNIX_MS,BODY*CRC32 (eight upper-case hex digits over everything before the '*'). None if damaged."""
    line = line.rstrip("\r\n")
    star = line.rfind("*")
    if star < 0 or len(line) != star + 9:
        return None
    crc = line[star + 1:]
    if not re.fullmatch("[0-9A-F]{8}", crc) or "%08X" % zlib.crc32(line[:star].encode("latin-1")) != crc:
        return None
    parts = line[:star].split(",", 4)
    if len(parts) != 5 or len(parts[0]) != 1 or not all(p.isdigit() for p in parts[1:4]):
        return None
    return Record(parts[0], int(parts[1]), int(parts[2]), int(parts[3]), parts[4], file)


def format_record(kind, seq, mono_ms, unix_ms, body):
    text = "%s,%d,%d,%d,%s" % (kind, seq, mono_ms, unix_ms, body)
    return "%s*%08X\n" % (text, zlib.crc32(text.encode("latin-1")))


CONSOLE_RE = re.compile(r"SCAN ([A-Z],[0-9]+,[0-9]+,[0-9]+,.*[*][0-9A-F]{8})" + chr(36))


def read_logs(paths):
    """All valid records in order, and the number of discarded lines (partial or damaged).

    Two kinds of file: the scanner's own SCnnnnn.LOG (every line is a record) and the console log LOGnnnnn.TXT fetched
    with tools/bike/fetch.py, which carries each record as "<time> SCAN <record>" among other console lines; there only
    the SCAN lines count, and a damaged one is discarded like any other.
    """
    records, bad = [], 0
    for path in paths:
        data = Path(path).read_bytes().decode("latin-1")
        console = Path(path).name.upper().startswith("LOG")
        lines = data.split("\n")
        tail = lines.pop()  # no newline: a partial last record
        if tail.strip() and (not console or "SCAN " in tail):
            bad += 1
        for line in lines:
            line = line.rstrip("\r")
            if console:
                m = CONSOLE_RE.search(line)
                if not m:
                    bad += 1 if re.search(r"SCAN [A-Z],[0-9]+,", line) else 0
                    continue
                line = m.group(1)
            elif not line.strip():
                continue
            rec = parse_record(line, str(path))
            if rec:
                records.append(rec)
            else:
                bad += 1
    return records, bad


# ---- notes ---------------------------------------------------------------------------------------------------------------
def parse_tz(text):
    if text is None:
        return datetime.datetime.now().astimezone().tzinfo
    m = re.fullmatch(r"(?:UTC)?([+-])(\d{1,2})(?::?(\d{2}))?", text)
    if not m:
        raise ValueError("bad --tz %r (use +HH:MM or -HH:MM)" % text)
    delta = datetime.timedelta(hours=int(m.group(2)), minutes=int(m.group(3) or 0))
    return datetime.timezone(delta if m.group(1) == "+" else -delta)


def parse_notes(lines, tz, default_date):
    """[(unix_ms, label)] sorted by time."""
    steps = []
    for n, raw in enumerate(lines, 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        m = re.match(r"(\d{4}-\d{2}-\d{2})[T ](\d{2}:\d{2}(?::\d{2})?(?:\.\d+)?(?:Z|[+-]\d{2}:?\d{2})?)\s*(.*)$", line)
        if m:
            stamp = m.group(1) + "T" + m.group(2)
            label = m.group(3)
        else:
            m = re.match(r"(\d{1,2}:\d{2}(?::\d{2})?)\s*(.*)$", line)
            if not m:
                raise ValueError("notes line %d: no time at the start: %r" % (n, raw))
            h, mi, *sec = m.group(1).split(":")
            when = datetime.datetime.combine(default_date, datetime.time(int(h), int(mi), int(sec[0]) if sec else 0), tz)
            steps.append((int(when.timestamp() * 1000), m.group(2) or "step %d" % (len(steps) + 1)))
            continue
        when = datetime.datetime.fromisoformat(stamp.replace("Z", "+00:00"))
        if when.tzinfo is None:
            when = when.replace(tzinfo=tz)
        steps.append((int(when.timestamp() * 1000), label or "step %d" % (len(steps) + 1)))
    steps.sort()
    return steps


# ---- analysis ------------------------------------------------------------------------------------------------------------
def retro_stamp(records):
    """Give real times to records written before the board's clock was set.

    The board's clock is set by the RE app, which may connect after the first records (the Vgate has to link first,
    #126). Within one boot the monotonic clock never jumps, so the offset (unix_ms - mono_ms) of the stamped records
    gives the real time of the unstamped ones. A boot is a run of records whose mono_ms never decreases; one offset
    (the median) is used per boot. Returns the number of records stamped. Their unix_ms is estimated, not logged: the
    estimate is as good as the clock set (about a second, plus drift over the run).
    """
    boots, cur, last = [], [], None
    for r in records:
        if last is not None and r.mono_ms < last:
            boots.append(cur)
            cur = []
        cur.append(r)
        last = r.mono_ms
    if cur:
        boots.append(cur)
    stamped = 0
    for boot in boots:
        offsets = [r.unix_ms - r.mono_ms for r in boot if r.unix_ms]
        if not offsets:
            continue
        offset = int(statistics.median(offsets))
        for r in boot:
            if not r.unix_ms:
                r.unix_ms = r.mono_ms + offset
                stamped += 1
    return stamped


def anchor_stamp(records, boot_unix_ms=None, poll_unix_ms=None):
    """Stamp records with no clock at all (the RTC was never set) from one time the owner noted.

    The RE app only sends the time of day to the board (no date, and the board does not set its RTC from it), so a
    session can have no real time on any record. The owner then notes the phone time of one board event:
      boot_unix_ms   the moment the board powered up (monotonic 0), or
      poll_unix_ms   the moment the screen first showed POLLING (the log's 'dtc read phase=poll' record).
    Applies to every boot segment that has no stamped record; returns the number of records stamped.
    """
    boots, cur, last = [], [], None
    for r in records:
        if last is not None and r.mono_ms < last:
            boots.append(cur)
            cur = []
        cur.append(r)
        last = r.mono_ms
    if cur:
        boots.append(cur)
    stamped = 0
    for boot in boots:
        if any(r.unix_ms for r in boot):
            continue
        offset = None
        if poll_unix_ms is not None:
            for r in boot:
                if r.kind == "S" and r.body.startswith("dtc read phase=poll"):
                    offset = poll_unix_ms - r.mono_ms
                    break
        if offset is None and boot_unix_ms is not None:
            offset = boot_unix_ms
        if offset is None:
            continue
        for r in boot:
            r.unix_ms = r.mono_ms + offset
            stamped += 1
    return stamped


def series(records):
    """{did: [(unix_ms, data_hex)]} from positive poll ('K') and scan ('Q') records with a real time, in time order."""
    out = defaultdict(list)
    for r in records:
        if r.kind not in ("K", "Q"):
            continue
        f = r.body.split(",")
        if len(f) < 4 or f[1] != "P" or not r.unix_ms:
            continue
        out[f[0]].append((r.unix_ms, f[3]))
    for v in out.values():
        v.sort()
    return out


def analyse(ser, steps, window_s=5.0, last_step_s=30.0):
    """Per identifier: changes at boundaries (the value just before vs just after a step start) and inside steps."""
    bounds = [t for t, _ in steps]
    ends = bounds[1:] + [bounds[-1] + int(last_step_s * 1000)]
    w = int(window_s * 1000)
    result = {}
    for did, pts in ser.items():
        at_boundary, inside, samples_in_steps = [], 0, 0
        for i, (t, label) in enumerate(steps):
            before = [v for ts, v in pts if t - w <= ts < t]
            after = [v for ts, v in pts if t <= ts < t + w]
            if before and after and before[-1] != after[0]:
                at_boundary.append(label)
            seg = [v for ts, v in pts if t <= ts < ends[i]]
            samples_in_steps += len(seg)
            inside += sum(1 for a, b in zip(seg, seg[1:]) if a != b)
        distinct = len({v for _, v in pts})
        result[did] = {"samples": len(pts), "in_steps": samples_in_steps, "distinct": distinct,
                       "boundary": at_boundary, "inside": inside}
    return result


def report(result, steps, out=None):
    out = out or sys.stdout
    n = len(steps)
    rows = [(d, r) for d, r in result.items() if r["boundary"]]
    rows.sort(key=lambda dr: (dr[1]["inside"] / max(dr[1]["in_steps"], 1), -len(dr[1]["boundary"]), dr[0]))
    out.write("# %d steps, %d identifiers with values, %d changed at a step boundary\n" % (n, len(result), len(rows)))
    out.write("# columns: DID, samples, distinct values, changes inside steps per sample, steps where it changed\n")
    for d, r in rows:
        noise = r["inside"] / max(r["in_steps"], 1)
        out.write("%s\t%d\t%d\t%.3f\t%s\n" % (d, r["samples"], r["distinct"], noise, "; ".join(r["boundary"])))
    static = sorted(d for d, r in result.items() if r["distinct"] == 1)
    out.write("# constant over the whole log (%d): %s\n" % (len(static), " ".join(static) or "none"))
    return rows


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("logs", nargs="*", help="scanner session logs (SCnnnnn.LOG)")
    p.add_argument("--notes", help="the owner's timed step notes")
    p.add_argument("--tz", help="the notes' UTC offset: --tz=-08:00 or --tz UTC-08:00 (default: this computer's)")
    p.add_argument("--date", help="date for notes with a bare time, YYYY-MM-DD (default: the first log record's date)")
    p.add_argument("--window-s", type=float, default=5.0, help="seconds either side of a step start that count as the boundary")
    p.add_argument("--last-step-s", type=float, default=30.0, help="length of the last step")
    p.add_argument("--clock-offset-s", type=float, default=0.0,
                   help="seconds to add to the notes' times (phone clock versus the board's clock)")
    p.add_argument("--boot-time", help="phone time (HH:MM:SS) the board powered up, when the board's clock was never set")
    p.add_argument("--poll-time", help="phone time (HH:MM:SS) the screen first showed POLLING, when the clock was never set")
    p.add_argument("--selftest-format", action="store_true")
    args = p.parse_args(argv)
    if args.selftest_format:
        line = format_record("Q", 12, 3456, 1764900000123, "F187,P,3,AABBCC")
        sys.stdout.write(line)
        return 0
    if not args.logs or not args.notes:
        p.error("give the logs and --notes")
    records, bad = read_logs(args.logs)
    sys.stdout.write("# %d valid records, %d discarded (partial or damaged)\n" % (len(records), bad))
    tz = parse_tz(args.tz)
    day = datetime.date.fromisoformat(args.date) if args.date else datetime.datetime.now(tz).date()

    def phone_ms(text):
        h, mi, *sec = text.split(":")
        return int(datetime.datetime.combine(day, datetime.time(int(h), int(mi), int(sec[0]) if sec else 0), tz).timestamp() * 1000)

    anchored = anchor_stamp(records, phone_ms(args.boot_time) if args.boot_time else None,
                            phone_ms(args.poll_time) if args.poll_time else None)
    if anchored:
        sys.stdout.write("# %d records had no clock; stamped from the noted phone time (accurate to the note, about a second)\n" % anchored)
    retro = retro_stamp(records)
    if retro:
        sys.stdout.write("# %d records written before the clock was set were stamped from the boot-relative offset\n" % retro)
    stamps = [r.unix_ms for r in records if r.unix_ms]
    if not stamps:
        sys.stderr.write("align: no record has a real time: the RE app had not set the board clock in that session\n")
        return 2
    date = datetime.date.fromisoformat(args.date) if args.date else \
        datetime.datetime.fromtimestamp(stamps[0] / 1000, tz).date()
    steps = parse_notes(Path(args.notes).read_text(encoding="utf-8").splitlines(), tz, date)
    steps = [(t + int(args.clock_offset_s * 1000), label) for t, label in steps]
    if not steps:
        sys.stderr.write("align: no steps in the notes\n")
        return 2
    ser = series(records)
    if not ser:
        sys.stderr.write("align: no positive identifier values with a real time in the logs\n")
        return 2
    first, last = min(stamps), max(stamps)
    outside = [label for t, label in steps if not first - 60000 <= t <= last + 60000]
    if outside:
        sys.stdout.write("# warning: steps outside the logged time span: %s\n" % ", ".join(outside))
    report(analyse(ser, steps, args.window_s, args.last_step_s), steps)
    return 0


if __name__ == "__main__":
    sys.exit(main())
