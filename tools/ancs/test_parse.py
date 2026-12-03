"""Parser tests; no hardware."""
import unittest
from pathlib import Path

import parse

FIX = Path(__file__).resolve().parent / "fixtures"


class ParseTests(unittest.TestCase):
    def test_each_kind(self):
        self.assertEqual(parse.parse_line("ANCS state t_us=5 what=subscribed detail=ok").what, "subscribed")
        ns = parse.parse_line("ANCS ns t_us=5 ev=added flags=0x16 cat=10 count=2 uid=4294967295")
        self.assertEqual((ns.ev, ns.cat, ns.uid), ("added", 10, 4294967295))
        self.assertEqual(ns.flag_names(), ["Important", "PreExisting", "NegativeAction"])
        self.assertTrue(ns.pre_existing)
        app = parse.parse_line("ANCS app t_us=5 uid=7 app=com.example.x allowed=1")
        self.assertTrue(app.allowed)
        self.assertEqual(parse.parse_line("ANCS drop t_us=5 what=queue uid=- count=3").uid, None)
        mem = parse.parse_line("ANCS mem t_us=5 phase=boot free_int=1 largest_int=2 min_int=3 free_psram=4")
        self.assertEqual((mem.free_int, mem.free_psram), (1, 4))
        self.assertIsNone(parse.parse_line("MARK t_us=- label=locked").t_us)
        self.assertEqual(parse.parse_line("MARK t_us=9 label=reroute").t_us, 9)

    def test_attr_decoding(self):
        a = parse.parse_line("ANCS attr t_us=1 uid=1 id=title len=3 hex=" + "é".encode().hex() + "41")
        self.assertEqual((a.text, a.utf8_errors, a.truncated), ("éA", False, False))
        bad = parse.parse_line("ANCS attr t_us=1 uid=1 id=title len=2 hex=ff41")
        self.assertTrue(bad.utf8_errors)
        self.assertIn("�", bad.text)
        empty = parse.parse_line("ANCS attr t_us=1 uid=1 id=message len=0 hex=")
        self.assertEqual((empty.text, empty.len), ("", 0))
        cut = parse.parse_line("ANCS attr t_us=1 uid=1 id=message len=10 hex=4142")
        self.assertTrue(cut.truncated)

    def test_host_prefix(self):
        e = parse.parse_line("2026-12-02T10:00:01.500Z ANCS state t_us=5 what=enabled detail=x")
        self.assertIsNotNone(e.host_ms)

    def test_non_ancs_ignored(self):
        for line in ("I (1) wifi: hello", "", "2026-12-02T10:00:01.500Z HOST > ancs on", "# comment"):
            self.assertIsNone(parse.parse_line(line))

    def test_malformed_reasons(self):
        for line, reason in (("ANCS ns t_us=1 ev=zap flags=0x00 cat=1 count=1 uid=5", "bad-enum"),
                             ("ANCS ns t_us=1 ev=added flags=00 cat=1 count=1 uid=5", "bad-flags"),
                             ("ANCS ns t_us=1 ev=added flags=0x00 cat=12 count=1 uid=5", "bad-category"),
                             ("ANCS ns t_us=-1 ev=added flags=0x00 cat=1 count=1 uid=5", "bad-number"),
                             ("ANCS attr t_us=1 uid=1 id=title len=2 hex=4G", "bad-hex"),
                             ("ANCS attr t_us=1 uid=1 id=title len=2 hex=4A41", "bad-hex"),
                             ("ANCS attr t_us=1 uid=1 id=title len=1 hex=4141", "len-mismatch"),
                             ("ANCS state t_us=1 what=discovered", "missing-key"),
                             ("ANCS state t_us=1 what=discovered detail=a detail=b", "duplicate-key"),
                             ("ANCS state t_us=1 what=discovered detail=a z=1", "unexpected-key"),
                             ("ANCS state t_us=1 what=discovered detail", "bad-token"),
                             ("ANCS", "missing-kind")):
            with self.assertRaises(parse.Malformed, msg=line) as ctx:
                parse.parse_line(line)
            self.assertEqual(str(ctx.exception), reason, line)

    def test_unknown_kinds_counted_not_rejected(self):
        log = parse.parse_lines(["ANCS status a=1", "ANCS config b=2", "ANCS rx c=3", "ANCS rx c=4"])
        self.assertEqual(dict(log.unknown_kinds), {"status": 1, "config": 1, "rx": 2})
        self.assertEqual(log.malformed, [])

    def test_malformed_fixture_counts(self):
        log = parse.parse_file(FIX / "malformed_lines.log")
        self.assertEqual(len(log.malformed), 10)
        self.assertEqual(log.malformed_counts["bad-enum"], 2)
        self.assertEqual(sum(log.unknown_kinds.values()), 3)
        self.assertEqual(len([e for e in log.events if isinstance(e, (parse.State, parse.Ns))]), 2)
        for _, reason in log.malformed:  # reasons only, never line text
            self.assertNotIn(" ", reason)


if __name__ == "__main__":
    unittest.main()
