from unittest import TestCase

import frames

# The same vectors are asserted against the firmware C implementation in
# firmware/waveshare/test/ble_frames_test.c.
VECTORS = {
    ("B", 1, 12): "42000000012e190097183756",
    ("N", 7, 20): "4e0000000708000000393d5c7b9ab9d8f7163554",
    ("c", 0x01020304, 8): "6301020304c5e487",
    ("K", 300, 5): "4b0000012c",
}


class FrameTest(TestCase):
    def test_vectors(self):
        for (kind, seq, size), expected in VECTORS.items():
            self.assertEqual(frames.build(kind, seq, size).hex(), expected)
            self.assertEqual(frames.check(bytes.fromhex(expected)), (kind, seq))

    def test_every_single_byte_corruption_is_detected(self):
        for kind, size in (("B", 12), ("N", 20), ("c", 244), ("S", 512)):
            frame = frames.build(kind, 0xFFFFFFFE, size)
            for index in range(5, size):
                damaged = bytearray(frame)
                damaged[index] ^= 0x01
                self.assertIsNone(frames.check(bytes(damaged)), (kind, index))

    def test_header_damage_changes_the_identity_or_fails(self):
        frame = bytearray(frames.build("N", 41, 20))
        frame[4] ^= 0x01  # A different sequence no longer matches the body.
        self.assertIsNone(frames.check(bytes(frame)))

    def test_bounds_and_kind(self):
        self.assertIsNone(frames.check(b"K\x00\x00\x00"))
        self.assertIsNone(frames.check(bytes(frames.FRAME_MAX + 1)))
        self.assertIsNone(frames.check(b"1\x00\x00\x00\x01"))
        self.assertEqual(frames.check(frames.build("S", 9, frames.FRAME_MAX)), ("S", 9))

    def test_echo_differs_from_request_in_every_body_byte(self):
        request, echo = frames.build("C", 77, 244), frames.build("c", 77, 244)
        self.assertTrue(all(a ^ b == 0x5A for a, b in zip(request[5:], echo[5:])))
        self.assertEqual(request[1:5], echo[1:5])


class TrackerTest(TestCase):
    def feed(self, sequence):
        tracker = frames.Tracker()
        for index, item in enumerate(sequence):
            tracker.add(item is not None, item or 0, 20, 1000 * (index + 1))
        return tracker

    def test_ordered_stream_is_clean(self):
        tracker = self.feed([5, 6, 7, 8])
        self.assertTrue(tracker.clean())
        self.assertEqual((tracker.count, tracker.bytes, tracker.min_gap_us, tracker.max_gap_us),
                         (4, 80, 1000, 1000))

    def test_loss_duplicate_reorder_and_corruption_are_separate(self):
        tracker = self.feed([1, 2, 5, 5, 4, None, 6])
        self.assertEqual((tracker.count, tracker.missing, tracker.duplicate, tracker.reordered,
                          tracker.corrupt), (4, 2, 1, 1, 1))
        self.assertFalse(tracker.clean())

    def test_rejected_frames_do_not_move_the_sequence(self):
        tracker = self.feed([10, None, 9, 10, 11])
        self.assertEqual((tracker.last, tracker.missing, tracker.count), (11, 0, 2))


class TextExchangeTest(TestCase):
    def test_vectors(self):
        self.assertEqual(frames.elm_request(0x2A, 3), b"Q0000002A03\r")
        self.assertEqual(frames.elm_response(0x2A, 3), b"R0000002A C5 E4 03\r\r>")
        self.assertEqual(len(frames.elm_response(1, frames.ELM_MAX_DATA)), frames.ELM_TEXT_MAX)

    def test_request_round_trip_and_rejection(self):
        self.assertEqual(frames.elm_parse_request(frames.elm_request(0xDEADBEEF, 64)), (0xDEADBEEF, 64))
        for bad in (b"Q0000002A03", b"Q0000002a03\r", b"X0000002A03\r", b"Q0000002A00\r",
                    b"Q0000002A41\r", b"Q0000002A03\r\r", b"Q000 002A03\r", b""):
            self.assertIsNone(frames.elm_parse_request(bad), bad)

    def test_reply_split_at_every_boundary(self):
        reply = frames.elm_response(123456, 8)
        for cut in range(1, len(reply)):
            assembler = frames.Assembler()
            self.assertEqual(assembler.feed(reply[:cut]), 0)
            self.assertEqual(assembler.feed(reply[cut:]), 1)
            self.assertEqual(assembler.text, reply)

    def test_default_chunks_reassemble(self):
        reply = frames.elm_response(9, 64)
        pieces = frames.chunks(reply)
        self.assertTrue(all(len(piece) <= frames.CHUNK for piece in pieces))
        assembler = frames.Assembler()
        self.assertEqual([assembler.feed(piece) for piece in pieces], [0] * (len(pieces) - 1) + [1])

    def test_prompt_alone_and_truncated_reply(self):
        assembler = frames.Assembler()
        self.assertEqual(assembler.feed(b">"), 1)
        assembler = frames.Assembler()
        self.assertEqual(assembler.feed(frames.elm_response(5, 8)[:-1]), 0)  # Still waiting.

    def test_overflow_is_bounded_and_sticky(self):
        assembler = frames.Assembler()
        self.assertEqual(assembler.feed(b"A" * frames.ELM_TEXT_MAX), 0)
        self.assertEqual(assembler.feed(b">"), -1)
        self.assertEqual(assembler.feed(b""), -1)
        self.assertLessEqual(len(assembler.text), frames.ELM_TEXT_MAX)

    def test_data_after_or_inside_the_prompt_is_rejected(self):
        assembler = frames.Assembler()
        self.assertEqual(assembler.feed(b"R>X"), -1)
        assembler = frames.Assembler()
        self.assertEqual(assembler.feed(b"R\r>"), 1)
        self.assertEqual(assembler.feed(b"late"), -1)
