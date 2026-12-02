import pathlib
import re
import unittest

import obd_discovery as od


def unescape(text):
    """Vector lines carry control characters as backslash, x and two hex digits (the C++ reader does the same)."""
    return re.sub(r"\\x([0-9A-Fa-f]{2})", lambda m: chr(int(m.group(1), 16)), text)


class SharedVectors(unittest.TestCase):
    def test_lines(self):
        path = pathlib.Path(__file__).resolve().parents[1] / "obd/vectors.tsv"
        for row in path.read_text().split("\n"):
            row = row.rstrip("\r")
            if not row:
                continue
            cmd, headers, line, kind, header, payload = row.split("\t")
            line = unescape(line)
            with self.subTest(line=line):
                r = od.parse_reply(cmd, line, headers == "1")
                if r["frames"]:
                    f, = r["frames"]
                    self.assertEqual((f["status"], f["header"] or "-", f.get("payload", "-")),
                                     (kind.lower(), header, payload.replace(" ", "")))
                elif kind == "Echo":
                    self.assertTrue(r["echo"])
                else:
                    key = {"Status": "status_lines", "Answer": "answer", "Error": "errors",
                           "Unrecognized": "unrecognized"}[kind]
                    self.assertEqual(r[key], [line.strip()])

    def test_values(self):
        path = pathlib.Path(__file__).resolve().parents[1] / "obd/values.tsv"
        for row in path.read_text().splitlines():
            cmd, payload, value, unit = row.split("\t")
            pid = int(cmd[2:], 16)
            with self.subTest(cmd=cmd, payload=payload):
                if value == "-":
                    with self.assertRaises(ValueError):
                        od.decode_value(pid, payload)
                else:
                    self.assertEqual(od.decode_value(pid, payload), {"value": float(value), "unit": unit})


if __name__ == "__main__":
    unittest.main()
