"""Hypothesis-driven classifier for Google Maps-style navigation notification text.

UNVALIDATED HYPOTHESIS. No real Google Maps ANCS payload has been published or captured by
this project; every phrase, field split and unit convention below is a guess modelled on
how turn-by-turn instructions are commonly worded in English. A real Stage C capture must
confirm or replace each table entry. The mapping is deliberately table based so a capture
can adjust rows without changing logic.

Rules of engagement:
  * Text that matches no table row returns maneuver=0, kind="other". Unknown never becomes
    "straight" (docs/protocol/navigation-ble.md: unknown must display unavailable).
  * "Head north" gives only a compass heading, so it is kind="guidance", maneuver=0 with
    compass_only=True; it is not mapped to a relative maneuver.
  * Maneuver values follow protocol v1: 0 unknown, 1 straight, 2 left, 3 right, 4 U-turn,
    5 roundabout, 6 slight left, 7 slight right, 8 keep left, 9 keep right.
  * Arrival and reroute are checked before maneuvers so "Your destination is on the left"
    is an arrival, not a left turn.
  * Distance to the maneuver is taken only from the segment that carries the maneuver, or
    from a segment that is nothing but a distance. ETA/remaining text is tracked separately.
"""
import re
from dataclasses import dataclass, field

STRAIGHT, LEFT, RIGHT, UTURN, ROUNDABOUT, SLIGHT_LEFT, SLIGHT_RIGHT, KEEP_LEFT, KEEP_RIGHT = 1, 2, 3, 4, 5, 6, 7, 8, 9

MANEUVER_PHRASE = {0: "unknown", 1: "continue straight", 2: "turn left", 3: "turn right", 4: "u-turn", 5: "roundabout",
                   6: "slight left", 7: "slight right", 8: "keep left", 9: "keep right"}

# Ordered, first match wins. (name, maneuver, regex over lower-cased segment text)
MANEUVER_TABLE = [
    ("u-turn", UTURN, r"\bu[\s-]?turn\b"),
    ("roundabout", ROUNDABOUT, r"\b(roundabout|traffic circle|rotary)\b"),
    ("slight-left", SLIGHT_LEFT, r"\b(slight(?:ly)? left|bear left)\b"),
    ("slight-right", SLIGHT_RIGHT, r"\b(slight(?:ly)? right|bear right)\b"),
    ("keep-left", KEEP_LEFT, r"\b(keep|stay) left\b"),
    ("keep-right", KEEP_RIGHT, r"\b(keep|stay) right\b"),
    ("turn-left", LEFT, r"\bturn (?:sharp )?left\b|\bsharp left\b|\bleft turn\b"),
    ("turn-right", RIGHT, r"\bturn (?:sharp )?right\b|\bsharp right\b|\bright turn\b"),
    ("straight", STRAIGHT, r"\b(?:continue|go|head) straight\b|\bstraight ahead\b|\bcontinue\b"),
]
ARRIVAL = r"\b(you have arrived|you've arrived|you arrived|arrived at|your destination is|destination reached)\b"
REROUTE = r"\b(rerouting|re-routing|recalculating|finding a (?:faster|better|new) route|new route|off route|route changed)\b"
HEAD = r"\bhead (north|south|east|west|northeast|northwest|southeast|southwest)\b"
ETA = r"\b\d+\s*(?:min|mins|minutes?|h|hr|hrs|hours?)\b|\b\d{1,2}:\d{2}\b|\beta\b|\bremaining\b|\barrive(?:s)? (?:at|by)\b"

ORDINALS = {"first": 1, "second": 2, "third": 3, "fourth": 4, "fifth": 5, "sixth": 6, "seventh": 7, "eighth": 8,
            "ninth": 9, "tenth": 10}
UNIT_M = {"m": 1.0, "meter": 1.0, "meters": 1.0, "metre": 1.0, "metres": 1.0, "km": 1000.0, "kilometer": 1000.0,
          "kilometers": 1000.0, "kilometre": 1000.0, "kilometres": 1000.0, "ft": 0.3048, "feet": 0.3048, "foot": 0.3048,
          "mi": 1609.344, "mile": 1609.344, "miles": 1609.344, "yd": 0.9144, "yds": 0.9144, "yard": 0.9144, "yards": 0.9144}
UNIT_LABEL = {"m": "m", "meter": "m", "meters": "m", "metre": "m", "metres": "m", "km": "km", "kilometer": "km",
              "kilometers": "km", "kilometre": "km", "kilometres": "km", "ft": "ft", "feet": "ft", "foot": "ft",
              "mi": "mi", "mile": "mi", "miles": "mi", "yd": "yd", "yds": "yd", "yard": "yd", "yards": "yd"}
_UNITS = "|".join(sorted(UNIT_M, key=len, reverse=True))
DISTANCE = re.compile(rf"(?<![\w.,])(\d+(?:[.,]\d+)*)\s*({_UNITS})(?![a-z])")
EXIT_RE = re.compile(r"\b(\d+)(?:st|nd|rd|th)\s+exit\b|\b(?:take the |exit )(" + "|".join(ORDINALS) + r")(?: exit)?\b")
ROAD_RE = re.compile(r"\b(?:onto|on|toward|towards|via)\s+(.+?)\s*(?:[·•|;,]|\sthen\b|\stoward\b|$)")


@dataclass
class Guidance:
    maneuver: int = 0
    distance_m: int | None = None
    exit: int | None = None
    road: str | None = None
    kind: str = "other"  # guidance | reroute | arrival | other
    rule: str = "no-match"
    compass_only: bool = False
    has_eta: bool = False
    remaining_m: int | None = None
    distance_unit: str | None = None
    fields: dict = field(default_factory=dict)  # which attribute carried: kind, maneuver, distance, road, exit

    @property
    def maneuver_phrase(self):
        return MANEUVER_PHRASE[self.maneuver]


def _norm(text):
    text = (text or "").replace("’", "'").replace("–", "-").replace(" ", " ")
    return re.sub(r"\s+", " ", text).strip()


def to_metres(value_text, unit):
    """Convert a numeric string and unit word to whole metres, or None if unparseable.

    "1,200" (comma then exactly three digits) is a thousands separator; "1,5" is a decimal comma.
    """
    text = value_text
    if "," in text and "." not in text:
        parts = text.split(",")
        text = "".join(parts) if all(len(p) == 3 for p in parts[1:]) else text.replace(",", ".")
    elif "," in text:
        text = text.replace(",", "")
    try:
        return int(round(float(text) * UNIT_M[unit]))
    except (ValueError, KeyError):
        return None


def _distance(segment):
    match = DISTANCE.search(segment.lower())
    if not match:
        return None
    unit = match.group(2)
    metres = to_metres(match.group(1), unit)
    return None if metres is None else (metres, UNIT_LABEL[unit])


def _pure_distance(segment):
    return re.fullmatch(r"\W*(?:in\s+|then\s+)?(\d+(?:[.,]\d+)*)\s*(" + _UNITS + r")\W*", segment.lower()) is not None


def _road(original, lowered):
    match = ROAD_RE.search(lowered)
    if not match:
        return None
    road = original[match.start(1):match.end(1)].strip(" .")
    return road or None


def classify(title="", subtitle="", message=""):
    """Classify one notification's text. Segments are searched in title, subtitle, message order."""
    names = ("title", "subtitle", "message")
    segments = [(n, _norm(t)) for n, t in zip(names, (title, subtitle, message)) if _norm(t)]
    result = Guidance()
    if not segments:
        result.rule = "empty"
        return result
    for name, seg in segments:
        if re.search(ETA, seg.lower()):
            result.has_eta = True
            found = _distance(seg)
            if found and result.remaining_m is None:
                result.remaining_m = found[0]
    for kind, pattern, rule in (("arrival", ARRIVAL, "arrival-phrase"), ("reroute", REROUTE, "reroute-phrase")):
        for name, seg in segments:
            if re.search(pattern, seg.lower()):
                result.kind, result.rule = kind, rule
                result.fields["kind"] = name
                return result
    for name, seg in segments:
        low = seg.lower()
        for rule, maneuver, pattern in MANEUVER_TABLE:
            if not re.search(pattern, low):
                continue
            result.maneuver, result.kind, result.rule = maneuver, "guidance", rule
            result.fields["maneuver"] = name
            found = _distance(seg)
            if found:
                result.fields["distance"] = name
            else:
                for other_name, other in segments:
                    if other_name != name and _pure_distance(other):
                        found = _distance(other)
                        result.fields["distance"] = other_name
                        break
            if found:
                result.distance_m, result.distance_unit = found
            road = _road(seg, low)
            if road:
                result.road, result.fields["road"] = road, name
            if maneuver == ROUNDABOUT:
                for ename, eseg in segments:
                    m = EXIT_RE.search(eseg.lower())
                    if m:
                        result.exit = int(m.group(1)) if m.group(1) else ORDINALS[m.group(2)]
                        result.fields["exit"] = ename
                        break
            return result
    for name, seg in segments:
        if re.search(HEAD, seg.lower()):
            result.kind, result.rule, result.compass_only = "guidance", "head-compass-only", True
            result.fields["maneuver"] = name
            found = _distance(seg)
            if found:
                result.distance_m, result.distance_unit = found
            road = _road(seg, seg.lower())
            if road:
                result.road, result.fields["road"] = road, name
            return result
    return result
