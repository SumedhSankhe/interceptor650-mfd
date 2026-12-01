"""Host mirror of firmware/waveshare/main/ble_frames.c. All payloads are synthetic."""

FRAME_MIN = 5
FRAME_MAX = 512
ELM_MAX_DATA = 64
ELM_TEXT_MAX = 1 + 8 + 3 * ELM_MAX_DATA + 3
CHUNK = 20  # Value bytes of one notification at the default ATT MTU of 23.


def frame_byte(kind, seq, index):
    upper = kind.upper()
    if index == 0:
        return ord(kind)
    if index < 5:
        return seq >> (32 - 8 * index) & 0xFF
    value = (seq + index * 31) & 0xFF
    if upper == "B" and index < 9:
        field = 11800 + seq % 2600 if index < 7 else 150 + seq % 900
        value = (field >> 8 if index % 2 else field) & 0xFF
    elif upper == "N" and index < 10:
        value = 1 + seq % 9 if index == 5 else (50 + seq % 1951) >> (8 * (9 - index)) & 0xFF
    return value if kind == upper else value ^ 0x5A


def build(kind, seq, size):
    return bytes(frame_byte(kind, seq, i) for i in range(size))


def check(data):
    """Return (kind, seq) for an intact frame, otherwise None."""
    if not FRAME_MIN <= len(data) <= FRAME_MAX or not chr(data[0]).isascii() or not chr(data[0]).isalpha():
        return None
    kind, seq = chr(data[0]), int.from_bytes(data[1:5], "big")
    return (kind, seq) if bytes(data) == build(kind, seq, len(data)) else None


class Tracker:
    """Sequence accounting identical to seq_track_add()."""

    def __init__(self):
        self.count = self.last = self.missing = self.duplicate = self.reordered = self.corrupt = 0
        self.bytes = 0
        self.first_us = self.last_us = self.min_gap_us = self.max_gap_us = 0

    def add(self, valid, seq, size, now_us):
        if not valid:
            self.corrupt += 1
            return
        if self.count:
            gap = now_us - self.last_us
            if seq == self.last:
                self.duplicate += 1
                return
            if seq < self.last:
                self.reordered += 1
                return
            self.missing += seq - self.last - 1
            if self.count == 1 or gap < self.min_gap_us:
                self.min_gap_us = gap
            self.max_gap_us = max(self.max_gap_us, gap)
        else:
            self.first_us = now_us
        self.count += 1
        self.bytes += size
        self.last = seq
        self.last_us = now_us

    def clean(self):
        return not (self.missing or self.duplicate or self.reordered or self.corrupt)


def elm_request(seq, data_bytes):
    return b"Q%08X%02X\r" % (seq, data_bytes)


def elm_response(seq, data_bytes):
    body = b"".join(b" %02X" % frame_byte("E", seq, 5 + i) for i in range(data_bytes))
    return b"R%08X" % seq + body + b"\r\r>"


def elm_parse_request(text):
    """Return (seq, data_bytes) for a well-formed synthetic request, otherwise None."""
    if len(text) != 12 or text[:1] != b"Q" or text[11:] != b"\r":
        return None
    digits = text[1:11]
    if any(c not in b"0123456789ABCDEF" for c in digits):
        return None
    seq, count = int(digits[:8], 16), int(digits[8:], 16)
    return (seq, count) if 0 < count <= ELM_MAX_DATA else None


def chunks(text, size=CHUNK):
    return [text[i:i + size] for i in range(0, len(text), size)]


class Assembler:
    """Accumulate notification chunks through the '>' prompt with a bounded buffer."""

    def __init__(self):
        self.text = b""
        self.overflow = False

    def feed(self, chunk):
        if self.overflow or self.text.endswith(b">") or b">" in chunk[:-1]:
            return -1
        if len(chunk) > ELM_TEXT_MAX - len(self.text):
            self.overflow = True
            return -1
        self.text += chunk
        return 1 if chunk.endswith(b">") else 0


# Synthetic metric polling (bench-defined, not OBD-II PIDs or ELM327 commands); see ble_frames.h.
METRIC_BATTERY, METRIC_OIL, METRIC_INTAKE, METRIC_RPM, METRIC_UNSUPPORTED, METRIC_UNAVAILABLE = range(1, 7)


def metric_value(seq, metric):
    return {METRIC_BATTERY: 11800 + seq % 2600, METRIC_OIL: 15 + seq % 120,
            METRIC_INTAKE: 5 + seq % 45, METRIC_RPM: seq % 9000}.get(metric, 0)


def metric_request(seq, metric):
    return b"M%08X%02X\r" % (seq, metric)


def metric_parse_request(text):
    """Return (seq, metric) for a well-formed synthetic metric request, otherwise None."""
    if len(text) != 12 or text[:1] != b"M" or text[11:] != b"\r":
        return None
    digits = text[1:11]
    if any(c not in b"0123456789ABCDEF" for c in digits):
        return None
    seq, metric = int(digits[:8], 16), int(digits[8:], 16)
    return (seq, metric) if 1 <= metric <= METRIC_UNAVAILABLE else None


def metric_response(seq, metric):
    value = metric_value(seq, metric)
    if metric in (METRIC_BATTERY, METRIC_RPM):
        raw = value if metric == METRIC_BATTERY else value * 4
        body = b" %02X %02X" % (raw >> 8, raw & 0xFF)
    elif metric in (METRIC_OIL, METRIC_INTAKE):
        body = b" %02X" % (value + 40)
    elif metric == METRIC_UNSUPPORTED:
        body = b" ?"
    else:
        body = b" NA"
    return b"R%08X" % seq + body + b"\r\r>"


def ctime_encode(moment, fraction256=0, adjust=0):
    """Current Time characteristic layout for a naive or aware UTC datetime."""
    return bytes([moment.year & 0xFF, moment.year >> 8, moment.month, moment.day, moment.hour,
                  moment.minute, moment.second, moment.isoweekday(), fraction256, adjust])
