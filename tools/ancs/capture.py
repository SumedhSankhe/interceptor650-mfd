"""No-reset serial capture for the ANCS diagnostic image.

Every received line is appended, with the host UTC time, to a new PRIVATE log whose path you
give. The path must be outside any git repository (including this one); the tool refuses
otherwise, because raw logs contain notification text and must never be committed.

Typed at the prompt:
  mark <label>   write "MARK t_us=- label=<label>" into the log (host time only; not sent)
                 e.g. mark maneuver-passed | reroute | arrived | locked | unlocked | disconnect | reconnect
  quit           close the console
  anything else  sent to the board unchanged, e.g. "ancs on", "ancs allow <bundle-id>", "status"

DTR and RTS stay deasserted while opening so the ESP32-S3 USB Serial/JTAG port is not reset
(same approach as tools/cts/bench.py). Requires pyserial.
"""
import argparse
import re
import sys
import threading
import time
from datetime import datetime, timezone
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
ALERTS = ("E (", "rst:", "Guru Meditation", "abort()", "assert", "Backtrace")


def stamp(host_utc_ns):
    return datetime.fromtimestamp(host_utc_ns / 1e9, timezone.utc).strftime("%Y-%m-%dT%H:%M:%S.%f")[:-3] + "Z"


def inside_repository(path):
    """True if path lies in this repository or in any directory tree that has a .git entry."""
    resolved = Path(path).resolve()
    if resolved == REPO_ROOT or REPO_ROOT in resolved.parents:
        return True
    return any((p / ".git").exists() for p in resolved.parents)


def check_log_path(path):
    """Return the resolved path or raise ValueError when it is unsafe for a private log."""
    path = Path(path)
    if inside_repository(path):
        raise ValueError(f"{path} is inside a git repository; raw ANCS logs must stay private, choose a path outside it")
    if path.exists():
        raise ValueError(f"{path} already exists; choose a new log file name")
    return path.resolve()


def mark_line(label, host_utc_ns):
    if not re.fullmatch(r"[A-Za-z0-9_.-]+", label or ""):
        raise ValueError("mark label must be one token of letters, digits, '_', '.', '-'")
    return f"{stamp(host_utc_ns)} MARK t_us=- label={label}"


def shown(line, verbose=False):
    return verbose or line.startswith(("ANCS ", "MARK ")) or any(a in line for a in ALERTS)


class Console:
    def __init__(self, port, log, verbose=False):
        import serial  # pyserial

        self.serial = serial.Serial(None, 115200, timeout=0.2)
        self.serial.port = port
        self.serial.dtr = False
        self.serial.rts = False
        self.serial.open()
        self.log, self.verbose, self.lock, self.running = log, verbose, threading.Lock(), True

    def record(self, text):
        with self.lock:
            self.log.write(text + "\n")
            self.log.flush()

    def reader(self):
        pending = b""
        while self.running:
            try:
                pending += self.serial.read(4096)
            except Exception as error:
                self.record(f"{stamp(time.time_ns())} HOST serial-error {type(error).__name__}")
                time.sleep(1)
                continue
            while b"\n" in pending:
                raw, pending = pending.split(b"\n", 1)
                line = raw.decode("utf-8", "replace").rstrip("\r")
                self.record(f"{stamp(time.time_ns())} {line}")
                if shown(line, self.verbose):
                    print(line)

    def send(self, command):
        self.record(f"{stamp(time.time_ns())} HOST > {command}")
        self.serial.write(command.encode() + b"\n")
        self.serial.flush()


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("port", help="serial port, for example COM3")
    parser.add_argument("log", type=Path, help="new private log file outside any git repository")
    parser.add_argument("--verbose", action="store_true", help="show every board line, not only ANCS lines and errors")
    args = parser.parse_args(argv)
    try:
        path = check_log_path(args.log)
    except ValueError as error:
        parser.error(str(error))
    with path.open("x", encoding="utf-8") as log:
        console = Console(args.port, log, args.verbose)
        threading.Thread(target=console.reader, daemon=True).start()
        print("Type board commands; 'mark <label>' annotates the log; 'quit' exits.")
        for text in sys.stdin:
            command = text.strip()
            if not command:
                continue
            if command == "quit":
                break
            if command.split()[0] == "mark":
                try:
                    console.record(mark_line(command[4:].strip(), time.time_ns()))
                except ValueError as error:
                    print(error)
                continue
            console.send(command)
        console.running = False


if __name__ == "__main__":
    main()
