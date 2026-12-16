import io
import contextlib
import unittest

import thermal_sweep as ts


class SweepTest(unittest.TestCase):
    def run_board(self, board):
        buf = io.StringIO()
        rows, passed = ts.run_sweep(board, out=lambda s="": print(s, file=buf))
        return rows, passed, buf.getvalue()

    def test_good_board_passes_every_step(self):
        rows, passed, text = self.run_board(ts.FakeBoard())
        self.assertTrue(passed, text)
        self.assertEqual(len(rows), len(ts.SEQUENCE))
        self.assertIn("PASS step  3 sim  60.0", text)

    def test_board_that_lowers_on_a_rise_fails(self):
        rows, passed, text = self.run_board(ts.FakeBoard(hold_bug=True))
        self.assertFalse(passed)
        self.assertIn("FAIL", text)

    def test_sim_is_switched_off_at_the_end(self):
        board = ts.FakeBoard()
        self.run_board(board)
        self.assertIsNone(board.sim)

    def test_sequence_covers_the_spec_points(self):
        temps = [s.temp_c for s in ts.SEQUENCE]
        for t in (60.0, 57.5, 55.0, 52.5, 50.0, 47.5, 45.0, 42.5, 35.0, 34.9):
            self.assertIn(t, temps)
        self.assertEqual([s.level for s in ts.SEQUENCE if s.temp_c == 42.5], [80])
        self.assertEqual(ts.SEQUENCE[-1].reason, "trip")

    def test_register_mapping(self):
        self.assertEqual(ts.register_for_percent(25), 0x40)
        self.assertEqual(ts.register_for_percent(100), 0xFF)

    def test_dry_run_main_exits_zero(self):
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(ts.main(["--dry-run"]), 0)


if __name__ == "__main__":
    unittest.main()
