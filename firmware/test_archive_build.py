"""Host tests for firmware/archive-build.sh with a fake builds/<variant>/ tree (needs bash):
python3 -m unittest discover -s firmware -p 'test_*.py'"""

import hashlib
import json
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parent / "archive-build.sh"
BASH = shutil.which("bash")


def sha(data):
    return hashlib.sha256(data).hexdigest()


@unittest.skipUnless(BASH, "bash not available")
class ArchiveBuildTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        self.root = Path(self._tmp.name).resolve()
        self.builds = self.root / "builds"
        self.elf = b"ELF" * 100
        self.app = b"APP" * 50
        self.make_build()

    def make_build(self, elf_sha=None, manifest=True):
        d = self.builds / "live"
        d.mkdir(parents=True, exist_ok=True)
        (d / "interceptor650_mfd.elf").write_bytes(self.elf)
        (d / "interceptor650_mfd.bin").write_bytes(self.app)
        if manifest:
            (d / "mfd-build-manifest.json").write_text(json.dumps({
                "variant": "live",
                "source": {"commit": "a" * 40, "dirty": False, "version": "v1.2.3-4-gabcdef"},
                "outputs": {"app": {"sha256": sha(self.app)}, "elf": {"sha256": elf_sha or sha(self.elf)}},
            }), encoding="utf-8")
        elif (d / "mfd-build-manifest.json").exists():
            (d / "mfd-build-manifest.json").unlink()

    def run_script(self, *args, archive_env=None):
        env = dict(os.environ, MFD_BUILDS_DIR=str(self.builds))
        env.pop("MFD_ARCHIVE_DIR", None)
        if archive_env:
            env["MFD_ARCHIVE_DIR"] = archive_env
        return subprocess.run([BASH, str(SCRIPT), *args], capture_output=True, text=True, env=env)

    def test_success_layout(self):
        dest = self.root / "archive"
        r = self.run_script("live", str(dest))
        self.assertEqual(r.returncode, 0, r.stderr)
        folder = dest / f"live-v1.2.3-4-gabcdef-{sha(self.elf)[:8]}"
        self.assertEqual(sorted(p.name for p in folder.iterdir()),
                         ["interceptor650_mfd.bin", "interceptor650_mfd.elf", "mfd-build-manifest.json"])
        self.assertEqual((folder / "interceptor650_mfd.elf").read_bytes(), self.elf)
        self.assertTrue(r.stdout.strip().endswith(folder.name))

    def test_dest_from_environment_and_repeat_is_ok(self):
        dest = self.root / "archive"
        self.assertEqual(self.run_script("live", archive_env=str(dest)).returncode, 0)
        self.assertEqual(self.run_script("live", archive_env=str(dest)).returncode, 0)

    def test_no_destination(self):
        r = self.run_script("live")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("MFD_ARCHIVE_DIR", r.stderr)

    def test_mismatched_hash(self):
        self.make_build(elf_sha="0" * 64)
        dest = self.root / "archive"
        r = self.run_script("live", str(dest))
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("does not match the manifest", r.stderr)
        self.assertFalse(dest.exists())

    def test_missing_manifest(self):
        self.make_build(manifest=False)
        r = self.run_script("live", str(self.root / "archive"))
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("no manifest", r.stderr)

    def test_dest_inside_repo_refused(self):
        repo = SCRIPT.parent.parent
        for dest in (repo / "archive-test-never-created", repo / "firmware" / "x" / "y"):
            r = self.run_script("live", str(dest))
            self.assertNotEqual(r.returncode, 0)
            self.assertIn("inside a git checkout", r.stderr)
            self.assertFalse(dest.exists())

    def test_existing_different_folder_not_overwritten(self):
        dest = self.root / "archive"
        self.assertEqual(self.run_script("live", str(dest)).returncode, 0)
        folder = next(dest.iterdir())
        (folder / "interceptor650_mfd.bin").write_bytes(b"changed")
        r = self.run_script("live", str(dest))
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("not overwriting", r.stderr)
        self.assertEqual((folder / "interceptor650_mfd.bin").read_bytes(), b"changed")


if __name__ == "__main__":
    unittest.main()
