"""Integration checks using the host CI replay binary and a synthetic probe capture."""
import asyncio
import csv
from datetime import datetime, timedelta, timezone
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent


# Reuse the discovery suite's offline transport. Only the published payloads
# and adapter answers are measured. All transport events and times are generated.
sys.path.insert(0, str(HERE.parent / "ble"))
from test_obd_discovery import FakeAdapter, od


def reconstruct(run):
    with (HERE / "reconstructed-64.tsv").open() as stream:
        data = {row["command"]: row[run] for row in csv.DictReader(stream, delimiter="\t")}
    start, end = data.pop("ATRV_start"), data.pop("ATRV_end")
    script = {cmd: "OK\r>" for cmd in od.SETUP_COMMANDS}
    script.update(ATI="synthetic\r>", ATDP="CAN\r>", ATDPN="A6\r>", ATRV=start + "\r>")
    script["AT@1"] = "synthetic\r>"
    for cmd, payload in data.items():
        frame = bytes.fromhex("41" + cmd[2:] + payload)
        script[cmd] = f"7E8 {len(frame):02X} {frame.hex(' ').upper()}\r>"
    fake = FakeAdapter(script, chunk=6)
    records = []

    async def write(raw):
        await fake.write(raw)
        if raw == b"ATRV\r":
            fake.script["ATRV"] = end + "\r>"

    elm = od.Elm(write, lambda **record: records.append(record))
    fake.elm = elm
    asyncio.run(od.discover(elm, show=lambda _: None))
    origin = datetime(2000, 1, 1, tzinfo=timezone.utc)
    return [dict(utc=(origin + timedelta(milliseconds=i)).isoformat(timespec="milliseconds"), **r)
            for i, r in enumerate(records)]


class ReplayTest(unittest.TestCase):
    def run_capture(self, path):
        return subprocess.run([sys.executable, HERE / "replay.py", path], text=True, capture_output=True)

    def replay_records(self, records):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "reconstructed.jsonl"
            path.write_text("".join(json.dumps(record) + "\n" for record in records))
            return self.run_capture(path)

    def test_documented_runs(self):
        for run, rpm, oil, volts in (("key-on", 0, 17, 10.8), ("idle-1", 1622, 19, 13.3),
                                     ("idle-2", 1648.25, 28, 13.1)):
            with self.subTest(run=run):
                records = reconstruct(run)
                result = self.replay_records(records)
                self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
                summary = records[-1]
                commands = [r["text"] for r in records if r["event"] == "tx"]
                for cmd in ("010C", "010F", "015C"):
                    self.assertEqual(summary["priority"][cmd]["advertised_by"], ["7E8"])
                for cmd in ("0142", "0105", "012F", "011F"):
                    self.assertEqual(summary["priority"][cmd]["status"], "unsupported")
                    self.assertNotIn(cmd, commands)
                    self.assertNotIn(f"status {cmd} ", result.stdout)
                for expected in (f"snapshot Rpm Valid Ecu {rpm} ", f"snapshot Oil Valid Ecu {oil} ",
                                 "snapshot Intake Valid Ecu 18 ",
                                 # ADR-016: displayed adapter voltage is raw ATRV + 1.0 V; the raw value stays available.
                                 f"snapshot Voltage Valid AdapterCorrected {round(volts + 1, 1)} ",
                                 f"snapshot AdapterRaw Valid Adapter {volts} "):
                    self.assertIn(expected, result.stdout)

    def test_voltage_at_discovery_staleness_and_error(self):
        records = reconstruct("idle-1")
        last = next(i for i, r in enumerate(records) if r.get("command") == "0140" and r["event"] == "reply")
        prefix = records[:last + 1]
        anchor = next(i for i, r in enumerate(records) if r.get("command") == "ATRV" and r["event"] == "reply") - 1
        self.assertEqual(records[anchor]["event"], "rx")
        def check(records, expected):
            result = self.replay_records(records)
            self.assertEqual(result.returncode, 2, result.stderr + result.stdout)  # truncated before summary
            self.assertIn(f"snapshot Voltage {expected}\n", result.stdout)
        check(prefix, f"Valid AdapterCorrected 14.1 {anchor}")
        delayed = dict(event="time", utc="2000-01-01T00:00:04.000+00:00")
        check(prefix + [delayed], f"Stale AdapterCorrected - {anchor}")
        # Replace only the final adapter response with a prompted ELM error. A failed poll must not erase a
        # fresh value; the value then ages out on its own.
        tx = max(i for i, r in enumerate(records) if r.get("text") == "ATRV")
        error = dict(records[tx + 1], hex=b"NO DATA\r>".hex())
        reply = next(r for r in records[tx:] if r["event"] == "reply")
        check(records[:tx + 1] + [error, reply], f"Valid AdapterCorrected 14.1 {anchor}")
        # Once the value is old, a failure is visible as Error. Error ages to Stale too.
        late = dict(event="time", utc="2000-01-01T00:00:10.000+00:00")
        late_error = dict(error, utc="2000-01-01T00:00:10.001+00:00")
        late_reply = dict(reply, utc="2000-01-01T00:00:10.002+00:00")
        check(records[:tx + 1] + [late, late_error, late_reply], "Error AdapterCorrected - 10001")

    def test_fixture(self):
        result = self.run_capture(HERE / "synthetic.jsonl")
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
        for expected in ("value 0142 7E8 12.345 V", "summary snapshot Voltage Valid Ecu 12.345",
                         "snapshot AdapterRaw Valid Adapter 12.4",
                         "snapshot Oil Unsupported Ecu -", "snapshot Rpm Valid Ecu 1726",
                         "summary snapshot Rpm Valid Ecu 1726", "disconnected snapshot Rpm Missing None -",
                         "disconnected snapshot Intake Missing None -", "disconnected snapshot Oil Missing None -",
                         "disconnected snapshot Voltage Valid AdapterCorrected 13.4",
                         "disconnected snapshot AdapterRaw Valid Adapter 12.4", "Mode 01 summary diff: none"):
            self.assertIn(expected, result.stdout)

    def test_late_rpm_cannot_publish_a_value(self):
        records = [json.loads(line) for line in (HERE / "synthetic.jsonl").read_text().splitlines()]
        reply = next(r for r in records if r["event"] == "reply" and r["command"] == "010C")
        reply["timed_out"] = True
        priority = next(r for r in records if r["event"] == "summary")["priority"]["010C"]
        priority["status"] = "timeout"
        del priority["values"]
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "late.jsonl"
            path.write_text("".join(json.dumps(record) + "\n" for record in records))
            result = self.run_capture(path)
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
        self.assertIn("snapshot Rpm Error Ecu -", result.stdout)
        self.assertNotIn("value 010C", result.stdout)

    def test_summary_mismatch(self):
        records = [json.loads(line) for line in (HERE / "synthetic.jsonl").read_text().splitlines()]
        next(r for r in records if r["event"] == "summary")["priority"]["010C"]["values"]["7E8"]["value"] = 0
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "synthetic.jsonl"
            path.write_text("".join(json.dumps(record) + "\n" for record in records))
            result = self.run_capture(path)
        self.assertEqual(result.returncode, 1)
        self.assertIn("-value 010C 7E8 [0.0, 'rpm']", result.stdout)


if __name__ == "__main__":
    unittest.main()
