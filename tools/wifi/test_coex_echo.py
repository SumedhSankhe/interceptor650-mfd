import socket
import time
import unittest

from coex_echo import FRAME_BYTES, Echo, frames


def recv_exact(sock, count):
    data = bytearray()
    while len(data) < count:
        part = sock.recv(count - len(data))
        if not part:
            raise ConnectionError("closed")
        data.extend(part)
    return bytes(data)


class EchoTest(unittest.TestCase):
    def setUp(self):
        self.lines = []
        self.echo = Echo("127.0.0.1", 0, self.lines.append, allow_loopback=True)
        self.echo.start()

    def tearDown(self):
        self.echo.stop()

    def connect(self):
        sock = socket.create_connection(("127.0.0.1", self.echo.port), timeout=3)
        self.addCleanup(sock.close)
        return sock

    def wait_for(self, predicate):
        deadline = time.monotonic() + 3
        while not predicate():
            if time.monotonic() > deadline:
                self.fail("timed out; log: %r" % self.lines)
            time.sleep(0.01)

    def test_returns_frames_unchanged_and_counts(self):
        sock = self.connect()
        for seq in (1, 2, 4):
            out = frames.build("W", seq, FRAME_BYTES)
            sock.sendall(out)
            self.assertEqual(recv_exact(sock, FRAME_BYTES), out)
        bad = bytearray(frames.build("W", 5, FRAME_BYTES))
        bad[-1] ^= 1
        sock.sendall(bad)
        self.assertEqual(recv_exact(sock, FRAME_BYTES), bytes(bad))  # echoed even when corrupt
        self.wait_for(lambda: self.echo.echoed == 4)
        self.assertEqual((self.echo.echoed, self.echo.ok, self.echo.corrupt, self.echo.missing), (4, 3, 1, 1))

    def test_split_and_coalesced_writes(self):
        sock = self.connect()
        a, b = frames.build("W", 1, FRAME_BYTES), frames.build("W", 2, FRAME_BYTES)
        sock.sendall(a[:7])
        time.sleep(0.05)
        sock.sendall(a[7:] + b)
        self.assertEqual(recv_exact(sock, 2 * FRAME_BYTES), a + b)
        self.assertEqual(self.echo.ok, 2)

    def test_other_kind_is_corrupt(self):
        sock = self.connect()
        sock.sendall(frames.build("B", 1, FRAME_BYTES))
        recv_exact(sock, FRAME_BYTES)
        self.assertEqual((self.echo.ok, self.echo.corrupt), (0, 1))

    def test_new_connection_replaces_old(self):
        first = self.connect()
        first.sendall(frames.build("W", 1, FRAME_BYTES))
        recv_exact(first, FRAME_BYTES)
        second = self.connect()
        self.wait_for(lambda: self.echo.connects == 2)
        second.sendall(frames.build("W", 2, FRAME_BYTES))
        recv_exact(second, FRAME_BYTES)
        self.wait_for(lambda: self.echo.closes >= 1)
        self.assertEqual((self.echo.ok, self.echo.missing), (2, 0))
        self.assertTrue(any("event=replaced" in line for line in self.lines))

    def test_rejects_loopback_and_public_by_default(self):
        with self.assertRaises(ValueError):
            Echo("127.0.0.1", 0, print)
        with self.assertRaises(ValueError):
            Echo("8.8.8.8", 0, print)


if __name__ == "__main__":
    unittest.main()
