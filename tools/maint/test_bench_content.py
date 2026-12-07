import unittest

import bench_content as bc


class BenchContent(unittest.TestCase):
    def test_deterministic_and_seeded(self):
        self.assertEqual(bc.content(5, 1000), bc.content(5, 1000))
        self.assertNotEqual(bc.content(5, 64), bc.content(6, 64))
        self.assertEqual(bc.content(5, 1000)[:37], bc.content(5, 37))

    def test_first_words_match_the_c_generator(self):
        # state = seed * 0x9E3779B1 + 1; xorshift32 (13, 17, 5); little-endian words. Seed 0: state 1.
        self.assertEqual(bc.next_state(1), 270369)
        self.assertEqual(bc.content(0, 4), (270369).to_bytes(4, "little"))

    def test_set_is_329_files_of_about_85_mb(self):
        files = bc.set_files()
        self.assertEqual(len(files), 329)
        self.assertEqual(files[0][0], "LOG90001.TXT")
        total = sum(s for _, _, s in files)
        self.assertTrue(60_000_000 < total < 110_000_000, total)
        self.assertTrue(all(4096 <= s <= 4096 + 1270000 for _, _, s in files))


if __name__ == "__main__":
    unittest.main()
