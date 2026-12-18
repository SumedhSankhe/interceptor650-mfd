"""Stage 2 real-sensor warm-up test for the thermal brightness derate (docs/verification/board/thermal-derate.md).

For the `live-thermal-stage2` image only (firmware built with -DMFD_THERMAL_TEST_STAGE2=ON): its table is compressed
(trip at 48.0 C, steps every 1 C, hold 80 % down to 38.0 C, 100 % below) so the real die temperature can exercise the derate
without reaching 60 C. Die sensor accuracy is about +-2 C in the configured 20 to 100 C range (ESP-IDF documentation), so
1 C steps are finer than the sensor's accuracy: the test shows the behaviour against the sensor's own reading, not the true
temperature.

The script sends only `thermal stress on N`, `thermal stress off` and `thermal status` (anything else is refused before it
reaches the port), opens the port with DTR and RTS low (never resets the board), and ends with `thermal stress off` in every
case: normal end, error, Ctrl-C. The firmware has its own stops (58.0 C averaged, time limit). Panel brightness is not read
by this tool; watch it by eye or phone camera.

Phases: (1) idle samples; (2) stress on until the level has tripped to 25 % and --hold-after-trip seconds have passed, or the
die reaches 58.0 C, or the stress time limit; (3) stress off, keep recording until the die has cooled to 38.0 C, or has settled back at its idle
temperature (within 0.5 C of the first reading for 2 minutes), or --limit minutes total. A CSV row every 5 s: elapsed_s, die_c, level, register, stress.

  python3 tools/bench/thermal_warmup.py [--port COM5] [--csv out.csv]
  python3 tools/bench/thermal_warmup.py --dry-run          built-in thermal model board, no port

One process on the port at a time.
"""
import argparse
import csv
import math
import re
import sys
import time

import thermal_sweep as ts

SAMPLE_S = 5.0
TRIP_C = 48.0
STOP_C = 58.0
COOL_C = 38.0
# Stage 2 table: (level, temperature the step is earned at or below), ascending level.
STEPS = [(33, 47.0), (41, 46.0), (49, 45.0), (56, 44.0), (64, 43.0), (72, 42.0), (80, 41.0)]
SETTLE_S = 120.0
NOISE_C = 0.3  # tolerance for "rose" / "fell" between samples (averaged sensor readings)
ALLOWED = re.compile(r"^thermal (stress on( \d{1,2})?|stress off|status)$")


class GuardedBoard:
    """Wraps a board and refuses every command except the three the test is allowed to send."""

    def __init__(self, board):
        self.board = board

    def command(self, text):
        if not ALLOWED.match(text):
            raise ValueError(f"refused command: {text!r}")
        self.board.command(text)

    def collect(self, seconds):
        return self.board.collect(seconds)

    def elapsed(self):
        return self.board.elapsed()


class RealBoard(ts.SerialBoard):
    def __init__(self, port):
        super().__init__(port)
        self.t0 = time.monotonic()

    def elapsed(self):
        return time.monotonic() - self.t0


def line_ms(line):
    m = re.match(r"\s*\w \((\d+)\)", line)
    return int(m.group(1)) if m else None


def parse_status(lines):
    st = ts.status_of(lines)
    if not st:
        return None
    try:
        temp = float(st["temp_c"]) if st.get("temp_c", "-") != "-" else None
        return {"temp": temp, "level": int(st["level"]), "reg": st.get("reg", ""), "stress": st.get("stress") == "on",
                "table": st.get("table")}
    except (KeyError, ValueError):
        return None


def events_of(lines):
    out = []
    for line in lines:
        for f in ts.thermal_lines([line]):
            out.append((line_ms(line), f))
    return out


def threshold_for(level):
    for lv, t in STEPS:
        if lv == level:
            return t
    return None


def evaluate(samples, events):
    """samples: [(t, temp, level, reg, stress)], events: [(t, fields)] of THERMAL level lines.
    Returns (checks, summary): checks is a list of (name, passed, detail)."""
    checks = []
    trips = [e for e in events if e[1].get("reason") == "trip"]
    trip = trips[0] if trips else None
    if trip is None:
        checks.append(("trip at about 48.0", False, "no trip: the die did not reach 48.0 C (inconclusive)"))
    else:
        tt = float(trip[1]["temp_c"])
        before = [s[1] for s in samples if s[0] < trip[0] and s[1] is not None]
        prev = before[-1] if before else None
        ok = tt >= TRIP_C and (prev is None or prev < TRIP_C)
        checks.append(("trip at about 48.0", ok, f"averaged {tt:.1f} C at trip, previous sample "
                       f"{'-' if prev is None else f'{prev:.1f}'} C"))
    rose = []
    for a, b in zip(samples, samples[1:]):
        if a[1] is not None and b[1] is not None and b[1] > a[1] + NOISE_C and b[2] > a[2]:
            rose.append(f"t={b[0]:.0f}s {a[2]}->{b[2]} % while {a[1]:.1f}->{b[1]:.1f} C")
    checks.append(("level never rose while temperature rose", not rose, "; ".join(rose) or "ok"))
    rec = [e for e in events if e[1].get("reason") == "recover"]
    problems = []
    last_level, last_temp = 0, None
    for t, f in rec:
        lv, tc = int(f["level"]), float(f["temp_c"])
        thr = threshold_for(lv)
        if lv <= last_level and lv != 100:
            problems.append(f"level {lv} after {last_level}")
        if thr is not None and tc > thr + 1e-9:
            problems.append(f"level {lv} at {tc:.1f} C, above its {thr:.1f} C step")
        if last_temp is not None and tc > last_temp + NOISE_C:
            problems.append(f"level {lv} at {tc:.1f} C after {last_temp:.1f} C (not falling)")
        last_level, last_temp = max(last_level, lv), tc
    if trip is None:
        checks.append(("recovery steps in order on falling temperature", False, "no trip, nothing to recover from"))
    else:
        later = [e for e in rec if e[0] >= trip[0]]
        checks.append(("recovery steps in order on falling temperature", not problems and bool(later),
                       "; ".join(problems) or (f"{len(later)} steps" if later else "no recovery step seen")))
    best = max([int(f["level"]) for _, f in rec] or [0])
    checks.append(("recovered to at least 80 %", best >= 80, f"highest recovered level {best} %"))
    return checks


def summarize(samples, events, stress_start_t, out=print):
    temps = [s[1] for s in samples if s[1] is not None]
    out("")
    out("Summary")
    out(f"  idle start temperature : {temps[0]:.1f} C" if temps else "  idle start temperature : -")
    if temps:
        out(f"  maximum / lowest die   : {max(temps):.1f} C / {min(temps):.1f} C")
    level_events = [e for e in events if e[1].get("reason") in ("trip", "recover")]
    if level_events and stress_start_t is not None:
        out(f"  time to first level change after stress on: {level_events[0][0] - stress_start_t:.0f} s")
    for t, f in events:
        if f.get("reason") == "trip":
            out(f"  trip                   : t={t:.0f} s, {f['temp_c']} C averaged, level {f['level']} %")
        elif f.get("reason") == "recover":
            out(f"  recovery step          : t={t:.0f} s, {f['temp_c']} C averaged, level {f['level']} %")


def run(board, csv_path, limit_s=40 * 60, stress_minutes=20, hold_after_trip_s=20.0, out=print):
    board = GuardedBoard(board)
    samples, events = [], []
    stress_start_t = None
    writer = None
    handle = None
    stop_reason = "end"

    try:
        handle = open(csv_path, "w", newline="", encoding="utf-8") if csv_path else None
        writer = csv.writer(handle) if handle else None
        if writer:
            writer.writerow(["elapsed_s", "die_c", "level", "register", "stress"])
        dev_offset = None  # elapsed time minus device uptime, from the first status line with a device stamp

        def record(st, t):
            if st is None:
                return
            samples.append((t, st["temp"], st["level"], st["reg"], st["stress"]))
            if writer:
                writer.writerow([f"{t:.1f}", "" if st["temp"] is None else f"{st['temp']:.1f}", st["level"], st["reg"],
                                 "on" if st["stress"] else "off"])
                handle.flush()

        def step_phase():
            nonlocal dev_offset
            board.command("thermal status")
            first = board.collect(1.5)
            t = board.elapsed()
            st = parse_status(first)
            ms = [line_ms(l) for l in first if "THERMAL status" in l]
            if dev_offset is None and ms and ms[-1] is not None:
                dev_offset = t - ms[-1] / 1000.0
            rest = board.collect(SAMPLE_S - 1.5)
            for line in first + rest:
                for f in ts.thermal_lines([line]):
                    m = line_ms(line)
                    et = (m / 1000.0 + dev_offset) if (m is not None and dev_offset is not None) else board.elapsed()
                    events.append((et, f))
            record(st, t)
            return st

        st = step_phase()
        if st is None or st.get("table") != "stage2":
            out("FAIL: no `thermal status` reply with table=stage2: this is not the live-thermal-stage2 image")
            return 2
        step_phase()
        board.command(f"thermal stress on {stress_minutes}")
        stress_start_t = board.elapsed()
        out(f"stress on at t={stress_start_t:.0f} s")
        tripped_at = None
        while board.elapsed() < limit_s:
            st = step_phase()
            if st and st["temp"] is not None and st["temp"] >= STOP_C:
                stop_reason = "die reached 58.0 C"
                break
            if tripped_at is None and any(f.get("reason") == "trip" for _, f in events):
                tripped_at = board.elapsed()
            if tripped_at is not None and board.elapsed() - tripped_at >= hold_after_trip_s:
                stop_reason = "tripped, hold time over"
                break
            if st and not st["stress"]:
                stop_reason = "firmware stopped the stress"
                break
        else:
            stop_reason = "time limit"
        board.command("thermal stress off")
        out(f"stress off at t={board.elapsed():.0f} s ({stop_reason})")
        idle_c = next((x[1] for x in samples if x[1] is not None), None)
        settled_since = None
        while board.elapsed() < limit_s:
            st = step_phase()
            if st and st["temp"] is not None:
                if st["temp"] <= COOL_C:
                    break
                # The bench idle temperature can sit above 38.0 C: stop once the die is back within 0.5 C of where it
                # started and has stayed there for SETTLE_S (the run then cannot cool further).
                if idle_c is not None and st["temp"] <= idle_c + 0.5:
                    settled_since = settled_since if settled_since is not None else board.elapsed()
                    if board.elapsed() - settled_since >= SETTLE_S:
                        out(f"die back at its idle temperature ({st['temp']:.1f} C) for {SETTLE_S:.0f} s; ending")
                        break
                else:
                    settled_since = None
    finally:
        try:  # always: normal end, error or Ctrl-C
            board.command("thermal stress off")
            board.collect(1.0)
        except Exception as exc:  # the board may be gone; say so, never hide it
            print(f"WARNING: could not confirm `thermal stress off`: {exc}", file=sys.stderr)
        if handle:
            handle.close()
    checks = evaluate(samples, events)
    summarize(samples, events, stress_start_t, out=out)
    out("")
    for name, ok, detail in checks:
        out(f"{'PASS' if ok else 'FAIL'}  {name}: {detail}")
    passed = all(ok for _, ok, _ in checks)
    out("RESULT: " + ("PASS" if passed else "FAIL"))
    return 0 if passed else 1


class FakeThermalBoard:
    """A first-order thermal model plus the stage 2 derate, for --dry-run and the host test. Time advances in collect()."""

    def __init__(self, idle=36.0, loaded=60.0, tau_up=80.0, tau_down=100.0, noise=0.2):
        self.t = 0.0
        self.temp = idle
        self.idle, self.loaded, self.tau_up, self.tau_down = idle, loaded, tau_up, tau_down
        self.stress = False
        self.stress_until = 0.0
        self.level = 100
        self.booted = False
        self.window = []
        self.avg = idle
        self.out = []
        self.noise = noise
        self.k = 0

    def elapsed(self):
        return self.t

    def earned(self, a):
        if a >= TRIP_C:
            return 25
        if a < COOL_C:
            return 100
        for lv, thr in sorted(STEPS, key=lambda s: s[1]):
            if a <= thr:
                return lv
        return 25

    def tick(self):
        self.t += 1.0
        target = self.loaded if self.stress else self.idle
        tau = self.tau_up if self.stress else self.tau_down
        self.temp += (target - self.temp) / tau
        self.k += 1
        reading = self.temp + self.noise * math.sin(self.k * 1.7)
        self.window = (self.window + [reading])[-5:]
        self.avg = round(sum(self.window) / len(self.window), 1)
        if self.stress and (self.t >= self.stress_until or self.avg >= STOP_C):
            self.stress = False
            self.out.append(f"I ({int(self.t * 1000)}) health: THERMAL stress stopped reason="
                            f"{'limit' if self.t >= self.stress_until else 'temp'}")
        change = None
        if not self.booted:
            self.booted = True
            self.level = 25 if self.avg >= TRIP_C else 100
        elif self.avg >= TRIP_C:
            if self.level != 25:
                self.level, change = 25, "trip"
        else:
            e = self.earned(self.avg)
            if e > self.level:
                self.level, change = e, "recover"
        if change:
            self.out.append(f"I ({int(self.t * 1000)}) health: THERMAL level={self.level} temp_c={self.avg:.1f} reason={change}")

    def command(self, text):
        if text == "thermal status":
            self.out.append(f"I ({int(self.t * 1000)}) health: THERMAL status source=sensor temp_c={self.avg:.1f} "
                            f"level={self.level} reg=0x{ts.register_for_percent(self.level):02X} fade=idle table=stage2 "
                            f"stress={'on' if self.stress else 'off'}")
        elif text.startswith("thermal stress on"):
            minutes = int(text.split()[3]) if len(text.split()) > 3 else 10
            self.stress, self.stress_until = True, self.t + minutes * 60
        elif text == "thermal stress off":
            self.stress = False

    def collect(self, seconds):
        for _ in range(int(round(seconds))):
            self.tick()
        out, self.out = self.out, []
        return out


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", help="serial port (default: the one Espressif USB device)")
    parser.add_argument("--dry-run", action="store_true", help="use a built-in thermal model board; no port")
    parser.add_argument("--csv", default="thermal_warmup.csv", help="CSV output path (default: thermal_warmup.csv)")
    parser.add_argument("--limit", type=float, default=40.0, help="total time limit in minutes (default 40)")
    parser.add_argument("--stress-minutes", type=int, default=20, help="firmware stress time limit, 1 to 20 (default 20)")
    parser.add_argument("--hold-after-trip", type=float, default=20.0, help="seconds of stress kept after the trip")
    args = parser.parse_args(argv)
    if not 1 <= args.stress_minutes <= 20:
        parser.error("--stress-minutes must be 1 to 20")
    board = FakeThermalBoard() if args.dry_run else RealBoard(args.port or ts.find_port())
    return run(board, args.csv, limit_s=args.limit * 60, stress_minutes=args.stress_minutes,
               hold_after_trip_s=args.hold_after_trip)


if __name__ == "__main__":
    sys.exit(main())
