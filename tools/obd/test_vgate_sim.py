"""Tests for the Vgate adapter simulator's reply logic (no Bluetooth, no winrt).

Run from the repository root:
    python -m unittest discover -s tools/obd -p "test_vgate_sim.py" -v
"""
import contextlib
import io
import re
import tempfile
import unittest
from pathlib import Path

import vgate_sim as sim_mod
from vgate_sim import PARAMS, PROMPT, Simulator

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
TSV = HERE / "reconstructed-64.tsv"
OBD_HPP = REPO / "firmware" / "include" / "mfd" / "obd.hpp"
TOLERANCE = 0.8  # one least significant bit of the coarsest encoding is 0.78 (trims)


def reply(sim, cmd):
    """The reply text for one command: the last chunk without its prompt."""
    chunks = sim.respond(cmd)
    assert chunks[-1].endswith(PROMPT), chunks
    return chunks[-1][: -len(PROMPT)]


def firmware_decode(pid, payload):
    """Decode a Mode 01 payload with the formulas in firmware/include/mfd/obd.hpp decode() and values.tsv."""
    a = payload[0]
    b = payload[1] if len(payload) > 1 else 0
    word = 256 * a + b
    if pid == 0x0C:
        return word / 4
    if pid in (0x5C, 0x0F, 0x05):
        return a - 40.0
    if pid == 0x0B or pid == 0x0D:
        return float(a)
    if pid == 0x0E:
        return a / 2.0 - 64
    if pid in (0x04, 0x11, 0x2F):
        return round(a * 1000.0 / 255) / 10
    if pid in (0x06, 0x07, 0x08, 0x09):
        return round((a - 128) * 1000.0 / 128) / 10
    raise AssertionError("no formula for %02X" % pid)


def tsv_rows():
    rows = []
    for line in TSV.read_text(encoding="utf-8").splitlines()[1:]:
        cells = line.split("\t")
        rows.append((cells[0], cells[1:]))
    return rows


class WireList(unittest.TestCase):
    def test_matches_firmware_wire_requests(self):
        text = OBD_HPP.read_text(encoding="utf-8")
        block = text[text.index("wire_requests[] = {"): text.index("};", text.index("wire_requests[] = {"))]
        firmware = re.findall(r'"([A-Z0-9@]+)\\r"', block)
        self.assertEqual(firmware, sim_mod.WIRE_REQUESTS)


class Setup(unittest.TestCase):
    def test_setup_commands_return_ok(self):
        s = Simulator(1)
        for cmd in ("ATE0", "ATL0", "ATS1", "ATH1"):
            self.assertEqual(reply(s, cmd), "OK", cmd)

    def test_identity_commands(self):
        s = Simulator(1)
        self.assertEqual(reply(s, "ATI"), "ELM327 v2.3")
        self.assertEqual(reply(s, "AT@1"), "OBDII to RS232 Interpreter")
        self.assertEqual(reply(s, "ATDP"), "AUTO, ISO 15765-4 (CAN 11/500)")
        self.assertEqual(reply(s, "ATDPN"), "A6")

    def test_voltage_has_one_decimal(self):
        s = Simulator(1)
        for _ in range(50):
            s.step()
            self.assertRegex(reply(s, "ATRV"), r"^\d+\.\dV$")

    def test_echo_until_ate0(self):
        s = Simulator(1)
        self.assertEqual(s.respond("ATI"), ["ATI\r", "ELM327 v2.3\r\r>"])
        self.assertEqual(s.respond("ATE0"), ["ATE0\r", "OK\r\r>"])
        self.assertEqual(s.respond("ATI"), ["ELM327 v2.3\r\r>"])

    def test_headers_after_ath1(self):
        s = Simulator(1)
        self.assertEqual(reply(s, "0100"), "41 00 B7 BE C0 11")
        reply(s, "ATH1")
        self.assertEqual(reply(s, "0100"), "7E8 06 41 00 B7 BE C0 11")


class Bitmaps(unittest.TestCase):
    def test_bitmaps_match_tsv(self):
        s = Simulator(1)
        s.respond("ATH1")
        tsv = {name: cells for name, cells in tsv_rows()}
        for cmd, base in (("0100", 0x00), ("0120", 0x20), ("0140", 0x40)):
            expected = tsv[cmd]
            self.assertEqual(set(expected), {expected[0]}, "TSV columns differ for " + cmd)
            payload = expected[0].replace(" ", "")
            self.assertEqual(sim_mod.BITMAPS[base], payload, cmd)
            self.assertEqual(reply(s, cmd), "7E8 06 41 %02X %s" % (base, " ".join(payload[i:i + 2] for i in range(0, 8, 2))))

    def test_bitmap_ranges_end_as_the_firmware_expects(self):
        # 0140 ends with a clear bit, so the firmware never asks for 0160; 0100 and 0120 set their last bit.
        self.assertEqual(int(sim_mod.BITMAPS[0x40], 16) & 1, 0)
        self.assertEqual(int(sim_mod.BITMAPS[0x00], 16) & 1, 1)
        self.assertEqual(int(sim_mod.BITMAPS[0x20], 16) & 1, 1)

    def test_every_simulated_pid_is_supported(self):
        supported = sim_mod.supported_pids()
        for pid in list(PARAMS) + list(sim_mod.STATIC):
            self.assertIn(pid, supported, "%02X is not in the support bitmaps" % pid)

    def test_unsupported_pids_get_no_data(self):
        s = Simulator(1)
        s.respond("ATH1")
        for cmd in ("0142", "0105", "012F", "011F", "0160"):
            self.assertEqual(reply(s, cmd), "NO DATA", cmd)
        s = Simulator(1, mode09=False)
        s.respond("ATH1")
        for cmd in ("0900", "0904", "0906"):
            self.assertEqual(reply(s, cmd), "NO DATA", cmd)


class Decoding(unittest.TestCase):
    def test_formulas_reproduce_tsv_decoded_values(self):
        # Values are the ones values.tsv and the bench record give for these raw payloads.
        self.assertEqual(firmware_decode(0x0C, bytes.fromhex("1958")), 1622)
        self.assertEqual(firmware_decode(0x0C, bytes.fromhex("19C1")), 1648.25)
        self.assertEqual(firmware_decode(0x5C, bytes([0x39])), 17)
        self.assertEqual(firmware_decode(0x0F, bytes([0x3A])), 18)
        self.assertEqual(firmware_decode(0x0E, bytes([0xAA])), 21)
        self.assertEqual(firmware_decode(0x0B, bytes([0x3E])), 62)
        self.assertEqual(firmware_decode(0x07, bytes([0x81])), 0.8)
        self.assertAlmostEqual(firmware_decode(0x11, bytes([0x29])), 16.1, places=6)
        self.assertAlmostEqual(firmware_decode(0x06, bytes([0x7A])), -4.7, places=6)

    def test_encode_round_trips_through_firmware_formula(self):
        for pid in PARAMS:
            for value in (PARAMS[pid].lo, PARAMS[pid].mean, PARAMS[pid].hi):
                raw = sim_mod.encode(pid, value)
                self.assertLess(abs(firmware_decode(pid, raw) - value), TOLERANCE, "%02X %s" % (pid, value))


class PidReplies(unittest.TestCase):
    def test_each_pid_reply_decodes_inside_its_clamp(self):
        for seed in (1, 2, 3):
            s = Simulator(seed)
            s.respond("ATH1")
            for _ in range(2000):
                s.step()
                for pid, p in PARAMS.items():
                    text = reply(s, "01%02X" % pid)
                    data = bytes.fromhex("".join(text.split()[2:]))  # "7E8 PCI 41 PID data..."
                    self.assertEqual(data[:2], bytes([0x41, pid]), text)
                    value = firmware_decode(pid, data[2:])
                    self.assertGreaterEqual(value, p.lo - TOLERANCE, "%02X %s" % (pid, text))
                    self.assertLessEqual(value, p.hi + TOLERANCE, "%02X %s" % (pid, text))
                volts = float(reply(s, "ATRV")[:-1])
                self.assertGreaterEqual(volts, sim_mod.ADAPTER_VOLTAGE.lo - 0.05)
                self.assertLessEqual(volts, sim_mod.ADAPTER_VOLTAGE.hi + 0.05)

    def test_static_status_replies_are_the_recorded_payloads(self):
        s = Simulator(1)
        s.respond("ATH1")
        for pid, payload in sim_mod.STATIC.items():
            self.assertEqual(reply(s, "01%02X" % pid), "7E8 %02X 41 %02X %s" % (
                len(payload) // 2 + 2, pid, " ".join(payload[i:i + 2] for i in range(0, len(payload), 2))))

    def test_values_move_slowly(self):
        s = Simulator(9)
        previous = s.values[0x0C]
        steps = []
        for _ in range(500):
            s.step()
            steps.append(abs(s.values[0x0C] - previous))
            previous = s.values[0x0C]
        self.assertLess(sum(steps) / len(steps), PARAMS[0x0C].sd)

    def test_dtc_no_codes(self):
        s = Simulator(1)
        self.assertEqual(reply(s, "03"), "43 00")
        self.assertEqual(reply(s, "07"), "47 00")
        self.assertEqual(reply(s, "0A"), "4A 00")
        s.respond("ATH1")
        self.assertEqual(reply(s, "03"), "7E8 02 43 00")
        self.assertEqual(reply(s, "07"), "7E8 02 47 00")
        self.assertEqual(reply(s, "0A"), "7E8 02 4A 00")


class BikeStatus(unittest.TestCase):
    """SYNTHETIC status scenarios for the bench: the light, codes per service, NO DATA and the 0103 payload."""

    def headers_on(self, status):
        s = Simulator(1, status=status)
        s.respond("ATH1")
        return s

    def test_encode_dtc_is_j2012(self):
        self.assertEqual(sim_mod.encode_dtc("P0133"), [0x01, 0x33])
        self.assertEqual(sim_mod.encode_dtc("C0123"), [0x41, 0x23])
        self.assertEqual(sim_mod.encode_dtc("B1A2F"), [0x9A, 0x2F])
        self.assertEqual(sim_mod.encode_dtc("U3FFF"), [0xFF, 0xFF])
        for bad in ("P4133", "X0133", "P013", "p0133"):
            with self.assertRaises(ValueError):
                sim_mod.encode_dtc(bad)

    def test_light_on_with_two_stored_codes(self):
        s = self.headers_on(sim_mod.Status(stored=["P0133", "P0171"], mil=True))
        self.assertEqual(reply(s, "0101"), "7E8 06 41 01 82 44 6C 00")
        self.assertEqual(reply(s, "03"), "7E8 06 43 02 01 33 01 71")
        self.assertEqual(reply(s, "07"), "7E8 02 47 00")

    def test_pending_and_permanent(self):
        s = self.headers_on(sim_mod.Status(pending=["P0300"], permanent=["P0133", "P0171", "P0300"]))
        self.assertEqual(reply(s, "0101"), "7E8 06 41 01 00 44 6C 00")  # pending codes are not counted by 0101
        self.assertEqual(reply(s, "07"), "7E8 04 47 01 03 00")
        # Eight bytes: a first frame and a consecutive frame, as the adapter prints a multi-frame reply.
        self.assertEqual(reply(s, "0A"), "7E8 10 08 4A 03 01 33 01 71\r7E8 21 03 00 00 00 00 00 00")

    def test_light_and_codes_appear_after_a_delay(self):
        s = self.headers_on(sim_mod.Status(stored=["P0133"], mil=True, after_s=3))
        for _ in range(2):
            s.step()
        self.assertEqual(reply(s, "0101"), "7E8 06 41 01 00 44 6C 00")
        self.assertEqual(reply(s, "03"), "7E8 02 43 00")
        s.step()
        self.assertEqual(reply(s, "0101"), "7E8 06 41 01 81 44 6C 00")
        self.assertEqual(reply(s, "03"), "7E8 04 43 01 01 33")

    def test_no_data_and_the_bike_loop_value(self):
        s = self.headers_on(sim_mod.Status(no_data=["0101", "0a"], fuel="2100"))
        self.assertEqual(reply(s, "0101"), "NO DATA")
        self.assertEqual(reply(s, "0A"), "NO DATA")
        self.assertEqual(reply(s, "0103"), "7E8 04 41 03 21 00")

    def test_defaults_are_unchanged(self):
        s = self.headers_on(None)
        self.assertEqual(reply(s, "0101"), "7E8 06 41 01 00 44 6C 00")
        self.assertEqual(reply(s, "0103"), "7E8 04 41 03 02 00")

    def test_bad_settings_are_refused(self):
        with self.assertRaises(ValueError):
            sim_mod.Status(stored=["P0133X"])
        with self.assertRaises(ValueError):
            sim_mod.Status(fuel="21")


class Mode09(unittest.TestCase):
    """SYNTHETIC replies in the J1979 layout. The real ECU's Mode 09 format had not been captured."""

    def test_bitmap_and_cvn_single_frames(self):
        s = Simulator(1)
        s.respond("ATH1")
        self.assertEqual(reply(s, "0900"), "7E8 06 49 00 14 00 00 00")
        self.assertEqual(reply(s, "0906"), "7E8 07 49 06 01 53 49 4D 30")

    def test_calid_is_multiframe_with_padding(self):
        s = Simulator(1)
        s.respond("ATH1")
        lines = reply(s, "0904").split(chr(13))
        self.assertEqual(lines, ["7E8 10 13 49 04 01 53 49 4D", "7E8 21 55 4C 41 54 45 44 2D",
                                 "7E8 22 43 41 4C 2D 30 30 00"])
        data = bytes.fromhex(lines[0][10:]) + bytes.fromhex(lines[1][7:]) + bytes.fromhex(lines[2][7:])[:6]
        self.assertEqual(data, bytes([0x49, 0x04, 0x01]) + b"SIMULATED-CAL-00")

    def test_without_headers_or_when_off_there_is_no_data(self):
        self.assertEqual(reply(Simulator(1), "0900"), "NO DATA")  # ATH1 not sent yet
        s = Simulator(1, mode09=False)
        s.respond("ATH1")
        for cmd in ("0900", "0904", "0906"):
            self.assertEqual(reply(s, cmd), "NO DATA")

    def test_vin_and_other_pids_are_refused(self):
        s = Simulator(1)
        s.respond("ATH1")
        for cmd in ("0902", "0901", "0903", "0905", "0908", "090A", "09", "0A04"):
            self.assertEqual(reply(s, cmd), "?", cmd)
        self.assertNotIn("0902", sim_mod.WIRE_REQUESTS)


class Refusals(unittest.TestCase):
    def test_forbidden_and_unlisted_commands_get_question_mark(self):
        s = Simulator(1)
        for cmd in ("ATZ", "ATSP0", "ATSP6", "ATTP6", "ATWS", "ATCV1200", "ATPP0FSV01", "ATSP", "04", "0400",
                    "0902", "02", "08", "0200", "09", "0A00", "ATXX", "ATE1", "ATS0", "ATL1", ""):
            self.assertEqual(reply(s, cmd), "?", repr(cmd))

    def test_forbidden_commands_change_nothing(self):
        s = Simulator(1)
        s.respond("ATH1")
        before = reply(s, "010C")
        for cmd in ("ATZ", "ATSP6", "ATWS", "ATCV1200", "ATPP0FSV01", "04"):
            reply(s, cmd)
        self.assertTrue(s.headers)
        self.assertTrue(reply(s, "010C").startswith("7E8 04 41 0C "))
        self.assertIsNotNone(before)


class SyntheticUds(unittest.TestCase):
    """--uds-test-data: service 0x22 answered with SYNTHETIC test data (never the bike's identifiers)."""

    def sim(self):
        s = Simulator(1, uds=True)
        for cmd in ("ATE0", "ATH1"):
            s.respond(cmd)
        return s

    def test_off_by_default(self):
        s = Simulator(1)
        s.respond("ATH1")
        self.assertEqual(reply(s, "22F187"), "?")
        self.assertEqual(reply(s, "ATSH7E0"), "?")

    def test_positive_single_frame(self):
        s = self.sim()
        text = reply(s, "22F187")
        self.assertTrue(text.startswith("7E8 10 0C 62 F1 87 53 59"), text)  # 12 bytes: first frame, one consecutive
        self.assertEqual(len(text.split("\r")), 2)

    def test_multi_frame_reassembles(self):
        s = self.sim()
        data = reassemble(reply(s, "22F1A0"))
        self.assertEqual(data[:3], bytes([0x62, 0xF1, 0xA0]))
        self.assertEqual(data[3:], sim_mod.SYNTHETIC_DIDS[0xF1A0])

    def test_switch_and_counter_move(self):
        s = self.sim()
        self.assertEqual(reply(s, "220102"), "7E8 04 62 01 02 00")
        s.switch = 1
        self.assertEqual(reply(s, "220102"), "7E8 04 62 01 02 01")
        s.step()
        self.assertEqual(reply(s, "221005"), "7E8 05 62 10 05 00 01")

    def test_unknown_identifier_is_out_of_range(self):
        s = self.sim()
        self.assertEqual(reply(s, "220BAD"), "7E8 03 7F 22 31")

    def test_identifying_identifiers_are_refused(self):
        s = self.sim()
        for did in sim_mod.IDENTIFYING_DIDS:
            self.assertEqual(reply(s, "22%04X" % did), "?")

    def test_forbidden_services_still_refused(self):
        s = self.sim()
        for cmd in ("1001", "1003", "2701", "2EF18000", "2F0100", "3101", "14FFFFFF", "1101", "2801", "8501", "3400", "3700",
                    "04", "ATZ", "ATSP6", "ATWS", "ATCV1200", "ATPP0FSV01", "22", "22F1", "22F1800"):
            self.assertEqual(reply(s, cmd), "?", repr(cmd))

    def test_other_read_only_services(self):
        s = self.sim()
        self.assertEqual(reply(s, "215A"), "7E8 05 61 5A 11 22 33")
        self.assertEqual(reply(s, "2101"), "7E8 03 7F 21 11")
        self.assertEqual(reply(s, "0600"), "7E8 06 46 00 C0 00 00 00")
        self.assertEqual(reply(s, "0601"), "NO DATA")
        vin = reassemble(reply(s, "0902"))
        self.assertEqual(vin[:3], bytes([0x49, 0x02, 0x01]))
        self.assertEqual(vin[3:], sim_mod.SYNTHETIC_VIN)
        self.assertEqual(reassemble(reply(s, "090A"))[3:], sim_mod.SYNTHETIC_ECU_NAME)
        self.assertEqual(reply(Simulator(1), "215A"), "?")   # off by default
        self.assertEqual(reply(Simulator(1, uds=True), "215A"), "NO DATA")  # headers not on yet
        s.uds_awake = False
        for cmd in ("215A", "0600", "0902", "090A"):
            self.assertEqual(reply(s, cmd), "NO DATA", cmd)

    def test_asleep_ecu_is_silent(self):
        s = self.sim()
        s.uds_awake = False
        for cmd in ("22F187", "220BAD", "0100", "010C", "03"):
            self.assertEqual(reply(s, cmd), "NO DATA", cmd)
        self.assertTrue(reply(s, "ATRV").endswith("V"))
        s.uds_awake = True
        self.assertTrue(reply(s, "0100").startswith("7E8"))

    def test_labelled_synthetic(self):
        self.assertIn("SYNTHETIC", sim_mod.__doc__)
        self.assertIn("NOT identifiers or values from the motorcycle", sim_mod.__doc__)


def reassemble(text):
    """ISO 15765-2 message bytes from the adapter's lines (first frame and consecutive frames)."""
    lines = [l.split() for l in text.split("\r")]
    first = [int(x, 16) for x in lines[0][1:]]
    if first[0] >> 4 == 0:
        return bytes(first[1:1 + first[0]])
    total = ((first[0] & 15) << 8) | first[1]
    data = first[2:]
    for n, line in enumerate(lines[1:], 1):
        frame = [int(x, 16) for x in line[1:]]
        assert frame[0] == 0x20 | (n & 15)
        data += frame[1:]
    return bytes(data[:total])


class Determinism(unittest.TestCase):
    def test_same_seed_same_sequence(self):
        def run(seed):
            s = Simulator(seed)
            s.respond("ATH1")
            out = []
            for _ in range(60):
                s.step()
                out.extend(reply(s, "01%02X" % pid) for pid in PARAMS)
                out.append(reply(s, "ATRV"))
            return out

        self.assertEqual(run(42), run(42))
        self.assertNotEqual(run(42), run(43))


class Derive(unittest.TestCase):
    def test_derive_reads_valid_sums_and_voltage(self):
        lines = [
            "2026-12-03T20:32:31.875Z I (59963) obd: OBD sum pid=010C name=engine_rpm q=valid link=1 t=59052 "
            "age=196 raw=2E23 engine_rpm=2952.75rpm\n",
            "2026-12-03T20:32:31.875Z I (59964) obd: OBD sum pid=010C name=engine_rpm q=missing link=0 t=0 "
            "age=1 raw=- \n",
            "2026-12-03T20:32:31.875Z I (59965) obd: OBD sum pid=0101 name=monitor_status q=valid link=1 t=1 "
            "age=2 raw=00446C00 monitor=x\n",
            "2026-12-03T20:32:31.875Z I (59966) obd: OBD reading m=voltage_raw q=valid src=adapter v=10.700 at=1\n",
        ]
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "log.txt"
            path.write_text("".join(lines), encoding="utf-8")
            buf = io.StringIO()
            with contextlib.redirect_stdout(buf):
                try:
                    sim_mod.derive(path)
                except SystemExit:
                    pass
        self.assertIn('0x0C: Param("engine_rpm", "rpm", 2952.75, 0.00, 2952.75, 2952.75),  # n=1', buf.getvalue())
        self.assertIn("ADAPTER_VOLTAGE = Param(\"adapter_voltage\", \"V\", 10.70, 0.00, 10.70, 10.70)  # n=1",
                      buf.getvalue())
        self.assertIn("# static 0101: 00446C00 x1", buf.getvalue())


class Fixed(unittest.TestCase):
    """--fixed holds chosen PIDs (a stopped bike at idle for the stopped-only gestures, #123)."""

    def test_fixed_values_hold_through_steps(self):
        s = Simulator(7, fixed=sim_mod.parse_fixed("0D=0,0C=1100"))
        for _ in range(30):
            s.step()
            self.assertEqual(s.values[0x0D], 0.0)
            self.assertEqual(s.values[0x0C], 1100.0)
        self.assertTrue(reply(s, "010D").endswith("41 0D 00"), reply(s, "010D"))

    def test_other_values_unchanged_by_fixing(self):
        a, b = Simulator(7), Simulator(7, fixed={0x0D: 0.0})
        for _ in range(10):
            a.step()
            b.step()
        self.assertEqual(a.values[0x5C], b.values[0x5C])

    def test_parse_rejects_unknown_pid(self):
        with self.assertRaises(ValueError):
            sim_mod.parse_fixed("FF=1")
        self.assertEqual(sim_mod.parse_fixed(""), {})


if __name__ == "__main__":
    unittest.main()
