"""USB control of the concurrent (dual-role) BLE diagnostic. Captures stay private; payloads are synthetic.

Every command is sent as "<id> <verb> [arguments]" and answered by "done=<status> id=<id>", so
commands for the adapter link and the phone link can run at the same time.
"""
import asyncio
import itertools
import json
import re
import threading
import time
from pathlib import Path

import serial
from esptool.reset import HardReset

from checks import check_batch, fields

FAULTS = ("Guru Meditation", "abort() was called", "assert failed", "Task watchdog got triggered",
          "Brownout", "stack overflow")
LINE = re.compile(r"I \((\d+)\) (bleq|bench|example): (.+)")
SAFE = re.compile(r"[a-z_0-9]+=[A-Za-z0-9_.-]+(?: [a-z_0-9]+=[A-Za-z0-9_.-]+)*")


class DualBoard:
    def __init__(self, device, output, reset=True):
        self.port = serial.Serial(port=None, baudrate=115200, timeout=0.3, write_timeout=2)
        self.port.port = device
        self.port.dtr = self.port.rts = False
        self.port.open()
        self.phase = "boot"
        self.output = Path(output).open("x", encoding="utf-8", buffering=1)
        # Every console line, for private debugging only; never exported or committed.
        self.raw = Path(output).with_suffix(".raw.log").open("x", encoding="utf-8", buffering=1)
        self.history = []  # Firmware diagnostic lines, in arrival order.
        self.changed = threading.Condition()
        self.ids = itertools.count(1)
        self.writing = threading.Lock()
        self.boots = 0
        self.faults = 0
        self.closed = threading.Event()
        self.thread = threading.Thread(target=self.read, daemon=True)
        self.thread.start()
        if reset:
            HardReset(self.port, uses_usb=True).reset()
            self.wait_line(lambda f: f.get("state") == "boot", 0, 15)
            time.sleep(1)

    # ---- capture ----
    def write(self, record):
        record["h"] = round(time.time(), 3)  # Host UTC, used only for clock and timing checks.
        self.output.write(json.dumps(record) + "\n")

    def read(self):
        while not self.closed.is_set():
            try:
                raw = self.port.readline()
            except (serial.SerialException, OSError):
                time.sleep(0.2)
                continue
            line = raw.decode("utf-8", errors="replace").strip()
            if not line:
                continue
            self.raw.write("%.3f %s\n" % (time.time(), line))
            match = LINE.fullmatch(line)
            if not match:
                if any(k in line for k in FAULTS):
                    self.faults += 1
                    self.write(dict(phase=self.phase, fault=True))
                continue
            ms, tag, text = match.groups()
            if tag == "example" and not text.startswith(("refresh_ms=", "first dashboard refresh:")):
                continue
            if tag == "bench" and not text.startswith("tick="):
                continue
            if tag == "bleq" and not SAFE.fullmatch(text):
                continue
            self.write(dict(ms=int(ms), phase=self.phase, tag=tag, text=text))
            if tag == "bleq":
                with self.changed:
                    if text.startswith("state=boot"):
                        self.boots += 1
                    self.history.append(text)
                    self.changed.notify_all()

    def note(self, text):
        self.write(dict(phase=self.phase, tag="host", ms=0, text=text))

    def mark(self):
        with self.changed:
            return len(self.history)

    def wait_line(self, predicate, since, timeout):
        """Return the fields of the first firmware line at or after `since` that satisfies `predicate`."""
        end = time.monotonic() + timeout
        with self.changed:
            index = since
            while True:
                while index < len(self.history):
                    parsed = fields(self.history[index])
                    index += 1
                    if predicate(parsed):
                        return parsed
                remaining = end - time.monotonic()
                if remaining <= 0:
                    raise TimeoutError("no matching firmware line")
                self.changed.wait(remaining)

    # ---- commands ----
    def cmd(self, text, success=True, timeout=20):
        """Run one command; return the lines logged until its reply. success=None accepts either status."""
        ident = str(next(self.ids))
        since = self.mark()
        # pyserial on Windows shares one overlapped write structure per port: one writer at a time.
        with self.writing:
            self.port.write(("%s %s\n" % (ident, text)).encode("ascii"))
        verb = " ".join(text.split()[:2]) if text.split()[0] in ("obd", "phone") else text.split()[0]
        try:
            done = self.wait_line(lambda f: "done" in f and f.get("id") == ident, since, timeout)
        except TimeoutError:
            raise TimeoutError("USB command timeout: " + verb) from None
        with self.changed:
            end = self.history.index(next(h for h in self.history[since:] if
                                          h.startswith("done=") and fields(h).get("id") == ident), since)
            lines = self.history[since:end + 1]
        if success is not None and (done["done"] == "0") != success:
            raise RuntimeError("unexpected status for %s: %s" % (verb, done["done"]))
        return lines

    def batch(self, link, text, expect=True, timeout=90):
        owner = "phone" if link == "ptime" else link  # The time client works on the phone link.
        op = "g" if text.startswith("time") else text.split()[1]  # The batch line names its operation.
        lines = [line for line in self.cmd("%s %s" % (link, text), expect, timeout)
                 if fields(line).get("ln") == owner and fields(line).get("batch", op) == op
                 and not line.startswith("done=")]
        return check_batch(lines, expect)

    def status(self):
        lines = self.cmd("status")
        result = {}
        for line in lines:
            f = fields(line)
            # Only the status reply's own lines; operation lines from concurrent workloads also carry status=.
            if line.startswith("status=") and "link" in f:
                result[f["ln"]] = f
            elif "status_global" in f:
                result["global"] = f
        return result

    def stats(self):
        """Per-link, per-kind receive counters and isolation counters."""
        result = {"obd": {}, "phone": {}}
        for line in self.cmd("stat"):
            f = fields(line)
            if "rx" in f:
                result[f["ln"]][f["rx"]] = {k: int(v) for k, v in f.items() if k not in ("rx", "ln")}
            elif "isolation" in f:
                result[f["ln"]]["isolation"] = {k: int(v) for k, v in f.items() if k not in ("isolation", "ln")}
        return result

    async def run(self, method, *args, **kwargs):
        return await asyncio.to_thread(method, *args, **kwargs)

    def close(self):
        self.closed.set()
        self.thread.join(2)
        self.port.close()
        self.output.close()
        self.raw.close()
