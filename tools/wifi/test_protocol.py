from unittest import TestCase
from unittest.mock import Mock, call, patch

from protocol import batch, join


class BatchTest(TestCase):
    def test_partial_transfer_has_no_unbounded_retry(self):
        board = Mock()
        board.cmd.return_value = ["batch=U bytes=32 attempts=2 ok=1 corrupt=0 elapsed_us=500"]
        with self.assertRaises(RuntimeError):
            batch(board, "U", 32, 2)
        board.cmd.assert_called_once_with("tx U 32 2")

    def test_injected_loss_must_be_observed(self):
        board = Mock()
        board.cmd.return_value = ["batch=U bytes=32 attempts=2 ok=0 corrupt=0 elapsed_us=500"]
        batch(board, "U", 32, 2, expect=False)
        board.cmd.return_value = ["batch=U bytes=32 attempts=2 ok=2 corrupt=0 elapsed_us=500"]
        with self.assertRaises(RuntimeError):
            batch(board, "U", 32, 2, expect=False)

    def test_shutdown_before_transfer_is_not_a_pass(self):
        board = Mock()
        board.cmd.return_value = ["done=259"]
        with self.assertRaises(RuntimeError):
            batch(board, "T", 32, 1)


class AssociationTest(TestCase):
    @patch("protocol.time.sleep")
    def test_retry_requires_fresh_authorized_scan(self, delay):
        board = Mock()
        board.cmd.side_effect = [RuntimeError(), [], []]
        join(board)
        self.assertEqual(board.cmd.call_args_list, [call("join"), call("scan"), call("join")])

    @patch("protocol.time.sleep")
    def test_retries_are_bounded(self, delay):
        board = Mock()
        board.cmd.side_effect = [RuntimeError(), [], RuntimeError(), [], RuntimeError()]
        with self.assertRaises(RuntimeError):
            join(board)
        self.assertEqual(board.cmd.call_count, 5)
