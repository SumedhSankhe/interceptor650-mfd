"""USB control of the BLE diagnostic firmware. Captures stay private; payloads are synthetic."""
import asyncio
import importlib.util
import queue
import time
from pathlib import Path

from checks import check_batch, fields

# Reuse the Wi-Fi bench serial reader and allowlisted JSONL capture.
_spec = importlib.util.spec_from_file_location(
    "wifi_bench_host", Path(__file__).resolve().parents[1] / "wifi" / "bench_host.py")
_wifi = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(_wifi)


class BleBoard(_wifi.Board):
    tag = "bleq"
    backlog = ()

    def __init__(self, device, output):
        self.backlog = []
        super().__init__(device, output)

    def cmd(self, text, success=True, timeout=16):
        """Send one command and return its reply lines. success=None accepts either status,
        for a batch that is expected to be interrupted. Arguments never appear in errors."""
        self.port.write(text.encode("ascii") + b"\n")
        end, lines = time.monotonic() + timeout, []
        while time.monotonic() < end:
            try:
                line = self.events.get(timeout=max(0.01, end - time.monotonic()))
            except queue.Empty:
                break
            lines.append(line)
            self.backlog.append(line)  # Unsolicited events may arrive inside a reply.
            del self.backlog[:-200]
            if line.startswith("done="):
                if success is not None and (line == "done=0") != success:
                    raise RuntimeError("unexpected status for %s: %s" % (text.split()[0], line))
                return lines
        raise TimeoutError("USB command timeout: " + text.split()[0])

    def expect(self, key, timeout=10):
        """Wait for an unsolicited firmware line whose first field is `key`."""
        while self.backlog:
            line = self.backlog.pop(0)
            if line.split("=", 1)[0] == key:
                return fields(line)
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            try:
                line = self.events.get(timeout=max(0.01, end - time.monotonic()))
            except queue.Empty:
                break
            if line.split("=", 1)[0] == key:
                return fields(line)
        raise TimeoutError("no firmware event: " + key)

    def drain(self):
        """Forget events seen so far; call before the action whose event is awaited."""
        self.backlog.clear()
        while not self.events.empty():
            self.events.get_nowait()

    def result(self, text, key, success=True, timeout=16):
        """Run a command and return the fields of its line that starts with `key`."""
        for line in self.cmd(text, success, timeout):
            if line.split("=", 1)[0] == key:
                return fields(line)
        raise RuntimeError("missing %s in reply to %s" % (key, text.split()[0]))

    def batch(self, text, expect=True, timeout=90):
        """Run a tx command; the firmware status must agree with the expectation."""
        return check_batch(self.cmd(text, success=expect, timeout=timeout), expect)

    def stats(self):
        """Per-kind receive counters accumulated by the firmware."""
        return {f["rx"]: {k: int(v) for k, v in f.items() if k != "rx"}
                for f in map(fields, self.cmd("stat")) if "rx" in f}

    async def run(self, method, *args, **kwargs):
        return await asyncio.to_thread(method, *args, **kwargs)
