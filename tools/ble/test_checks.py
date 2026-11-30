from unittest import TestCase

import checks
import frames


class BatchTest(TestCase):
    COMPLETE = ["op=c kind=C seq=1 size=20 ok=1 rtt_us=90 first_us=0",
                "batch=c kind=C bytes=20 attempts=2 ok=2 corrupt=0 timeouts=0 elapsed_us=500", "done=0"]

    def test_complete_batch(self):
        self.assertEqual(checks.check_batch(self.COMPLETE)["ok"], "2")

    def test_partial_batch_is_a_failure(self):
        lines = ["batch=c kind=C bytes=20 attempts=2 ok=1 corrupt=0 timeouts=1 elapsed_us=500", "done=-1"]
        with self.assertRaises(RuntimeError):
            checks.check_batch(lines)

    def test_corruption_is_a_failure_even_when_counts_match(self):
        lines = ["batch=r kind=R bytes=20 attempts=2 ok=2 corrupt=1 timeouts=0 elapsed_us=500"]
        with self.assertRaises(RuntimeError):
            checks.check_batch(lines)

    def test_injected_fault_must_be_observed(self):
        blocked = ["batch=e kind=E bytes=8 attempts=2 ok=0 corrupt=0 timeouts=2 elapsed_us=4000000"]
        checks.check_batch(blocked, expect=False)
        with self.assertRaises(RuntimeError):
            checks.check_batch(self.COMPLETE, expect=False)

    def test_refused_command_is_not_a_pass(self):
        with self.assertRaises(RuntimeError):
            checks.check_batch(["not_subscribed=1 secured=1", "done=259"])

    def test_interrupted_batch_is_returned_unjudged(self):
        lines = ["batch=t kind=S bytes=244 attempts=287 ok=287 corrupt=0 timeouts=0 elapsed_us=4668464"]
        self.assertEqual(checks.check_batch(lines, expect=None)["attempts"], "287")


class DeliveryTest(TestCase):
    CLEAN = {"count": 30, "missing": 0, "duplicate": 0, "reordered": 0, "corrupt": 0}

    def test_board_counters(self):
        self.assertIs(checks.require_clean({"B": self.CLEAN}, "B", 30), self.CLEAN)
        for damage in ("missing", "duplicate", "reordered", "corrupt"):
            with self.assertRaises(RuntimeError):
                checks.require_clean({"B": dict(self.CLEAN, **{damage: 1})}, "B")
        with self.assertRaises(RuntimeError):
            checks.require_clean({"B": self.CLEAN}, "B", 31)
        with self.assertRaises(RuntimeError):
            checks.require_clean({}, "B")

    def test_host_trackers(self):
        tracker = frames.Tracker()
        for seq in (1, 2, 3):
            tracker.add(True, seq, 12, seq * 1000)
        self.assertIs(checks.require_tracker({"B": tracker}, "B", 3), tracker)
        with self.assertRaises(RuntimeError):
            checks.require_tracker({"B": tracker}, "B", 4)
        tracker.add(True, 5, 12, 5000)
        with self.assertRaises(RuntimeError):
            checks.require_tracker({"B": tracker}, "B")
        self.assertIn("missing=1", checks.tracker_text("B", tracker))


class HelperTest(TestCase):
    def test_session_identifiers(self):
        first, second = checks.session_uuids(), checks.session_uuids()
        self.assertNotEqual(first["service"], second["service"])
        for index, name in enumerate(checks.UUID_NAMES):
            self.assertEqual(first[name].int >> 96 & 0xFFFF, index)
            self.assertEqual(first[name].int & ~(0xFFFF << 96), first["service"].int)

    def test_passkey_shape(self):
        for _ in range(50):
            self.assertRegex(checks.new_passkey(), r"^\d{6}$")

    def test_statistics(self):
        self.assertEqual(checks.percentile(list(range(1, 101)), 0.95), 95)
        self.assertEqual(checks.summarize([5, 1, 9]), (5, 9, 9))
        self.assertIn("ok=0", checks.timing_text("c", "C", 20, 3, [], 10))
        self.assertEqual(checks.fields("a=1 b=x=y junk")["b"], "x=y")
