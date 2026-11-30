"""Deterministic checks for the RTC bench helper; no serial port required."""
import unittest

from pathlib import Path

from bench import FIRST_INCREMENT_S, device_drift, fit_drift, parse_args, parse_line, set_schedule


class BenchTests(unittest.TestCase):
    def test_parse(self):
        self.assertEqual(parse_line("RTC edge state=synchronized unix=1796072280 us=12 polls=3"),
                         ("edge", {"state": "synchronized", "unix": "1796072280", "us": "12", "polls": "3"}))
        self.assertEqual(parse_line("RTC error=unknown-command"), ("", {"error": "unknown-command"}))
        self.assertIsNone(parse_line("I (123) clock: rtc=synchronized"))

    def test_arguments(self):
        args = parse_args(["analyze", "drift.csv"])
        self.assertEqual((args.action, args.csv), ("analyze", Path("drift.csv")))
        args = parse_args(["COM3", "sample", "--count", "3", "out.csv"])
        self.assertEqual((args.port, args.action, args.count), ("COM3", "sample", 3))

    def test_schedule(self):
        target, send_at = set_schedule(1796072280.25, latency_s=0.002)
        self.assertEqual(target, 1796072281)
        self.assertAlmostEqual(send_at, target + 1 - FIRST_INCREMENT_S - 0.002)
        self.assertGreater(send_at, 1796072280.25)

    def test_drift(self):
        # An RTC losing 20 ppm: each host second the RTC edge arrives 20 us later.
        samples = [(1000.0 + t + 0.0015 + t * 20e-6, 1000 + t) for t in range(0, 3600, 60)]
        ppm, offset, residual = fit_drift(samples)
        self.assertAlmostEqual(ppm, 20.0, places=3)
        self.assertGreater(offset, 1.5)
        self.assertLess(residual, 1e-6)
        with self.assertRaises(ValueError):
            fit_drift(samples[:1])

    def test_device_drift(self):
        rows = [{"rtc_unix": str(1000 + t), "device_us": str(int(t * (1 + 5e-6) * 1e6))} for t in range(0, 600, 10)]
        self.assertAlmostEqual(device_drift(rows), 5.0, places=1)


if __name__ == "__main__":
    unittest.main()
