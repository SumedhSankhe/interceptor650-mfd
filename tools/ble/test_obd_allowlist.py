"""The C++ request table in firmware/include/mfd/obd.hpp and the Python allowlist must be the same set."""
import pathlib
import re
import unittest

import obd_discovery as od

HEADER = pathlib.Path(__file__).resolve().parents[2] / "firmware/include/mfd/obd.hpp"


def cpp_requests():
    text = HEADER.read_text()
    block = re.search(r"wire_requests\[\]\s*=\s*\{(.*?)\};", text, re.S).group(1)
    return re.findall(r'"([^"]*)"', block)


class AllowlistParity(unittest.TestCase):
    def test_same_commands(self):
        wire = cpp_requests()
        self.assertTrue(all(w.endswith("\\r") for w in wire), "every C++ request ends with CR")
        commands = [w[:-2] for w in wire]
        self.assertEqual(len(commands), len(set(commands)), "no duplicates in the C++ table")
        self.assertEqual(set(commands), set(od.ADAPTER_COMMANDS + od.ECU_COMMANDS))

    def test_python_refuses_what_cpp_does_not_list(self):
        for command in ("ATZ", "ATSP0", "ATWS", "ATCV", "ATPP", "0902", "03", "04", "07", "0A", "08", "010C ", "010c"):
            self.assertNotIn(command, [w[:-2] for w in cpp_requests()])
            with self.assertRaises(od.Refused):
                od.require_allowed(command)


if __name__ == "__main__":
    unittest.main()
