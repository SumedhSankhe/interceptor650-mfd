"""Deterministic checks for the CTS bench console helpers; no serial port required."""
import unittest

import bench
from bench import annotate, host_minus_phone_ms, loggable, new_passkey, parse_line, shown, stamp

RESULT = ("CTS result source=read ct_raw=ea070b1e0a0f1e018000 lti_raw=e000 ct=ok lti=ok lti_cached=0 "
          "local=2026-11-30T10:15:30+128/256 dow=1 adjust=0x00 zone_min=-480 dst_min=0 offset_min=-480 "
          "utc=2026-11-30T18:15:30.500Z unix_ms=1796062530500 bench_rule_offset_min=-480 rule_match=1 "
          "reason=trusted quality=trusted enc=1 auth=1 bonded=1 keysize=16 us=123")


class BenchTests(unittest.TestCase):
    def test_parse(self):
        event, fields = parse_line(RESULT)
        self.assertEqual(event, "result")
        self.assertEqual(fields["unix_ms"], "1796062530500")
        self.assertEqual(fields["reason"], "trusted")
        self.assertEqual(parse_line("CTS rtc set unix=1 error=ESP_OK"), ("rtc set", {"unix": "1", "error": "ESP_OK"}))
        self.assertEqual(parse_line("CTS rtc refused=link-not-trusted jump_ms=0")[0], "rtc")
        self.assertIsNone(parse_line("I (123) clock: rtc=synchronized"))

    def test_delta(self):
        _, fields = parse_line(RESULT)
        self.assertAlmostEqual(host_minus_phone_ms(fields, 1796062530540 * 1_000_000), 40.0)
        self.assertIsNone(host_minus_phone_ms({"reason": "local-time-missing"}, 0))
        self.assertIn("+40 ms", annotate(RESULT, 1796062530540 * 1_000_000))
        self.assertEqual(annotate("CTS link=0 reason=531", 0), "")
        self.assertEqual(annotate("ordinary log line", 0), "")

    def test_passkey_never_logged(self):
        for _ in range(200):
            key = new_passkey()
            self.assertRegex(key, r"^\d{6}$")
        self.assertEqual(loggable("key 012345"), "key ******")
        self.assertEqual(loggable("status"), "status")
        self.assertEqual(loggable("keyboard"), "keyboard")

    def test_screen_filter(self):
        self.assertTrue(shown(RESULT))
        self.assertTrue(shown("E (1269) phy_init: esp_phy_load_cal_data_from_nvs: NVS has not been initialized."))
        self.assertTrue(shown("rst:0x15 (USB_UART_CHIP_RESET),boot:0x2b (SPI_FAST_FLASH_BOOT)"))
        self.assertFalse(shown("I (5123) bench: tick=3 design=0 mode=0"))
        self.assertTrue(shown("I (5123) bench: tick=3 design=0 mode=0", verbose=True))

    def test_show_filter(self):
        line = "I (5000) obd: OBD status t_s=5 acq=polling"
        self.assertFalse(bench.shown(line))
        self.assertTrue(bench.shown(line, show=("OBD status",)))
        self.assertFalse(bench.shown("I (1) obd: OBD param x", show=("OBD status",)))

    def test_note(self):
        self.assertEqual(bench.note_text("note battery 12.64 V key on"), "battery 12.64 V key on")
        self.assertEqual(bench.note_text("note"), "")
        self.assertIsNone(bench.note_text("notes"))
        self.assertIsNone(bench.note_text("pod status"))

    def test_resolve_port(self):
        self.assertEqual(bench.resolve_port("COM3"), "COM3")
        self.assertIsNone(bench.resolve_port("/nonexistent-mfd-dir/cu.usbmodem*"))

    def test_stamp(self):
        self.assertEqual(stamp(1796062530500 * 1_000_000), "2026-11-30T18:15:30.500Z")


if __name__ == "__main__":
    unittest.main()
