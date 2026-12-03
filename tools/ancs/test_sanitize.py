"""Sanitizer tests: nothing private may survive."""
import re
import tempfile
import unittest
from pathlib import Path

import parse
import sanitize

FIX = Path(__file__).resolve().parent / "fixtures"
MAPS = ["com.google.Maps"]


class SanitizeTests(unittest.TestCase):
    def test_fixtures_are_clean(self):
        for path in sorted(FIX.glob("*.log")):
            log = parse.parse_file(path)
            json_text, md_text = sanitize.sanitize(log, MAPS)
            both = json_text + md_text
            self.assertNotIn("com.example", both, path.name)
            self.assertNotRegex(both, r"[0-9a-f]{16,}", path.name)
            self.assertNotIn("hex=", both)
            for street in ("Alder", "Birch", "Fennel", "Cedar", "Quill"):
                self.assertNotIn(street, both, path.name)
            for uid in re.findall(r"uid=(\d{4,})", path.read_text(encoding="utf-8")):
                self.assertNotRegex(both, rf"(?<!\d){uid}(?!\d)")

    def test_shape_tokens_and_allowlisted_id_kept(self):
        json_text, md_text = sanitize.sanitize(parse.parse_file(FIX / "nav_positive.log"), MAPS)
        self.assertIn("<distance> m · turn left <road>", md_text)
        self.assertIn("roundabout <exit> <road>", md_text)
        self.assertIn("com.google.Maps", md_text)
        self.assertIn("SANITIZED", md_text)
        self.assertIn("Social", json_text)  # other apps survive only as category counts

    def test_verifier_catches_leaks(self):
        log = parse.parse_file(FIX / "nav_positive.log")
        allow = set(MAPS)
        for leak in ("see com.example.chat here", "road Alder Street", "payload " + "ab" * 12, "uid 2002 leaked",
                     "Turn left onto Alder Street"):
            with self.assertRaises(sanitize.SanitizeError, msg=leak):
                sanitize.verify_clean(leak, log, allow)
        sanitize.verify_clean("com.google.Maps <distance> m · turn left <road>", log, allow)

    def test_refuses_to_overwrite(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / "x.json"
            out.write_text("{}")
            with self.assertRaises(FileExistsError):
                sanitize.main([str(FIX / "nav_positive.log"), "--json", str(out), "--md", str(Path(tmp) / "x.md"),
                               "--app", "com.google.Maps"])


if __name__ == "__main__":
    unittest.main()
