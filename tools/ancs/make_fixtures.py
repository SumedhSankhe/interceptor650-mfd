"""Deterministic generator for the SYNTHETIC ANCS fixtures in tools/ancs/fixtures/.

Nothing here was captured from a phone. Every notification text is invented by hand from the
HYPOTHESIS in guidance.py, using fictional street names. The fixtures exist to test the
parser, classifier, analyzer and sanitizer; they are not evidence about Google Maps.

Run `python make_fixtures.py` to rewrite the files; the tests regenerate and compare them.
"""
import sys
from pathlib import Path

FIXTURES = Path(__file__).resolve().parent / "fixtures"
MAPS = "com.google.Maps"
CHAT = "com.example.chat"
MAIL = "com.example.mail"
HEADER = ["# SYNTHETIC FIXTURE - not captured from any phone or board.",
          "# Text is invented from the unvalidated hypothesis in guidance.py; street names are fictional.",
          "# Scenario: {scenario}"]


class Log:
    def __init__(self, scenario):
        self.lines = [h.format(scenario=scenario) for h in HEADER]
        self.t = 1_000_000

    def tick(self, ms):
        self.t += ms * 1000
        return self.t

    def raw(self, line):
        self.lines.append(line)

    def state(self, what, detail="ok", ms=100):
        self.raw(f"ANCS state t_us={self.tick(ms)} what={what} detail={detail}")

    def ns(self, ev, uid, cat=0, flags=0x00, count=1, ms=0):
        self.raw(f"ANCS ns t_us={self.tick(ms)} ev={ev} flags=0x{flags:02x} cat={cat} count={count} uid={uid}")

    def app(self, uid, app, allowed):
        self.raw(f"ANCS app t_us={self.tick(2)} uid={uid} app={app} allowed={int(allowed)}")

    def attr(self, uid, id_, text):
        data = text.encode("utf-8")
        self.raw(f"ANCS attr t_us={self.tick(3)} uid={uid} id={id_} len={len(data)} hex={data.hex()}")

    def text(self, uid, title="", subtitle="", message=""):
        for id_, value in (("title", title), ("subtitle", subtitle), ("message", message)):
            self.attr(uid, id_, value)

    def mark(self, label, with_t=True):
        self.raw(f"MARK t_us={self.t + 1000 if with_t else '-'} label={label}")

    def drop(self, what, uid, count):
        self.raw(f"ANCS drop t_us={self.tick(1)} what={what} uid={uid if uid is not None else '-'} count={count}")

    def mem(self, phase, free, largest, low, psram=7_000_000):
        self.raw(f"ANCS mem t_us={self.tick(5)} phase={phase} free_int={free} largest_int={largest} min_int={low} free_psram={psram}")

    def noise(self):
        self.raw("I (12345) wifi: unrelated firmware log line")

    def render(self):
        return "\n".join(self.lines) + "\n"


def positive():
    log = Log("positive navigation session: start, two maneuvers, roundabout, reroute, arrival, removed")
    log.noise()
    log.state("discovered")
    log.state("subscribed")
    log.mem("subscribed", 150000, 90000, 140000)
    log.raw("ANCS status t_us=1 connected=1")  # unknown kind, must be ignored and counted
    log.ns("added", 2001, cat=4, flags=0x00, ms=200)
    log.app(2001, CHAT, False)
    maps = 2002
    log.ns("added", maps, cat=10, flags=0x00, ms=500)
    log.app(maps, MAPS, True)
    log.text(maps, "Head north on Quill Road", "12 min · 1.1 km")
    log.mark("start")
    steps = [  # (title, subtitle, message)
        ("In 300 m", "12 min · 1.1 km", "Turn left onto Alder Street"),
        ("In 150 m", "11 min · 1.0 km", "Turn left onto Alder Street"),
        ("In 50 m", "11 min · 0.9 km", "Turn left onto Alder Street"),
        ("In 500 ft", "10 min · 0.8 km", "Slight right onto Fennel Lane"),
        ("In 200 ft", "9 min · 0.7 km", "Slight right onto Fennel Lane"),
        ("In 200 m", "8 min · 0.6 km", "At the roundabout, take the 2nd exit onto Birch Road"),
        ("In 40 m", "8 min · 0.5 km", "At the roundabout, take the 2nd exit onto Birch Road"),
    ]
    for i, step in enumerate(steps):
        log.ns("modified", maps, cat=10, ms=1000)
        log.text(maps, *step)
        if i in (2, 4):
            log.mark("maneuver-passed")
    log.mark("reroute")
    log.ns("modified", maps, cat=10, ms=1500)
    log.text(maps, "Rerouting...", "", "")
    log.ns("modified", maps, cat=10, ms=2000)
    log.text(maps, "In 500 m", "7 min · 0.5 km", "Turn right onto Cedar Avenue")
    log.ns("modified", maps, cat=10, ms=1000)
    log.text(maps, "In 100 m", "6 min · 0.1 km", "Make a U-turn on Cedar Avenue")
    log.mem("navigating", 120000, 70000, 100000)
    log.mark("arrived")
    log.ns("modified", maps, cat=10, ms=1500)
    log.text(maps, "You have arrived", "", "Your destination is on the left")
    log.ns("removed", maps, cat=10, ms=3000)
    log.raw("ANCS ns t_us=%d ev=removed flags=0x00 cat=4 count=0 uid=2001" % log.tick(100))
    return log.render()


def live_activity_only():
    log = Log("negative: navigation shown only as a Live Activity; no Google Maps notification reaches ANCS")
    log.state("discovered")
    log.state("subscribed")
    log.ns("added", 3001, cat=4, ms=800)
    log.app(3001, CHAT, False)
    log.ns("added", 3002, cat=6, flags=0x02, ms=900)
    log.app(3002, MAIL, False)
    log.ns("modified", 3001, cat=4, ms=4000)
    log.mark("start")
    log.mark("maneuver-passed")
    log.ns("removed", 3002, cat=6, ms=6000)
    return log.render()


def ambiguous():
    log = Log("ambiguous: only generic 'Navigation in progress' text from the allowlisted app")
    log.state("discovered")
    log.state("subscribed")
    maps = 4001
    log.ns("added", maps, cat=10, ms=500)
    log.app(maps, MAPS, True)
    log.text(maps, "Google Maps", "", "Navigation in progress")
    for _ in range(3):
        log.ns("modified", maps, cat=10, ms=5000)
        log.text(maps, "Google Maps", "", "Navigation in progress")
    log.ns("removed", maps, cat=10, ms=5000)
    return log.render()


def redacted():
    log = Log("redacted previews: every text attribute has len=0")
    log.state("discovered")
    log.state("subscribed")
    maps = 5001
    log.ns("added", maps, cat=10, ms=500)
    log.app(maps, MAPS, True)
    log.text(maps)
    for _ in range(2):
        log.ns("modified", maps, cat=10, ms=2000)
        log.text(maps)
    log.ns("removed", maps, cat=10, ms=2000)
    return log.render()


def burst():
    log = Log("burst/drop: 120 PreExisting notifications at connect, drops, low memory, then guidance")
    log.state("discovered")
    log.state("subscribed")
    log.mem("connect", 90000, 60000, 85000)
    for i in range(120):
        uid = 6000 + i
        log.ns("added", uid, cat=4, flags=0x04, count=i + 1, ms=1)
        log.app(uid, CHAT if i % 2 else MAIL, False)
    log.drop("queue", None, 20)
    log.drop("overflow", 6100, 3)
    log.drop("timeout", 6101, 1)
    log.mem("burst", 40000, 20000, 18000)
    maps = 7001
    log.ns("added", maps, cat=10, flags=0x04, ms=300)
    log.app(maps, MAPS, True)
    log.text(maps, "In 300 m", "", "Turn left onto Alder Street")
    log.ns("modified", maps, cat=10, ms=1000)
    log.text(maps, "In 100 m", "", "Turn left onto Alder Street")
    log.mem("after-burst", 80000, 50000, 18000)
    return log.render()


def malformed():
    log = Log("malformed and unknown lines mixed with a few valid ones")
    log.state("discovered")
    for line in (
        "ANCS ns t_us=1 ev=exploded flags=0x00 cat=1 count=1 uid=5",
        "ANCS ns t_us=1 ev=added flags=0x00 cat=99 count=1 uid=5",
        "ANCS attr t_us=1 uid=5 id=title len=2 hex=zz",
        "ANCS attr t_us=1 uid=5 id=title len=1 hex=4142",
        "ANCS app t_us=1 uid=5 app=com.example.chat allowed=2",
        "ANCS drop t_us=1 what=queue uid=abc count=1",
        "ANCS mem t_us=1 phase=boot free_int=1",
        "ANCS ns t_us=1 ev=added flags=0x00 cat=1 count=1 uid=99999999999",
        "MARK t_us=x label=a",
        "ANCS state t_us=1 what=discovered detail=x extra=1",
        "ANCS status t_us=1 connected=1",
        "ANCS config max_uids=8",
        "ANCS rx t_us=1 bytes=12",
    ):
        log.raw(line)
    log.ns("added", 8001, cat=4, ms=10)
    log.noise()
    return log.render()


ALL = {"nav_positive.log": positive, "nav_live_activity_only.log": live_activity_only, "nav_ambiguous.log": ambiguous,
       "nav_redacted.log": redacted, "nav_burst_drop.log": burst, "malformed_lines.log": malformed}


def main():
    FIXTURES.mkdir(exist_ok=True)
    for name, build in ALL.items():
        (FIXTURES / name).write_text(build(), encoding="utf-8", newline="\n")
    print(f"wrote {len(ALL)} fixtures to {FIXTURES}")


if __name__ == "__main__":
    sys.exit(main())
