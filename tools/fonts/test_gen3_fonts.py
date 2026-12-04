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
        self.assertIn(("l", 56), sets)
        self.assertIn(("o", 121), sets)
        self.assertTrue({"—", "−", "+", ".", ":", "h"} <= sets[("l", 56)])
        self.assertTrue(set("0123456789—") <= sets[("o", 121)])
        self.assertTrue(set("STFT 12%°LOADkPa") <= sets[("l", 23)])

    def test_generated_files_match_tables(self):
        """Each committed font carries exactly the table's symbols (its lv_font_conv "Opts:" line)."""
        for (family, size), chars in gen3_fonts.parse_header().items():
            path = MAIN / f"{gen3_fonts.name(family, size)}.c"
            self.assertTrue(path.exists(), path)
            opts = re.search(r"--symbols=(.*?) --no-compress", path.read_text(encoding="utf-8")).group(1)
            self.assertEqual(set(opts), chars, path.name)

    def test_face_uses_only_generated_fonts(self):
        face = (MAIN / "gen3_face.cpp").read_text(encoding="utf-8")
        declared = set(re.findall(r"LV_FONT_DECLARE\((gen3_[lo]\d+)\)", face))
        generated = {gen3_fonts.name(f, s) for f, s in gen3_fonts.parse_header()}
        self.assertTrue(declared <= generated, declared - generated)


if __name__ == "__main__":
    unittest.main()
