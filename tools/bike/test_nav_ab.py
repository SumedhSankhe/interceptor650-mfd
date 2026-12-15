"""Tests for nav_ab.py (synthetic console lines)."""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(__file__))
import nav_ab as m  # noqa: E402

LINES = [
    "I (800) app_init: App version:      v0.2.0",
    "I (6396) startup: ribbon: strips=10 frames=32 duration_us=903791 inv_px_total=1 refresh_us_total=1 refresh_us_max=87431",
    "I (6397) startup: startup animation: complete=1 frames=150/150 late=56 dropped=58 slip_us=1 total_us=1",
    "I (10000) load: LOAD t_s=10 core0=5% core1=5% int_free=42000 int_min=29580 int_largest=21504 psram_free=3 psram_min=2",
    "I (10001) vgate: VGATE mem phase=periodic int_free=42000 int_min=1 int_largest=1 dma_free=1 dma_min=21792 dma_largest=21504",
    "2026-12-15T00:00:00+00:00 HOST swipe routine start",
    "I (11000) example: refresh_big pixels=217156 us=45000 flushes=1",
    "2026-12-15T00:00:01+00:00 HOST swipe routine end",
    "I (12000) example: refresh_big pixels=60000 us=20000 flushes=1",
    "I (13000) example: refresh_big pixels=217156 us=55000 flushes=1",
    "I (20000) nav: NAV wifi ev=station_join stations=1",
    "I (30000) load: LOAD t_s=30 core0=30% core1=70% int_free=39000 int_min=29000 int_largest=1 psram_free=3 psram_min=2",
    "I (40000) load: LOAD t_s=40 core0=40% core1=90% int_free=39400 int_min=29000 int_largest=1 psram_free=3 psram_min=2",
    "I (80000) navvideo: NAV video idr_n=1 idr_ms=160 idr_max_ms=160 p_n=200 p_ms=110 p_max_ms=300 conv_n=204 conv_ms=45 conv_skipped=1 queue_full=0",
    "I (89000) nav: NAV state state=live session=1 seq=0",
    "I (90000) nav: NAV stat t_s=90 rtp_pkts=1000 rtp_lost=15 decoded=200 decode_fail=0",
    "I (95000) imu_log: status blocks=1 dropped_total=0 stack_hwm_bytes=1",
    "I (96000) health: health uptime_ms=96000 int_free=1 sd_werr=0 sd_wslow_ms=40",
    "I (99000) nav: NAV wifi ev=station_leave stations=0",
]


class Ab(unittest.TestCase):
    def test_summary(self):
        r = dict(m.rows(m.summarize(LINES)))
        self.assertEqual(r["internal free, no phone (median B)"], 42000)
        self.assertEqual(r["internal free, phone joined (median B)"], 39200)
        self.assertEqual(r["internal lifetime low (B)"], 29000)
        self.assertEqual(r["DMA-capable low (B)"], 21792)
        self.assertEqual(r["full-screen refresh count"], 2)
        self.assertAlmostEqual(r["full-screen p50 (ms)"], 50.0)
        self.assertEqual(r["refresh max (ms)"], 55.0)
        self.assertEqual(r["swipe-window refresh count"], 1)
        self.assertEqual(r["swipe-window max (ms)"], 45.0)
        self.assertAlmostEqual(r["map shown per s, p50"], 3.4)
        self.assertEqual(r["core1 joined p50/p95/max (%)"], "80.0/89.0/90")
        self.assertEqual(r["RTP packets / lost (%)"], "1000/15 (1.50%)")
        self.assertEqual(r["task watchdog / panic / alloc_fail / boots"], "0/0/0/1")
        self.assertEqual(r["ribbon refresh max (ms)"], 87.431)

    def test_percentile(self):
        self.assertEqual(m.pct([1, 2, 3, 4], 50), 2.5)
        self.assertIsNone(m.pct([], 50))


if __name__ == "__main__":
    unittest.main()
