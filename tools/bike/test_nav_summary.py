import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import nav_summary  # noqa: E402

LOG = """+1.200 I (1200) nav: NAV start step=wifi_ap t_ms=1200 int_free=60000 int_min=40000 int_largest=30000
+2.900 I (2900) nav: NAV start step=k1g_listener t_ms=2900 int_free=52000 int_min=39000 int_largest=28000
+3.400 I (3400) navvideo: NAV start step=decoder_warmup t_ms=3400 int_free=36000 int_min=30000 int_largest=20000
+29.000 I (29000) nav: NAV wifi ev=station_join stations=1
+30.000 I (30000) nav: NAV link ev=up session=1
+30.100 I (30100) nav: NAV state state=active session=1 seq=1 glyph=0x14 dist=400 unit=0x30 then=- total=1230 total_unit=0x10 age_ms=100
+31.200 I (31200) nav: NAV state state=active session=1 seq=2 glyph=0x14 dist=350 unit=0x30 then=- total=1230 total_unit=0x10 age_ms=200
+40.000 I (40000) nav: NAV stat t_s=40 stations=1 sessions=1 handshakes=1 auth_fail=0 key_limited=3 pkts=80 hb=10 records=9 incomplete=0 unsupported=0 rtp_pkts=300 rtp_frames=30 rtp_lost=2 rtp_dropped=0 rtp_waiting=0 decoded=28 decode_fail=0 drain_limit=0 decode_ms=41 convert_ms=9 shown=1 au_max=52000 frame_age_ms=180 map=live
+40.010 I (40010) load: LOAD t_s=40 core0=25% core1=70% int_free=38000 int_min=29000 int_largest=21000 psram_free=3000000 psram_min=2900000 | h264:1:55 imu:1:4
+50.010 I (50010) load: LOAD t_s=50 core0=30% core1=82% int_free=37000 int_min=28000 int_largest=21000 psram_free=3000000 psram_min=2900000 | h264:1:66
+60.000 I (60000) nav: NAV stack k1g=3000 rtp=2500 h264=5000
+70.000 I (70000) nav: NAV link ev=down session=1 reason=silent
+75.000 I (75000) nav: NAV wifi ev=station_leave stations=0
"""


class NavSummaryTest(unittest.TestCase):
    def test_sections(self):
        r = nav_summary.summarize(LOG.splitlines())
        self.assertEqual([s["step"] for s in r["start"]], ["wifi_ap", "k1g_listener", "decoder_warmup"])
        self.assertEqual(r["start"][2]["int_min"], 30000)
        self.assertEqual(nav_summary.spans(r["link"]), [(30.0, 70.0, "silent")])
        self.assertEqual([w["ev"] for w in r["wifi"]], ["station_join", "station_leave"])
        self.assertEqual(r["states"]["active"], 2)
        self.assertEqual(r["stat"]["rtp_lost"], "2")
        self.assertEqual([x["core1"] for x in r["load"]], [70, 82])
        self.assertEqual(r["load"][1]["tasks"], "h264:1:66")
        self.assertEqual(r["stack"]["h264"], "5000")

    def test_report_prints_the_extremes_and_no_route_text(self):
        text = nav_summary.report(nav_summary.summarize(LOG.splitlines()))
        self.assertIn("core1: mean 76 %  max 82 %", text)
        self.assertIn("int_min: lowest 28000", text)
        self.assertIn("ended: silent", text)
        self.assertIn("1 joined, 1 left", text)
        self.assertNotIn("street", text.lower())

    def test_console_capture_without_card_stamps(self):
        lines = ["I (1500) nav: NAV link ev=up session=1", "I (9500) nav: NAV link ev=down session=1"]
        self.assertEqual(nav_summary.spans(nav_summary.summarize(lines)["link"]), [(1.5, 9.5, "-")])

    def test_a_log_without_navigation_lines(self):
        text = nav_summary.report(nav_summary.summarize(["+1.000 I (1000) obd: OBD status t_s=1"]))
        self.assertIn("not a live-nav log", text)
        self.assertIn("no phone session", text)


if __name__ == "__main__":
    unittest.main()
