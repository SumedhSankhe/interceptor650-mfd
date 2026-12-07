"""Regression test: the checked-in 2026-12-03 ride log still yields the figures that the telemetry checklist audit
(docs/research/telemetry-checklist-audit.md) and issues #15 and #6 quote. It reads the log only; nothing here is a
new measurement. Run: python3 -m unittest discover -s tools/bike -p "test_*.py"
"""
import gzip
import hashlib
import os
import re
import shutil
import tempfile
import unittest
from collections import Counter

import summarize

LOG = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "docs", "evidence", "2026-12-03-ride",
                   "20261203T203131Z-bike.log.gz")
RAW_SHA256 = "d7243e0b446f10b60d45a58669590119174c8ab6f993a92af3375870a5f4bb88"  # docs/evidence/.../README.md


class RideLogTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dir = tempfile.mkdtemp()
        cls.path = os.path.join(cls.dir, "ride.log")
        with gzip.open(LOG) as src, open(cls.path, "wb") as dst:
            shutil.copyfileobj(src, dst)
        cls.lines = list(summarize.parse(cls.path))
        cls.report = summarize.summarize(cls.lines)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.dir, ignore_errors=True)

    def test_log_is_the_recorded_one(self):  # the evidence README states this digest
        with open(self.path, "rb") as f:
            self.assertEqual(hashlib.sha256(f.read()).hexdigest(), RAW_SHA256)

    def test_values_are_all_valid_at_one_hertz(self):  # #15 box 5 "over time", box 6 "cadence"
        for metric, count, low, high in (("rpm", 3580, 0.00, 5073.50), ("oil", 3579, 17.00, 122.00),
                                         ("intake", 3579, 18.00, 30.00), ("voltage", 3579, 10.70, 13.60)):
            row = re.search(rf"^\s+{metric}\s+n=\s*(\d+)\s+min\s+([\d.]+)\s+max\s+([\d.]+).*~([\d.]+)/s\s+"
                            rf"quality (\{{.*\}})$", self.report, re.M)
            self.assertIsNotNone(row, metric)
            self.assertEqual(int(row.group(1)), count, metric)
            self.assertEqual((float(row.group(2)), float(row.group(3))), (low, high), metric)
            self.assertEqual(float(row.group(4)), 1.00, metric)
            self.assertEqual(eval(row.group(5)), {"valid": count}, metric)  # no error/stale/unsupported event

    def test_per_metric_gaps_and_the_one_timeout(self):  # #15 box 6 "timeouts", "cadence"
        stamps = {}
        for t, text in self.lines:
            m = re.search(r"OBD ev m=(\w+) q=\w+ src=\w+ v=\S+ at=(\d+)", text)
            if m:
                stamps.setdefault(m.group(1), []).append(int(m.group(2)) / 1000)
        for metric in ("rpm", "intake", "voltage"):
            gaps = sorted((b - a) for a, b in zip(stamps[metric], stamps[metric][1:]))
            self.assertLess(gaps[-1], 1.3, metric)  # audit: maxima 1.19 to 1.21 s
            self.assertAlmostEqual(gaps[len(gaps) // 2], 1.0, delta=0.05, msg=metric)
        oil = sorted((b - a) for a, b in zip(stamps["oil"], stamps["oil"][1:]))
        self.assertGreater(oil[-1], 2.5)  # the single timed-out request
        self.assertLess(oil[-1], 3.5)
        self.assertLess(oil[-2], 1.3)  # and only one such gap

    def test_link_counters(self):  # #15 box 6; #6 link stability
        last = re.search(r"^\s+last: (.*)$", self.report, re.M).group(1)
        for want in ("timeouts=1", "desyncs=0", "late=0", "write_fail=0", "ev_dropped=0", "internal=0",
                     "conn_fail=0", "stuck=0", "connects=1", "ble_drops=1"):
            self.assertIn(want, last.split())
        self.assertIn("status lines with an ECU link (link != 0): 717 of 766", self.report)

    def test_old_link_counter_never_moved(self):  # #15 box 6 "old-link rejection", hardware side
        values = {m.group(1) for _, t in self.lines for m in [re.search(r"\bold_link=(\d+)", t)] if m}
        self.assertEqual(values, {"0"})

    def test_memory_floor(self):  # #6 "heap and stack headroom"
        self.assertIn("lowest internal-heap minimum seen: 77548 B", self.report)
        self.assertIn("OBD task stack high-water mark: min 4332", self.report)

    def test_trouble_code_layouts(self):  # #6 "trouble-code reply layout"
        layouts = Counter()
        for _, t in self.lines:
            m = re.search(r"OBD dtc mode=(\w+) .*status=(\w+) .*n=(\d+) .*layout=(\d+)", t)
            if m:
                layouts[(m.group(1), m.group(2), m.group(3), m.group(4))] += 1
        self.assertEqual(set(layouts), {("03", "none", "0", "1"), ("07", "none", "0", "1"),
                                        ("0A", "no_data", "0", "0")})
        self.assertEqual(layouts[("03", "none", "0", "1")], layouts[("07", "none", "0", "1")])
        self.assertEqual(layouts[("03", "none", "0", "1")], layouts[("0A", "no_data", "0", "0")])
        self.assertGreaterEqual(layouts[("03", "none", "0", "1")], 60)

    def test_phone_links_beside_the_adapter(self):  # #6 "link stability with both links"
        self.assertIn("connections 10; radio-lost drops 8; connections without an ID reply 2", self.report)


if __name__ == "__main__":
    unittest.main()
