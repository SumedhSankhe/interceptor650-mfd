import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import standin_protocol as P  # noqa: E402
import standin_scenarios as S  # noqa: E402


def run(name, naive=False, payload=20, perform=False, **kw):
    standin = P.AncsStandIn(payload=payload, **kw)
    client = S.ReferenceClient(naive=naive, send_perform_action=perform)
    loop = S.Loopback(standin, client)
    loop.run(S.all_scenarios()[name])
    return standin, client, loop


class Encoding(unittest.TestCase):
    def test_notification_source_roundtrip(self):
        raw = P.encode_notification_source(P.EVENT_ADDED, P.FLAG_PRE_EXISTING, 10, 3, 0x01020304)
        self.assertEqual(raw, bytes([0, 4, 10, 3, 4, 3, 2, 1]))
        self.assertEqual(P.decode_notification_source(raw), (0, 4, 10, 3, 0x01020304))
        with self.assertRaises(ValueError):
            P.decode_notification_source(raw[:7])

    def test_parse_get_notification_attributes(self):
        raw = P.encode_get_notification_attributes(7, [(0, None), (1, 32), (4, None)])
        self.assertEqual(raw, bytes([0, 7, 0, 0, 0, 0, 1, 32, 0, 4]))
        cmd = P.parse_control_point(raw)
        self.assertEqual(cmd, P.GetNotificationAttributes(7, ((0, None), (1, 32), (4, None))))

    def test_parse_get_app_attributes(self):
        cmd = P.parse_control_point(P.encode_get_app_attributes("com.google.Maps"))
        self.assertEqual(cmd, P.GetAppAttributes("com.google.Maps", (0,)))


class ErrorCodes(unittest.TestCase):
    def code(self, raw):
        parsed = P.parse_control_point(raw)
        self.assertIsInstance(parsed, P.CommandError)
        return parsed.code

    def test_codes(self):
        self.assertEqual(self.code(bytes([9])), 0xA0)
        self.assertEqual(self.code(b""), 0xA1)
        self.assertEqual(self.code(bytes([0, 1, 0])), 0xA1)
        self.assertEqual(self.code(bytes([0, 1, 0, 0, 0, 1, 5])), 0xA1)  # Title without max length.
        self.assertEqual(self.code(bytes([0, 1, 0, 0, 0, 99])), 0xA2)
        self.assertEqual(self.code(b"\x01abc"), 0xA1)  # No NUL.
        self.assertEqual(self.code(b"\x01abc\x00\x05"), 0xA2)
        self.assertEqual(self.code(bytes([2, 1, 0, 0, 0, 7])), 0xA2)

    def test_unknown_uid_is_invalid_parameter_without_data(self):
        out = P.AncsStandIn().handle_control_point_write(P.encode_get_notification_attributes(5, [(0, None)]))
        self.assertEqual((out.att_error, out.data_source), (0xA2, []))


class Fragmentation(unittest.TestCase):
    def test_roundtrip_every_payload_size(self):
        note = P.Notification(1, S.MAPS, "Turn left onto Fernwick Lane", "in 400 m", "x" * 150)
        attrs = [(0, None), (1, 200), (2, 200), (3, 200), (4, None), (5, None)]
        for payload in (1, 3, 7, 20, 23, 185, 500):
            s = P.AncsStandIn(payload=payload)
            s.add(note)
            out = s.handle_control_point_write(P.encode_get_notification_attributes(1, attrs))
            self.assertTrue(all(len(c) <= payload for c in out.data_source))
            buf = b""
            for i, c in enumerate(out.data_source):
                self.assertIsNone(P.parse_notification_attributes_response(buf, [a for a, _ in attrs]))
                buf += c
            uid, vals = P.parse_notification_attributes_response(buf, [a for a, _ in attrs])
            self.assertEqual(uid, 1)
            self.assertEqual(vals[1].decode(), note.title)
            self.assertEqual(vals[4], b"150")
            self.assertEqual(vals[5], b"20260101T120000")

    def test_incomplete_then_trailing_bytes(self):
        data = P.struct.pack("<BI", 0, 1) + P.encode_tuples([(0, b"abc")])
        self.assertIsNone(P.parse_notification_attributes_response(data[:-1], [0]))
        with self.assertRaises(ValueError):
            P.parse_notification_attributes_response(data + b"z", [0])

    def test_exact_multiple_last_chunk_is_full(self):
        standin, client, _ = run("exact_multiple")
        for rec in standin.commands:
            pass
        for uid, with_app in ((S.FIRST_UID, False), (S.FIRST_UID + 1, True)):
            attrs = ([(0, None)] if with_app else []) + [(1, 96), (2, 96), (3, 96)]
            s = P.AncsStandIn()
            s.add(standin.store[uid])
            out = s.handle_control_point_write(P.encode_get_notification_attributes(uid, attrs))
            self.assertEqual(len(out.data_source[-1]), 20)


class Truncation(unittest.TestCase):
    def test_max_length(self):
        s = P.AncsStandIn()
        s.add(P.Notification(1, S.MAPS, title="abcdefghij"))
        out = s.handle_control_point_write(P.encode_get_notification_attributes(1, [(1, 4), (1, 0), (1, 0xFFFF)]))
        _, v = P.parse_notification_attributes_response(b"".join(out.data_source), [1, 1, 1])
        self.assertEqual(v[1], b"abcdefghij")  # Last tuple wins in the dict; check the raw bytes too.
        raw = b"".join(out.data_source)
        self.assertIn(b"\x01\x04\x00abcd\x01\x00\x00\x01\x0a\x00abcdefghij", raw)

    def test_utf8_boundary_and_mid_char(self):
        self.assertEqual(P.truncate_utf8("aéb", 2), b"a")
        self.assertEqual(P.truncate_utf8("aéb", 2, mid_char=True), b"a\xc3")


class Privacy(unittest.TestCase):
    def test_reference_client_unrelated_apps_clean(self):
        standin, client, _ = run("unrelated_apps")
        self.assertEqual(standin.violations, [])
        self.assertTrue(standin.commands)

    def test_naive_client_is_flagged(self):
        standin, _, _ = run("unrelated_apps", naive=True)
        kinds = {v.kind for v in standin.violations}
        self.assertEqual(kinds, {"text_requested_for_non_allowlisted_app"})
        self.assertTrue(all(v.app_id != S.MAPS for v in standin.violations))

    def test_perform_action_flagged_and_failed(self):
        standin, client, _ = run("navigation_session", perform=True)
        self.assertTrue(any(v.kind == "perform_notification_action" for v in standin.violations))
        self.assertIn(0xA3, client.att_errors)

    def test_commands_are_timestamped(self):
        standin, _, _ = run("navigation_session")
        self.assertTrue(all(c.time.endswith("+00:00") for c in standin.commands))

    def test_subscription_order_warning(self):
        s = P.AncsStandIn()
        s.note_subscription("data_source", True)
        s.note_subscription("notification_source", True)
        self.assertEqual(s.warnings, [])
        s.note_subscription("data_source", True)
        self.assertEqual(len(s.warnings), 1)


class Scenarios(unittest.TestCase):
    def test_navigation_session(self):
        standin, client, _ = run("navigation_session")
        self.assertEqual(standin.violations, [])
        self.assertEqual(client.status[S.FIRST_UID], "removed")
        self.assertEqual(client.att_errors, [])

    def test_navigation_text_arrives_and_modified_refetches(self):
        standin = P.AncsStandIn()
        client = S.ReferenceClient()
        loop = S.Loopback(standin, client)
        steps = S.navigation_session().steps
        loop.run(S.Scenario("t", "", steps[:1]))
        self.assertEqual(client.texts[S.FIRST_UID][1], "Turn left onto Fernwick Lane")
        loop.run(S.Scenario("t", "", [steps[2]]))
        self.assertEqual(client.texts[S.FIRST_UID][2], "in 150 m")

    def test_preexisting_burst_100(self):
        standin, client, _ = run("preexisting_burst")
        self.assertEqual(len(client.preexisting), 100)
        self.assertEqual(standin.violations, [])
        self.assertEqual(client.att_errors, [])
        texts = [u for u, t in client.texts.items()]
        self.assertEqual(len(texts), 1)  # Only the allowlisted notification had text fetched.

    def test_redacted_is_unavailable_then_ok(self):
        standin = P.AncsStandIn()
        client = S.ReferenceClient()
        loop = S.Loopback(standin, client)
        steps = S.redacted_previews().steps
        loop.run(S.Scenario("t", "", steps[:2]))
        self.assertEqual(client.status[S.FIRST_UID], "unavailable")
        self.assertNotIn(S.FIRST_UID + 1, client.texts)
        loop.run(S.Scenario("t", "", steps[2:3]))
        self.assertEqual(client.status[S.FIRST_UID], "ok")

    def test_removed_mid_fetch(self):
        standin, client, _ = run("removed_mid_fetch")
        self.assertEqual(client.att_errors, [0xA2])
        self.assertEqual(standin.removed_during_fetch, [S.FIRST_UID])
        self.assertEqual(client.status[S.FIRST_UID], "removed")

    def test_service_changed_and_disconnect_actions(self):
        _, _, loop = run("service_changed")
        self.assertEqual(loop.events, ["service_changed"])
        _, client, loop = run("disconnect")
        self.assertEqual(loop.events, ["disconnect"])
        self.assertEqual(client.status[S.FIRST_UID], "stale")

    def test_all_scenarios_clean_for_reference_client(self):
        for name in S.all_scenarios():
            standin, _, _ = run(name)
            self.assertEqual(standin.violations, [], name)

    def test_small_payload_burst(self):
        standin, client, _ = run("preexisting_burst", payload=3)
        self.assertEqual(client.att_errors, [])
        self.assertEqual(standin.violations, [])


if __name__ == "__main__":
    unittest.main()
