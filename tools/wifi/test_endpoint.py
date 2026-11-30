import struct
from unittest.mock import Mock
import unittest

from endpoint import Endpoint, expected, read_exact


def frame(seq, size):
    return struct.pack("!I", seq) + bytes((seq + i * 31) % 256 for i in range(4, size))


class ProtocolTest(unittest.TestCase):
    def test_integrity_and_sequence(self):
        endpoint = Endpoint("192.0.2.1")
        data = frame(10, 512)
        self.assertEqual(endpoint.reply(data), bytes(b ^ 0x5a for b in data))
        endpoint.reply(data)
        self.assertEqual(endpoint.reordered, 1)
        with self.assertRaises(ValueError):
            endpoint.reply(data[:-1] + bytes([data[-1] ^ 1]))
        self.assertEqual(endpoint.bad, 1)

    def test_navigation_fixture(self):
        data = bytearray(frame(9, 96))
        data[4:7] = struct.pack("!BH", 2, 59)
        self.assertEqual(expected(data), 9)
        data[6] ^= 1
        with self.assertRaises(ValueError):
            expected(data)

    def test_frame_bounds(self):
        for size in (7, 32769):
            with self.assertRaises(ValueError):
                expected(frame(1, size))

    def test_interface_scope(self):
        for address in ("0.0.0.0", "224.0.0.1", "8.8.8.8", "127.0.0.1"):
            with self.assertRaises(ValueError):
                Endpoint(address)

    def test_short_frame(self):
        reader = Mock()
        reader.recv.side_effect = [b'a', b'']
        with self.assertRaises(ValueError):
            read_exact(reader, 2)
