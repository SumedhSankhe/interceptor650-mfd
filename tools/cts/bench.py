"""Interactive host console for the phone Current Time Service bench (-DMFD_CTS_BENCH=ON).

Every received line is appended with the host UTC time to a new private log. The screen shows
only "CTS" lines and board errors unless --verbose is given.
For each "CTS result" with a UTC value, the tool prints host UTC minus phone UTC. That
difference includes BLE read latency and USB transfer time, and the host clock is only as
good as its own synchronization (record `w32tm /query /status` beside the capture).

Commands typed at the prompt are sent to the board unchanged, except:
  key        generate a random six-digit passkey, send it, and show it here only
             (it is never written to the log)
  quit       close the console

Board commands: status, read, rtc, auto on|off, clock, adv, noadv, solicit cts|ancs, forget, restart;
persistent variant only: newid, nvs-erase.
"""
import argparse
import secrets
import sys
import threading
import time
from datetime import datetime, timezone
from pathlib import Path


def parse_line(line):
    """Return (event, fields) for a "CTS ..." line, otherwise None.

    The event is the leading words without "=" (for example "result" or "rtc set");
    fields are the key=value words.
    """
    if not line.startswith("CTS "):
        return None
    words = line[4:].split()
    event = " ".join(word for word in words if "=" not in word)
    fields = dict(word.split("=", 1) for word in words if "=" in word)
    return event, fields


def host_minus_phone_ms(fields, host_utc_ns):
    """Host UTC at reception minus the phone UTC in a result line, or None."""
    if "unix_ms" not in fields:
        return None
    return host_utc_ns / 1e6 - int(fields["unix_ms"])


def new_passkey():
    """Uniformly random six-digit passkey, zero padded."""
    return f"{secrets.randbelow(1_000_000):06d}"


def loggable(command):
    """The command text that may be written to the log; passkeys are redacted."""
    return "key ******" if command.split()[:1] == ["key"] else command


def stamp(host_utc_ns):
    return datetime.fromtimestamp(host_utc_ns / 1e9, timezone.utc).strftime("%Y-%m-%dT%H:%M:%S.%f")[:-3] + "Z"


# Board lines worth showing besides "CTS ": ESP-IDF errors, resets and crashes.
ALERTS = ("E (", "rst:", "Guru Meditation", "abort()", "assert", "Backtrace")


def shown(line, verbose=False):
    """Whether a received line is printed on screen (every line is always logged)."""
    return verbose or line.startswith("CTS ") or any(alert in line for alert in ALERTS)


def annotate(line, host_utc_ns):
    """Extra text printed after a line (not part of the device output)."""
    parsed = parse_line(line)
    if not parsed:
        return ""
    event, fields = parsed
    if event == "result":
        delta = host_minus_phone_ms(fields, host_utc_ns)
        if delta is not None:
            return f"   [host - phone = {delta:+.0f} ms, quality {fields.get('quality')}]"
    return ""


class Console:
    def __init__(self, port, log, verbose=False):
        import serial  # pyserial 3.5 in the bench environment

        # Keep DTR and RTS deasserted while opening: on the ESP32-S3 USB Serial/JTAG port an
        # asserted RTS resets the chip, which would restart the session under test.
        self.serial = serial.Serial(None, 115200, timeout=0.2)
        self.serial.port = port
        self.serial.dtr = False
        self.serial.rts = False
        self.serial.open()
        self.log = log
        self.lock = threading.Lock()
        self.running = True
        self.verbose = verbose

    def record(self, text):
        with self.lock:
            self.log.write(text + "\n")
            self.log.flush()

    def reader(self):
        pending = b""
        while self.running:
            try:
                chunk = self.serial.read(4096)
            except Exception as error:  # the port vanishes during a board power cycle
                self.record(f"{stamp(time.time_ns())} HOST serial-error {error}")
                print(f"serial error: {error}", file=sys.stderr)
                time.sleep(1)
                self.reopen()
                continue
            pending += chunk
            while b"\n" in pending:
                raw, pending = pending.split(b"\n", 1)
                received = time.time_ns()
                line = raw.decode("utf-8", "replace").rstrip("\r")
                self.record(f"{stamp(received)} {line}")
                if shown(line, self.verbose):
                    print(f"{stamp(received)} {line}{annotate(line, received)}")

    def reopen(self):
        try:
            self.serial.close()
            self.serial.dtr = False
            self.serial.rts = False
            self.serial.open()
            self.record(f"{stamp(time.time_ns())} HOST serial-reopened")
        except Exception:
            pass

    def send(self, command):
        self.record(f"{stamp(time.time_ns())} HOST > {loggable(command)}")
        self.serial.write(command.encode() + b"\n")
        self.serial.flush()


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("port", help="Serial port, for example COM3")
    parser.add_argument("log", type=Path, help="New private log file (must not exist)")
    parser.add_argument("--verbose", action="store_true", help="Show every board line, not only CTS lines and errors")
    args = parser.parse_args(argv)
    if args.log.exists():
        parser.error(f"{args.log} already exists; choose a new log file name")
    with args.log.open("x", encoding="utf-8") as log:
        console = Console(args.port, log, args.verbose)
        threading.Thread(target=console.reader, daemon=True).start()
        print("Type board commands; 'key' provisions a passkey, 'quit' exits.")
        for text in sys.stdin:
            command = text.strip()
            if not command:
                continue
            if command == "quit":
                break
            if command == "key":
                passkey = new_passkey()
                print(f"Passkey for this pairing (enter it on the phone): {passkey}")
                command = f"key {passkey}"
            console.send(command)
        console.running = False


if __name__ == "__main__":
    main()
