"""Independent glyph-coverage check for the gen3 Navigation and Hybrid screens.

Reads only the committed generated fonts (the lv_font_conv "Opts: --symbols=" line of each .c file), gen3_text.hpp and
gen2_text.hpp, and compares them with what gen3_face.cpp draws in each font:

  gen3_l19   EXIT, THEN; Hybrid tile headers (unit_c / unit_f / unit_v drawn at 19 px)
  gen3_l23   bottom line: route distance remaining (display_distance, number and unit), the warning and reconnect words
  gen3_l30   the distance unit next to the big number (split off display_distance's text at the last space)
  gen3_l76    the big distance number (digits and '.'), the roundabout exit number (digits), the dash
  gen3_l44    Hybrid tile values: temperature_value (U+2212 minus), battery_value, the dash
  gen3_l42    Status headlines (nav_headline), gen3_l23 reasons (nav_reason)

display_distance (display_format.hpp) is re-implemented below and its format strings are checked against the header,
so a changed format fails this test instead of silently drifting.
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MAIN = ROOT / "firmware" / "waveshare" / "main"
INC = ROOT / "firmware" / "include" / "mfd"

DASH = "—"
MINUS = "−"
DIGITS = "0123456789"


def font_symbols(name):
    text = (MAIN / f"{name}.c").read_text(encoding="utf-8")
    match = re.search(r"Opts:.*?--symbols=(.*?)(?: --no-compress)? --lv-include", text)
    assert match, f"{name}.c has no --symbols= option"
    return set(match.group(1))


def gen3_labels():
    """{identifier: (font name, string)} from MFD_GEN3_TEXT."""
    source = (INC / "gen3_text.hpp").read_text(encoding="utf-8")
    body = re.search(r"#define\s+MFD_GEN3_TEXT\(X\)((?:[^\n]*\\\n)*[^\n]*)", source).group(1)
    return {
        ident: (f"gen3_{family.lower()}{size}", string)
        for ident, family, size, string in re.findall(r'X\((\w+),\s*([LO]),\s*(\d+),\s*"([^"]*)"\)', body)
    }


def gen2_nav_states():
    source = (INC / "gen2_text.hpp").read_text(encoding="utf-8")
    body = re.search(r"#define\s+MFD_GEN2_NAV_STATES\(X\)((?:[^\n]*\\\n)*[^\n]*)", source).group(1)
    return re.findall(r'X\((\w+),\s*"([^"]*)",\s*"([^"]*)"\)', body)


def nearbyint(x):
    return round(x)  # Python rounds half to even, as std::nearbyint does in the default mode


def display_distance(meters, imperial):
    """Mirror of mfd::display_distance (firmware/include/mfd/display_format.hpp)."""
    if imperial:
        feet = meters / 0.3048
        if feet < 5280:
            rounded = nearbyint(feet) if feet < 10 else 10 * nearbyint(feet / 10)
            return "%.0f ft" % rounded
        miles = feet / 5280
        return ("%.1f mi" if miles < 100 else "%.0f mi") % miles
    if meters < 1000:
        return "%u m" % meters
    return ("%.1f km" if meters < 100000 else "%.0f km") % (meters / 1000.0)


def split_distance(text):
    """Mirror of split_distance in gen3_face.cpp."""
    at = text.rfind(" ")
    return (text, "") if at < 0 else (text[:at], text[at + 1:])


def distance_samples():
    values = list(range(0, 12000)) + list(range(12000, 400000, 37)) + [99999, 100000, 100049, 100050, 2**32 - 1]
    # Reachable maxima: the app's count 0xFFFF times 100 m (km x 10), 0xFFFF m, 0xFFFF feet, 0xFFFF * 160.9 m.
    values += [65535 * 100, 65535, int(65535 * 0.3048), int(65535 * 160.9344), 65526 * 100, 65526]
    return values


class Base(unittest.TestCase):
    def assert_covers(self, font, needed, why):
        have = font_symbols(font)
        missing = sorted(set(needed) - have)
        self.assertEqual(missing, [], f"{font} lacks {[hex(ord(c)) for c in missing]} needed for {why}")


class FormatterMirror(unittest.TestCase):
    def test_format_strings_match_the_header(self):
        header = (INC / "display_format.hpp").read_text(encoding="utf-8")
        for fmt in ('"%.0f ft"', '"%.1f mi"', '"%.0f mi"', '"%u m"', '"%.1f km"', '"%.0f km"'):
            self.assertIn(fmt.strip('"'), header)
        self.assertEqual(display_distance(950, False), "950 m")
        self.assertEqual(display_distance(1200, False), "1.2 km")
        self.assertEqual(display_distance(250 * 0.3048, True), "250 ft")
        self.assertEqual(display_distance(1700, True), "1.1 mi")  # under a mile is feet


class DistanceGlyphs(Base):
    def test_big_distance_numbers_gen3_l76(self):
        needed = set()
        for m in distance_samples():
            for imperial in (False, True):
                number, _unit = split_distance(display_distance(m, imperial))
                needed |= set(number)
        self.assertTrue(needed <= set(DIGITS + "."), needed)
        self.assert_covers("gen3_l76", needed | set(DASH), "the big distance number and the dash for none")

    def test_distance_units_gen3_l30(self):
        units = set()
        for m in distance_samples():
            for imperial in (False, True):
                units.add(split_distance(display_distance(m, imperial))[1])
        self.assertEqual(units, {"m", "km", "ft", "mi"})
        self.assert_covers("gen3_l30", "".join(units), "the distance unit beside the number")

    def test_bottom_line_distance_gen3_l23(self):
        needed = set()
        for m in distance_samples():
            for imperial in (False, True):
                needed |= set(display_distance(m, imperial))
        self.assert_covers("gen3_l23", needed, "route distance remaining on the bottom line (number, space, unit)")

    def test_named_examples(self):
        for text in ("0.4 mi", "250 ft", "1.2 km", "950 m", "100 mi", "99.9 mi", "999 km", "5280 ft"):
            number, unit = split_distance(text)
            with self.subTest(text=text):
                self.assert_covers("gen3_l76", number, text)
                self.assert_covers("gen3_l30", unit, text)
                self.assert_covers("gen3_l23", text, text)

    def test_distance_not_known_dash(self):
        self.assert_covers("gen3_l76", DASH, "0xFFF6 / no distance")
        self.assert_covers("gen3_l23", DASH, "dash glyph at 23 px")

    def test_exit_number_gen3_l76(self):
        self.assert_covers("gen3_l76", DIGITS, "roundabout exit 1-9 (and any digit the app sends)")

    def test_letters_of_the_old_gen3_l76_unit_are_not_required(self):
        # The unit is drawn at 30 px, so gen3_l76 needs no letters (documents the split).
        self.assertTrue(set(DIGITS + ".") <= font_symbols("gen3_l76"))


class Labels(Base):
    NAV = ("nav_exit", "nav_then", "nav_next", "nav_call")
    # Phone states on the bottom line are icons only since 2026-12-06 (owner): no words to cover.
    ICON_ONLY = ("nav_lowbat", "nav_nodata", "nav_reconnecting", "nav_offline")

    def test_nav_labels_are_in_the_font_they_name(self):
        labels = gen3_labels()
        for ident in self.NAV:
            self.assertIn(ident, labels)
            font, string = labels[ident]
            with self.subTest(ident=ident):
                self.assert_covers(font, string, f"{ident} {string!r}")

    def test_nav_labels_are_drawn_with_the_font_the_face_uses(self):
        # gen3_face.cpp draws nav_exit, nav_then and nav_next with gen3_l19. The bottom line's phone states are icons
        # (lowbat, nodata, phoneoff) and its route distance is gen3_l30.
        labels = gen3_labels()
        for ident in ("nav_exit", "nav_then", "nav_next"):
            self.assertEqual(labels[ident][0], "gen3_l19")
        self.assertEqual(labels["nav_call"][0], "gen3_l23")
        face = (MAIN / "gen3_face.cpp").read_text(encoding="utf-8")
        for ident in ("nav_exit", "nav_then", "nav_next"):
            self.assertRegex(face, rf"g3::text::{ident}, &gen3_l19")
        for ident in self.ICON_ONLY:
            self.assertNotIn(ident, labels)
            self.assertNotIn(f"g3::text::{ident}", face)
        for icon in ("gen3_icon_lowbat", "gen3_icon_nodata", "gen3_icon_phoneoff", "gen3_icon_flag"):
            self.assertIn(f"&{icon}", face)
        self.assert_covers("gen3_l30", "0123456789. mikft", "route distance remaining at 30 px")

    def test_hybrid_tile_headers_l19(self):
        # draw_hybrid draws temperature_header (unit_c / unit_f) and unit_v with gen3_l19, not gen3_l23.
        labels = gen3_labels()
        for ident in ("unit_c", "unit_f", "unit_v"):
            with self.subTest(ident=ident):
                self.assert_covers("gen3_l19", labels[ident][1], f"Hybrid tile header {ident} at 19 px")
        self.assert_covers("gen3_l19", "°CF V", "degree sign, C, F, V")


class HybridTileValues(Base):
    def test_tile_values_gen3_l44(self):
        # temperature_value: "%.0f" of C or F, U+2212 for negatives; battery_value "%.1f"; the dash.
        for text in ("100", "212", "-40", MINUS + "17", MINUS + "40", "0", "14.4", "9.9", "10.0", DASH):
            with self.subTest(text=text):
                self.assert_covers("gen3_l44", text, f"hybrid tile value {text!r}")

    def test_negative_temperature_minus(self):
        self.assert_covers("gen3_l44", MINUS, "negative oil temperature in Hybrid (tile_signed writes U+2212)")

    def test_tile_signed_still_uses_u2212(self):
        gen3 = (INC / "gen3.hpp").read_text(encoding="utf-8")
        self.assertIn(MINUS, gen3)


class Headlines(Base):
    def test_headlines_gen3_l42(self):
        for ident, headline, _reason in gen2_nav_states():
            with self.subTest(ident=ident):
                self.assert_covers("gen3_l42", headline, f"headline {headline!r}")

    def test_reasons_gen3_l23(self):
        for ident, _headline, reason in gen2_nav_states():
            with self.subTest(ident=ident):
                self.assert_covers("gen3_l23", reason, f"reason {reason!r}")

    def test_statuses_drawn_by_the_face_are_covered(self):
        # The Status view shows Idle, Rerouting, Arrived, Unavailable (the Navigation screen also draws the reason).
        wanted = {"nav_idle", "nav_rerouting", "nav_arrived", "nav_unavailable"}
        seen = {ident for ident, _h, _r in gen2_nav_states()}
        self.assertTrue(wanted <= seen)


if __name__ == "__main__":
    unittest.main()
