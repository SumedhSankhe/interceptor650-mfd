"""Host tests for the draw-buffer qualification summarizer and judge (no hardware)."""
import tempfile
import unittest
from pathlib import Path

import judge
import summarize


def trace(**over):
    t = {"buf1": 3000, "buf2": 0, "buf_large": 600, "tx_psram": 0, "other_psram": 0, "bounced": 0, "staged": 0,
         "max_buf_bytes": 6728, "nvs_overlap": 40, "span_s": 600.0, "small_per_s": 3.0, "large_per_s": 1.0}
    t.update(over)
    t["small_per_s"] = (t["buf1"] + t["buf2"] - t["buf_large"]) / t["span_s"]
    t["large_per_s"] = t["buf_large"] / t["span_s"]
    return {"trace": t, "nvs": {"state": 1, "errors": 0, "writes": 1250, "max_us": 9000}}


class Precondition(unittest.TestCase):
    def test_internal_passes_without_psram(self):
        self.assertEqual(judge.precondition("A58x2", trace())[0], "PASS")

    def test_direct_needs_every_draw_buffer_flush_from_psram(self):
        self.assertEqual(judge.precondition("C58x2d", trace(tx_psram=3000))[0], "PASS")
        self.assertEqual(judge.precondition("C58x2d", trace(tx_psram=0))[0], "FAIL")
        self.assertEqual(judge.precondition("C58x2d", trace(tx_psram=3000, other_psram=5))[0], "FAIL")

    def test_bounce_needs_copies_and_no_psram_dma(self):
        self.assertEqual(judge.precondition("E58x2b", trace(bounced=3000))[0], "PASS")
        self.assertEqual(judge.precondition("E58x2b", trace(bounced=3000, tx_psram=1))[0], "FAIL")

    def test_rate_outside_ten_percent_fails(self):
        self.assertEqual(judge.precondition("A58x2", trace(buf1=1800, buf_large=600))[0], "FAIL")  # 2.0/s

    def test_nvs_must_overlap(self):
        self.assertEqual(judge.precondition("A58x2", trace(nvs_overlap=3))[0], "FAIL")


def run(lifetime, dlifetime, cpu=100, medians=(48000, 48000, 70000)):
    by_design = {str(d): {"median": m, "p95": m * 1.05, "max": m * 1.1} for d, m in enumerate(medians)}
    return {"internal": {"lifetime_min": lifetime, "free_min_sampled": lifetime + 40000, "largest_min": 98304},
            "dma": {"lifetime_min": dlifetime, "free_min_sampled": dlifetime + 40000, "largest_min": 98304},
            "cpu_sum_permille": {"median": cpu}, "cpu0_permille": {"median": cpu}, "cpu1_permille": {"median": 2},
            "refresh_us_by_design": by_design}


class Rules(unittest.TestCase):
    def test_total_recovery_uses_ninety_percent_of_expected(self):
        base = run(130000, 122000)
        self.assertEqual(judge.memory_total(run(130000 + 48849, 122000 + 48849), base, 54276)[0], "PASS")
        self.assertEqual(judge.memory_total(run(130000 + 48000, 122000 + 60000), base, 54276)[0], "FAIL")

    def test_cpu_limit_is_fifty_per_mille_of_one_core(self):
        self.assertEqual(judge.cpu(run(0, 0, cpu=150), run(0, 0, cpu=100))[0], "PASS")
        self.assertEqual(judge.cpu(run(0, 0, cpu=151), run(0, 0, cpu=100))[0], "FAIL")

    def test_timing_limits(self):
        base = run(0, 0)
        self.assertEqual(judge.timing(run(0, 0, medians=(52800, 48000, 70000)), base)[0], "PASS")
        self.assertEqual(judge.timing(run(0, 0, medians=(52801, 48000, 70000)), base)[0], "FAIL")

    def test_largest_block_no_regression(self):
        c, b = run(0, 0), run(0, 0)
        c["dma"]["largest_min"] = 98303
        self.assertEqual(judge.memory_largest(c, b, None, None)[0], "FAIL")


class Parsing(unittest.TestCase):
    def test_cut_final_line_is_dropped(self):
        self.assertEqual(summarize.complete_lines("a\nb\nc"), ["a", "b"])
        self.assertEqual(summarize.complete_lines("a\nb\n"), ["a", "b"])

    def test_records_need_every_key(self):
        lines = ["I (5) res: res=1 us=1 valid=1", "I (6) res: res=1 us=2"]
        self.assertEqual(len(summarize.records(lines, " res: res=1 ", ("us", "valid"))), 1)

    def test_dual_windows(self):
        text = "".join("I (%d) bleq: res=1 us=%d cpu0=100 cpu1=20 free=60000 min=40000 largest=31744 "
                       "dfree=50000 dmin=32000 dlargest=%d psram=1\n" % (i, i * 1_000_000, 31744 - (i > 1500))
                       for i in range(1830))
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "dual.log"
            path.write_text(text, encoding="utf-8")
            out = summarize.summarize_dual(path)
        self.assertEqual(out["dma_largest_window"]["first5_min"], 31744)
        self.assertEqual(out["dma_largest_window"]["last5_min"], 31743)
        self.assertEqual(out["cpu_sum_permille"]["median"], 120)

    def test_nearest_rank(self):
        self.assertEqual(summarize.nearest_rank(list(range(1, 101)), 95), 95)
        self.assertEqual(summarize.nearest_rank([7], 95), 7)


if __name__ == "__main__":
    unittest.main()
