import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import links_summary  # noqa: E402

OLD = """I (500) mfd: first dashboard refresh: uptime_us=900000
I (2100) obd: OBD link up gen=1 app_link=1
I (2300) obd: OBD reading m=rpm q=valid src=ecu v=1200.000 at=2300
POD state t_us=1500000 what=adv detail=fast
POD state t_us=3000000 what=connected detail=-
"""

NEW = OLD + """I (1500) link: LINK src=phone ev=advertising detail=fast
I (3000) link: LINK src=phone ev=connected
I (2000) link: LINK src=obd ev=ready conn=1
I (9000) link: LINK src=phone ev=disconnect reason=0x208
I (9500) link: LINK src=obd ev=disconnect reason=0x216
I (10000) link: LINKSTAT phone=down phone_age_ms=1000 phone_rx=7 phone_bad=0 phone_connects=1 phone_disconnects=1 phone_last_reason=0x208 obd=down obd_age_ms=500 obd_rx=90 obd_adapter_age_ms=400 obd_connects=1 obd_disconnects=1 obd_last_reason=0x216
"""


class LinksSummaryTest(unittest.TestCase):
    def test_old_log_keeps_its_keys_and_gains_none(self):
        r = links_summary.summarize(OLD)
        self.assertEqual(r["first_dash_ms"], 900)
        self.assertEqual(r["obd_link_up_ms"], 2100)
        self.assertEqual(r["obd_first_valid_ms"], 2300)
        self.assertEqual(r["pod_adv_ms"], 1500)
        self.assertEqual(r["pod_link_ms"], 3000)
        self.assertFalse([k for k in r if k.startswith("link")])

    def test_unified_link_lines_add_keys(self):
        r = links_summary.summarize(NEW)
        self.assertEqual(r["pod_link_ms"], 3000)  # the old keys are unchanged
        self.assertEqual(r["link_phone_connected_ms"], 3000)
        self.assertEqual(r["link_obd_ready_ms"], 2000)
        self.assertEqual(r["link_disconnects"], "phone=1 obd=1")
        self.assertEqual(r["linkstat"], "phone=down phone_rx=7 phone_disconnects=1 obd=down obd_rx=90 obd_disconnects=1")


if __name__ == "__main__":
    unittest.main()
