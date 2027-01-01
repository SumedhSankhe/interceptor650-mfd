import http.server
import threading
import unittest

import maint_client
from maint_client import sums_digest

GOOD = "ab" * 32


class SumsDigest(unittest.TestCase):
    def test_finds_the_app(self):
        text = f"{'11' * 32}  flash_args\n{GOOD}  interceptor650_mfd.bin\n{'22' * 32}  bootloader.bin\n"
        self.assertEqual(sums_digest(text), GOOD)

    def test_binary_marker_and_case(self):
        self.assertEqual(sums_digest(f"{GOOD.upper()} *interceptor650_mfd.bin\n"), GOOD)

    def test_missing_or_other_names(self):
        self.assertIsNone(sums_digest(f"{GOOD}  other.bin\n"))
        self.assertIsNone(sums_digest(f"{GOOD}  interceptor650_mfd.bin.sig\n"))
        self.assertIsNone(sums_digest(""))

    def test_bad_digest_length(self):
        self.assertIsNone(sums_digest(f"{GOOD[:-1]}  interceptor650_mfd.bin\n"))


class Routes(unittest.TestCase):
    def test_logs_and_crash_dumps_have_their_own_addresses(self):
        self.assertEqual(maint_client.routes("LOG00074.TXT"), ("/logs", "/log/"))
        self.assertEqual(maint_client.routes("LOG00074.IMU"), ("/logs", "/log/"))
        self.assertEqual(maint_client.routes("CD00428.BIN"), ("/crashes", "/crash/"))
        self.assertEqual(maint_client.routes("CD00428.TXT"), ("/crashes", "/crash/"))


class ActionHeader(unittest.TestCase):
    """The board refuses a state-changing request without X-Mfd-Action: the client must always send it, GET or not."""

    def test_post_carries_the_header_and_get_does_not_need_it(self):
        seen = []

        class H(http.server.BaseHTTPRequestHandler):
            def _answer(self):
                seen.append((self.command, self.headers.get("X-Mfd-Action"), self.headers.get("X-Confirm")))
                self.send_response(200)
                self.send_header("Content-Length", "2")
                self.end_headers()
                self.wfile.write(b"{}")

            do_GET = do_POST = _answer

            def log_message(self, *a):
                pass

        srv = http.server.HTTPServer(("127.0.0.1", 0), H)
        threading.Thread(target=srv.serve_forever, daemon=True).start()
        old = maint_client.PORT
        maint_client.PORT = srv.server_address[1]
        try:
            for method, path, extra in (("POST", "/exit", None), ("POST", "/clear", {"X-Confirm": "clear-logs"}),
                                        ("POST", "/update", {"X-Sha256": "0" * 64}), ("POST", "/rollback", None), ("GET", "/status", None)):
                conn, resp = maint_client.request("127.0.0.1", method, path, body=b"x" if path == "/update" else None, headers=extra)
                resp.read()
                conn.close()
        finally:
            maint_client.PORT = old
            srv.shutdown()
        self.assertEqual([m for m, _, _ in seen], ["POST", "POST", "POST", "POST", "GET"])
        for method, action, _ in seen:
            self.assertEqual(action, "maintenance" if method == "POST" else None)
        self.assertEqual(seen[1][2], "clear-logs")


if __name__ == "__main__":
    unittest.main()
