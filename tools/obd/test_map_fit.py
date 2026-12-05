"""Unit checks for tools/obd/map_fit.py on a tiny synthetic log (values made up for the test)."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import map_fit  # noqa: E402


def line(pid, t, raw, q="valid"):
    return f"x I (1) obd: OBD param pid={pid} name=n q={q} link=1 t={t} age=1 raw={raw} ok=1"


class MapFit(unittest.TestCase):
    def test_decode(self):
        self.assertEqual(map_fit.decode("010C", "1958"), 1622.0)
        self.assertAlmostEqual(map_fit.decode("0107", "81"), 0.78125)
        self.assertAlmostEqual(map_fit.decode("0109", "7D"), -2.34375)
        self.assertEqual(map_fit.decode("010E", "AA"), 21.0)
        self.assertEqual(map_fit.decode("010F", "3A"), 18)
        self.assertIsNone(map_fit.decode("010C", "-"))
        self.assertIsNone(map_fit.decode("010C", "19"))  # RPM needs two bytes

    def test_only_valid_lines_and_alignment(self):
        log = [line("010C", 1000, "1958"), line("010B", 1100, "3E"), line("0106", 1200, "7A"),
               line("010C", 2000, "0000"), line("0106", 9000, "80"), line("010B", 1500, "3E", q="error")]
        series = map_fit.parse(log)
        self.assertEqual(len(series["010B"]), 1)  # the error line is dropped
        res = map_fit.analyse(series)
        self.assertEqual(len(res["base"]), 1)
        self.assertEqual(res["base"][0]["rpm"], 1622.0)
        # The trim at t=1200 pairs with RPM and MAP; the one at t=9000 is out of range of every partner.
        self.assertEqual([t["stft"] for t in res["trims"]], [(0x7A - 128) * 100 / 128])
        self.assertIn("## Samples", map_fit.md(res, series))


if __name__ == "__main__":
    unittest.main()
