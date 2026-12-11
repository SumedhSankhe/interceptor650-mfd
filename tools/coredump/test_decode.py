"""Tests for decode.py with synthetic bytes and a canned decode text; no Docker, no real ELF or dump. Run:
    python3 -I -m unittest discover -s tools/coredump -p "test_*.py"
"""
import hashlib
import os
import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import decode  # noqa: E402


def make_dump(sha=b"2c219ee81", crc=True, note=True):
    """A synthetic dump: u32 total length, filler, an ESP_CORE_DUMP_INFO note, CRC32."""
    body = b"\x00" * 20
    if note:
        name = b"ESP_CORE_DUMP_INFO\x00"
        desc = struct.pack("<I", 0x00090102) + sha.ljust(64, b"\x00")
        body += struct.pack("<III", len(name), len(desc), 0x204A) + name + b"\x00" + desc
    total = 4 + len(body) + 4
    out = struct.pack("<I", total) + body
    return out + struct.pack("<I", zlib.crc32(out) if crc else 0)


def partition(dump):
    return dump + b"\xff" * (decode.PARTITION_SIZE - len(dump))


CANNED = """espcoredump.py v1.17.2
Crashed task handle: 0x3fce1884, name: 'btController', GDB name: 'process 1'
Crash happened in the interrupt context

================== CURRENT THREAD REGISTERS ===================
exccause       0x45 (InterruptWDTTimoutCPU0)
excvaddr       0x0
epc1           0x403894a7
pc             0x40384da4          0x40384da4 <i2c_isr_handler_default+20>
ps             0x50624             329252
threadptr      <unavailable>
a0             0x403823e0          1077421024
a15            0x3fcefd7c          1070529916

==================== CURRENT THREAD STACK =====================
#0  i2c_isr_handler_default (arg=0x3c2aea88) at /opt/esp/idf/components/driver/i2c/i2c.c:571
#1  0x403823e0 in _xt_lowint1 () at /opt/esp/idf/components/xtensa/xtensa_vectors.S:1264
"""


class TrimTest(unittest.TestCase):
    def test_blank_partition(self):
        self.assertTrue(decode.is_blank(b"\xff" * decode.PARTITION_SIZE))
        self.assertTrue(decode.is_blank(b""))
        self.assertFalse(decode.is_blank(partition(make_dump())))

    def test_trims_partition_to_header_length(self):
        d = make_dump()
        self.assertEqual(decode.trim_dump(partition(d)), d)

    def test_exact_size_copy(self):
        d = make_dump()
        self.assertEqual(decode.trim_dump(d), d)

    def test_length_zero(self):
        with self.assertRaisesRegex(decode.DumpError, "is 0"):
            decode.trim_dump(b"\x00" * 100)

    def test_longer_than_file(self):
        with self.assertRaisesRegex(decode.DumpError, "larger than the file"):
            decode.trim_dump(make_dump()[:-10])

    def test_longer_than_partition(self):
        with self.assertRaisesRegex(decode.DumpError, "larger than the 256 KiB"):
            decode.trim_dump(struct.pack("<I", decode.PARTITION_SIZE + 1) + b"\x00" * 100)

    def test_too_short_for_header(self):
        with self.assertRaises(decode.DumpError):
            decode.trim_dump(b"\x01\x02")

    def test_crc(self):
        self.assertTrue(decode.crc_ok(make_dump()))
        self.assertFalse(decode.crc_ok(make_dump(crc=False)))


class ShaTest(unittest.TestCase):
    def test_extracts_recorded_sha(self):
        self.assertEqual(decode.extract_app_sha(make_dump()), "2c219ee81")

    def test_full_length_sha(self):
        full = hashlib.sha256(b"x").hexdigest().encode()
        self.assertEqual(decode.extract_app_sha(make_dump(sha=full)), full.decode())

    def test_missing_note(self):
        self.assertIsNone(decode.extract_app_sha(make_dump(note=False)))

    def test_garbage_sha_text(self):
        self.assertIsNone(decode.extract_app_sha(make_dump(sha=b"zzzzzzzzz")))
        self.assertIsNone(decode.extract_app_sha(make_dump(sha=b"2c21")))

    def test_matches_prefix_only(self):
        sha = hashlib.sha256(b"elf").hexdigest()
        self.assertTrue(decode.sha_matches(sha, sha[:9]))
        self.assertTrue(decode.sha_matches(sha.upper(), sha[:9]))
        self.assertFalse(decode.sha_matches(sha, "0" * 9))
        self.assertFalse(decode.sha_matches(sha, sha[:4]))


class ArchiveTest(unittest.TestCase):
    def test_finds_matching_elf(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for name, content in (("live-v1-aaaa", b"one"), ("live-v2-bbbb", b"two")):
                (root / name).mkdir()
                (root / name / decode.ELF_NAME).write_bytes(content)
            want = hashlib.sha256(b"two").hexdigest()[:9]
            self.assertEqual(decode.find_elf(root, want), root / "live-v2-bbbb" / decode.ELF_NAME)
            self.assertIsNone(decode.find_elf(root, "0" * 9))

    def test_missing_archive(self):
        with self.assertRaises(decode.DumpError):
            decode.find_elf("no-such-archive-folder", "0" * 9)


class RunTest(unittest.TestCase):
    def run_cli(self, dump_bytes, elf_bytes=b"elf", extra=()):
        with tempfile.TemporaryDirectory() as tmp:
            dump = Path(tmp) / "coredump.bin"
            dump.write_bytes(dump_bytes)
            elf = Path(tmp) / "x.elf"
            elf.write_bytes(elf_bytes)
            args = decode.argparse.Namespace(dump=dump, elf=elf, archive=None, out=Path(tmp) / "out",
                                             local=False)
            return decode.run(args)

    def test_blank_says_no_dump(self):
        self.assertEqual(self.run_cli(b"\xff" * decode.PARTITION_SIZE), 0)

    def test_wrong_elf_is_refused(self):
        with self.assertRaisesRegex(decode.DumpError, "ELF MISMATCH"):
            self.run_cli(partition(make_dump(sha=b"000000000")), elf_bytes=b"elf")

    def test_main_reports_error_without_traceback(self):
        with tempfile.TemporaryDirectory() as tmp:
            dump = Path(tmp) / "bad.bin"
            dump.write_bytes(b"\x00" * 64)
            self.assertEqual(decode.main([str(dump), "--elf", str(dump)]), 1)


class SummaryTest(unittest.TestCase):
    def test_parse(self):
        s = decode.parse_summary(CANNED)
        self.assertEqual(s["cause"], "InterruptWDTTimoutCPU0 (0x45)")
        self.assertEqual(s["task"], "btController")
        self.assertEqual(s["pc"], "0x40384da4")
        self.assertEqual(s["pc_symbol"], "i2c_isr_handler_default+20")
        self.assertTrue(s["location"].endswith("i2c.c:571"))
        self.assertEqual(s["registers"]["a15"], "0x3fcefd7c")
        self.assertNotIn("threadptr", s["registers"])

    def test_format(self):
        out = decode.format_summary(decode.parse_summary(CANNED))
        self.assertIn("exception: InterruptWDTTimoutCPU0 (0x45)", out)
        self.assertIn("crashed task: btController", out)
        self.assertIn("PC: 0x40384da4 i2c_isr_handler_default+20", out)
        self.assertIn("a0=0x403823e0", out)

    def test_unparseable_text(self):
        out = decode.format_summary(decode.parse_summary("nothing useful"))
        self.assertIn("exception: ?", out)


class CommandTest(unittest.TestCase):
    def test_docker_form(self):
        cmd = decode.docker_command(Path("/d/dump.bin"), Path("/e/a.elf"))
        self.assertEqual(cmd[:3], ["docker", "run", "--rm"])
        self.assertIn("espressif/idf:v5.5.6", cmd)
        self.assertEqual(cmd[-2:], ["/dump/dump.bin", "/elf/a.elf"])


if __name__ == "__main__":
    unittest.main()
