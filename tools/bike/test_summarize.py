import unittest

import summarize

LOG = [
    "2026-12-03T10:00:00.000Z I (100) cts: CTS boot us=1",
    "2026-12-03T10:00:01.000Z HOST note key on",
    "2026-12-03T10:00:05.000Z I (5000) obd: OBD status t_s=5 acq=polling link=1 ecu=1 timeouts=0 stack_hwm=4000 elf=x",
    "2026-12-03T10:00:06.000Z I (6000) obd: OBD ev m=voltage q=valid src=adapter v=12.400 at=6000 ok=1",
    "2026-12-03T10:00:06.500Z I (6500) obd: OBD reading m=voltage q=valid src=adapter v=13.400 at=6000",
    "2026-12-03T10:00:07.000Z HOST note battery 13.30 V key on",
    "2026-12-03T10:00:08.000Z POD state t_us=8 what=time detail=10:00",
    "2026-12-03T10:00:09.000Z POD nav t_us=9 b1=45 icon=14 dist=400 unit=1 applied=active",
    "2026-12-03T10:00:10.000Z I (10000) mfd: step=2 free=120000 min=77000 largest=36864",
]


class SummarizeTest(unittest.TestCase):
    def report(self):
        lines = [(summarize.datetime.fromisoformat(l[:23]), l[25:]) for l in LOG]
        return summarize.summarize(lines)

    def test_sections(self):
        r = self.report()
        self.assertIn("Boots seen 1", r)
        self.assertIn("key on", r)
        self.assertIn("link (link != 0): 1 of 1", r)
        self.assertIn("min 4000", r)
        self.assertIn("77000 B", r)
        self.assertIn("voltage", r)
        self.assertIn("applied {'active': 1}", r)
        self.assertIn("board 10:00", r)

    def test_battery_gate(self):
        r = self.report()
        self.assertIn("meter 13.30 V", r)
        self.assertIn("displayed 13.40 V (diff +0.10, PASS)", r)
        self.assertIn("acquired 12.40 V", r)

    def test_empty(self):
        self.assertIn("No stamped lines", summarize.summarize(iter(())))


if __name__ == "__main__":
    unittest.main()
