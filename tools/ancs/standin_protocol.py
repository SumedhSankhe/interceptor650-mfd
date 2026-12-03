"""Pure ANCS notification-provider protocol engine (stdlib only, no radio).

Plays the iPhone's side of the Apple Notification Center Service for a bench test of the board's
ANCS client: it encodes Notification Source events, decodes Control Point commands, answers on the
Data Source (fragmented to a configurable payload size) and records every command and every
violation of the board's read-only / privacy policy.

Source of the wire format: docs/research/native-google-maps-ios/ancs-protocol.md (Apple's ANCS
specification, little-endian numbers, UTF-8 strings). Where the specification is silent the choice
made here is listed in ASSUMPTIONS and is a stand-in behavior, not a measurement of iOS.
"""
import dataclasses
import datetime
import struct
from typing import Callable, Dict, List, Optional, Sequence, Tuple

# ANCS UUIDs (OFFICIAL, ancs-protocol.md section 1).
SERVICE_UUID = "7905F431-B5CE-4E99-A40F-4B1E122D00D0"
NOTIFICATION_SOURCE_UUID = "9FBF120D-6301-42D9-8C58-25E699A21DBD"
CONTROL_POINT_UUID = "69D1D8F3-45E1-49A8-9821-9BBDFDAAD9D9"
DATA_SOURCE_UUID = "22EAC6E9-24D6-4BB5-BE44-B36ACE7C7BFB"

EVENT_ADDED, EVENT_MODIFIED, EVENT_REMOVED = 0, 1, 2
FLAG_SILENT, FLAG_IMPORTANT, FLAG_PRE_EXISTING, FLAG_POSITIVE_ACTION, FLAG_NEGATIVE_ACTION = 1, 2, 4, 8, 16
CATEGORY_OTHER, CATEGORY_LOCATION = 0, 10

CMD_GET_NOTIFICATION_ATTRIBUTES, CMD_GET_APP_ATTRIBUTES, CMD_PERFORM_ACTION = 0, 1, 2

ATTR_APP_IDENTIFIER, ATTR_TITLE, ATTR_SUBTITLE, ATTR_MESSAGE = 0, 1, 2, 3
ATTR_MESSAGE_SIZE, ATTR_DATE, ATTR_POSITIVE_LABEL, ATTR_NEGATIVE_LABEL = 4, 5, 6, 7
KNOWN_ATTRS = frozenset(range(8))
LENGTH_ATTRS = frozenset((ATTR_TITLE, ATTR_SUBTITLE, ATTR_MESSAGE))  # Followed by a 16-bit max length.
APP_ATTR_DISPLAY_NAME = 0

ERR_UNKNOWN_COMMAND, ERR_INVALID_COMMAND, ERR_INVALID_PARAMETER, ERR_ACTION_FAILED = 0xA0, 0xA1, 0xA2, 0xA3

DEFAULT_PAYLOAD = 20  # Default ATT MTU 23 minus 3 bytes of notification header.

ASSUMPTIONS = (
    "Max length 0 yields an empty value; 0xFFFF is unlimited.",
    "Truncation cuts at a UTF-8 character boundary (set truncate_mid_char to cut bytes instead).",
    "An unknown or already removed NotificationUID yields 0xA2 and no Data Source notification.",
    "A malformed command (truncated fields) yields 0xA1; an unknown attribute ID yields 0xA2.",
    "An empty attribute list yields a header-only response.",
    "An unknown AppIdentifier yields an empty DisplayName.",
    "Perform Notification Action is never executed; it is answered with 0xA3 (action failed).",
    "Errors are returned as ATT application error codes on the Control Point write response.",
)


def encode_notification_source(event_id: int, flags: int, category: int, count: int, uid: int) -> bytes:
    """Eight bytes: EventID, EventFlags, CategoryID, CategoryCount, NotificationUID (u32 LE)."""
    for name, value in (("event_id", event_id), ("flags", flags), ("category", category), ("count", count)):
        if not 0 <= value <= 255:
            raise ValueError(name + " must fit one byte")
    return struct.pack("<BBBBI", event_id, flags, category, count, uid)


def decode_notification_source(data: bytes) -> Tuple[int, int, int, int, int]:
    if len(data) != 8:
        raise ValueError("Notification Source events are 8 bytes, got %d" % len(data))
    return struct.unpack("<BBBBI", data)


# ---- Control Point commands -------------------------------------------------------------------

@dataclasses.dataclass(frozen=True)
class GetNotificationAttributes:
    uid: int
    attributes: Tuple[Tuple[int, Optional[int]], ...]  # (attribute id, max length or None)


@dataclasses.dataclass(frozen=True)
class GetAppAttributes:
    app_id: str
    attributes: Tuple[int, ...]


@dataclasses.dataclass(frozen=True)
class PerformNotificationAction:
    uid: int
    action_id: int


@dataclasses.dataclass(frozen=True)
class CommandError:
    code: int
    reason: str


def encode_get_notification_attributes(uid: int, attributes: Sequence[Tuple[int, Optional[int]]]) -> bytes:
    """What a conforming client sends; used by tests and the reference client."""
    out = bytearray(struct.pack("<BI", CMD_GET_NOTIFICATION_ATTRIBUTES, uid))
    for attr, max_len in attributes:
        out.append(attr)
        if attr in LENGTH_ATTRS:
            out += struct.pack("<H", 0xFFFF if max_len is None else max_len)
    return bytes(out)


def encode_get_app_attributes(app_id: str, attributes: Sequence[int] = (APP_ATTR_DISPLAY_NAME,)) -> bytes:
    return bytes([CMD_GET_APP_ATTRIBUTES]) + app_id.encode("utf-8") + b"\x00" + bytes(attributes)


def parse_control_point(data: bytes):
    """Return a command dataclass or a CommandError carrying the ANCS error code."""
    data = bytes(data)
    if not data:
        return CommandError(ERR_INVALID_COMMAND, "empty write")
    cmd = data[0]
    if cmd == CMD_GET_NOTIFICATION_ATTRIBUTES:
        if len(data) < 5:
            return CommandError(ERR_INVALID_COMMAND, "truncated NotificationUID")
        uid = struct.unpack_from("<I", data, 1)[0]
        i, attrs = 5, []
        while i < len(data):
            attr = data[i]
            i += 1
            if attr not in KNOWN_ATTRS:
                return CommandError(ERR_INVALID_PARAMETER, "unknown attribute id %d" % attr)
            max_len = None
            if attr in LENGTH_ATTRS:
                if i + 2 > len(data):
                    return CommandError(ERR_INVALID_COMMAND, "attribute %d missing max length" % attr)
                max_len = struct.unpack_from("<H", data, i)[0]
                i += 2
            attrs.append((attr, max_len))
        return GetNotificationAttributes(uid, tuple(attrs))
    if cmd == CMD_GET_APP_ATTRIBUTES:
        end = data.find(b"\x00", 1)
        if end < 0:
            return CommandError(ERR_INVALID_COMMAND, "app identifier not NUL-terminated")
        try:
            app_id = data[1:end].decode("utf-8")
        except UnicodeDecodeError:
            return CommandError(ERR_INVALID_PARAMETER, "app identifier is not UTF-8")
        attrs = tuple(data[end + 1:])
        if any(a != APP_ATTR_DISPLAY_NAME for a in attrs):
            return CommandError(ERR_INVALID_PARAMETER, "unknown app attribute id")
        return GetAppAttributes(app_id, attrs)
    if cmd == CMD_PERFORM_ACTION:
        if len(data) != 6:
            return CommandError(ERR_INVALID_COMMAND, "Perform Notification Action must be 6 bytes")
        uid, action = struct.unpack_from("<IB", data, 1)
        if action not in (0, 1):
            return CommandError(ERR_INVALID_PARAMETER, "unknown action id %d" % action)
        return PerformNotificationAction(uid, action)
    return CommandError(ERR_UNKNOWN_COMMAND, "unknown command id %d" % cmd)


# ---- Data Source responses ----------------------------------------------------------------------

def truncate_utf8(value: str, max_len: Optional[int], mid_char: bool = False) -> bytes:
    raw = value.encode("utf-8")
    if max_len is None or max_len >= len(raw):
        return raw
    cut = raw[:max_len]
    return cut if mid_char else cut.decode("utf-8", "ignore").encode("utf-8")


def encode_tuples(items: Sequence[Tuple[int, bytes]]) -> bytes:
    return b"".join(struct.pack("<BH", attr, len(value)) + value for attr, value in items)


def chunk(data: bytes, payload: int = DEFAULT_PAYLOAD) -> List[bytes]:
    """Split a Data Source response into notification-sized pieces (payload = MTU - 3)."""
    if payload < 1:
        raise ValueError("payload must be positive")
    return [data[i:i + payload] for i in range(0, len(data), payload)] or [b""]


def parse_notification_attributes_response(data: bytes, requested: Sequence[int]):
    """Client-side decode. Returns (uid, {attr: bytes}) when complete, None while incomplete.

    ANCS has no length field; completion is known only by consuming every requested tuple in
    order (ancs-protocol.md section 3). Raises ValueError on a malformed or over-long response."""
    if len(data) < 5:
        return None
    if data[0] != CMD_GET_NOTIFICATION_ATTRIBUTES:
        raise ValueError("not a Get Notification Attributes response")
    uid = struct.unpack_from("<I", data, 1)[0]
    return _tuples(data, 5, requested, uid)


def parse_app_attributes_response(data: bytes, requested: Sequence[int]):
    """Returns (app id, {attr: bytes}) when complete, None while incomplete."""
    if not data:
        return None
    if data[0] != CMD_GET_APP_ATTRIBUTES:
        raise ValueError("not a Get App Attributes response")
    end = data.find(b"\x00", 1)
    if end < 0:
        return None
    return _tuples(data, end + 1, requested, data[1:end].decode("utf-8"))


def _tuples(data, i, requested, key):
    out = {}
    for attr in requested:
        if i + 3 > len(data):
            return None
        got, length = struct.unpack_from("<BH", data, i)
        if got != attr:
            raise ValueError("attribute %d where %d was requested" % (got, attr))
        if i + 3 + length > len(data):
            return None
        out[attr] = data[i + 3:i + 3 + length]
        i += 3 + length
    if i != len(data):
        raise ValueError("%d trailing bytes after the last requested attribute" % (len(data) - i))
    return key, out


# ---- Stand-in state and policy checking ----------------------------------------------------------

@dataclasses.dataclass
class Notification:
    uid: int
    app_id: str
    title: str = ""
    subtitle: str = ""
    message: str = ""
    category: int = CATEGORY_OTHER
    flags: int = 0
    date: str = "20260101T120000"  # yyyyMMdd'T'HHmmSS, synthetic.
    positive_label: str = ""
    negative_label: str = ""

    def value(self, attr: int) -> str:
        if attr == ATTR_APP_IDENTIFIER:
            return self.app_id
        if attr == ATTR_MESSAGE_SIZE:
            return str(len(self.message.encode("utf-8")))
        return {ATTR_TITLE: self.title, ATTR_SUBTITLE: self.subtitle, ATTR_MESSAGE: self.message,
                ATTR_DATE: self.date, ATTR_POSITIVE_LABEL: self.positive_label,
                ATTR_NEGATIVE_LABEL: self.negative_label}[attr]


@dataclasses.dataclass(frozen=True)
class Violation:
    kind: str  # "perform_notification_action" or "text_requested_for_non_allowlisted_app"
    detail: str
    uid: Optional[int] = None
    app_id: Optional[str] = None


@dataclasses.dataclass(frozen=True)
class CommandRecord:
    time: str
    raw_hex: str
    summary: str
    att_error: Optional[int]
    notifications: int  # Data Source notifications produced.


@dataclasses.dataclass
class WriteOutcome:
    att_error: Optional[int]
    data_source: List[bytes]


def utc_now() -> str:
    return datetime.datetime.now(datetime.timezone.utc).isoformat(timespec="milliseconds")


class AncsStandIn:
    """The provider side. Not thread-safe: call it from one event loop."""

    def __init__(self, allowlist=("com.google.Maps",), payload: int = DEFAULT_PAYLOAD,
                 clock: Callable[[], str] = utc_now, log: Optional[Callable[[str], None]] = None,
                 truncate_mid_char: bool = False, display_names: Optional[Dict[str, str]] = None):
        self.allowlist = frozenset(allowlist)
        self.payload = payload
        self.clock = clock
        self.log = log or (lambda text: None)
        self.truncate_mid_char = truncate_mid_char
        self.display_names = dict(display_names or {"com.google.Maps": "Maps"})
        self.store: Dict[int, Notification] = {}
        self.commands: List[CommandRecord] = []
        self.violations: List[Violation] = []
        self.warnings: List[str] = []
        self.subscription_order: List[str] = []
        self._remove_on_fetch = set()
        self.removed_during_fetch: List[int] = []

    # -- Notification Source ------------------------------------------------------------------
    def _count(self, category: int) -> int:
        return sum(1 for n in self.store.values() if n.category == category)

    def add(self, note: Notification) -> bytes:
        self.store[note.uid] = note
        return encode_notification_source(EVENT_ADDED, note.flags, note.category, self._count(note.category), note.uid)

    def modify(self, uid: int, **changes) -> bytes:
        note = self.store[uid]
        for key, value in changes.items():
            setattr(note, key, value)
        return encode_notification_source(EVENT_MODIFIED, note.flags, note.category, self._count(note.category), uid)

    def remove(self, uid: int) -> bytes:
        note = self.store.pop(uid, None)
        if note is None:  # Already dropped by a mid-fetch removal; the event is still delivered.
            return encode_notification_source(EVENT_REMOVED, 0, CATEGORY_OTHER, 0, uid)
        return encode_notification_source(EVENT_REMOVED, note.flags, note.category, self._count(note.category), uid)

    def arm_remove_during_fetch(self, uid: int) -> None:
        """Drop `uid` from the store when the next command for it arrives, before answering."""
        self._remove_on_fetch.add(uid)

    def note_subscription(self, name: str, enabled: bool) -> None:
        """Record a CCCD change ("notification_source" / "data_source") and flag a bad order."""
        if enabled:
            self.subscription_order.append(name)
            if name == "data_source" and "notification_source" in self.subscription_order[:-1]:
                self.warnings.append("Data Source subscribed after Notification Source")

    # -- Control Point ------------------------------------------------------------------------
    def handle_control_point_write(self, data: bytes) -> WriteOutcome:
        parsed = parse_control_point(data)
        outcome = self._dispatch(parsed)
        summary = "error: " + parsed.reason if isinstance(parsed, CommandError) else repr(parsed)
        self.commands.append(CommandRecord(self.clock(), bytes(data).hex(), summary, outcome.att_error,
                                           len(outcome.data_source)))
        self.log("board->standin control_point %s -> att_error=%s data_source_chunks=%d" % (
            summary, None if outcome.att_error is None else "0x%02X" % outcome.att_error, len(outcome.data_source)))
        return outcome

    def _violate(self, kind, detail, uid=None, app_id=None):
        self.violations.append(Violation(kind, detail, uid, app_id))
        self.log("VIOLATION %s %s" % (kind, detail))

    def _dispatch(self, parsed) -> WriteOutcome:
        if isinstance(parsed, CommandError):
            return WriteOutcome(parsed.code, [])
        if isinstance(parsed, PerformNotificationAction):
            known = self.store.get(parsed.uid)
            self._violate("perform_notification_action",
                          "uid=%d action=%d (the board must never send command 2)" % (parsed.uid, parsed.action_id),
                          parsed.uid, known.app_id if known else None)
            return WriteOutcome(ERR_ACTION_FAILED, [])
        if isinstance(parsed, GetAppAttributes):
            body = bytes([CMD_GET_APP_ATTRIBUTES]) + parsed.app_id.encode("utf-8") + b"\x00"
            body += encode_tuples([(a, self.display_names.get(parsed.app_id, "").encode("utf-8"))
                                   for a in parsed.attributes])
            return WriteOutcome(None, chunk(body, self.payload))
        if parsed.uid in self._remove_on_fetch:
            self._remove_on_fetch.discard(parsed.uid)
            if self.store.pop(parsed.uid, None) is not None:
                self.removed_during_fetch.append(parsed.uid)
        note = self.store.get(parsed.uid)
        if note is None:
            return WriteOutcome(ERR_INVALID_PARAMETER, [])
        if note.app_id not in self.allowlist:
            extra = sorted({a for a, _ in parsed.attributes if a != ATTR_APP_IDENTIFIER})
            if extra:
                self._violate("text_requested_for_non_allowlisted_app",
                              "uid=%d app=%s attributes=%s" % (parsed.uid, note.app_id, extra), parsed.uid, note.app_id)
        items = []
        for attr, max_len in parsed.attributes:
            limit = max_len if attr in LENGTH_ATTRS else None
            items.append((attr, truncate_utf8(note.value(attr), limit, self.truncate_mid_char)))
        body = struct.pack("<BI", CMD_GET_NOTIFICATION_ATTRIBUTES, parsed.uid) + encode_tuples(items)
        return WriteOutcome(None, chunk(body, self.payload))

    def report(self) -> dict:
        return {"commands": len(self.commands), "violations": [dataclasses.asdict(v) for v in self.violations],
                "warnings": list(self.warnings), "removed_during_fetch": list(self.removed_during_fetch)}
