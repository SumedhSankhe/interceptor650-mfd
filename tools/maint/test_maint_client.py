import unittest

from maint_client import sums_digest

GOOD = "ab" * 32


class SumsDigest(unittest.TestCase):
    def test_finds_the_app(self):
        text = f"{'11' * 32}  flash_args\n{GOOD}  interceptor650_mfd.bin\n{'22' * 32}  bootloader.bin\n"
        self.assertEqual(sums_digest(text), GOOD)

    def test_binary_marker_and_case(self):
        self.assertEqual(sums_digest(f"{GOOD.upper()} *interceptor650_mfd.bin\n"), GOOD)

    def test_missing_or_other_names(self):
        self.assertIsNone(sums_digest(f"{GOOD}  other.bin\n"))
        self.assertIsNone(sums_digest(f"{GOOD}  interceptor650_mfd.bin.sig\n"))
        self.assertIsNone(sums_digest(""))

    def test_bad_digest_length(self):
        self.assertIsNone(sums_digest(f"{GOOD[:-1]}  interceptor650_mfd.bin\n"))


if __name__ == "__main__":
    unittest.main()
