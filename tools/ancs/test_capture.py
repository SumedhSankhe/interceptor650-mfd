"""Capture helper tests; no serial port is opened."""
import tempfile
import unittest
from pathlib import Path

import capture
import parse


class CaptureTests(unittest.TestCase):
    def test_refuses_path_inside_repository(self):
        with self.assertRaises(ValueError):
            capture.check_log_path(capture.REPO_ROOT / "raw.log")
        with self.assertRaises(ValueError):
            capture.check_log_path(capture.REPO_ROOT / "tools" / "ancs" / "raw.log")

    def test_refuses_path_inside_any_git_checkout(self):
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / ".git").mkdir()
            (Path(tmp) / "sub").mkdir()
            with self.assertRaises(ValueError):
                capture.check_log_path(Path(tmp) / "sub" / "raw.log")

    def test_accepts_private_path_and_refuses_existing(self):
        with tempfile.TemporaryDirectory() as tmp:
            if capture.inside_repository(Path(tmp) / "x"):
                self.skipTest("temp directory is itself inside a git checkout")
            path = Path(tmp) / "raw.log"
            self.assertEqual(capture.check_log_path(path), path.resolve())
            path.write_text("x")
            with self.assertRaises(ValueError):
                capture.check_log_path(path)

    def test_mark_line_roundtrips_through_parser(self):
        line = capture.mark_line("maneuver-passed", 1_796_000_000_000_000_000)
        event = parse.parse_line(line)
        self.assertEqual((event.label, event.t_us), ("maneuver-passed", None))
        self.assertIsNotNone(event.host_ms)
        for bad in ("", "two words", "a=b"):
            with self.assertRaises(ValueError):
                capture.mark_line(bad, 0)

    def test_shown(self):
        self.assertTrue(capture.shown("ANCS ns t_us=1"))
        self.assertTrue(capture.shown("E (12) nimble: x"))
        self.assertFalse(capture.shown("I (12) ordinary"))
        self.assertTrue(capture.shown("I (12) ordinary", verbose=True))


if __name__ == "__main__":
    unittest.main()
