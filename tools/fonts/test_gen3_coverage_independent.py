"""Independent glyph-coverage check for the gen3 fonts.

Reads only the committed generated fonts (the lv_font_conv "Opts: --symbols=" line of each .c file) and the label
table of gen3_text.hpp, and compares them with the output alphabet of every formatter gen3_face.cpp feeds to each
font. The alphabets below were derived by reading the formatters, not by running the converter:

  gen3_l30   clock: gen3_clock_text = display_clock text + optional " AM"/" PM" ("--:--" placeholder, ASCII '-')
  gen3_l64   tile values: temperature_value / battery_value (display_value "%.0f" / "%.1f": digits, '.', and an ASCII
             '-' for a negative number), rpm_value, speed_value, param_value ("%.0f", "%.1f" which is signed for
             ignition advance, signed_percent_text with U+2212 and '+'), ride_time_text ("m:ss", "1h04"), dash U+2014
  gen3_l19   meter text "%.1f V", the dash
  gen3_o121  speed_value digits, dash
  gen3_o40   rpm_value digits, dash
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MAIN = ROOT / "firmware" / "waveshare" / "main"
HEADER = ROOT / "firmware" / "include" / "mfd" / "gen3_text.hpp"

DASH = "—"
MINUS = "−"
DIGITS = "0123456789"


def font_symbols(name):
    text = (MAIN / f"{name}.c").read_text(encoding="utf-8")
    match = re.search(r"Opts:.*?--symbols=(.*?)(?: --no-compress)? --lv-include", text)
    assert match, f"{name}.c has no --symbols= option"
    return set(match.group(1))


def static_labels():
    """{font name: [strings]} from the MFD_GEN3_TEXT table of the header."""
    source = HEADER.read_text(encoding="utf-8")
    body = re.search(r"#define\s+MFD_GEN3_TEXT\(X\)((?:[^\n]*\\\n)*[^\n]*)", source).group(1)
    labels = {}
    for _id, family, size, string in re.findall(r'X\((\w+),\s*([LO]),\s*(\d+),\s*"([^"]*)"\)', body):
        labels.setdefault(f"gen3_{family.lower()}{size}", []).append(string)
    return labels


# What gen3_face.cpp draws with each font besides the labels: (alphabet, justification).
TIME_12H_CLOCK = DIGITS + ":" + " AMP"
PLACEHOLDER_CLOCK = "-:"
RIDE_TIME = DIGITS + ":h"          # "34:12", "1h04", "10h05", "123h59"
UNSIGNED_NUMBER = DIGITS + "."
TRIM = DIGITS + "." + "+" + MINUS  # signed_percent_text without "%"


class GlyphCoverage(unittest.TestCase):
    def assert_covers(self, font, needed, why):
        have = font_symbols(font)
        missing = sorted(set(needed) - have)
        self.assertEqual(missing, [], f"{font} lacks {[hex(ord(c)) for c in missing]} needed for {why}")

    def test_static_labels_are_covered(self):
        for font, strings in static_labels().items():
            for s in strings:
                with self.subTest(font=font, label=s):
                    self.assert_covers(font, s, f"label {s!r}")

    def test_clock_l30(self):
        self.assert_covers("gen3_l30", TIME_12H_CLOCK, "12-hour clock with AM/PM")
        self.assert_covers("gen3_l30", PLACEHOLDER_CLOCK, "the --:-- placeholder")

    def test_clock_has_no_dash_or_other_glyph(self):
        # gen3_clock_text never returns the em dash, but record it: a zone/offset suffix would need more.
        self.assertTrue(set("0123456789:- AMP") <= font_symbols("gen3_l30"))

    def test_tile_values_l56_unsigned(self):
        self.assert_covers("gen3_l64", UNSIGNED_NUMBER, "3- and 4-digit values with a decimal point")
        self.assert_covers("gen3_l64", DASH, "the dash for an unavailable value")

    def test_ride_time_l64(self):
        self.assert_covers("gen3_l64", RIDE_TIME, "ride time under and over 10 hours")

    def test_fuel_trim_l64(self):
        self.assert_covers("gen3_l64", TRIM, "signed fuel trim (U+2212 minus, plus)")

    def test_battery_l64(self):
        self.assert_covers("gen3_l64", UNSIGNED_NUMBER, "battery 13.4")

    # Found by this suite and fixed: the gen3 formatters write negatives with U+2212 (gen3::tile_signed), which
    # gen3_l64 carries; the ASCII hyphen never reaches a tile.
    def test_negative_temperature_l64(self):
        self.assert_covers("gen3_l64", "−", "a negative temperature in C or F (intake air below 0 C or -17.8 C)")

    def test_negative_ignition_advance_l64(self):
        self.assert_covers("gen3_l64", "−", "a negative ignition advance")

    def test_trouble_codes_l56(self):
        self.assert_covers("gen3_l56", DIGITS + "ABCDEFPU", "a trouble code such as P0133 or U0100 (Codes page)")

    def test_loop_line_l19(self):
        """The fuel system loop line is 19 px (owner 2026-12-13): every wording and the hex byte of an undefined value."""
        for text in ("LOOP OFF", "OPEN LOOP COLD", "CLOSED LOOP", "OPEN LOOP LOAD", "OPEN LOOP FAULT", "CLOSED LOOP FAULT",
                     "LOOP DECEL", "LOOP START", "LOOP STOPPED", "LOOP ?", "LOOP \u2014"):
            self.assert_covers("gen3_l19", text.replace(" ", ""), text)
        self.assert_covers("gen3_l19", DIGITS + "ABCDEF", "the raw byte of an undefined loop state, as hex")

    def test_meter_text_l19(self):
        self.assert_covers("gen3_l19", DIGITS + ". V", "meter voltage '%.1f V'")
        self.assert_covers("gen3_l19", DASH, "meter dash")

    def test_speed_digits_o121(self):
        self.assert_covers("gen3_o121", DIGITS + DASH, "speed in km/h or mph, up to 3 digits")

    def test_rpm_digits_o40(self):
        self.assert_covers("gen3_o40", DIGITS + DASH, "rpm up to 5 digits")

    def test_meter_letters_o23(self):
        self.assert_covers("gen3_o23", "CD", "meter ends")

    def test_orbitron_only_digits_and_dc(self):
        # Orbitron fonts must stay the digit-and-letter subsets the owner decided on.
        self.assertTrue(font_symbols("gen3_o121") <= set(DIGITS + DASH))
        self.assertTrue(font_symbols("gen3_o40") <= set(DIGITS + DASH))
        self.assertTrue(font_symbols("gen3_o23") <= set("CD"))


if __name__ == "__main__":
    unittest.main()
