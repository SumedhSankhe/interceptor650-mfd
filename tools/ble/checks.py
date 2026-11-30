"""Pure checks shared by the BLE bench controllers and their unit tests."""
import math
import secrets
import statistics
import uuid

UUID_NAMES = ("service", "rx", "tx", "info", "hello", "nosub", "elm_rx", "elm_tx")


def session_uuids():
    """A random service identifier for this run; the low 16 bits of the first group select the characteristic."""
    base = secrets.randbits(128) & ~(0xFFFF << 96)
    return {name: uuid.UUID(int=base | index << 96) for index, name in enumerate(UUID_NAMES)}


def new_passkey():
    return "%06d" % secrets.randbelow(1_000_000)


def fields(line):
    return dict(item.split("=", 1) for item in line.split() if "=" in item)


def percentile(values, fraction):
    return sorted(values)[math.ceil(len(values) * fraction) - 1]


def summarize(values):
    """Median, p95 and maximum of a list of microsecond durations."""
    return statistics.median(values), percentile(values, 0.95), max(values)


def check_batch(lines, expect=True):
    """Return the summary of a tx command. A partial batch is a failure; nothing is replayed.
    expect=None returns the summary of a batch that the caller interrupts on purpose."""
    summary = next((fields(line) for line in lines if line.startswith("batch=")), None)
    if summary is None:
        raise RuntimeError("missing batch summary")
    complete = summary["ok"] == summary["attempts"] and not int(summary["corrupt"])
    if expect and not complete:
        raise RuntimeError("incomplete or corrupt batch")
    if expect is False and int(summary["ok"]):
        raise RuntimeError("failure injection did not prevent the exchange")
    return summary


def require_clean(stats, kind, count=None):
    """Raise unless a receive tracker saw exactly the expected intact, ordered frames."""
    entry = stats.get(kind)
    if entry is None:
        raise RuntimeError("no %s frames received" % kind)
    if any(entry[k] for k in ("missing", "duplicate", "reordered", "corrupt")):
        raise RuntimeError("%s stream lost, repeated, reordered or corrupted frames" % kind)
    if count is not None and entry["count"] != count:
        raise RuntimeError("%s stream delivered %d of %d" % (kind, entry["count"], count))
    return entry


def tracker_text(kind, tracker):
    """One allowlisted host line for a windows_peer/frames Tracker."""
    return ("host_rx=%s count=%d bytes=%d missing=%d duplicate=%d reordered=%d corrupt=%d "
            "span_us=%d min_gap_us=%d max_gap_us=%d" % (
                kind, tracker.count, tracker.bytes, tracker.missing, tracker.duplicate,
                tracker.reordered, tracker.corrupt, tracker.last_us - tracker.first_us,
                tracker.min_gap_us, tracker.max_gap_us))


def require_tracker(trackers, kind, count=None):
    """Host-side counterpart of require_clean()."""
    tracker = trackers.get(kind)
    if tracker is None:
        raise RuntimeError("no %s frames received by the host" % kind)
    if not tracker.clean():
        raise RuntimeError("%s stream lost, repeated, reordered or corrupted frames" % kind)
    if count is not None and tracker.count != count:
        raise RuntimeError("%s stream delivered %d of %d" % (kind, tracker.count, count))
    return tracker


def timing_text(op, kind, size, attempts, durations_us, elapsed_us):
    """Host-measured batch summary in the same shape as the firmware batch line."""
    ok = len(durations_us)
    median, p95, slowest = summarize(durations_us) if ok else (0, 0, 0)
    return ("host_batch=%s kind=%s bytes=%d attempts=%d ok=%d elapsed_us=%d rtt_p50_us=%d "
            "rtt_p95_us=%d rtt_max_us=%d" % (op, kind, size, attempts, ok, elapsed_us, median, p95, slowest))
