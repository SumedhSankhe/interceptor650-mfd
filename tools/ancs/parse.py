"""Parser for the firmware's ANCS diagnostic log grammar (and operator MARK lines).

Grammar, one line each, space separated key=value, optionally prefixed by the host
timestamp that capture.py adds (YYYY-MM-DDTHH:MM:SS.mmmZ). Everything that does not start
with "ANCS " or "MARK " is ignored (counted, never interpreted).

  ANCS state t_us=<n> what=<discovered|subscribed|unavailable|denied|service-changed|disabled|enabled|error> detail=<token>
  ANCS ns    t_us=<n> ev=<added|modified|removed> flags=0x<hh> cat=<0-11> count=<n> uid=<u32>
  ANCS app   t_us=<n> uid=<u32> app=<bundle-id> allowed=<0|1>
  ANCS attr  t_us=<n> uid=<u32> id=<title|subtitle|message|msgsize|date> len=<n> hex=<lowercase hex UTF-8>
  ANCS drop  t_us=<n> what=<queue|timeout|overflow|malformed> uid=<u32 or -> count=<n>
  ANCS mem   t_us=<n> phase=<token> free_int=<B> largest_int=<B> min_int=<B> free_psram=<B>
  MARK       t_us=<n or -> label=<token>

Unknown ANCS kinds (for example "ANCS status", "ANCS config", "ANCS rx") are not errors:
they are ignored and counted in ParsedLog.unknown_kinds. Malformed lines of a known kind
are rejected and counted by reason; the line text itself is never kept (it may contain
private data), only its line number and the reason.
"""
import re
from collections import Counter
from dataclasses import dataclass, field
from datetime import datetime, timezone

STATE_WHAT = ("discovered", "subscribed", "unavailable", "denied", "service-changed", "disabled", "enabled", "error")
NS_EV = ("added", "modified", "removed")
ATTR_ID = ("title", "subtitle", "message", "msgsize", "date")
DROP_WHAT = ("queue", "timeout", "overflow", "malformed")
CATEGORIES = ("Other", "IncomingCall", "MissedCall", "Voicemail", "Social", "Schedule", "Email", "News",
              "HealthAndFitness", "BusinessAndFinance", "Location", "Entertainment")
FLAG_BITS = ((0, "Silent"), (1, "Important"), (2, "PreExisting"), (3, "PositiveAction"), (4, "NegativeAction"))
KNOWN_KINDS = ("state", "ns", "app", "attr", "drop", "mem")

_STAMP = re.compile(r"^(\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d(?:\.\d+)?Z) ")
_U32 = 0xFFFFFFFF


class Malformed(Exception):
    """A line that looks like ANCS/MARK output but violates the grammar."""


class UnknownKind(Exception):
    """An ANCS line of a kind this grammar does not define (ignored, counted)."""


@dataclass(kw_only=True)
class Base:
    line_no: int = 0
    t_us: int | None = None
    host_ms: float | None = None


@dataclass(kw_only=True)
class State(Base):
    what: str
    detail: str


@dataclass(kw_only=True)
class Ns(Base):
    ev: str
    flags: int
    cat: int
    count: int
    uid: int

    def flag_names(self):
        return [name for bit, name in FLAG_BITS if self.flags >> bit & 1]

    @property
    def pre_existing(self):
        return bool(self.flags >> 2 & 1)


@dataclass(kw_only=True)
class App(Base):
    uid: int
    app: str
    allowed: bool


@dataclass(kw_only=True)
class Attr(Base):
    uid: int
    id: str
    len: int
    text: str
    raw_len: int  # bytes actually present in the hex field
    truncated: bool = False
    utf8_errors: bool = False


@dataclass(kw_only=True)
class Drop(Base):
    what: str
    uid: int | None
    count: int


@dataclass(kw_only=True)
class Mem(Base):
    phase: str
    free_int: int
    largest_int: int
    min_int: int
    free_psram: int


@dataclass(kw_only=True)
class Mark(Base):
    label: str


@dataclass
class ParsedLog:
    events: list = field(default_factory=list)
    malformed: list = field(default_factory=list)  # (line_no, reason)
    unknown_kinds: Counter = field(default_factory=Counter)
    ignored: int = 0
    total: int = 0

    @property
    def malformed_counts(self):
        return dict(Counter(reason for _, reason in self.malformed))


def _fields(words, keys):
    out = {}
    for word in words:
        if "=" not in word:
            raise Malformed("bad-token")
        key, value = word.split("=", 1)
        if key in out:
            raise Malformed("duplicate-key")
        if key not in keys:
            raise Malformed("unexpected-key")
        out[key] = value
    for key in keys:
        if key not in out:
            raise Malformed("missing-key")
    return out


def _uint(text, limit=None, reason="bad-number"):
    if not re.fullmatch(r"[0-9]+", text):
        raise Malformed(reason)
    value = int(text)
    if limit is not None and value > limit:
        raise Malformed(reason)
    return value


def _choice(text, options):
    if text not in options:
        raise Malformed("bad-enum")
    return text


def _token(text):
    if not re.fullmatch(r"[^\s=]+", text):
        raise Malformed("bad-token")
    return text


def _stamp_ms(stamp):
    try:
        return datetime.fromisoformat(stamp.replace("Z", "+00:00")).astimezone(timezone.utc).timestamp() * 1000
    except ValueError:
        return None


def parse_line(line, line_no=0):
    """Return a typed event, None for non-ANCS lines; raise Malformed or UnknownKind."""
    line = line.rstrip("\r\n")
    host_ms = None
    match = _STAMP.match(line)
    if match:
        host_ms = _stamp_ms(match.group(1))
        line = line[match.end():]
    words = line.split()
    if not words or words[0] not in ("ANCS", "MARK"):
        return None
    common = dict(line_no=line_no, host_ms=host_ms)
    if words[0] == "MARK":
        f = _fields(words[1:], ("t_us", "label"))
        t_us = None if f["t_us"] == "-" else _uint(f["t_us"])
        return Mark(t_us=t_us, label=_token(f["label"]), **common)
    if len(words) < 2:
        raise Malformed("missing-kind")
    kind, rest = words[1], words[2:]
    if kind not in KNOWN_KINDS:
        raise UnknownKind(kind if re.fullmatch(r"[A-Za-z0-9_-]{1,16}", kind) else "?")
    if kind == "state":
        f = _fields(rest, ("t_us", "what", "detail"))
        return State(t_us=_uint(f["t_us"]), what=_choice(f["what"], STATE_WHAT), detail=_token(f["detail"]), **common)
    if kind == "ns":
        f = _fields(rest, ("t_us", "ev", "flags", "cat", "count", "uid"))
        if not re.fullmatch(r"0x[0-9a-fA-F]{2}", f["flags"]):
            raise Malformed("bad-flags")
        cat = _uint(f["cat"])
        if cat > 11:
            raise Malformed("bad-category")
        return Ns(t_us=_uint(f["t_us"]), ev=_choice(f["ev"], NS_EV), flags=int(f["flags"], 16), cat=cat,
                  count=_uint(f["count"]), uid=_uint(f["uid"], _U32, "bad-uid"), **common)
    if kind == "app":
        f = _fields(rest, ("t_us", "uid", "app", "allowed"))
        return App(t_us=_uint(f["t_us"]), uid=_uint(f["uid"], _U32, "bad-uid"), app=_token(f["app"]),
                   allowed=_choice(f["allowed"], ("0", "1")) == "1", **common)
    if kind == "attr":
        f = _fields(rest, ("t_us", "uid", "id", "len", "hex"))
        hexs = f["hex"]
        if not re.fullmatch(r"(?:[0-9a-f]{2})*", hexs):
            raise Malformed("bad-hex")
        data = bytes.fromhex(hexs)
        length = _uint(f["len"])
        if len(data) > length:
            raise Malformed("len-mismatch")
        try:
            text, errors = data.decode("utf-8"), False
        except UnicodeDecodeError:
            text, errors = data.decode("utf-8", "replace"), True
        return Attr(t_us=_uint(f["t_us"]), uid=_uint(f["uid"], _U32, "bad-uid"), id=_choice(f["id"], ATTR_ID),
                    len=length, text=text, raw_len=len(data), truncated=len(data) < length, utf8_errors=errors, **common)
    if kind == "drop":
        f = _fields(rest, ("t_us", "what", "uid", "count"))
        uid = None if f["uid"] == "-" else _uint(f["uid"], _U32, "bad-uid")
        return Drop(t_us=_uint(f["t_us"]), what=_choice(f["what"], DROP_WHAT), uid=uid, count=_uint(f["count"]), **common)
    f = _fields(rest, ("t_us", "phase", "free_int", "largest_int", "min_int", "free_psram"))
    return Mem(t_us=_uint(f["t_us"]), phase=_token(f["phase"]), free_int=_uint(f["free_int"]),
               largest_int=_uint(f["largest_int"]), min_int=_uint(f["min_int"]), free_psram=_uint(f["free_psram"]), **common)


def parse_lines(lines):
    log = ParsedLog()
    for number, line in enumerate(lines, 1):
        log.total += 1
        try:
            event = parse_line(line, number)
        except Malformed as error:
            log.malformed.append((number, str(error)))
            continue
        except UnknownKind as error:
            log.unknown_kinds[str(error)] += 1
            continue
        if event is None:
            log.ignored += 1
        else:
            log.events.append(event)
    return log


def parse_file(path):
    with open(path, encoding="utf-8", errors="replace") as handle:
        return parse_lines(handle)
