"""Classifier tests. They check the HYPOTHESIS table, not real Google Maps behaviour."""
import unittest

from guidance import classify


class GuidanceTests(unittest.TestCase):
    def test_turns_metric_and_imperial(self):
        g = classify("In 300 m", "", "Turn left onto Alder Street")
        self.assertEqual((g.kind, g.maneuver, g.distance_m, g.road), ("guidance", 2, 300, "Alder Street"))
        g = classify("", "", "In 300 m, turn right")
        self.assertEqual((g.maneuver, g.distance_m, g.road), (3, 300, None))
        g = classify("0.5 mi", "", "Turn right onto Fennel Lane")
        self.assertEqual((g.maneuver, g.distance_m), (3, 805))
        self.assertEqual(classify("In 500 ft", "", "Turn left").distance_m, 152)
        self.assertEqual(classify("", "", "In 100 yards, turn left").distance_m, 91)
        self.assertEqual(classify("", "", "In 1.2 km turn left").distance_m, 1200)
        self.assertEqual(classify("", "", "In 1,2 km turn left").distance_m, 1200)
        self.assertEqual(classify("", "", "In 1,200 ft turn left").distance_m, 366)

    def test_maneuver_table(self):
        cases = {"Slight left onto Elm Road": 6, "Slight right": 7, "Keep left at the fork": 8, "Keep right": 9,
                 "Make a U-turn": 4, "Continue on Quill Road": 1, "Continue straight": 1, "Turn sharp left": 2,
                 "Bear right": 7}
        for text, maneuver in cases.items():
            self.assertEqual(classify("", "", text).maneuver, maneuver, text)

    def test_roundabout_exit(self):
        g = classify("", "", "At the roundabout, take the 2nd exit onto Birch Road")
        self.assertEqual((g.maneuver, g.exit, g.road), (5, 2, "Birch Road"))
        self.assertEqual(classify("", "", "At the roundabout, take the third exit").exit, 3)
        self.assertIsNone(classify("", "", "Enter the roundabout").exit)

    def test_kinds(self):
        self.assertEqual(classify("Rerouting...").kind, "reroute")
        self.assertEqual(classify("", "", "You have arrived").kind, "arrival")
        g = classify("", "", "Your destination is on the left")
        self.assertEqual((g.kind, g.maneuver), ("arrival", 0))
        h = classify("Head north on Quill Road")
        self.assertEqual((h.kind, h.maneuver, h.compass_only, h.road), ("guidance", 0, True, "Quill Road"))

    def test_unknown_is_refused(self):
        for text in ("Navigation in progress", "Google Maps", "Lunch with Sam at 12:30", "Take the ramp on the left",
                     "Exit toward downtown", "Arrive at 10:45", "Wi-Fi connected"):
            g = classify("", "", text)
            self.assertEqual((g.maneuver, g.kind), (0, "other"), text)
        g = classify("", "", "")
        self.assertEqual((g.maneuver, g.kind, g.rule), (0, "other", "empty"))

    def test_eta_is_not_a_maneuver_distance(self):
        g = classify("12 min · 3.4 km", "", "Turn left onto Alder Street")
        self.assertEqual((g.maneuver, g.distance_m, g.has_eta, g.remaining_m), (2, None, True, 3400))
        g = classify("In 300 m", "12 min · 3.4 km", "Turn left")
        self.assertEqual((g.distance_m, g.remaining_m), (300, 3400))

    def test_minutes_are_not_metres(self):
        self.assertIsNone(classify("", "", "Turn left in 5 min").distance_m)


if __name__ == "__main__":
    unittest.main()
