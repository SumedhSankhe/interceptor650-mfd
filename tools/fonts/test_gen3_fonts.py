"""Checks for the gen3 font glyph sets (gen3_fonts.py, firmware/include/mfd/gen3_text.hpp). No converter needed."""
import re
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import gen3_fonts  # noqa: E402

MAIN = gen3_fonts.OUT_DIR


class Gen3Fonts(unittest.TestCase):
    def test_sets_parse(self):
        sets = gen3_fonts.parse_header()
        self.assertIn(("l", 64), sets)
        self.assertIn(("o", 121), sets)
        self.assertTrue({"—", "−", "+", ".", ":", "h"} <= sets[("l", 64)])
        self.assertTrue(set("0123456789—") <= sets[("o", 121)])
        self.assertTrue(set("STFT 12%°LOADkPa") <= sets[("l", 23)])

    def test_generated_files_match_tables(self):
        """Each committed font carries exactly the table's symbols (its lv_font_conv "Opts:" line)."""
        for (family, size), chars in gen3_fonts.parse_header().items():
            path = MAIN / f"{gen3_fonts.name(family, size)}.c"
            self.assertTrue(path.exists(), path)
            opts = re.search(r"--symbols=(.*?)( --no-compress)? --lv-include", path.read_text(encoding="utf-8"))
            self.assertEqual(set(opts.group(1)), chars, path.name)
            self.assertEqual(opts.group(2) is None, (family, size) in gen3_fonts.COMPRESSED, path.name)

    def test_sources_use_only_generated_fonts(self):
        """No source names a gen2 or stock LVGL font; every declared gen3 font is generated and compiled."""
        generated = {gen3_fonts.name(f, s) for f, s in gen3_fonts.parse_header()}
        declared = set()
        for path in [*MAIN.glob("*.c"), *MAIN.glob("*.cpp")]:
            if path.name.startswith("gen3_") and path.name[5] in "lo" and path.name[6].isdigit():
                continue  # a generated font file defines its own symbol
            source = path.read_text(encoding="utf-8")
            declared |= set(re.findall(r"LV_FONT_DECLARE\((gen3_[lo]\d+)\)", source))
            self.assertNotRegex(source, r"\bgen2_\d+\b", path.name)
            if path.name not in {"dashboard.cpp", "scanner.cpp"}:  # the earlier faces and the scanner bench: source only
                self.assertNotIn("lv_font_montserrat", source, path.name)
        self.assertTrue(declared <= generated, declared - generated)
        cmake = (MAIN / "CMakeLists.txt").read_text(encoding="utf-8")
        for font in generated:
            self.assertIn(f'"{font}.c"', cmake)
        self.assertFalse(list(MAIN.glob("gen2_*")))


if __name__ == "__main__":
    unittest.main()
