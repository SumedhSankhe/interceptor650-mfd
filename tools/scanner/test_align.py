"""Tests for tools/scanner/align.py. All log data here is SYNTHETIC. Run from the repository root:
    python -m unittest discover -s tools/scanner -p "test_align.py" -v
"""
import contextlib
import datetime
import io
import tempfile
import unittest
from pathlib import Path

import align

TZ = datetime.timezone(datetime.timedelta(hours=-8))
T0 = int(datetime.datetime(2026, 12, 5, 14, 0, 0, tzinfo=TZ).timestamp() * 1000)


def log_text(samples):
    """samples: [(offset_s, did, data_hex)] -> poll records ('K') with real time."""
    out = [align.format_record("H", 0, 0, T0, "scanner=1 synthetic=1")]
    for seq, (off, did, data) in enumerate(samples, 1):
        out.append(align.format_record("K", seq, off * 1000, T0 + off * 1000, "%s,P,%d,%s" % (did, len(data) // 2, data)))
    return "".join(out)


def scenario():
    """A switch (0102) that flips at 20 s and 40 s, a constant (F187), a noisy counter (1005) and a slow one (2001)."""
    samples = []
    for t in range(0, 61):
        samples.append((t, "F187", "AABB"))
        samples.append((t, "1005", "%04X" % (t * 7)))             # changes every second: noise
        samples.append((t, "0102", "01" if 20 <= t < 40 else "00"))  # changes at step boundaries 2 and 3
        samples.append((t, "2001", "00" if t < 55 else "01"))       # one change, far from any boundary
    return samples


NOTES = """# synthetic
14:00:00 S1 baseline
14:00:20 S2 side stand up
14:00:40 S2 side stand down
"""


class Records(unittest.TestCase):
    def test_check_value_matches_the_firmware_test(self):
        # The same literal line is parsed by firmware/test/uds_scan_test.cpp.
        rec = align.parse_record("Q,12,3456,1764900000123,F187,P,3,AABBCC*3373A1AF")
        self.assertIsNotNone(rec)
        self.assertEqual((rec.kind, rec.seq, rec.mono_ms, rec.unix_ms, rec.body), ("Q", 12, 3456, 1764900000123, "F187,P,3,AABBCC"))
        self.assertEqual(align.format_record("Q", 12, 3456, 1764900000123, "F187,P,3,AABBCC"),
                         "Q,12,3456,1764900000123,F187,P,3,AABBCC*3373A1AF\n")

    def test_damaged_and_partial_lines_are_discarded(self):
        good = align.format_record("K", 1, 2, 3, "F187,P,1,AA")
        bad_crc = good.replace("AA", "AB")
        self.assertIsNone(align.parse_record(bad_crc))
        self.assertIsNone(align.parse_record(good[:-5]))
        self.assertIsNone(align.parse_record(""))
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "SC00001.LOG"
            p.write_text(good + bad_crc + good + good[:20], encoding="latin-1")
            records, bad = align.read_logs([p])
        self.assertEqual(len(records), 2)
        self.assertEqual(bad, 2)  # the damaged line and the partial last record


class Notes(unittest.TestCase):
    def test_bare_times_use_the_date_and_tz(self):
        steps = align.parse_notes(NOTES.splitlines(), TZ, datetime.date(2026, 12, 5))
        self.assertEqual([s[0] - T0 for s in steps], [0, 20000, 40000])
        self.assertEqual(steps[1][1], "S2 side stand up")

    def test_iso_and_dated_times(self):
        steps = align.parse_notes(["2026-12-05T22:00:05Z a", "2026-12-05 14:01:00 b", "14:02 c"], TZ, datetime.date(2026, 12, 5))
        self.assertEqual([s[0] - T0 for s in steps], [5000, 60000, 120000])

    def test_bad_line(self):
        with self.assertRaises(ValueError):
            align.parse_notes(["no time here"], TZ, datetime.date(2026, 12, 5))


class Analysis(unittest.TestCase):
    def test_flags_the_switch_not_the_noise_or_constant(self):
        records = [align.parse_record(l) for l in log_text(scenario()).splitlines(True)]
        steps = align.parse_notes(NOTES.splitlines(), TZ, datetime.date(2026, 12, 5))
        result = align.analyse(align.series([r for r in records if r]), steps, window_s=3.0, last_step_s=20)
        self.assertEqual(result["0102"]["boundary"], ["S2 side stand up", "S2 side stand down"])
        self.assertEqual(result["0102"]["inside"], 0)
        self.assertEqual(result["F187"]["boundary"], [])
        self.assertEqual(result["F187"]["distinct"], 1)
        # The counter changes at every boundary too (it changes every second), but its inside-step noise is high.
        self.assertGreater(result["1005"]["inside"], 30)
        self.assertEqual(result["2001"]["boundary"], [])

    def test_report_ranks_quiet_candidates_first(self):
        records = [align.parse_record(l) for l in log_text(scenario()).splitlines(True)]
        steps = align.parse_notes(NOTES.splitlines(), TZ, datetime.date(2026, 12, 5))
        result = align.analyse(align.series([r for r in records if r]), steps, window_s=3.0, last_step_s=20)
        out = io.StringIO()
        rows = align.report(result, steps, out)
        self.assertEqual([d for d, _ in rows], ["0102", "1005"])
        self.assertIn("constant over the whole log (1): F187", out.getvalue())

    def test_command_line(self):
        with tempfile.TemporaryDirectory() as d:
            log = Path(d) / "SC00001.LOG"
            notes = Path(d) / "notes.txt"
            log.write_text(log_text(scenario()), encoding="latin-1")
            notes.write_text(NOTES, encoding="utf-8")
            buf = io.StringIO()
            with contextlib.redirect_stdout(buf):
                code = align.main(["--notes", str(notes), "--tz=-08:00", "--window-s", "3", "--last-step-s", "20", str(log)])
        self.assertEqual(code, 0)
        text = buf.getvalue()
        self.assertIn("0102\t", text)
        self.assertIn("S2 side stand up; S2 side stand down", text)

    def test_records_before_the_clock_was_set_are_stamped_from_the_offset(self):
        # Clock set at 25 s (the first 25 records have unix_ms 0), then a second boot with its own offset and no clock.
        lines = [align.format_record("H", 0, 0, 0, "x")]
        for t in range(1, 61):
            real = T0 + t * 1000 if t >= 25 else 0
            lines.append(align.format_record("K", t, t * 1000, real, "0102,P,1,%s" % ("01" if 30 <= t < 50 else "00")))
        lines.append(align.format_record("K", 0, 500, 0, "0102,P,1,00"))  # new boot (mono went back), never stamped
        recs = [align.parse_record(l) for l in lines]
        self.assertEqual(align.retro_stamp(recs), 25)
        self.assertEqual(recs[1].unix_ms, T0 + 1000)
        self.assertEqual(recs[24].unix_ms, T0 + 24000)
        self.assertEqual(recs[-1].unix_ms, 0)

    def test_command_line_with_late_clock(self):
        lines = [align.format_record("H", 0, 0, 0, "x")]
        for t in range(0, 61):
            real = T0 + t * 1000 if t >= 25 else 0
            lines.append(align.format_record("K", t + 1, t * 1000, real, "0102,P,1,%s" % ("01" if 20 <= t < 40 else "00")))
        with tempfile.TemporaryDirectory() as d:
            log, notes = Path(d) / "SC00001.LOG", Path(d) / "n.txt"
            log.write_text("".join(lines), encoding="latin-1")
            notes.write_text(NOTES, encoding="utf-8")
            buf = io.StringIO()
            with contextlib.redirect_stdout(buf):
                code = align.main(["--notes", str(notes), "--tz=-08:00", "--window-s", "3", "--last-step-s", "20", str(log)])
        self.assertEqual(code, 0)
        self.assertIn("stamped from the boot-relative offset", buf.getvalue())
        self.assertIn("0102	", buf.getvalue())

    def test_no_real_time_is_reported(self):
        with tempfile.TemporaryDirectory() as d:
            log = Path(d) / "SC00001.LOG"
            notes = Path(d) / "notes.txt"
            log.write_text(align.format_record("K", 1, 5, 0, "F187,P,1,AA"), encoding="latin-1")
            notes.write_text(NOTES, encoding="utf-8")
            err = io.StringIO()
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(err):
                code = align.main(["--notes", str(notes), "--tz=-08:00", str(log)])
        self.assertEqual(code, 2)
        self.assertIn("no record has a real time", err.getvalue())


if __name__ == "__main__":
    unittest.main()
