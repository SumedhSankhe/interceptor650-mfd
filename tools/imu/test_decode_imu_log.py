"""Tests for decode_imu_log.py (#150). Run: python3 -m unittest discover -s tools/imu -p "test_*.py"

The golden block is the same byte string firmware/test/imu_log_test.cpp checks the C++ encoder against, so the board's
writer and this decoder are tied to one definition. No sensor data is involved: every value here is made up.
"""
import os
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import decode_imu_log as d  # noqa: E402

GOLDEN_BLOCK = bytes.fromhex(
    "A503000004030201100000FFFFFF0019070100FEFF0300FCFF0500FAFF0010000000F02000E0FF0000FF7F008000000000000001007B42")

HEADER = (
    "mfd_imu_log=1\nsensor=QMI8658\naddress=0x6a\nwho_am_i=0x05\nrevision=0x7c\nacc_range_g=8\nacc_lsb_per_g=4096\n"
    "gyr_range_dps=1024\ngyr_lsb_per_dps=32\ntemperature_lsb_per_c=256\nodr_hz=125\nctrl1=0x60\nctrl2=0x26\n"
    "ctrl3=0x66\nctrl5=0x00\nctrl7=0x03\nconfig_verified=1\nblock_samples=25\nsample_bytes=12\n"
    "sample_order=ax,ay,az,gx,gy,gz\nsample_type=i16le\naxes=sensor_frame,mounting_not_calibrated\napp=test\n"
    "data=blocks\n"
).encode("ascii")


def encode_block(seq, samples, host_ms=1000, ts_first=0, ts_last=0, temperature=0x1900, lost=0):
    b = bytearray([0xA5, len(samples)]) + struct.pack("<HI", seq & 0xFFFF, host_ms)
    b += ts_first.to_bytes(3, "little") + ts_last.to_bytes(3, "little") + struct.pack("<h", temperature) + bytes([lost])
    for s in samples:
        b += struct.pack("<6h", *s)
    b += struct.pack("<H", d.crc16(bytes(b)))
    return bytes(b)


def block_of(seq, n=25, **kw):
    return encode_block(seq, [(seq % 1000, -(seq % 1000), 4096, 0, 0, 0)] * n, **kw)


class CrcTest(unittest.TestCase):
    def test_check_value(self):
        self.assertEqual(d.crc16(b"123456789"), 0x29B1)


class GoldenTest(unittest.TestCase):
    def test_golden_block_decodes(self):
        log = d.parse(HEADER + GOLDEN_BLOCK)
        self.assertEqual(len(log.blocks), 1)
        b = log.blocks[0]
        self.assertEqual((b.seq, b.count, b.host_ms, b.ts_first, b.ts_last, b.temperature, b.lost),
                         (0, 3, 0x01020304, 0x10, 0xFFFFFF, 0x1900, 7))
        self.assertEqual(b.samples, [(1, -2, 3, -4, 5, -6), (4096, 0, -4096, 32, -32, 0), (32767, -32768, 0, 0, 0, 1)])
        self.assertEqual((log.bad_bytes, log.seq_gaps, log.lost_samples), (0, 0, 7))

    def test_golden_block_matches_independent_encoder(self):
        rebuilt = encode_block(0, [(1, -2, 3, -4, 5, -6), (4096, 0, -4096, 32, -32, 0), (32767, -32768, 0, 0, 0, 1)],
                               host_ms=0x01020304, ts_first=0x10, ts_last=0xFFFFFF, lost=7)
        self.assertEqual(rebuilt, GOLDEN_BLOCK)


class ParseTest(unittest.TestCase):
    def test_header_fields_and_scale(self):
        log = d.parse(HEADER)
        self.assertEqual((log.acc_lsb_per_g, log.gyr_lsb_per_dps, log.temperature_lsb_per_c), (4096, 32, 256))
        self.assertEqual(log.header["address"], "0x6a")
        self.assertEqual(log.blocks, [])

    def test_bad_headers(self):
        with self.assertRaises(d.FormatError):
            d.parse(b"not an imu file\n")
        with self.assertRaises(d.FormatError):
            d.parse(HEADER.replace(b"mfd_imu_log=1", b"mfd_imu_log=2"))
        with self.assertRaises(d.FormatError):
            d.parse(HEADER.replace(b"acc_lsb_per_g=4096\n", b""))
        with self.assertRaises(d.FormatError):
            d.parse(HEADER.replace(b"sample_bytes=12", b"sample_bytes=14"))

    def test_clean_file_with_partial_last_block(self):
        data = HEADER + block_of(0) + block_of(1) + block_of(2, n=10)
        log = d.parse(data)
        self.assertEqual([b.count for b in log.blocks], [25, 25, 10])
        self.assertEqual((log.bad_bytes, log.bad_regions, log.seq_gaps, log.missing_blocks), (0, 0, 0, 0))

    def test_corrupt_block_is_skipped_and_the_gap_reported(self):
        bad = bytearray(block_of(1))
        bad[40] ^= 0x10
        log = d.parse(HEADER + block_of(0) + bytes(bad) + block_of(2))
        self.assertEqual([b.seq for b in log.blocks], [0, 2])
        self.assertEqual(log.bad_regions, 1)
        self.assertEqual(log.bad_bytes, len(bad))
        self.assertEqual((log.seq_gaps, log.missing_blocks), (1, 1))

    def test_truncated_tail_is_counted(self):
        log = d.parse(HEADER + block_of(0) + block_of(1)[:100])
        self.assertEqual(len(log.blocks), 1)
        self.assertEqual((log.bad_bytes, log.bad_regions), (100, 1))

    def test_sequence_wraps_at_65536(self):
        log = d.parse(HEADER + block_of(65535) + block_of(65536) + block_of(65537))
        self.assertEqual([b.seq for b in log.blocks], [65535, 0, 1])
        self.assertEqual(log.seq_gaps, 0)

    def test_lost_samples_summed(self):
        log = d.parse(HEADER + block_of(0, lost=3) + block_of(1) + block_of(2, lost=255))
        self.assertEqual(log.lost_samples, 258)

    def test_sync_byte_inside_data_does_not_derail_resync(self):
        # A damaged block whose payload contains 0xA5: resync must still find the next real block.
        inner = encode_block(1, [(-0x5A5B, 0xA5, 0xA5, 0xA5, 0xA5, 0xA5)])
        damaged = bytearray(inner)
        damaged[-1] ^= 0xFF
        log = d.parse(HEADER + block_of(0) + bytes(damaged) + block_of(2))
        self.assertEqual([b.seq for b in log.blocks], [0, 2])


PAIRED_HEADER = HEADER.replace(b"app=test\n", b"app=test\nboot_id=1a2b3c4d\ntext_log=LOG00049.TXT\n")


def run_block(seq, ts_first, span, n=25, host_ms=None):
    """A block of n samples whose first and last sensor timestamps are span counts apart (n - 1 for a clean block)."""
    return block_of(seq, n=n, host_ms=1000 + 226 * seq if host_ms is None else host_ms,
                    ts_first=ts_first & 0xFFFFFF, ts_last=(ts_first + span) & 0xFFFFFF)


class PairingHeaderTest(unittest.TestCase):
    """ADR-019: boot_id= and text_log= are additive header keys; files without them still decode."""

    def test_paired_header_is_read(self):
        log = d.parse(PAIRED_HEADER + block_of(0))
        self.assertEqual((log.boot_id, log.text_log), ("1a2b3c4d", "LOG00049.TXT"))
        self.assertEqual(log.header["mfd_imu_log"], "1")  # no version bump
        self.assertIn("boot_id 1a2b3c4d  text_log LOG00049.TXT", d.summary(log))

    def test_old_header_still_decodes(self):
        log = d.parse(HEADER + block_of(0))
        self.assertEqual((log.boot_id, log.text_log), (None, None))
        self.assertIn("boot_id (not in this file)  text_log (not in this file)", d.summary(log))


class JumpsTest(unittest.TestCase):
    """Sensor-timestamp jumps inside and between blocks (the gap the 2026-12-07 soak found: the decoder reported 0 gaps
    for a file with a 110-set outage inside one block)."""

    def stream(self, *blocks):
        return d.parse(HEADER + b"".join(blocks))

    def test_clean_stream_has_no_events(self):
        log = self.stream(*(run_block(i, 1000 + 25 * i, 24) for i in range(6)))
        self.assertEqual((log.jumps.step, log.jumps.events), (1, []))
        self.assertIn("0 with missing sets (0 sets)", d.summary(log))

    def test_outage_inside_a_block_is_reported(self):
        # The soak's block 38974: 25 samples across 135 sets, so 110 sets were never read. The `lost` field is 0.
        log = self.stream(run_block(0, 1000, 24), run_block(1, 1025, 134), run_block(2, 1160, 24))
        self.assertEqual(log.lost_samples, 0)
        self.assertEqual(len(log.jumps.events), 1)
        e = log.jumps.events[0]
        self.assertEqual((e.where, e.seq, e.missing, e.repeated), ("in-block", 1, 110, 0))
        text = d.summary(log)
        self.assertIn("jumps in-block: 1 with missing sets (110 sets", text)
        self.assertIn("block 1 (board time 1.226 s): 110 sets never read", text)
        self.assertIn("samples dropped by the board 0", text)  # a different count, unchanged

    def test_a_set_read_twice_is_reported_as_repeated(self):
        log = self.stream(run_block(0, 1000, 24), run_block(1, 1025, 23), run_block(2, 1049, 24))
        self.assertEqual([(e.where, e.missing, e.repeated) for e in log.jumps.events], [("in-block", 0, 1)])
        self.assertIn("1 with repeated sets (1 sets)", d.summary(log))

    def test_jump_between_blocks(self):
        # Block 1 starts 10 counts after block 0's last sample: 9 sets in between were never read.
        log = self.stream(run_block(0, 1000, 24), run_block(1, 1034, 24), run_block(2, 1059, 24))
        self.assertEqual([(e.where, e.seq, e.missing) for e in log.jumps.events], [("between-blocks", 1, 9)])

    def test_repeat_across_a_block_boundary(self):
        log = self.stream(run_block(0, 1000, 24), run_block(1, 1024, 24))  # first sample of 1 == last of 0
        self.assertEqual([(e.where, e.repeated) for e in log.jumps.events], [("between-blocks", 1)])

    def test_24_bit_wrap_is_not_a_jump(self):
        start = 0xFFFFFF - 30
        log = self.stream(*(run_block(i, start + 25 * i, 24) for i in range(4)))
        self.assertEqual(log.jumps.events, [])

    def test_block_number_gap_is_damage_not_a_timestamp_jump(self):
        log = self.stream(run_block(0, 1000, 24), run_block(2, 1050, 24))
        self.assertEqual(log.seq_gaps, 1)
        self.assertEqual(log.jumps.events, [])

    def test_a_step_that_is_not_a_whole_number_switches_the_analysis_off(self):
        log = self.stream(*(block_of(i, ts_first=i * 100, ts_last=i * 100 + 36) for i in range(4)))  # 1.5 counts/sample
        self.assertIsNone(log.jumps.step)
        self.assertEqual(log.jumps.events, [])
        self.assertIn("not analysed", d.summary(log))

    def test_larger_whole_step_is_used(self):
        # 40 counts per sample (as the existing summary test): a jump is measured in sets, not counts.
        blocks = [run_block(0, 0, 24 * 40), run_block(1, 25 * 40, 24 * 40 + 3 * 40), run_block(2, 25 * 40 + 27 * 40 + 160, 24 * 40)]
        log = self.stream(*blocks)
        self.assertEqual(log.jumps.step, 40)
        self.assertEqual([(e.where, e.missing) for e in log.jumps.events], [("in-block", 3), ("between-blocks", 3)])

    def test_backwards_timestamp_is_counted_not_invented(self):
        log = self.stream(run_block(0, 5000, 24), run_block(1, 100, 24), run_block(2, 125, 24))
        self.assertEqual(log.jumps.backwards, 1)
        self.assertEqual(log.jumps.events, [])

    def test_cli_exit_code_reports_missing_sets(self):
        data = HEADER + run_block(0, 1000, 24) + run_block(1, 1025, 134) + run_block(2, 1160, 24)
        code, text, _ = CliTest().run_main(data)
        self.assertEqual(code, 1)
        self.assertIn("110 sets never read", text)
        code, _, _ = CliTest().run_main(HEADER + run_block(0, 1000, 24) + run_block(1, 1025, 23) + run_block(2, 1048, 24))
        self.assertEqual(code, 0)  # a repeated set is noted, not a gap

    def test_log_helpers_for_the_summarizer(self):
        log = self.stream(*(run_block(i, 1000 + 25 * i, 24, host_ms=1000 + 250 * i) for i in range(5)))
        self.assertEqual(log.samples, 125)
        self.assertEqual(log.host_span_ms, 1000)
        self.assertAlmostEqual(log.measured_rate, 100.0)  # 100 samples before the last block in 1.000 s


class ConversionTest(unittest.TestCase):
    def test_rows_convert_with_the_headers_scale(self):
        data = HEADER + encode_block(0, [(4096, -4096, 2048, 32, -32, 16)], temperature=25 * 256)
        r = next(d.rows(d.parse(data)))
        self.assertEqual((r["ax"], r["ay"], r["gz"]), (4096, -4096, 16))  # raw counts kept
        self.assertAlmostEqual(r["ax_g"], 1.0)
        self.assertAlmostEqual(r["ay_g"], -1.0)
        self.assertAlmostEqual(r["az_g"], 0.5)
        self.assertAlmostEqual(r["gx_dps"], 1.0)
        self.assertAlmostEqual(r["gy_dps"], -1.0)
        self.assertAlmostEqual(r["gz_dps"], 0.5)
        self.assertAlmostEqual(r["block_temp_c"], 25.0)

    def test_scale_comes_from_the_file_not_a_constant(self):
        other = HEADER.replace(b"acc_lsb_per_g=4096", b"acc_lsb_per_g=16384").replace(b"gyr_lsb_per_dps=32",
                                                                                      b"gyr_lsb_per_dps=2048")
        r = next(d.rows(d.parse(other + encode_block(0, [(16384, 0, 0, 2048, 0, 0)]))))
        self.assertAlmostEqual(r["ax_g"], 1.0)
        self.assertAlmostEqual(r["gx_dps"], 1.0)

    def test_timestamp_unwrap(self):
        self.assertEqual(d.unwrap_ts([0xFFFFF0, 0x000010, 0x000020]), [0xFFFFF0, 0x1000010, 0x1000020])
        self.assertEqual(d.unwrap_ts([5, 5, 6]), [5, 5, 6])


class CliTest(unittest.TestCase):
    def run_main(self, data, *extra):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "LOG00001.IMU")
            with open(path, "wb") as f:
                f.write(data)
            csv_path = os.path.join(tmp, "out.csv")
            import contextlib
            import io
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                code = d.main([path, "--csv", csv_path, *extra])
            rows = []
            if os.path.exists(csv_path):
                with open(csv_path) as f:
                    rows = f.read().splitlines()
            return code, out.getvalue(), rows

    def test_summary_and_csv(self):
        # 3 blocks of 25 at 8 ms: the host time advances 200 ms per block.
        blocks = b"".join(block_of(i, host_ms=1000 + 200 * i, ts_first=i * 25 * 40, ts_last=i * 25 * 40 + 24 * 40)
                          for i in range(3))
        code, text, rows = self.run_main(HEADER + blocks)
        self.assertEqual(code, 0)
        self.assertIn("blocks 3  samples 75", text)
        self.assertIn("output rate 125 Hz", text)
        self.assertIn("40.00 counts per sample", text)
        self.assertIn("mean rate from host time 125.00 Hz", text)
        self.assertEqual(len(rows), 1 + 75)
        self.assertTrue(rows[0].startswith("n,block,in_block,block_host_ms,ax,ay,az,gx,gy,gz,ax_g"))

    def test_repeated_samples_are_counted(self):
        same = (1, 2, 3, 4, 5, 6)
        data = HEADER + encode_block(0, [same, same, (9, 9, 9, 9, 9, 9), same, same, same])
        self.assertEqual(d.repeated_samples(d.parse(data)), 3)
        code, text, _ = self.run_main(data)
        self.assertIn("identical consecutive samples 3 of 5", text)

    def test_damage_gives_nonzero_exit(self):
        code, text, _ = self.run_main(HEADER + block_of(0) + block_of(2))
        self.assertEqual(code, 1)
        self.assertIn("block-number gaps 1", text)

    def test_not_an_imu_file(self):
        code, _, _ = self.run_main(b"hello")
        self.assertEqual(code, 2)


if __name__ == "__main__":
    unittest.main()
