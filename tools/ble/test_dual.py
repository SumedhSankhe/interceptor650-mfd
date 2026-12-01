"""Host tests for the concurrent BLE bench: framing additions, identifiers, analysis and export rules."""
import datetime
import json
import tempfile
from pathlib import Path
from unittest import TestCase

import dual_export
import dual_summary
import frames

# The same vectors are asserted against the firmware in firmware/waveshare/test/ble_frames_test.c.
METRIC_VECTORS = {
    (1, frames.METRIC_BATTERY): b"R00000001 2E 19\r\r>",
    (0x1234, frames.METRIC_OIL): b"R00001234 9B\r\r>",
    (77, frames.METRIC_INTAKE): b"R0000004D 4D\r\r>",
    (9001, frames.METRIC_RPM): b"R00002329 00 04\r\r>",
    (5, frames.METRIC_UNSUPPORTED): b"R00000005 ?\r\r>",
    (6, frames.METRIC_UNAVAILABLE): b"R00000006 NA\r\r>",
}


class MetricTest(TestCase):
    def test_vectors_and_round_trip(self):
        for (seq, metric), reply in METRIC_VECTORS.items():
            self.assertEqual(frames.metric_response(seq, metric), reply)
            self.assertEqual(frames.metric_parse_request(frames.metric_request(seq, metric)), (seq, metric))

    def test_values_are_the_documented_synthetic_encodings(self):
        self.assertEqual(frames.metric_value(1, frames.METRIC_BATTERY), 11801)
        self.assertEqual(frames.metric_value(9001, frames.METRIC_RPM), 1)
        self.assertEqual(frames.metric_value(3, frames.METRIC_UNSUPPORTED), 0)

    def test_rejects_unknown_and_malformed_requests(self):
        for text in (b"M0000000107\r", b"M0000000100\r", b"M000000010a\r", b"Q0000000101\r", b"M00000001\r"):
            self.assertIsNone(frames.metric_parse_request(text))

    def test_reply_assembles_from_small_chunks(self):
        reply = frames.metric_response(42, frames.METRIC_RPM)
        assembler = frames.Assembler()
        results = [assembler.feed(chunk) for chunk in frames.chunks(reply, 3)]
        self.assertEqual(results[-1], 1)
        self.assertEqual(assembler.text, reply)

    def test_truncated_reply_never_completes(self):
        assembler = frames.Assembler()
        self.assertTrue(all(assembler.feed(c) == 0 for c in frames.chunks(frames.metric_response(1, 1)[:-1])))


class CurrentTimeTest(TestCase):
    def test_vector_matches_firmware(self):
        moment = datetime.datetime(2026, 11, 30, 21, 30, 47)
        self.assertEqual(frames.ctime_encode(moment, 128).hex(), "ea070b1e151e2f018000")


class IdentifierTest(TestCase):
    def test_session_identifiers_share_a_base_and_select_by_index(self):
        import dual_ids as dual
        ids = dual.dual_uuids()
        self.assertEqual(len(ids), len(dual.NAMES))
        values = [ids[name].int for name in dual.NAMES]
        bases = {v & ~(0xFFFF << 96) for v in values}
        self.assertEqual(len(bases), 1)
        self.assertEqual([(v >> 96) & 0xFFFF for v in values], list(range(len(dual.NAMES))))
        self.assertNotEqual(dual.dual_uuids()["service"], ids["service"])


def op(t, batch, ok="1"):
    return dict(t_us=str(t), batch_index=batch, ok=ok, rtt_us="1000")


class CadenceTest(TestCase):
    def test_on_time_batches_have_no_missed_slots(self):
        ops = [op(i * 200_000, 0) for i in range(5)] + [op(1_010_000 + i * 200_000, 1) for i in range(5)]
        result = dual_summary.board_cadence(ops, 200_000)
        self.assertEqual(result["missed"], 0)
        self.assertEqual(result["boundary_slip_us"]["max"], 10_000)

    def test_overrun_counts_missed_slots_within_a_batch(self):
        # 10 Hz requested, each exchange takes 150 ms: starts drift later every slot.
        ops = [op(i * 150_000, 0) for i in range(10)]
        result = dual_summary.board_cadence(ops, 100_000)
        self.assertGreater(result["missed"], 0)
        self.assertLess(result["achieved_hz"], 7)

    def test_a_stall_between_batches_is_missed_slots(self):
        ops = [op(0, 0), op(100_000, 0), op(500_000, 1), op(600_000, 1)]
        self.assertEqual(dual_summary.board_cadence(ops, 100_000)["missed"], 3)

    def test_a_lost_log_line_is_not_a_missed_slot(self):
        # Sequence 3 of a 5 Hz batch never reached the host log; the board started it on time.
        ops = [dict(op(i * 200_000, 0), seq=str(i + 1)) for i in range(6) if i != 2]
        result = dual_summary.board_cadence(ops, 200_000, batch_attempts=6)
        self.assertEqual(result["missed"], 0)
        self.assertEqual(result["lost_lines"], 1)
        self.assertEqual(result["attempts"], 6)
        self.assertEqual(result["slot_deficit"], 0)

    def test_clock_parsing_handles_both_formats(self):
        self.assertEqual(dual_summary.clock_minutes("13:30", False), 13 * 60 + 30)
        self.assertEqual(dual_summary.clock_minutes("1:30 PM", True), 13 * 60 + 30)
        self.assertEqual(dual_summary.clock_minutes("12:05 AM", True), 5)
        self.assertIsNone(dual_summary.clock_minutes("--:--", False))

    def test_slope(self):
        self.assertAlmostEqual(dual_summary.slope_per_minute([(0, 100), (1, 90), (2, 80)]), -10)
        self.assertEqual(dual_summary.slope_per_minute([(0, 5), (1, 5), (2, 5)]), 0)


class ExportTest(TestCase):
    def test_categorical_allowlist(self):
        self.assertEqual(dual_export.clean("ln", "obd"), "obd")
        self.assertEqual(dual_export.clean("segment", "stress_1#2"), "stress_1_repeat2")
        for key, value in (("ln", "bluetooth"), ("kind", "ab"), ("state", "secret"), ("error", "Key 1234"),
                           ("free", "12ab"), ("check", "Bad Name")):
            with self.assertRaises(ValueError):
                dual_export.clean(key, value)

    def test_capture_round_trip_contains_no_label_text_or_host_time(self):
        records = [
            dict(ms=1, phase="setup", tag="bleq", text="state=boot us=1 free=10 min=9 largest=8 dfree=7 dmin=6 "
                 "dlargest=5 psram=4 psmin=3 pslargest=2", h=1796074247.0),
            dict(ms=2, phase="workload", tag="host", text="host_test=concurrent_1hz hz=1 seconds=3 obd=1 phone=1 begin=1",
                 h=1796074248.0),
            dict(ms=3, phase="workload", tag="bench", text="tick=0 design=0 mode=0 us=1000000 rtc=7 layout=0 free=1 "
                 "min=1 largest=1 psram=1 psmin=1 pslargest=1 reset=1 labels=|13:30|SECRET LABEL|MOCK / COOL",
                 h=1796074249.0),
            dict(ms=4, phase="workload", tag="example", text="refresh_ms=50 pixels=217156", h=1796074249.1),
            dict(ms=5, phase="workload", tag="host", text="host_check=concurrent_1hz_obd_poll pass=1 attempts=3 ok=3",
                 h=1796074250.0),
        ]
        with tempfile.TemporaryDirectory() as directory:
            capture = Path(directory) / "capture.jsonl"
            capture.write_text("\n".join(json.dumps(r) for r in records), encoding="utf8")
            out = Path(directory) / "out"
            import sys
            argv = sys.argv
            sys.argv = ["dual_export", str(out), "unit=" + str(capture)]
            try:
                dual_export.main()
            finally:
                sys.argv = argv
            text = "".join(path.read_text(encoding="ascii") for path in out.glob("*.csv"))
        self.assertNotIn("SECRET", text)
        self.assertNotIn("1796074", text)
        self.assertIn("concurrent_1hz_obd_poll", text)
        self.assertIn(",810,0", text)  # Clock minutes 13:30 and zero offset from host UTC in UTC-8.
