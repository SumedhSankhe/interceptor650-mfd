"""Tests for release_package.py (#57): run with
python3 -m unittest discover -s firmware -p 'test_*.py'"""

import hashlib
import json
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import release_package as rp  # noqa: E402

FLASH_ARGS = ("--flash_mode dio --flash_freq 80m --flash_size 16MB\n0x0 bootloader/bootloader.bin\n"
              "0x10000 interceptor650_mfd.bin\n0x8000 partition_table/partition-table.bin\n")


def make_build(root: Path, tag="v0.1.0", app=b"\xe9app image", **changes) -> Path:
    build = root / "builds/live"
    (build / "bootloader").mkdir(parents=True)
    (build / "partition_table").mkdir()
    (build / "bootloader/bootloader.bin").write_bytes(b"boot")
    (build / "partition_table/partition-table.bin").write_bytes(b"table")
    (build / "interceptor650_mfd.bin").write_bytes(app)
    (build / "interceptor650_mfd.elf").write_bytes(b"elf")
    (build / "THIRD_PARTY_NOTICES.txt").write_text("notices\n", encoding="utf-8")
    (build / "flash_args").write_text(FLASH_ARGS, encoding="utf-8")
    manifest = {
        "variant": "live", "kind": "ordinary",
        "source": {"commit": "a" * 40, "dirty": False, "version": tag},
        "container": {"base_image": "espressif/idf@sha256:" + "b" * 64},
        "outputs": {"app": {"sha256": hashlib.sha256(app).hexdigest()},
                    "third_party_notices": {"path": "builds/live/THIRD_PARTY_NOTICES.txt"}},
        "app_desc": {"version": tag, "idf_version": "v5.5.6", "sha256_excluding_build_time": "c" * 64},
    }
    for key, value in changes.items():
        section, _, field = key.partition("__")
        if field:
            manifest[section][field] = value
        else:
            manifest[section] = value
    (build / "mfd-build-manifest.json").write_text(json.dumps(manifest), encoding="utf-8")
    (root / "LICENSE").write_text("Apache License\n", encoding="utf-8")
    (root / "NOTICE").write_text("Interceptor 650 MFD\n", encoding="utf-8")
    return build


class PackageTest(unittest.TestCase):
    def test_release_contents(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            build = make_build(root)
            zip_path = rp.package(build, root, "v0.1.0", root / "dist")
            name = "interceptor650-mfd-live-v0.1.0"
            self.assertEqual(zip_path.name, f"{name}.zip")
            with zipfile.ZipFile(zip_path) as archive:
                files = sorted(Path(item).name for item in archive.namelist())
            self.assertEqual(files, sorted([
                "bootloader.bin", "partition-table.bin", "interceptor650_mfd.bin", "interceptor650_mfd.elf",
                "mfd-build-manifest.json", "THIRD_PARTY_NOTICES.txt", "LICENSE", "NOTICE", "flash_args",
                "SHA256SUMS"]))
            flash_args = (root / "dist" / name / "flash_args").read_text(encoding="utf-8")
            self.assertEqual(flash_args, "--flash-mode dio --flash-freq 80m --flash-size 16MB\n"
                                         "0x0 bootloader.bin\n0x8000 partition-table.bin\n"
                                         "0x10000 interceptor650_mfd.bin\n")
            sums = (root / "dist" / name / "SHA256SUMS").read_text(encoding="utf-8")
            self.assertIn(f"{hashlib.sha256(b'boot').hexdigest()}  bootloader.bin\n", sums)
            self.assertNotIn("SHA256SUMS", sums)
            notes = (root / "dist/release-notes.md").read_text(encoding="utf-8")
            self.assertIn("Experimental prototype, not road-qualified", notes)
            self.assertNotIn("pre-release", notes.lower())
            self.assertIn("write-flash 0x10000 interceptor650_mfd.bin", notes)
            self.assertIn("| `0x8000` | `partition-table.bin` |", notes)

    def test_rejects_builds_that_are_not_the_tagged_clean_image(self):
        cases = {
            "dirty": {"source__dirty": True},
            "source.version": {"source__version": "v0.1.0-1-g0123456789ab"},
            "holds version": {"app_desc__version": "1"},
            "not distributable": {"kind": "bench"},
            "no THIRD_PARTY_NOTICES": {"outputs__third_party_notices": None},
        }
        for expected, changes in cases.items():
            with self.subTest(expected), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                build = make_build(root, **changes)
                with self.assertRaisesRegex(rp.ReleaseError, expected):
                    rp.package(build, root, "v0.1.0", root / "dist")

    def test_rejects_bad_tags_and_changed_images(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            build = make_build(root, tag="v0.1")
            with self.assertRaisesRegex(rp.ReleaseError, "not vMAJOR.MINOR.PATCH"):
                rp.package(build, root, "v0.1", root / "dist")
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            build = make_build(root)
            (build / "interceptor650_mfd.bin").write_bytes(b"something else")
            with self.assertRaisesRegex(rp.ReleaseError, "not the image the manifest describes"):
                rp.package(build, root, "v0.1.0", root / "dist")

    def test_rejects_device_address_text_in_the_image(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            build = make_build(root, app=b"\xe9\x00name=AA:BB:CC:11:22:33\x00")
            with self.assertRaisesRegex(rp.ReleaseError, "AA:BB:CC:11:22:33 at 0x"):
                rp.package(build, root, "v0.1.0", root / "dist")


class DryRunTest(unittest.TestCase):
    def test_dry_run_accepts_a_described_version_and_says_so(self):
        version = "v0.1.0-3-g0123456789ab"
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            build = make_build(root, tag=version)
            with self.assertRaisesRegex(rp.ReleaseError, "not vMAJOR.MINOR.PATCH"):
                rp.package(build, root, version, root / "dist")
            zip_path = rp.package(build, root, version, root / "dist", dry_run=True)
            self.assertEqual(zip_path.name, f"interceptor650-mfd-live-{version}.zip")
            notes = (root / "dist/release-notes.md").read_text(encoding="utf-8")
            self.assertTrue(notes.startswith("**DRY RUN: not a release.**"))

    def test_dry_run_keeps_every_other_check(self):
        version = "v0.0.0-g0123456789ab"
        for changes in ({"source__dirty": True}, {"app_desc__version": "1"}, {"kind": "bench"}):
            with self.subTest(changes), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                build = make_build(root, tag=version, **changes)
                with self.assertRaises(rp.ReleaseError):
                    rp.package(build, root, version, root / "dist", dry_run=True)

    def test_a_real_release_has_no_banner(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            rp.package(make_build(root), root, "v0.1.0", root / "dist")
            self.assertNotIn("DRY RUN", (root / "dist/release-notes.md").read_text(encoding="utf-8"))


class HelperTest(unittest.TestCase):
    def test_tag_pattern(self):
        for tag in ("v0.1.0", "v1.20.300"):
            self.assertTrue(rp.TAG.match(tag), tag)
        for tag in ("0.1.0", "v0.1", "v0.1.0-rc1", "v01.0.0"):
            self.assertFalse(rp.TAG.match(tag), tag)

    def test_address_literals_ignore_format_strings_and_longer_runs(self):
        self.assertEqual(rp.address_literals(b"%02X:%02X:%02X:%02X:%02X:%02X"), [])
        self.assertEqual(rp.address_literals(b"00:11:22:33:44:55:66"), [])
        self.assertEqual(rp.address_literals(b"x 00-11-22-33-44-55 y"), [(2, "00-11-22-33-44-55")])

    def test_flash_args_parsing(self):
        options, regions = rp.parse_flash_args(FLASH_ARGS)
        self.assertEqual(options, ["--flash_mode", "dio", "--flash_freq", "80m", "--flash_size", "16MB"])
        self.assertEqual([offset for offset, _ in regions], ["0x0", "0x8000", "0x10000"])
        with self.assertRaises(rp.ReleaseError):
            rp.parse_flash_args("0x0 boot.bin\n")


if __name__ == "__main__":
    unittest.main()
