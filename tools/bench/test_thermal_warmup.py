import io
import os
import tempfile
import unittest

import thermal_warmup as tw


def run_board(board, **kw):
    buf = io.StringIO()
    with tempfile.TemporaryDirectory() as d:
        path = os.path.join(d, "w.csv")
        code = tw.run(board, path, out=lambda s="": print(s, file=buf), **kw)
        with open(path, encoding="utf-8") as f:
            rows = f.read().splitlines()
    return code, buf.getvalue(), rows


class WarmupTest(unittest.TestCase):
    def test_model_board_passes(self):
        board = tw.FakeThermalBoard()
        code, text, rows = run_board(board)
        self.assertEqual(code, 0, text)
        self.assertIn("RESULT: PASS", text)
        self.assertFalse(board.stress)
        self.assertEqual(rows[0], "elapsed_s,die_c,level,register,stress")
        self.assertGreater(len(rows), 20)

    def test_idle_above_38_ends_by_settling(self):
        board = tw.FakeThermalBoard(idle=41.5)
        code, text, _ = run_board(board)
        self.assertIn("back at its idle temperature", text)
        self.assertFalse(board.stress)
        self.assertEqual(code, 1)  # 41.5 C idle never earns the 80 % step (41.0 C): reported, not hidden
        self.assertIn("FAIL  recovered to at least 80 %", text)

    def test_board_that_never_gets_hot_fails_the_trip_check(self):
        board = tw.FakeThermalBoard(loaded=45.0)
        code, text, _ = run_board(board, limit_s=15 * 60)
        self.assertEqual(code, 1)
        self.assertIn("FAIL  trip at about 48.0", text)
        self.assertFalse(board.stress)

    def test_stress_is_stopped_on_error(self):
        class Boom(tw.FakeThermalBoard):
            def collect(self, seconds):
                if self.stress and self.t > 40:
                    raise RuntimeError("serial gone")
                return super().collect(seconds)

        board = Boom()
        with self.assertRaises(RuntimeError):
            run_board(board)
        self.assertFalse(board.stress)

    def test_only_allowed_commands_reach_the_board(self):
        g = tw.GuardedBoard(tw.FakeThermalBoard())
        for ok in ("thermal status", "thermal stress on", "thermal stress on 12", "thermal stress off"):
            g.command(ok)
        for bad in ("thermal sim 50.0", "restart", "thermal stress on 123x", "maint", "thermal status; restart"):
            with self.assertRaises(ValueError):
                g.command(bad)

    def test_wrong_image_is_refused(self):
        class NoStage2(tw.FakeThermalBoard):
            def command(self, text):
                super().command(text)
                self.out = [l.replace("table=stage2", "") for l in self.out]

        board = NoStage2()
        code, text, _ = run_board(board)
        self.assertEqual(code, 2)
        self.assertFalse(board.stress)

    def test_evaluate_catches_a_rise_and_a_bad_order(self):
        ev = [(10, {"level": "25", "temp_c": "48.1", "reason": "trip"}),
              (20, {"level": "41", "temp_c": "46.0", "reason": "recover"}),
              (30, {"level": "33", "temp_c": "46.9", "reason": "recover"})]
        samples = [(5, 47.9, 100, "0xFF", True), (10, 48.1, 25, "0x40", True), (20, 46.0, 41, "0x69", False)]
        checks = dict((n, ok) for n, ok, _ in tw.evaluate(samples, ev))
        self.assertTrue(checks["trip at about 48.0"])
        self.assertFalse(checks["recovery steps in order on falling temperature"])
        rising = [(5, 45.0, 25, "0x40", True), (10, 46.0, 41, "0x69", True)]
        checks = dict((n, ok) for n, ok, _ in tw.evaluate(rising, []))
        self.assertFalse(checks["level never rose while temperature rose"])

    def test_trip_check_needs_previous_sample_below_48(self):
        ev = [(10, {"level": "25", "temp_c": "48.2", "reason": "trip"})]
        samples = [(5, 48.3, 100, "0xFF", True)]
        self.assertFalse(dict((n, ok) for n, ok, _ in tw.evaluate(samples, ev))["trip at about 48.0"])


if __name__ == "__main__":
    unittest.main()
