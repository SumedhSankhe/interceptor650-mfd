"""Offline tests for the read-only OBD discovery (no BLE, no adapter, no ECU).

Scripted replies are synthetic. The 0100 bitmap B7BEC011 and 0140 bitmap 00000010 are the values in
the independent 2019 transcript cited in docs/research/phase-2-ecu.md, used here only as decoding
vectors; they say nothing about the 2023 US motorcycle.
"""
import asyncio
from unittest import TestCase

import obd_discovery as od


class FakeAdapter:
    """Answers allowlisted commands from a script, delivering each reply in the given chunks."""

    def __init__(self, script, echo=False, chunk=None):
        self.script = dict(script)
        self.sent = []
        self.echo = echo
        self.chunk = chunk  # split replies into chunks of this many bytes (None = whole)
        self.elm = None
        self.drop_link_on = None
        self.delays = {}  # command -> seconds before the first chunk
        self.fail_on = None  # command whose BLE write raises
        self.fail_lost = False  # also report a disconnect before raising, as bleak does on link loss

    async def write(self, data):
        cmd = data.decode("ascii").rstrip("\r")
        self.sent.append(cmd)
        if cmd == self.fail_on:
            if self.fail_lost:
                self.elm.lost()
            raise OSError("simulated GATT write failure")
        if cmd == self.drop_link_on:
            asyncio.get_running_loop().call_soon(self.elm.lost)
            return
        reply = self.script.get(cmd, "?\r\r>")
        if reply is None:
            return  # silent: no prompt ever
        text = ((cmd + "\r") if self.echo else "") + reply
        if cmd == "ATE0":
            self.echo = False
        raw = text.encode("ascii")
        size = self.chunk or len(raw)
        loop = asyncio.get_running_loop()
        delay = self.delays.get(cmd, 0)
        for i in range(0, len(raw), size):
            loop.call_later(delay, self.elm.on_notify, raw[i:i + size])


BASE_SCRIPT = {
    "ATI": "ELM327 v2.3\r\r>",
    "AT@1": "OBDII to RS232 Interpreter\r\r>",
    "ATRV": "12.4V\r\r>",
    "ATE0": "OK\r\r>",
    "ATL0": "OK\r\r>",
    "ATS1": "OK\r\r>",
    "ATH1": "OK\r\r>",
    "0100": "SEARCHING...\r7E8 06 41 00 B7 BE C0 11\r\r>",
    "ATDP": "AUTO, ISO 15765-4 (CAN 11/500)\r\r>",
    "ATDPN": "A6\r\r>",
    "0120": "7E8 06 41 20 80 00 00 01\r\r>",  # 0x21 and 0x40 (continue)
    "0140": "7E8 06 41 40 00 00 00 10\r\r>",  # 0x5C only, no continuation
    "010C": "7E8 04 41 0C 1A F8\r\r>",
    "015C": "7E8 03 41 5C 78\r\r>",
    "010F": "7E8 03 41 0F 46\r\r>",
    "0104": "7E8 03 41 04 FF\r\r>",
    "0106": "7E8 03 41 06 80\r\r>",
    "0107": "NO DATA\r\r>",
    "010B": "7E8 03 41 0B 64\r\r>",
    "010D": "7E8 03 41 0D 00\r\r>",
    "010E": "7E8 03 41 0E 80\r\r>",
    "0111": "7E8 04 41 11 33 00\r\r>",  # one byte too many: malformed
}


def run_discover(script, **kw):
    lines, records = [], []
    fake = FakeAdapter(script, echo=kw.pop("echo", True), chunk=kw.pop("chunk", None))
    drop = kw.pop("drop_link_on", None)
    elm = od.Elm(fake.write, lambda **r: records.append(r), grace=kw.pop("grace", 0.05))
    fake.elm, fake.drop_link_on = elm, drop
    fake.delays = kw.pop("delays", {})
    fake.fail_on = kw.pop("fail_on", None)
    fake.fail_lost = kw.pop("fail_lost", False)

    async def go():
        return await od.discover(elm, first_deadline=0.2, deadline=0.1, show=lines.append, **kw)

    return asyncio.run(go()), fake, records


class AllowlistTest(TestCase):
    def test_exact_allowlist_is_accepted(self):
        for cmd in od.ADAPTER_COMMANDS + od.ECU_COMMANDS:
            self.assertEqual(od.require_allowed(cmd), cmd)

    def test_everything_else_is_refused(self):
        refused = ["0902", "0903", "0905", "090A", "0901", "0908", "04", "0800", "0200", "0201", "2F", "3101", "3B90", "22F190",
                   "1003", "2701", "14FF00", "0102", "0120 1", "0100\r0902", "0100\r", " 0100", "atrv",
                   "ATZ", "ATWS", "ATD", "ATSP0", "ATSP6", "ATTP6", "ATCV1250", "ATPP0CSV", "ATSH7E0", "ATMA",
                   "ATCRA7E8", "STDI", "", None, 0x0100]
        for cmd in refused:
            with self.assertRaises(od.Refused, msg=repr(cmd)):
                od.require_allowed(cmd)

    def test_transact_refuses_before_writing(self):
        fake = FakeAdapter({})
        elm = od.Elm(fake.write, lambda **r: None)
        fake.elm = elm
        for cmd in ("0902", "04", "ATSP0"):
            with self.assertRaises(od.Refused):
                asyncio.run(elm.transact(cmd, 0.1))
        self.assertEqual(fake.sent, [])


class ReassemblyTest(TestCase):
    RAW = b"0100\rSEARCHING...\r7E8 06 41 00 B7 BE C0 11\r7E9 06 41 00 98 18 00 01\r\r>"

    def test_every_split_point_gives_the_same_reply(self):
        expected = None
        for cut in range(1, len(self.RAW)):
            for size in (cut, 1):
                asm = od.Assembler()
                done = False
                for i in range(0, len(self.RAW), size):
                    done = asm.feed(self.RAW[i:i + size])
                self.assertTrue(done)
                reply = od.parse_reply("0100", asm.text())
                if expected is None:
                    expected = reply
                self.assertEqual(reply, expected)
        self.assertTrue(expected["echo"])
        self.assertEqual(expected["status_lines"], ["SEARCHING..."])
        self.assertEqual([f["header"] for f in expected["frames"]], ["7E8", "7E9"])

    def test_prompt_alone_in_last_chunk(self):
        asm = od.Assembler()
        self.assertFalse(asm.feed(b"12.4V\r\r"))
        self.assertTrue(asm.feed(b">"))
        self.assertEqual(od.parse_reply("ATRV", asm.text())["answer"], ["12.4V"])

    def test_overflow_is_flagged(self):
        asm = od.Assembler()
        asm.feed(b"7E8 " * 2000)
        asm.feed(b">")
        self.assertTrue(asm.overflow)


class ParseTest(TestCase):
    def test_no_data_and_searching(self):
        r = od.parse_reply("0100", "SEARCHING...\rNO DATA\r\r")
        self.assertEqual(r["status_lines"], ["SEARCHING..."])
        self.assertEqual(r["errors"], ["NO DATA"])
        self.assertEqual(r["frames"], [])
        self.assertEqual(od.outcome(dict(r, timed_out=False, overflow=False)), "no_data")

    def test_unable_to_connect_is_an_error_not_status(self):
        r = od.parse_reply("0100", "SEARCHING...\rUNABLE TO CONNECT\r")
        self.assertEqual(r["errors"], ["UNABLE TO CONNECT"])
        self.assertEqual(od.outcome(dict(r, timed_out=False, overflow=False)), "error")

    def test_adapter_answer_outcomes(self):
        ok = od.parse_reply("ATRV", "ATRV\r12.4V\r\r")
        self.assertEqual((ok["echo"], ok["answer"]), (True, ["12.4V"]))
        self.assertEqual(od.outcome(dict(ok, timed_out=False, overflow=False)), "ok")
        bad = od.parse_reply("ATDPN", "?\r\r")
        self.assertEqual(od.outcome(dict(bad, timed_out=False, overflow=False)), "error")

    def test_bus_init_error(self):
        r = od.parse_reply("0100", "BUS INIT: ...ERROR\r")
        self.assertEqual(r["errors"], ["BUS INIT: ...ERROR"])

    def test_negative_and_mismatched_frames(self):
        neg = od.parse_frame("7E8 03 7F 01 12", 0x01, 0x0C)
        self.assertEqual(neg["status"], "negative")
        wrong = od.parse_frame("7E8 04 41 0D 1A F8", 0x01, 0x0C)
        self.assertEqual(wrong["status"], "malformed")
        short = od.parse_frame("7E8 06 41 00 B7", 0x01, 0x00)
        self.assertEqual(short["status"], "malformed")
        first = od.parse_frame("7E8 10 14 49 02 01 31 32", 0x09, 0x00)
        self.assertEqual(first["status"], "malformed")

    def test_header_layouts(self):
        can29 = od.parse_frame("18 DA F1 10 04 41 0C 1A F8", 0x01, 0x0C)
        self.assertEqual((can29["header"], can29["payload"]), ("18DAF110", "1AF8"))
        legacy = od.parse_frame("48 6B 10 41 0C 1A F8 C4", 0x01, 0x0C)
        self.assertEqual((legacy["header"], legacy["payload"], legacy["check_byte"]), ("486B10", "1AF8", "C4"))
        bare = od.parse_frame("41 0C 1A F8", 0x01, 0x0C, headers=False)
        self.assertEqual((bare["header"], bare["payload"]), (None, "1AF8"))


class DecodeTest(TestCase):
    def test_bitmap_0100(self):
        pids, more = od.decode_bitmap(0x00, "B7BEC011")
        self.assertEqual(pids, [0x01, 0x03, 0x04, 0x06, 0x07, 0x08, 0x09, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x11,
                                0x12, 0x1C, 0x20])
        self.assertTrue(more)

    def test_bitmap_0140(self):
        self.assertEqual(od.decode_bitmap(0x40, "00000010"), ([0x5C], False))

    def test_bitmap_length(self):
        with self.assertRaises(ValueError):
            od.decode_bitmap(0, "B7BEC0")

    def test_values_and_units(self):
        self.assertEqual(od.decode_value(0x0C, "1AF8"), {"value": 1726.0, "unit": "rpm"})
        self.assertEqual(od.decode_value(0x0C, "0000"), {"value": 0.0, "unit": "rpm"})  # valid zero
        self.assertEqual(od.decode_value(0x5C, "78"), {"value": 80, "unit": "degC"})
        self.assertEqual(od.decode_value(0x0F, "28"), {"value": 0, "unit": "degC"})
        self.assertEqual(od.decode_value(0x42, "312C"), {"value": 12.588, "unit": "V"})
        self.assertEqual(od.decode_value(0x0E, "80"), {"value": 0.0, "unit": "deg before TDC"})
        self.assertEqual(od.decode_value(0x06, "80")["value"], 0.0)
        self.assertEqual(od.decode_value(0x06, "8000")["value"], 0.0)
        self.assertEqual(od.decode_value(0x1F, "0102"), {"value": 258, "unit": "s"})
        with self.assertRaises(ValueError):
            od.decode_value(0x0C, "1A")


class DiscoverTest(TestCase):
    def test_full_sequence_is_read_only_and_follows_the_bitmaps(self):
        s, fake, records = run_discover(BASE_SCRIPT, chunk=7, mode09=False)
        self.assertIsNone(s["stopped"])
        for cmd in fake.sent:
            od.require_allowed(cmd)
        self.assertNotIn("0902", fake.sent)
        self.assertNotIn("0900", fake.sent)
        self.assertEqual(fake.sent[:9], ["ATI", "AT@1", "ATRV", "ATE0", "ATL0", "ATS1", "ATH1", "0100", "ATDP"])
        # 0120 advertised by 0100 bit 0x20; 0140 by 0120 bit 0x40; 0160 not advertised by 0140
        self.assertIn("0120", fake.sent)
        self.assertIn("0140", fake.sent)
        self.assertNotIn("0160", fake.sent)
        self.assertEqual(s["protocol"], {"ATDP": ["AUTO, ISO 15765-4 (CAN 11/500)"], "ATDPN": ["A6"],
                                         "after_valid_ecu_reply": True})
        self.assertIn("015C", s["responders"]["7E8"]["supported"])
        # each priority request sent at most once, only when advertised
        for cmd in ("010C", "015C", "010F", "0104", "0106", "0107", "010B", "010D", "010E", "0111"):
            self.assertEqual(fake.sent.count(cmd), 1, cmd)
        for cmd in ("0142", "0105", "012F", "011F"):
            self.assertNotIn(cmd, fake.sent)
        p = s["priority"]
        self.assertEqual(p["010C"]["values"]["7E8"]["value"], 1726.0)
        self.assertEqual(p["015C"]["values"]["7E8"], {"status": "ok", "payload": "78", "value": 80, "unit": "degC"})
        self.assertEqual(p["0142"]["status"], "unsupported")
        self.assertEqual(p["0107"]["status"], "no_data")
        self.assertEqual(p["0111"]["status"], "malformed")
        self.assertEqual(p["010D"]["values"]["7E8"]["value"], 0)  # valid zero, not missing
        # ATRV stays labelled as adapter input, separate from 0142
        self.assertEqual(s["adapter"]["ATRV_adapter_input_start"], ["12.4V"])
        self.assertEqual(s["adapter"]["ATRV_adapter_input_end"], ["12.4V"])
        self.assertEqual(records[-1]["event"], "summary")

    def test_multiple_responders_stay_apart(self):
        script = dict(BASE_SCRIPT)
        script["0100"] = "7E8 06 41 00 B7 BE C0 11\r7E9 06 41 00 00 18 00 00\r\r>"
        script["010C"] = "7E9 04 41 0C 00 00\r7E8 04 41 0C 1A F8\r\r>"
        script["010D"] = "7E9 03 41 0D 0A\r7E8 03 41 0D 00\r\r>"
        s, fake, _ = run_discover(script)
        self.assertEqual(s["responders"]["7E9"]["supported"], ["010C", "010D"])
        self.assertIn("0120", s["responders"]["7E8"]["supported"])
        self.assertEqual(s["responders"]["7E9"]["bitmaps_read"], ["0100"])  # 7E9 did not answer 0120
        self.assertEqual(s["priority"]["010C"]["advertised_by"], ["7E8", "7E9"])
        self.assertEqual(s["priority"]["010C"]["values"]["7E9"]["value"], 0.0)
        self.assertEqual(s["priority"]["010C"]["values"]["7E8"]["value"], 1726.0)
        self.assertEqual(s["priority"]["010D"]["values"]["7E9"]["value"], 10)

    def test_no_ecu_reply_stops_after_protocol_readout(self):
        script = dict(BASE_SCRIPT, **{"0100": "SEARCHING...\rUNABLE TO CONNECT\r\r>", "ATDP": "AUTO\r\r>",
                                      "ATDPN": "A0\r\r>"})
        s, fake, _ = run_discover(script)
        self.assertEqual(fake.sent[-3:], ["0100", "ATDP", "ATDPN"])
        self.assertFalse(s["protocol"]["after_valid_ecu_reply"])
        self.assertIn("no correctly decoded 0100 bitmap", s["stopped"])
        self.assertEqual(s["priority"], {})

    def test_timeout_with_late_prompt_invalidates_reply(self):
        s, fake, records = run_discover(BASE_SCRIPT, grace=0.3, delays={"010C": 0.2})
        self.assertIsNone(s["stopped"])
        self.assertEqual(s["priority"]["010C"]["status"], "timeout")  # late answer is not accepted
        late = [r for r in records if r.get("event") == "reply" and r["command"] == "010C"][0]
        self.assertTrue(late["timed_out"])
        self.assertTrue(late["prompt"])
        self.assertIn("015C", fake.sent)  # resynchronised on the prompt, then continued

    def test_no_prompt_at_all_stops_the_run(self):
        script = dict(BASE_SCRIPT)
        script["010C"] = None  # never answers
        s, fake, records = run_discover(script)
        # without a prompt in deadline + grace the run must stop instead of sending more
        self.assertEqual(fake.sent[-1], "010C")
        self.assertIn("no prompt after 010C", s["stopped"])

    def test_link_loss_stops_the_run(self):
        s, fake, records = run_discover(BASE_SCRIPT, drop_link_on="0120")
        self.assertEqual(s["stopped"], "BLE link lost during 0120")
        self.assertEqual(fake.sent[-1], "0120")
        self.assertIn({"event": "link_lost"}, records)

    def test_mode09_bitmap_only(self):
        script = dict(BASE_SCRIPT, **{"0900": "7E8 06 49 00 55 40 00 00\r\r>"})
        s, fake, _ = run_discover(script, mode09=True)
        self.assertEqual([c for c in fake.sent if c.startswith("09")], ["0900"])
        self.assertEqual(s["mode09"]["supported_by_responder"]["7E8"], ["0902", "0904", "0906", "0908", "090A"])


class InvalidatedReplyTest(TestCase):
    """Review findings on PR #62: late, overflowed or unidentifiable replies are never evidence."""

    def test_late_priority_reply_yields_no_value(self):
        s, fake, records = run_discover(BASE_SCRIPT, grace=0.3, delays={"010C": 0.15})
        rec = s["priority"]["010C"]
        self.assertEqual(rec["status"], "timeout")
        self.assertTrue(rec["invalidated"])
        self.assertNotIn("values", rec)
        self.assertEqual(rec["raw_lines"], ["7E8 04 41 0C 1A F8"])  # kept for diagnosis
        late = [r for r in records if r.get("event") == "reply" and r["command"] == "010C"][0]
        self.assertFalse(late["valid"])

    def test_late_bitmap_cannot_steer_later_requests(self):
        script = dict(BASE_SCRIPT, **{"0120": "7E8 06 41 20 00 02 00 01\r\r>",  # would advertise 012F and 0140
                                      "012F": "7E8 03 41 2F 80\r\r>"})
        s, fake, _ = run_discover(script, grace=0.3, delays={"0120": 0.15})
        self.assertTrue(s["bitmaps"]["0120"]["invalidated"])
        self.assertEqual(s["bitmaps"]["0120"]["accepted"], 0)
        self.assertEqual(s["responders"]["7E8"]["bitmaps_read"], ["0100"])
        for pid in ("0121", "012F", "0140"):
            self.assertNotIn(pid, s["responders"]["7E8"]["supported"])
        self.assertNotIn("0140", fake.sent)
        self.assertNotIn("012F", fake.sent)
        self.assertEqual(s["priority"]["012F"]["status"], "range_not_read")
        self.assertEqual(s["priority"]["015C"]["status"], "range_not_read")
        self.assertEqual(fake.sent.count("010C"), 1)  # still read: advertised by the valid 0100

    def test_late_0100_is_not_a_valid_discovery(self):
        s, fake, _ = run_discover(BASE_SCRIPT, grace=0.3, delays={"0100": 0.25})
        self.assertFalse(s["protocol"]["after_valid_ecu_reply"])
        self.assertEqual(s["responders"], {})
        self.assertIn("no correctly decoded 0100 bitmap (timeout)", s["stopped"])
        self.assertEqual(fake.sent[-2:], ["ATDP", "ATDPN"])

    def test_late_mode09_bitmap_is_not_used(self):
        script = dict(BASE_SCRIPT, **{"0900": "7E8 06 49 00 55 40 00 00\r\r>"})
        s, _, _ = run_discover(script, mode09=True, grace=0.3, delays={"0900": 0.15})
        self.assertEqual(s["mode09"]["supported_by_responder"], {})
        self.assertTrue(s["mode09"]["invalidated"])

    def test_overflowed_reply_is_not_used(self):
        flood = "7E8 04 41 0C 1A F8\r" * 300 + "\r>"
        s, _, _ = run_discover(dict(BASE_SCRIPT, **{"010C": flood}))
        self.assertEqual(s["priority"]["010C"]["status"], "malformed")
        self.assertNotIn("values", s["priority"]["010C"])

    def test_late_adapter_answer_is_marked(self):
        s, _, _ = run_discover(BASE_SCRIPT, grace=0.3, delays={"ATRV": 0.15})
        self.assertEqual(s["adapter"]["ATRV_adapter_input_start"]["invalidated"], "timeout")

    def test_0100_without_decodable_bitmap_is_not_valid(self):
        for reply in ("7E8 05 41 00 B7 BE C0\r\r>",  # three bitmap bytes
                      "7E8 07 41 00 B7 BE C0 11 00\r\r>",  # five
                      "7E8 06 41 0C B7 BE C0 11\r\r>",  # wrong PID
                      "7E8 03 7F 01 12\r\r>"):  # negative response
            s, fake, _ = run_discover(dict(BASE_SCRIPT, **{"0100": reply}))
            self.assertFalse(s["protocol"]["after_valid_ecu_reply"], reply)
            self.assertEqual(s["bitmaps"]["0100"]["accepted"], 0, reply)
            self.assertIn("no correctly decoded 0100 bitmap", s["stopped"], reply)
            self.assertNotIn("0120", fake.sent, reply)

    def test_one_good_responder_is_enough_for_0100(self):
        script = dict(BASE_SCRIPT, **{"0100": "7E9 05 41 00 00 18 00\r7E8 06 41 00 B7 BE C0 11\r\r>"})
        s, _, _ = run_discover(script)
        self.assertTrue(s["protocol"]["after_valid_ecu_reply"])
        self.assertEqual(s["bitmaps"]["0100"]["by_responder"]["7E9"]["status"], "malformed")
        self.assertNotIn("7E9", s["responders"])


class SetupFailureTest(TestCase):
    def test_each_failed_setup_command_stops_before_any_ecu_request(self):
        for cmd in od.SETUP_COMMANDS:
            for reply in ("?\r\r>", None):  # rejected, or no prompt at all
                s, fake, records = run_discover(dict(BASE_SCRIPT, **{cmd: reply}))
                self.assertFalse(any(c.startswith(("01", "09")) for c in fake.sent), (cmd, reply))
                self.assertIsNotNone(s["stopped"], (cmd, reply))
                self.assertEqual(records[-1]["event"], "summary", (cmd, reply))
                if reply is not None:
                    self.assertFalse(s["setup"][cmd]["ok"])
                    self.assertIn("%s not acknowledged" % cmd, s["stopped"])

    def test_late_ath1_ok_is_not_accepted(self):
        s, fake, _ = run_discover(BASE_SCRIPT, grace=0.3, delays={"ATH1": 0.15})
        self.assertFalse(s["setup"]["ATH1"]["ok"])
        self.assertNotIn("0100", fake.sent)


class TransportFailureTest(TestCase):
    def test_write_failure_ends_with_summary(self):
        s, fake, records = run_discover(BASE_SCRIPT, fail_on="0120")
        self.assertIn("BLE transport error: write of 0120 failed", s["stopped"])
        self.assertEqual(fake.sent[-1], "0120")
        failed = [r for r in records if r.get("event") == "write_failed"]
        self.assertEqual(failed[0]["command"], "0120")
        self.assertEqual(records[-1]["event"], "summary")
        self.assertEqual(records[-1]["last_command"], "0120")
        self.assertIn("010C", s["responders"]["7E8"]["supported"])  # evidence before the failure kept

    def test_write_failure_with_disconnect_is_link_loss(self):
        s, _, records = run_discover(BASE_SCRIPT, fail_on="010C", fail_lost=True)
        self.assertEqual(s["stopped"], "BLE link lost during 010C")
        self.assertEqual(records[-1]["event"], "summary")
