"""Stage 1 bench sweep for the thermal brightness derate (docs/verification/board/thermal-derate.md).

For the `live-thermal-test` image only (firmware built with -DMFD_THERMAL_TEST=ON). Sends `thermal sim <C>` values over the
board's USB console, collects the THERMAL log lines and the `thermal status` reply after each, and checks them against the
owner's rules (2026-12-16): trip at 60.0 C to 25 %, recovery through every step to 42.5 C (80 %), hold at 80 % down to
35.0 C, 100 % below 35.0 C, a rise partway through recovery holding the level, then a re-trip. Prints PASS or FAIL per step
and a final table. It reads and sends console text only; it never resets the board. The panel's brightness is not read back
by this tool: check it by eye or by phone camera while the sweep runs (the register value in `thermal status` is the value
the firmware last wrote, not a measurement of the panel).

  python3 tools/bench/thermal_sweep.py [--port COM5]      the board is found by Espressif VID 0x303A when no port is given
  python3 tools/bench/thermal_sweep.py --dry-run          the same expectations against a built-in simulated board; no port

One process on the port at a time (close any terminal or fetch tool first). The port is opened with DTR and RTS low so the
board is not reset.
"""
import argparse
import re
import sys
import time
from dataclasses import dataclass
from typing import Optional

ESPRESSIF_VID = 0x303A
SETTLE_S = 3.0  # one 1 s sample tick plus the 1.5 s fade, with margin
STATUS_WAIT_S = 1.5


def register_for_percent(percent):
    return (max(25, min(100, percent)) * 255 + 50) // 100


@dataclass
class Step:
    temp_c: float
    level: int
    reason: Optional[str]  # expected reason of a THERMAL line, or None for "no level change line"
    note: str


# (temperature, expected level, expected reason, note)
SEQUENCE = [
    Step(30.0, 100, None, "start cool"),
    Step(59.9, 100, None, "just under the trip: no change"),
    Step(60.0, 25, "trip", "trip at 60.0"),
    Step(58.0, 25, None, "falling, above 57.5: still 25"),
    Step(57.5, 33, "recover", "57.5"),
    Step(55.0, 41, "recover", "55.0"),
    Step(52.5, 49, "recover", "52.5"),
    Step(50.0, 56, "recover", "50.0"),
    Step(47.5, 64, "recover", "47.5"),
    Step(45.0, 72, "recover", "45.0"),
    Step(42.5, 80, "recover", "42.5"),
    Step(40.0, 80, None, "hold 80 between 42.5 and 35"),
    Step(35.0, 80, None, "35.0 still holds 80"),
    Step(34.9, 100, "recover", "below 35: 100"),
    Step(60.0, 25, "trip", "trip again from 100"),
    Step(50.0, 56, "recover", "recover to 56"),
    Step(59.9, 56, None, "rise partway: hold 56"),
    Step(60.0, 25, "trip", "re-trip"),
]


def parse_fields(text):
    return dict(w.split("=", 1) for w in text.split() if "=" in w)


def thermal_lines(lines):
    """THERMAL level=... lines (not status or sim notices), as dicts."""
    out = []
    for line in lines:
        m = re.search(r"THERMAL (level=.*)$", line)
        if m:
            out.append(parse_fields(m.group(1)))
    return out


def status_of(lines):
    for line in reversed(lines):
        m = re.search(r"THERMAL status (.*)$", line)
        if m:
            return parse_fields(m.group(1))
    return None


def check_step(step, lines, status):
    """Return a list of failure strings (empty: pass)."""
    fails = []
    changes = thermal_lines(lines)
    if step.reason is None:
        # A first step may report the boot line; any other level line is a failure.
        extra = [c for c in changes if c.get("reason") != "boot"]
        if extra:
            fails.append(f"unexpected THERMAL line {extra[0]}")
    else:
        match = [c for c in changes if c.get("reason") == step.reason and c.get("level") == str(step.level)]
        if not match:
            fails.append(f"no THERMAL level={step.level} reason={step.reason} line (saw {changes or 'none'})")
        else:
            if match[0].get("src") != "sim":
                fails.append("line lacks src=sim")
            if match[0].get("temp_c") != f"{step.temp_c:.1f}":
                fails.append(f"temp_c={match[0].get('temp_c')} expected {step.temp_c:.1f}")
    if status is None:
        fails.append("no thermal status reply")
    else:
        if status.get("source") != "sim":
            fails.append(f"status source={status.get('source')}")
        if status.get("level") != str(step.level):
            fails.append(f"status level={status.get('level')} expected {step.level}")
        if status.get("reg", "").lower() != f"0x{register_for_percent(step.level):02x}":
            fails.append(f"status reg={status.get('reg')} expected 0x{register_for_percent(step.level):02X}")
        if status.get("fade") != "idle":
            fails.append(f"status fade={status.get('fade')} after {SETTLE_S + STATUS_WAIT_S:.1f} s")
    return fails


def run_sweep(board, out=print):
    """Run SEQUENCE on a board object (command(text), collect(seconds) -> lines). Returns (rows, all_passed)."""
    rows = []
    try:
        for i, step in enumerate(SEQUENCE, 1):
            board.command(f"thermal sim {step.temp_c:.1f}")
            lines = board.collect(SETTLE_S)
            board.command("thermal status")
            lines += board.collect(STATUS_WAIT_S)
            fails = check_step(step, lines, status_of(lines))
            rows.append((i, step, fails))
            out(f"{'PASS' if not fails else 'FAIL'} step {i:2d} sim {step.temp_c:5.1f} C -> expect {step.level:3d} % "
                f"({step.note})" + ("" if not fails else ": " + "; ".join(fails)))
    finally:
        board.command("thermal sim off")  # never leave a simulation running
        board.collect(0.5)
    out("")
    out(f"{'step':>4}  {'sim C':>6}  {'level %':>7}  {'reason':<8}  result")
    for i, step, fails in rows:
        out(f"{i:>4}  {step.temp_c:>6.1f}  {step.level:>7}  {step.reason or '-':<8}  {'PASS' if not fails else 'FAIL'}")
    passed = all(not f for _, _, f in rows)
    out(f"{sum(1 for _, _, f in rows if not f)}/{len(rows)} steps passed: {'PASS' if passed else 'FAIL'}")
    return rows, passed


class FakeBoard:
    """A small model of the board's reaction to `thermal sim`, for --dry-run and the host test. `hold_bug` makes it lower the
    level when the temperature rises (the behaviour the sweep must catch)."""

    TABLE = [(42.5, 80), (45.0, 72), (47.5, 64), (50.0, 56), (52.5, 49), (55.0, 41), (57.5, 33)]

    def __init__(self, hold_bug=False):
        self.level = 100
        self.booted = False
        self.pending = []
        self.hold_bug = hold_bug
        self.sim = None

    def earned(self, t):
        if t >= 60.0:
            return 25
        if t < 35.0:
            return 100
        for limit, pct in self.TABLE:
            if t <= limit:
                return pct
        return 25

    def command(self, text):
        words = text.split()
        if words[:2] == ["thermal", "sim"]:
            if words[2] == "off":
                self.sim = None
                return
            t = float(words[2])
            self.sim = t
            if not self.booted:
                self.booted = True
                self.level = 25 if t >= 60.0 else 100
                self.pending.append(f"I (1) health: THERMAL level={self.level} temp_c={t:.1f} reason=boot src=sim")
                return
            if t >= 60.0:
                new, why = 25, "trip"
            else:
                e = self.earned(t)
                new, why = (e, "recover") if (e > self.level or (self.hold_bug and e != self.level)) else (self.level, None)
            if why and (new != self.level):
                self.level = new
                self.pending.append(f"I (1) health: THERMAL level={new} temp_c={t:.1f} reason={why} src=sim")
        elif words[:2] == ["thermal", "status"]:
            self.pending.append(f"I (1) health: THERMAL status source={'sim' if self.sim is not None else 'sensor'} "
                                f"temp_c={'-' if self.sim is None else f'{self.sim:.1f}'} level={self.level} "
                                f"reg=0x{register_for_percent(self.level):02X} fade=idle")

    def collect(self, seconds):
        out, self.pending = self.pending, []
        return out


class SerialBoard:
    def __init__(self, port):
        import serial  # pyserial
        self.serial = serial.Serial(None, 115200, timeout=0.2)
        self.serial.port = port
        self.serial.dtr = False  # never reset the board
        self.serial.rts = False
        self.serial.open()
        self.serial.reset_input_buffer()

    def command(self, text):
        self.serial.write(text.encode() + b"\n")
        self.serial.flush()

    def collect(self, seconds):
        lines, deadline = [], time.monotonic() + seconds
        while time.monotonic() < deadline:
            raw = self.serial.readline()
            if raw:
                lines.append(raw.decode("utf-8", "replace").strip())
        return lines


def find_port():
    from serial.tools import list_ports
    ports = [p.device for p in list_ports.comports() if p.vid == ESPRESSIF_VID]
    if not ports:
        sys.exit("No board found on USB. Plug the board in and try again.")
    if len(ports) > 1:
        sys.exit(f"More than one Espressif device is connected: {', '.join(ports)}. Unplug all but the board.")
    return ports[0]


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", help="serial port (default: the one Espressif USB device)")
    parser.add_argument("--dry-run", action="store_true", help="run the expectations against a simulated board; no port")
    args = parser.parse_args(argv)
    board = FakeBoard() if args.dry_run else SerialBoard(args.port or find_port())
    _, passed = run_sweep(board)
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
