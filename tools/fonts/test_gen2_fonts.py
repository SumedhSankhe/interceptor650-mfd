"""Check that the checked-in gen2 fonts match gen2_text.hpp, without needing lv_font_conv or the TTF.

A glyph missing from an embedded font draws as nothing and raises no error, so these tests compare what each
generated file really carries (its U+XXXX bitmap comments and its recorded command line) with the glyph sets that
tools/fonts/gen2_fonts.py derives from the label table.

Run: python -m unittest discover -s tools/fonts -p "test_*.py"
"""
import re
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import gen2_fonts  # noqa: E402

MAIN = gen2_fonts.ROOT / "firmware" / "waveshare" / "main"
# The sizes of the record's Layout table (docs/research/mfd-hmi-gen2.md), one font each.
LAYOUT_SIZES = {14, 16, 17, 19, 21, 22, 23, 24, 30, 38, 42, 44, 62, 76, 132}


def carried(path: Path):
    text = path.read_text(encoding="utf-8")
    return {chr(int(code, 16)) for code in re.findall(r"/\* U\+([0-9A-F]{4}) ", text)}


class Gen2FontTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.sets = gen2_fonts.parse_header()

    def test_sizes_are_the_layout_sizes(self):
        self.assertEqual(set(self.sets), LAYOUT_SIZES)

    def test_every_size_has_a_font_that_carries_exactly_its_glyphs(self):
        for size, chars in sorted(self.sets.items()):
            path = MAIN / f"gen2_{size}.c"
            self.assertTrue(path.exists(), f"{path.name} is missing: run tools/fonts/gen2_fonts.py")
            self.assertEqual(carried(path), chars, f"gen2_{size}.c does not match the glyph set for {size} px")

    def test_recorded_command_matches(self):
        for size, chars in sorted(self.sets.items()):
            head = (MAIN / f"gen2_{size}.c").read_text(encoding="utf-8").split("*/", 1)[0]
            self.assertIn(f" * Size: {size} px\n", head)
            self.assertIn(" * Bpp: 4\n", head)
            symbols = gen2_fonts.symbols_for(chars)
            self.assertIn(f"--font {gen2_fonts.FONT_NAME} --size {size} --bpp 4 --format lvgl --symbols={symbols} "
                          f"--no-compress --lv-include lvgl.h -o gen2_{size}.c", head)

    def test_no_font_files_beyond_the_table(self):
        files = {p.name for p in MAIN.glob("gen2_*.c")}
        self.assertEqual(files, {f"gen2_{size}.c" for size in self.sets})

    def test_build_and_face_use_exactly_these_fonts(self):
        cmake = (MAIN / "CMakeLists.txt").read_text(encoding="utf-8")
        face = (MAIN / "gen2_face.cpp").read_text(encoding="utf-8")
        for size in self.sets:
            self.assertIn(f'"gen2_{size}.c"', cmake)
            self.assertIn(f"LV_FONT_DECLARE(gen2_{size});", face)
        self.assertEqual(set(re.findall(r'"gen2_(\d+)\.c"', cmake)), {str(size) for size in self.sets})

    def test_numeric_sizes_carry_digits_and_the_dash(self):
        for size in (132, 76, 62, 44):
            self.assertTrue(set("0123456789—") <= self.sets[size], size)
        self.assertTrue(set("+−%°.") <= self.sets[44])
        self.assertTrue(set("PCBUABCDEF") <= self.sets[44])  # trouble codes

    def test_every_static_string_is_covered(self):
        header = gen2_fonts.HEADER.read_text(encoding="utf-8")
        body = gen2_fonts._macro_body(header, "MFD_GEN2_TEXT")
        for _id, size, text in re.findall(r"X\((\w+),\s*(\d+),\s*" + gen2_fonts._STRING + r"\)", body):
            self.assertLessEqual(set(text), self.sets[int(size)], f"{_id} at {size} px")
        for _id, text in re.findall(r"X\((\w+),\s*" + gen2_fonts._STRING + r"\)",
                                    gen2_fonts._macro_body(header, "MFD_GEN2_STATUS")):
            for size in gen2_fonts.STATUS_SIZES:
                self.assertLessEqual(set(text), self.sets[size], f"{_id} at {size} px")


if __name__ == "__main__":
    unittest.main()
