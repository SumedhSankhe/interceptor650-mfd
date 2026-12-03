"""Analyzer scoring tests over the SYNTHETIC fixtures; deterministic, no hardware."""
import json
import unittest
from pathlib import Path

import analyze
import make_fixtures
import parse

FIX = Path(__file__).resolve().parent / "fixtures"
MAPS = ["com.google.Maps"]


def run(name, **kw):
    return analyze.analyze(parse.parse_file(FIX / name), MAPS, **kw)


class FixtureFilesTests(unittest.TestCase):
    def test_committed_fixtures_match_generator_and_are_marked_synthetic(self):
        for name, build in make_fixtures.ALL.items():
            text = (FIX / name).read_text(encoding="utf-8")
            self.assertEqual(text, build(), name)
            self.assertTrue(text.startswith("# SYNTHETIC FIXTURE"), name)


class StageCTests(unittest.TestCase):
    def test_positive_passes(self):
        r = run("nav_positive.log")
        c = r["stage_c"]
        self.assertEqual(c["verdict"], "PASS")
        for field in ("next_maneuver", "distance_to_maneuver", "distance_on_maneuver_change", "road_name",
                      "roundabout_exit", "rerouting", "arrival", "remaining_distance_eta"):
            self.assertEqual(c["fields"][field]["status"], "PASS", field)
        self.assertEqual(r["parse"]["unknown_kinds"], {"status": 1})
        self.assertEqual(r["cadence"]["modified_intervals"]["n"], 10)
        deltas = [m["delta_ms"] for m in r["cadence"]["mark_to_next_update_ms"]]
        self.assertTrue(all(d is not None and d > 0 for d in deltas))

    def test_live_activity_only_fails(self):
        r = run("nav_live_activity_only.log")
        self.assertEqual(r["stage_c"]["verdict"], "FAIL")
        self.assertIn("no notification from an allowlisted app", r["stage_c"]["reason"])
        self.assertEqual(r["stage_c"]["fields"]["next_maneuver"]["status"], "NOT-OBSERVED")
        self.assertTrue(r["stage_d"]["verdict_of_log_derivable_checks"].startswith("NOT-APPLICABLE"))

    def test_ambiguous_is_fail_by_plan_rule(self):
        r = run("nav_ambiguous.log")
        self.assertIn(r["stage_c"]["verdict"], ("PARTIAL", "FAIL"))
        self.assertEqual(r["stage_c"]["verdict"], "FAIL")  # plan: only non-guidance text arrives => FAIL
        self.assertTrue(r["stage_c"]["ambiguous_only_non_guidance"])

    def test_redacted_is_unavailable(self):
        r = run("nav_redacted.log")
        self.assertEqual(r["stage_c"]["verdict"], "FAIL")
        check = r["stage_d"]["checks"]["redacted_text_is_unavailable"]
        self.assertEqual(check["status"], "PASS")
        self.assertIn("3 allowlisted", check["detail"])

    def test_burst_and_drops(self):
        r = run("nav_burst_drop.log")
        d = r["stage_d"]["checks"]
        self.assertEqual(d["drops"]["status"], "PARTIAL")
        self.assertEqual(d["preexisting_handling"]["status"], "PARTIAL")
        self.assertEqual(d["memory_low_water"]["values"]["min_min_int"], 18000)
        self.assertEqual(run("nav_burst_drop.log", mem_margin=20000)["stage_d"]["checks"]["memory_low_water"]["status"], "FAIL")
        self.assertEqual(r["per_app"]["other_apps"]["distinct_notifications"], 120)

    def test_malformed_file_reports_counts(self):
        r = run("malformed_lines.log")
        self.assertEqual(r["parse"]["malformed_total"], 10)
        self.assertEqual(r["parse"]["unknown_kinds"], {"status": 1, "config": 1, "rx": 1})

    def test_privacy_defaults(self):
        text = json.dumps(run("nav_positive.log")) + analyze.render(run("nav_positive.log"))
        for secret in ("com.example.chat", "Alder", "Birch", "2002"):
            self.assertNotIn(secret, text)
        private = json.dumps(run("nav_positive.log", include_text=True))
        self.assertIn("Alder Street", private)


class SyntheticScenarioTests(unittest.TestCase):
    def build(self, lines):
        return analyze.analyze(parse.parse_lines(lines), MAPS)

    def base(self):
        return ["ANCS app t_us=1000 uid=1 app=com.google.Maps allowed=1"]

    def snap(self, t, uid, text, ev="modified", flags="0x00"):
        h = text.encode().hex()
        return [f"ANCS ns t_us={t} ev={ev} flags={flags} cat=10 count=1 uid={uid}",
                f"ANCS attr t_us={t + 1} uid={uid} id=message len={len(text.encode())} hex={h}"]

    def test_guidance_after_disconnect_fails_unless_resubscribed(self):
        lines = self.base() + self.snap(2000, 1, "In 100 m, turn left", "added")
        lines += ["ANCS state t_us=3000 what=service-changed detail=x"] + self.snap(4000, 1, "In 50 m, turn left")
        self.assertEqual(self.build(lines)["stage_d"]["checks"]["no_guidance_after_disconnect"]["status"], "FAIL")
        ok = lines[:-2] + ["ANCS state t_us=3500 what=subscribed detail=x"] + lines[-2:]
        self.assertEqual(self.build(ok)["stage_d"]["checks"]["no_guidance_after_disconnect"]["status"], "PASS")

    def test_missing_distance_is_partial(self):
        lines = self.base() + self.snap(2000, 1, "Turn left onto X Road", "added") + self.snap(3000, 1, "Turn left onto X Road")
        r = self.build(lines)
        self.assertEqual(r["stage_c"]["verdict"], "PARTIAL")
        self.assertEqual(r["stage_c"]["fields"]["distance_to_maneuver"]["status"], "FAIL")

    def test_unknown_text_never_straight(self):
        lines = self.base() + self.snap(2000, 1, "Navigation in progress", "added")
        r = self.build(lines)
        self.assertEqual(r["stage_c"]["fields"]["next_maneuver"]["status"], "NOT-OBSERVED")
        self.assertEqual(r["stage_c"]["verdict"], "FAIL")

    def test_text_for_other_apps_is_flagged(self):
        lines = ["ANCS app t_us=1000 uid=9 app=com.example.chat allowed=0"] + self.snap(2000, 9, "hello there", "added")
        r = self.build(lines)
        self.assertEqual(r["stage_d"]["checks"]["no_text_fetched_for_other_apps"]["status"], "FAIL")

    def test_locked_marks(self):
        lines = self.base() + self.snap(2000, 1, "In 100 m, turn left", "added")
        lines += ["MARK t_us=2500 label=locked"] + self.snap(3000, 1, "In 50 m, turn left") + ["MARK t_us=4000 label=unlocked"]
        self.assertEqual(self.build(lines)["stage_d"]["checks"]["delivery_while_locked"]["status"], "PASS")

    def test_mark_without_t_uses_host_clock(self):
        lines = ["2026-12-02T10:00:00.000Z ANCS app t_us=1000000 uid=1 app=com.google.Maps allowed=1",
                 "2026-12-02T10:00:01.000Z ANCS ns t_us=2000000 ev=added flags=0x00 cat=10 count=1 uid=1",
                 "2026-12-02T10:00:02.000Z MARK t_us=- label=reroute",
                 "2026-12-02T10:00:03.000Z ANCS ns t_us=4000000 ev=modified flags=0x00 cat=10 count=1 uid=1"]
        deltas = self.build(lines)["cadence"]["mark_to_next_update_ms"]
        self.assertAlmostEqual(deltas[0]["delta_ms"], 1000, delta=1)


if __name__ == "__main__":
    unittest.main()
