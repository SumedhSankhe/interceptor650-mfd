"""Tests for phone_sim.py framing and packetisation (no network)."""
import os
import struct
import sys
import unittest

sys.path.insert(0, os.path.dirname(__file__))
import phone_sim as m  # noqa: E402


class Framing(unittest.TestCase):
    def test_envelope_round_trip(self):
        pkt = m.envelope([(0x06, 0x04, b"\xA2"), (0x08, 0x00, bytes(128))], seq=7)
        self.assertEqual(struct.unpack(">H", pkt[:2])[0], len(pkt))  # outer length, as envelope_valid checks
        self.assertEqual(pkt[12:16], m.MAGIC)
        self.assertEqual(pkt[16], 7)
        self.assertEqual(m.segments_of(pkt), [(0x06, 0x04, b"\xA2"), (0x08, 0x00, bytes(128))])

    def test_truncated_segment_dropped(self):
        pkt = m.envelope([(0x06, 0x04, b"\xA2"), (0x05, 0x01, b"abcdef")], seq=1)[:-2]
        self.assertEqual(m.segments_of(pkt), [(0x06, 0x04, b"\xA2")])

    def test_rsa_round_trip(self):
        # small textbook key: p=61, q=53 is too small for PKCS#1; use a 512-bit pair built from known primes
        p = 0xF7E75FDC469067FFDC4E847C51F452DF
        q = 0xE85CED54AF57E53E092113E62F436F4F
        n, e = p * q, 65537
        d = pow(e, -1, (p - 1) * (q - 1))
        mod = n.to_bytes(32, "big")
        c = m.rsa_pkcs1v15_encrypt(mod, e.to_bytes(3, "big"), b"RE_V2")
        em = pow(int.from_bytes(c, "big"), d, n).to_bytes(32, "big")
        self.assertEqual(em[:2], b"\x00\x02")
        self.assertEqual(em[em.index(b"\x00", 2) + 1:], b"RE_V2")


class Video(unittest.TestCase):
    STREAM = (b"\x00\x00\x00\x01\x67sps" + b"\x00\x00\x00\x01\x68pps" + b"\x00\x00\x01\x65" + b"\x5A" * 3000
              + b"\x00\x00\x01\x41" + b"\x11" * 100)

    def test_access_units(self):
        units = m.access_units(self.STREAM)
        self.assertEqual([[n[0] & 0x1F for n in u] for u in units], [[7, 8, 5], [1]])

    def test_rtp_fu_a_and_marker(self):
        unit = m.access_units(self.STREAM)[0]
        pkts, seq = m.rtp_packets(unit, 65534, 0, 1, mtu=1400)
        self.assertEqual(seq, 65534 + len(pkts))
        markers = [p[1] >> 7 for p in pkts]
        self.assertEqual(markers, [0] * (len(pkts) - 1) + [1])  # marker only on the picture's last packet
        self.assertTrue(all(p[1] & 0x7F == 96 for p in pkts))
        fu = [p[12:] for p in pkts if p[12] & 0x1F == 28]
        self.assertTrue(fu[0][1] & 0x80 and fu[-1][1] & 0x40)  # start and end bits
        rebuilt = bytes([(fu[0][0] & 0xE0) | (fu[0][1] & 0x1F)]) + b"".join(f[2:] for f in fu)
        self.assertEqual(rebuilt, unit[2])
        self.assertTrue(all(len(p) <= 12 + 1400 for p in pkts))


if __name__ == "__main__":
    unittest.main()
