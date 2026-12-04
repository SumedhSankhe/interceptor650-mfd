"""Host tests for firmware/build_manifest.py (#48): python3 -m unittest discover -s firmware -p 'test_*.py'."""

import struct
import tempfile
import unittest
from pathlib import Path

import build_manifest as bm


def make_image(version=b"v1", time=b"12:00:00", date=b"Dec  2 2026", elf=b"\x11" * 32,
               checksum=0x5A, digest=b"\x22" * 32, payload=b"\xAB" * 64, hash_appended=True):
    header = bytearray(24)
    header[0] = bm.IMAGE_MAGIC
    header[23] = 1 if hash_appended else 0
    segment = bytes(8)
    desc = bytearray(256)
    struct.pack_into("<I", desc, 0, bm.APP_DESC_MAGIC)

    def put(spec, value):
        desc[spec[0]:spec[0] + len(value)] = value

    put(bm.DESC_VERSION, version)
    put(bm.DESC_PROJECT, b"interceptor650_mfd")
    put(bm.DESC_TIME, time)
    put(bm.DESC_DATE, date)
    put(bm.DESC_IDF_VER, b"v5.5.6")
    put(bm.DESC_ELF_SHA256, elf)
    body = bytes(header) + segment + bytes(desc) + payload
    body += bytes(15 - len(body) % 16) + bytes([checksum])
    return body + (digest if hash_appended else b"")


class ParseAppImageTest(unittest.TestCase):
    def test_decodes_descriptor(self):
        desc = bm.parse_app_image(make_image())
        self.assertEqual(desc["version"], "v1")
        self.assertEqual(desc["project_name"], "interceptor650_mfd")
        self.assertEqual(desc["compile_time"], "12:00:00")
        self.assertEqual(desc["compile_date"], "Dec  2 2026")
        self.assertEqual(desc["idf_version"], "v5.5.6")
        self.assertEqual(desc["elf_sha256_embedded"], "11" * 32)
        self.assertTrue(desc["hash_appended"])

    def test_build_time_fields_do_not_change_masked_hash(self):
        first = bm.parse_app_image(make_image())
        second = bm.parse_app_image(make_image(time=b"23:59:59", date=b"Jan  1 2027", elf=b"\x33" * 32,
                                               checksum=0x01, digest=b"\x44" * 32))
        self.assertEqual(first["sha256_excluding_build_time"], second["sha256_excluding_build_time"])

    def test_other_differences_change_masked_hash(self):
        base = bm.parse_app_image(make_image())["sha256_excluding_build_time"]
        self.assertNotEqual(base, bm.parse_app_image(make_image(version=b"v1-dirty"))["sha256_excluding_build_time"])
        self.assertNotEqual(base, bm.parse_app_image(make_image(payload=b"\xAC" * 64))["sha256_excluding_build_time"])

    def test_image_without_appended_digest(self):
        first = bm.parse_app_image(make_image(hash_appended=False))
        second = bm.parse_app_image(make_image(hash_appended=False, time=b"01:02:03", checksum=0x77))
        self.assertFalse(first["hash_appended"])
        self.assertEqual(first["sha256_excluding_build_time"], second["sha256_excluding_build_time"])

    def test_rejects_non_images(self):
        with self.assertRaises(ValueError):
            bm.parse_app_image(b"\x00" * 512)
        image = bytearray(make_image())
        image[bm.APP_DESC_OFFSET] ^= 0xFF
        with self.assertRaises(ValueError):
            bm.parse_app_image(bytes(image))


class VendorRecordTest(unittest.TestCase):
    def test_reads_complete_record(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "VENDOR"
            path.write_text("repository=r\ncommit=c\nsubtree=s\nsubtree_git_tree=t\n", encoding="utf-8")
            self.assertEqual(bm.read_vendor(path)["commit"], "c")

    def test_missing_or_incomplete_record_is_an_error(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "VENDOR"
            with self.assertRaises(FileNotFoundError):
                bm.read_vendor(path)
            path.write_text("repository=r\ncommit=c\n", encoding="utf-8")
            with self.assertRaises(ValueError):
                bm.read_vendor(path)


class VersionCheckTest(unittest.TestCase):
    def test_matching_or_absent_version_passes(self):
        bm.check_version("v0.1.0", "v0.1.0", "ordinary")
        bm.check_version(None, "1", "ordinary")
        bm.check_version("v0.1.0", "emulator-only-do-not-flash", "emulator")

    def test_mismatch_is_an_error(self):
        with self.assertRaises(ValueError):
            bm.check_version("v0.1.0", "1", "ordinary")
        with self.assertRaises(ValueError):
            bm.check_version("v0.1.0-2-g0123456789ab-dirty", "v0.1.0", "bench")


class TextHelpersTest(unittest.TestCase):
    def test_sdkconfig_values_and_not_set(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "sdkconfig"
            path.write_text('CONFIG_A=y\n# CONFIG_B is not set\nCONFIG_C="text"\n', encoding="utf-8")
            self.assertEqual(bm.read_sdkconfig(path, ["CONFIG_A", "CONFIG_B", "CONFIG_C", "CONFIG_D"]),
                             {"CONFIG_A": "y", "CONFIG_B": "n", "CONFIG_C": "text", "CONFIG_D": None})

    def test_lf_hash_ignores_crlf_checkouts(self):
        with tempfile.TemporaryDirectory() as tmp:
            lf, crlf = Path(tmp) / "lf", Path(tmp) / "crlf"
            lf.write_bytes(b"CONFIG_A=y\nCONFIG_B=n\n")
            crlf.write_bytes(b"CONFIG_A=y\r\nCONFIG_B=n\r\n")
            self.assertEqual(bm.sha256_text_lf(lf), bm.sha256_text_lf(crlf))


if __name__ == "__main__":
    unittest.main()
