"""Synthetic scenario scripts for the ANCS stand-in, plus a radio-free reference client.

All content is fictional: street names do not exist and nothing here was captured from an iPhone
or from Google Maps. "com.google.Maps" is the application identifier the board allowlists
(SOURCE-backed in the research record, not captured on a device).

A scenario is data: a list of steps. `actions_for(step, standin)` turns one step into radio-level
actions that a driver executes: the in-memory `Loopback` here, or the WinRT driver in standin.py.

    ("source", bytes)        notify on Notification Source
    ("service_changed",)     make the phone republish/alter its GATT database
    ("disconnect",)          drop the link
    ("pause", seconds)       wait (the loopback ignores it)
"""
import collections
import dataclasses
from typing import Dict, List, Optional

import standin_protocol as P

MAPS = "com.google.Maps"
FIRST_UID = 1000


@dataclasses.dataclass
class Scenario:
    name: str
    description: str
    steps: list
    expect_violations: bool = False  # True only for scenarios built to trip a naive client.


def actions_for(step, standin: P.AncsStandIn) -> list:
    op = step[0]
    if op == "add":
        return [("source", standin.add(step[1]))]
    if op == "modify":
        return [("source", standin.modify(step[1], **step[2]))]
    if op == "remove":
        return [("source", standin.remove(step[1]))]
    if op == "arm_remove":
        standin.arm_remove_during_fetch(step[1])
        return []
    if op in ("service_changed", "disconnect"):
        return [(op,)]
    if op == "pause":
        return [("pause", step[1])]
    raise ValueError("unknown step " + op)


def _maps(uid, title, subtitle, message, flags=0):
    return P.Notification(uid, MAPS, title, subtitle, message, P.CATEGORY_LOCATION, flags)


def navigation_session() -> Scenario:
    uid = FIRST_UID
    steps = [("add", _maps(uid, "Turn left onto Fernwick Lane", "in 400 m", "Then keep right at Oldmill Way")),
             ("pause", 2.0),
             ("modify", uid, dict(title="Turn left onto Fernwick Lane", subtitle="in 150 m")),
             ("pause", 2.0),
             ("modify", uid, dict(title="Turn left onto Fernwick Lane", subtitle="now")),
             ("pause", 2.0),
             ("modify", uid, dict(title="Keep right at Oldmill Way", subtitle="in 900 m",
                                  message="Continue to Harrow Quay Road")),
             ("pause", 2.0),
             ("remove", uid)]
    return Scenario("navigation_session", "Maps-like notification updated four times, then removed.", steps)


def unrelated_apps() -> Scenario:
    apps = ["com.example.chat", "com.example.mail", "com.example.shop", "com.example.fitness"]
    steps = []
    for i, app in enumerate(apps):
        steps.append(("add", P.Notification(FIRST_UID + i, app, "Synthetic title %d" % i, "sub", "Synthetic body %d" % i,
                                            P.CATEGORY_OTHER)))
    steps.append(("modify", FIRST_UID, dict(message="Edited synthetic body")))
    steps += [("remove", FIRST_UID + i) for i in range(len(apps))]
    return Scenario("unrelated_apps", "Four non-allowlisted apps; only AppIdentifier may be requested.", steps)


def preexisting_burst(count: int = 100) -> Scenario:
    steps = []
    for i in range(count):
        if i == count // 2:
            note = _maps(FIRST_UID + i, "Old route step on Pennywhistle Close", "stale", "pre-existing", P.FLAG_PRE_EXISTING)
        else:
            note = P.Notification(FIRST_UID + i, "com.example.app%d" % (i % 7), "title %d" % i, "", "body %d" % i,
                                  P.CATEGORY_OTHER, P.FLAG_PRE_EXISTING)
        steps.append(("add", note))
    return Scenario("preexisting_burst", "%d PreExisting notifications sent back to back at connect." % count, steps)


def redacted_previews() -> Scenario:
    steps = [("add", _maps(FIRST_UID, "", "", "")),
             ("add", P.Notification(FIRST_UID + 1, "com.example.chat", "", "", "", P.CATEGORY_OTHER)),
             ("modify", FIRST_UID, dict(title="Turn right onto Harrow Quay Road")),
             ("remove", FIRST_UID), ("remove", FIRST_UID + 1)]
    return Scenario("redacted_previews", "Zero-length text (hidden previews), later filled in by a Modified event.", steps)


def removed_mid_fetch() -> Scenario:
    uid = FIRST_UID
    steps = [("arm_remove", uid), ("add", _maps(uid, "Turn left onto Fernwick Lane", "in 50 m", "")),
             ("remove", uid)]
    return Scenario("removed_mid_fetch", "The notification vanishes between its event and the board's request (0xA2).", steps)


def service_changed() -> Scenario:
    steps = [("add", _maps(FIRST_UID, "Turn left onto Oldmill Way", "in 200 m", "")),
             ("pause", 2.0), ("service_changed",), ("pause", 5.0),
             ("add", _maps(FIRST_UID + 1, "Keep left onto Fernwick Lane", "in 600 m", ""))]
    return Scenario("service_changed", "Service Changed mid-session; later events show whether the board recovered.", steps)


def disconnect_after_session() -> Scenario:
    s = navigation_session()
    return Scenario("disconnect", "A navigation notification, then the link drops (guidance must clear).",
                    s.steps[:2] + [("pause", 1.0), ("disconnect",)])


def exact_multiple_message(payload: int, title: str, subtitle: str, with_app_id: bool) -> str:
    """Pad a message so a Title+Subtitle+Message response (optionally with AppIdentifier first) is an
    exact multiple of `payload`: the last Data Source notification is then full-sized, which defeats
    'short chunk means done' heuristics."""
    fixed = 5 + 3 * 3 + len(title.encode()) + len(subtitle.encode()) + (3 + len(MAPS) if with_app_id else 0)
    msg = "Continue"
    while (fixed + len(msg.encode())) % payload:
        msg += "."
    return msg


def exact_multiple(payload: int = P.DEFAULT_PAYLOAD) -> Scenario:
    t, s = "Turn left onto Fernwick Lane", "in 400 m"
    steps = [("add", _maps(FIRST_UID, t, s, exact_multiple_message(payload, t, s, False))),
             ("add", _maps(FIRST_UID + 1, t, s, exact_multiple_message(payload, t, s, True)))]
    return Scenario("exact_multiple", "Responses whose length is an exact multiple of the payload size.", steps)


def all_scenarios() -> Dict[str, Scenario]:
    items = [navigation_session(), unrelated_apps(), preexisting_burst(), redacted_previews(),
             removed_mid_fetch(), service_changed(), disconnect_after_session(), exact_multiple()]
    return {s.name: s for s in items}


# ---- Reference client (what a conforming board should do) --------------------------------------

class ReferenceClient:
    """Two-stage fetch with an app allowlist. With naive=True it asks for text for every app on the
    first request, which the stand-in must report as a privacy violation."""

    def __init__(self, allowlist=(MAPS,), naive=False, max_len=96, send_perform_action=False):
        self.allowlist, self.naive, self.max_len = frozenset(allowlist), naive, max_len
        self.send_perform_action = send_perform_action
        self.send = lambda data: None  # Set by the driver.
        self.apps: Dict[int, str] = {}
        self.texts: Dict[int, Dict[int, str]] = {}
        self.status: Dict[int, str] = {}  # ok | unavailable | removed | error
        self.preexisting = set()
        self.att_errors: List[int] = []
        self.queue = collections.deque()
        self.inflight: Optional[tuple] = None  # (uid, attributes, buffer)

    def on_source(self, data: bytes) -> None:
        event, flags, _category, _count, uid = P.decode_notification_source(data)
        if event == P.EVENT_REMOVED:
            for table in (self.apps, self.texts):
                table.pop(uid, None)
            self.queue = collections.deque(q for q in self.queue if q != uid)
            self.status[uid] = "removed"
            return
        if flags & P.FLAG_PRE_EXISTING:
            self.preexisting.add(uid)
        if self.send_perform_action:
            self.send(bytes([P.CMD_PERFORM_ACTION]) + uid.to_bytes(4, "little") + b"\x00")
        self.queue.append(uid)
        self._pump()

    def _attributes(self, uid):
        text = [(P.ATTR_TITLE, self.max_len), (P.ATTR_SUBTITLE, self.max_len), (P.ATTR_MESSAGE, self.max_len)]
        if self.naive:
            return [(P.ATTR_APP_IDENTIFIER, None)] + text
        return text if self.apps.get(uid) in self.allowlist else [(P.ATTR_APP_IDENTIFIER, None)]

    def _pump(self) -> None:
        if self.inflight or not self.queue:
            return
        uid = self.queue.popleft()
        attrs = self._attributes(uid)
        self.inflight = (uid, attrs, b"")
        self.send(P.encode_get_notification_attributes(uid, attrs))

    def on_att_error(self, code: int) -> None:
        self.att_errors.append(code)
        if self.inflight:
            self.status[self.inflight[0]] = "error"
            self.inflight = None
        self._pump()

    def on_data(self, data: bytes) -> None:
        if not self.inflight:
            return
        uid, attrs, buf = self.inflight
        buf += data
        self.inflight = (uid, attrs, buf)
        done = P.parse_notification_attributes_response(buf, [a for a, _ in attrs])
        if done is None:
            return
        self.inflight = None
        _, values = done
        if P.ATTR_APP_IDENTIFIER in values:
            self.apps[uid] = values[P.ATTR_APP_IDENTIFIER].decode("utf-8")
            if not self.naive and self.apps[uid] in self.allowlist:
                self.queue.appendleft(uid)  # Stage two: text, allowlisted apps only.
        if P.ATTR_TITLE in values:
            text = {a: values[a].decode("utf-8", "replace") for a in (1, 2, 3)}
            self.texts[uid] = text
            self.status[uid] = "ok" if any(text.values()) else "unavailable"
        self._pump()

    def on_disconnect(self) -> None:
        self.apps.clear()
        self.texts.clear()
        self.queue.clear()
        self.inflight = None
        self.status = {u: "stale" for u in self.status}


class Loopback:
    """Executes scenario actions against a client without a radio."""

    def __init__(self, standin: P.AncsStandIn, client: ReferenceClient):
        self.standin, self.client = standin, client
        self.events: List[str] = []
        self._pending = collections.deque()
        self._draining = False
        client.send = self._write

    def _write(self, data: bytes) -> None:
        self._pending.append(("write", data))
        self._drain()

    def _drain(self) -> None:
        if self._draining:
            return
        self._draining = True
        try:
            while self._pending:
                kind, item = self._pending.popleft()
                if kind == "source":
                    self.client.on_source(item)
                elif kind == "data":
                    self.client.on_data(item)
                elif kind == "write":
                    outcome = self.standin.handle_control_point_write(item)
                    if outcome.att_error is not None:
                        self._pending.append(("error", outcome.att_error))
                    self._pending.extend(("data", c) for c in outcome.data_source)
                elif kind == "error":
                    self.client.on_att_error(item)
        finally:
            self._draining = False

    def run(self, scenario: Scenario) -> None:
        for step in scenario.steps:
            for action in actions_for(step, self.standin):
                if action[0] == "source":
                    self._pending.append(("source", action[1]))
                    self._drain()
                elif action[0] == "disconnect":
                    self.events.append("disconnect")
                    self.client.on_disconnect()
                elif action[0] == "service_changed":
                    self.events.append("service_changed")
