"""Tests for nav_mem_cycles.py (synthetic console lines; no real log)."""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(__file__))
import nav_mem_cycles as m  # noqa: E402


def mem(t_ms, free, largest=20000, dma=30000, dma_largest=20000, psram=3000000):
    return [
        f"I ({t_ms}) load: LOAD t_s={t_ms // 1000} core0=5% core1=5% int_free={free} int_min=1 int_largest={largest} psram_free={psram}",
        f"I ({t_ms + 1}) vgate: VGATE mem phase=periodic int_free={free} int_min=1 int_largest={largest} dma_free={dma} dma_min=1 "
        f"dma_largest={dma_largest}",
    ]


def log(posts, largest=None, cycle_s=400):
    lines, t = [], 10_000
    lines += mem(t, 42000)
    for i, post in enumerate(posts):
        join = t + 20_000
        lines += mem(join - 5_000, 42000 if i == 0 else posts[i - 1])
        lines.append(f"I ({join}) nav: NAV wifi ev=station_join stations=1")
        lines += mem(join + 60_000, post - 2600)
        leave = join + 180_000
        lines.append(f"I ({leave}) nav: NAV wifi ev=station_leave stations=0")
        lines += mem(leave + 130_000, post, largest[i] if largest else 20000)
        t = leave + 140_000
    return lines


class Cycles(unittest.TestCase):
    def rows(self, lines):
        samples, events = m.parse(lines)
        return m.profile(samples, m.cycles(events))

    def test_one_time(self):
        rows = self.rows(log([40100] * 10))
        self.assertEqual(len(rows), 10)
        self.assertEqual(rows[0]["pre"]["int_free"], 42000)
        self.assertEqual(rows[0]["post"]["int_free"], 40100)
        self.assertEqual(rows[0]["during"]["int_free"], 40100 - 2600)
        self.assertTrue(m.classify(rows).startswith("one-time"))

    def test_progressive(self):
        rows = self.rows(log([40100 - 300 * i for i in range(10)]))
        self.assertTrue(m.classify(rows).startswith("progressive"))

    def test_fragmentation(self):
        rows = self.rows(log([40100] * 10, largest=[21500 - 400 * i for i in range(10)]))
        self.assertTrue(m.classify(rows).startswith("fragmentation"))

    def test_post_before_next_join(self):
        # a leave with no sample in the settle window before the next join has no post value
        lines = log([40100, 40100], cycle_s=400)
        samples, events = m.parse(lines)
        rows = m.profile(samples, m.cycles(events), settle_s=10_000)
        self.assertIsNone(rows[0]["post"])

    def test_link_anchor(self):
        lines = ["I (1000) nav: NAV link ev=up session=1", "I (5000) nav: NAV link ev=down session=1 reason=silent",
                 "I (9000) nav: NAV wifi ev=station_leave stations=0", "I (9100) nav: NAV wifi ev=station_join stations=1",
                 "I (9200) nav: NAV link ev=up session=2", "I (12000) nav: NAV link ev=down session=2 reason=silent"]
        _, events = m.parse(lines)
        self.assertEqual(m.cycles(events, "link"), [(1.0, 5.0), (9.2, 12.0)])

    def test_card_stamp(self):
        self.assertEqual(m.stamp("+12.345 NAV wifi ev=station_join"), 12.345)


if __name__ == "__main__":
    unittest.main()
