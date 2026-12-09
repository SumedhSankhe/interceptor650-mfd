"""Deterministic host renderer checks; requires compiled fixture."""
import itertools
import json
import threading
import unittest
from http.server import ThreadingHTTPServer
from urllib.error import HTTPError
from urllib.request import urlopen

from server import Handler
from render import GLYPHS, HERE, MANEUVERS, MANEUVER_LABELS, MIRRORED, MODES, SCENARIOS, NAV_STATES, render, runtime_snapshot


class RenderTests(unittest.TestCase):
    def test_all_fixture_combinations(self):
        for mode, scenario, nav, unit in itertools.product(MODES, SCENARIOS, NAV_STATES, ("C", "F")):
            with self.subTest(mode=mode, scenario=scenario, nav=nav, unit=unit):
                svg = render(mode, scenario, nav, unit)
                self.assertIn('viewBox="0 0 466 466"', svg)
                self.assertIn("SIMULATOR · MOCK ONLY", svg)
                self.assertEqual("400 m" in svg, mode != "telemetry" and nav == "active")
                if mode != "navigation":
                    if scenario in ("stale", "disconnected"):
                        self.assertNotIn("14.2V", svg)
                        self.assertNotIn("108°C", svg)
                        self.assertNotIn("226°F", svg)
                        self.assertIn("STALE" if scenario == "stale" else "MISSING", svg)
                    elif scenario == "unsupported":
                        self.assertIn("UNSUPPORTED", svg)
                        self.assertIn("14.2V", svg)
                    else:
                        self.assertIn("108°C" if unit == "C" else "226°F", svg)
                        self.assertIn("14.2V", svg)

    def test_invalid_input(self):
        for args in [("bad",), ("telemetry", "bad"), ("hybrid", "normal", "bad"), ("telemetry", "normal", "active", "K")]:
            with self.assertRaises(ValueError):
                render(*args)

        for options in ({"maneuver": "unknown"}, {"distance": "-1"}, {"distance": "1e3"},
                        {"distance": "4294967296"}, {"exit_number": 256}, {"age": ""},
                        {"distance_unit": "bad"}, {"connection": "bad"}):
            with self.subTest(**options), self.assertRaises(ValueError):
                render(**options)

    def test_navigation_snapshot(self):
        self.assertIn("ROUNDABOUT · EXIT 3", render("hybrid", maneuver="roundabout", exit_number=3))
        self.assertIn("0 m", render("navigation", distance=0, age=2999))
        self.assertIn("STALE", render("navigation", age=3000))
        self.assertIn("ARRIVED", render("navigation", nav="arrived", age=10000))
        self.assertNotIn("400 m", render("navigation", connection="waiting"))
        self.assertIn("400 m", render("navigation", connection="reconnected"))
        self.assertIn("1310 ft", render("hybrid", unit="C", distance_unit="imperial"))

    def test_committed_snapshots(self):
        for name, args in [("telemetry", ("telemetry", "normal", "active")),
                           ("hybrid", ("hybrid", "normal", "active")),
                           ("degraded", ("hybrid", "stale", "disconnected"))]:
            self.assertEqual(render(*args), (HERE / "screenshots" / (name + ".svg")).read_text(encoding="utf-8"))


class ManeuverTableTests(unittest.TestCase):
    def test_tables_match_the_maneuver_enum(self):
        # One name, one label and one glyph per Maneuver value 0-19 (navigation.hpp).
        self.assertEqual(len(GLYPHS), 20)
        self.assertEqual(len(MANEUVERS), len(GLYPHS))
        self.assertEqual(len(MANEUVER_LABELS), len(GLYPHS))
        self.assertTrue(set(MIRRORED) <= set(range(len(GLYPHS))))


class RideDiagnosticsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        cls.server_thread = threading.Thread(target=cls.server.serve_forever)
        cls.server_thread.start()

    @classmethod
    def tearDownClass(cls):
        cls.server.shutdown()
        cls.server_thread.join()
        cls.server.server_close()

    def diagnostics(self, query, path="ride.json"):
        with urlopen(f"http://127.0.0.1:{self.server.server_port}/{path}?{query}", timeout=5) as response:
            self.assertEqual(response.headers.get_content_type(), "application/json")
            self.assertEqual(response.headers["Cache-Control"], "no-store")
            return json.load(response)

    def test_ride_lifecycle(self):
        stopped = self.diagnostics("scenario=ignition")
        self.assertEqual((stopped["rpm"], stopped["engine"], stopped["session"]), (0, "stopped", 1))
        stall = self.diagnostics("scenario=stall")
        self.assertEqual((stall["session"], stall["sync_requests"]), (1, 1))
        loss = self.diagnostics("scenario=ecu-loss")
        self.assertEqual((loss["rpm"], loss["engine"], loss["session"]), (None, "unknown", 1))
        reboot = self.diagnostics("scenario=power-loss")
        self.assertEqual((reboot["session"], reboot["recovered_records"]), (2, 2))
        self.assertIn("Truncated tail", reboot["recovery"])
        storage = self.diagnostics("scenario=storage-failure")
        self.assertEqual((storage["recording"], storage["last_error"]), ("degraded", "full"))
        resumed = self.diagnostics("scenario=storage-recovery")
        self.assertEqual((resumed["recording"], resumed["session"]), ("recording", 1))

    def test_shared_runtime_snapshot(self):
        query = "replay=timeline&mode=hybrid&step=7"
        result = self.diagnostics(query, "snapshot.json")
        state = result["diagnostics"]
        self.assertIsNone(state["oil_c"])
        self.assertEqual((state["ecu"], state["phone"], state["engine"]),
                         ("disconnected", "connected", "unknown"))
        self.assertIn("ROUNDABOUT · EXIT 2", result["svg"])
        self.assertIn(f'{state["voltage_v"]:.1f}V', result["svg"])
        self.assertEqual(result, self.diagnostics(query, "snapshot.json"))
        reboot = self.diagnostics("replay=timeline&mode=hybrid&step=17", "snapshot.json")
        self.assertEqual((reboot["diagnostics"]["session"], reboot["diagnostics"]["elapsed_ms"]), (2, 0))
        self.assertNotIn("400 m", reboot["svg"])
        with self.assertRaises(HTTPError) as invalid:
            self.diagnostics("replay=timeline&step=18", "snapshot.json")
        self.assertEqual(invalid.exception.code, 400)
        invalid.exception.close()

    def test_rider_clock(self):
        # 2026-11-30 20:05:00 UTC is 12:05 PM Pacific standard time.
        noon = 1796069100
        cases = (
            ({"clock": noon, "hour_format": "12"}, "12:05", "PM", "shown", "2026-11-30 12:05"),
            ({"clock": noon}, "12:05", "", "shown", "2026-11-30 12:05"),
            ({"clock": noon, "zone": "utc"}, "20:05", "", "shown", "2026-11-30 20:05"),
            ({"clock": noon + 11 * 3600 + 54 * 60}, "23:59", "", "shown", "2026-11-30 23:59"),
            ({"clock": noon + 11 * 3600 + 55 * 60}, "00:00", "", "shown", "2026-12-01 00:00"),
            ({"clock": noon, "clock_quality": "unverified"}, "--:--", "", "unverified", None),
            ({"clock": noon, "clock_quality": "unknown"}, "--:--", "", "unknown", None),
            ({"clock": "none"}, "--:--", "", "unknown", None),
            ({"clock": noon, "zone": "none"}, "--:--", "", "no-time-zone", None),
        )
        for options, text, suffix, availability, local in cases:
            with self.subTest(options=options):
                clock = runtime_snapshot("hybrid", **options)["rider_clock"]
                self.assertEqual((clock["text"], clock["suffix"], clock["availability"], clock["local"]),
                                 (text, suffix, availability, local))
        # The clock survives the power-loss replay only when a new reading is supplied.
        lost = runtime_snapshot(ride="power-loss")["rider_clock"]
        self.assertEqual((lost["text"], lost["availability"]), ("--:--", "unknown"))
        for options in ({"clock": noon, "clock_quality": "valid"}, {"clock": noon, "hour_format": "13"},
                        {"clock": noon, "zone": "mars"}, {"clock": "-1"}, {"clock": "1e9"}):
            with self.subTest(options=options), self.assertRaises(ValueError):
                runtime_snapshot(**options)

    def test_unknown_ride_scenario(self):
        for query in ("scenario=bad", "scenario="):
            with self.subTest(query=query), self.assertRaises(HTTPError) as response:
                self.diagnostics(query)
            self.assertEqual(response.exception.code, 400)
            response.exception.close()


if __name__ == "__main__":
    unittest.main()
