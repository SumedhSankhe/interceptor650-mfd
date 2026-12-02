"""Integration checks using the host CI replay binary and a synthetic probe capture."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent


class ReplayTest(unittest.TestCase):
    def run_capture(self, path):
        return subprocess.run([sys.executable, HERE / "replay.py", path], text=True, capture_output=True)

    def test_fixture(self):
        result = self.run_capture(HERE / "synthetic.jsonl")
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
        for expected in ("value 0142 7E8 12.345 V", "snapshot Voltage Valid Adapter 12.4",
                         "snapshot Oil Unsupported Ecu -", "snapshot Rpm Valid Ecu 1726",
                         "Mode 01 summary diff: none"):
            self.assertIn(expected, result.stdout)

    def test_late_rpm_cannot_publish_a_value(self):
        records = [json.loads(line) for line in (HERE / "synthetic.jsonl").read_text().splitlines()]
        reply = next(r for r in records if r["event"] == "reply" and r["command"] == "010C")
        reply["timed_out"] = True
        priority = records[-1]["priority"]["010C"]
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
        records[-1]["priority"]["010C"]["values"]["7E8"]["value"] = 0
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "synthetic.jsonl"
            path.write_text("".join(json.dumps(record) + "\n" for record in records))
            result = self.run_capture(path)
        self.assertEqual(result.returncode, 1)
        self.assertIn("-value 010C 7E8 [0.0, 'rpm']", result.stdout)


if __name__ == "__main__":
    unittest.main()
