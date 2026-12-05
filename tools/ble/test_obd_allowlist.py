"""The C++ request table in firmware/include/mfd/obd.hpp and the Python allowlist must be the same set."""
import pathlib
import re
import unittest

import obd_discovery as od

HEADER = pathlib.Path(__file__).resolve().parents[2] / "firmware/include/mfd/obd.hpp"


def cpp_requests():
    text = HEADER.read_text()
    block = re.search(r"wire_requests\[\]\s*=\s*\{(.*?)\};", text, re.S).group(1)
    block = re.sub(r"//[^\n]*", "", block)  # comments in the table
    return re.findall(r'"([^"]*)"', block)


# Never allowed, in either table: clear (04), freeze frame (Mode 02), VIN (0902), adapter reset and any command
# that stores or changes adapter settings or voltage calibration.
NEVER = ("04", "0902", "02", "0200", "0201", "0202", "0203", "02FF", "0903", "0905", "0907", "0908", "090A", "0901",
         "09", "0902\r", "ATZ", "ATSP0", "ATSP6",
         "ATSP", "ATWS", "ATCV", "ATCV1250", "ATPP", "ATPP0CSV", "ATD", "ATTP6", "ATSH7E0", "08", "0800", "0100\r04")


class AllowlistParity(unittest.TestCase):
    def test_same_commands(self):
        wire = cpp_requests()
        self.assertTrue(all(w.endswith("\\r") for w in wire), "every C++ request ends with CR")
        commands = [w[:-2] for w in wire]
        self.assertEqual(len(commands), len(set(commands)), "no duplicates in the C++ table")
        self.assertEqual(set(commands), set(od.ADAPTER_COMMANDS + od.ECU_COMMANDS))

    def test_python_refuses_what_cpp_does_not_list(self):
        for command in NEVER + ("010c ", "010c", "A", "0B", "05"):
            self.assertNotIn(command, [w[:-2] for w in cpp_requests()])
            with self.assertRaises(od.Refused):
                od.require_allowed(command)

    def test_the_code_services_are_read_only(self):
        commands = [w[:-2] for w in cpp_requests()]
        for command in ("03", "07", "0A"):
            self.assertIn(command, commands)
            self.assertEqual(od.require_allowed(command), command)
        # No Mode 02, 04 or 08 request and no Mode 09 request other than 0900 (bitmap), 0904 (calibration ID) and
        # 0906 (CVN), in any form. Never 0902 (VIN).
        for command in commands:
            if command.startswith("AT"):
                continue
            self.assertNotRegex(command, r"^(02|04|08)", command)
            self.assertTrue(not command.startswith("09") or command in ("0900", "0904", "0906"), command)
            self.assertTrue(command in ("03", "07", "0A") or command.startswith(("01", "09")), command)
        self.assertNotIn("0902", commands)

    def test_all_known_pids_are_allowlisted(self):
        for pid in (0x01, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x11, 0x12, 0x1C, 0x1F,
                    0x21, 0x2F, 0x42, 0x5C):
            self.assertIn("01%02X" % pid, [w[:-2] for w in cpp_requests()])

    def test_discovery_request_sequence_is_unchanged(self):
        # `vgate_probe.py pids` reads exactly these PIDs, in this order. Adding to the allowlist must not add to it.
        self.assertEqual(tuple(od.PRIORITY), (0x0C, 0x5C, 0x0F, 0x42, 0x05, 0x0B, 0x11, 0x0D, 0x04, 0x0E, 0x06, 0x07,
                                              0x2F, 0x1F))
        self.assertEqual(od.BITMAP_BASES, (0x00, 0x20, 0x40, 0x60, 0x80, 0xA0, 0xC0))
        self.assertEqual(od.SETUP_COMMANDS, ("ATE0", "ATL0", "ATS1", "ATH1"))


if __name__ == "__main__":
    unittest.main()
