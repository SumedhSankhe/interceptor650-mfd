"""TCP echo at the hotspot gateway for the combined-radio diagnostic image (MFD_COEX_BENCH).

The board's Wi-Fi station connects to its DHCP gateway on TCP 7777, sends synthetic 48-byte 'W'
frames (tools/ble/frames.py) and requires each one back unchanged within 3 s. This peer returns
every 48-byte frame byte for byte, and checks each frame on the host side, so its counts can be
reconciled with the board's `w_ok` and `w_bad`. Payloads are synthetic; nothing leaves the bench
subnet.

    python tools/wifi/coex_echo.py GATEWAY_IPV4 LOG [--port 7777]

Bind to the hotspot's own private address (Windows Mobile Hotspot: usually 192.168.137.1), never
to all interfaces. One board connection is served at a time; a new connection replaces the old
one, as the board reconnects after any failed exchange. Every line goes to stdout and to the log
file with host UTC timestamps. Stop with Ctrl+C (or Ctrl+Break) for the final summary.
"""
import argparse
import datetime
import ipaddress
import os
import signal
import socket
import sys
import threading

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), os.pardir, "ble"))
import frames  # noqa: E402

FRAME_BYTES = 48
KIND = "W"


class Echo:
    def __init__(self, address, port, log, allow_loopback=False):
        ip = ipaddress.IPv4Address(address)
        if ip.is_loopback and not allow_loopback:
            raise ValueError("bind to the hotspot address, not loopback")
        if not ip.is_private or ip.is_unspecified or ip.is_multicast:
            raise ValueError("bench interface requires a private unicast address")
        self.log = log
        self.lock = threading.Lock()
        self.closing = threading.Event()
        self.conn = None
        self.connects = self.closes = self.echoed = self.ok = self.corrupt = 0
        self.missing = self.duplicate = self.reordered = self.partial = 0
        self.last_seq = None
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.bind((address, port))
        self.sock.listen(2)
        self.sock.settimeout(0.25)
        self.port = self.sock.getsockname()[1]
        self.thread = threading.Thread(target=self._accept, daemon=True)

    def start(self):
        self.thread.start()

    def _accept(self):
        while not self.closing.is_set():
            try:
                conn, peer = self.sock.accept()
            except socket.timeout:
                continue
            except OSError:
                return
            with self.lock:
                old, self.conn = self.conn, conn
                self.connects += 1
                n = self.connects
            if old is not None:
                self._close(old)
                self.log("echo event=replaced connects=%d" % n)
            self.log("echo event=connected connects=%d peer_port=%d" % (n, peer[1]))
            threading.Thread(target=self._serve, args=(conn, n), daemon=True).start()

    @staticmethod
    def _close(conn):
        try:
            conn.close()
        except OSError:
            pass

    def _account(self, frame):
        got = frames.check(frame)
        if got is None or got[0] != KIND:
            self.corrupt += 1
            return "corrupt"
        seq = got[1]
        self.ok += 1
        if self.last_seq is not None:
            if seq == self.last_seq:
                self.duplicate += 1
                return "duplicate"
            if seq < self.last_seq:
                self.reordered += 1
                self.last_seq = seq
                return "reordered"
            if seq > self.last_seq + 1:
                self.missing += seq - self.last_seq - 1
        self.last_seq = seq
        return None

    def _serve(self, conn, n):
        buf = bytearray()
        reason = "peer_closed"
        try:
            conn.settimeout(1.0)
            while not self.closing.is_set():
                try:
                    part = conn.recv(4096)
                except socket.timeout:
                    continue
                if not part:
                    break
                buf.extend(part)
                while len(buf) >= FRAME_BYTES:
                    frame = bytes(buf[:FRAME_BYTES])
                    del buf[:FRAME_BYTES]
                    with self.lock:
                        issue = self._account(frame)
                    conn.sendall(frame)  # unchanged, whatever the host check says
                    with self.lock:
                        self.echoed += 1
                    if issue:
                        self.log("echo event=%s connects=%d head=%s" % (issue, n, frame[:5].hex()))
        except OSError as e:
            reason = "error errno=%s" % e.errno
        finally:
            with self.lock:
                self.closes += 1
                if buf:
                    self.partial += 1
                if self.conn is conn:
                    self.conn = None
            self._close(conn)
            self.log("echo event=closed connects=%d reason=%s leftover_bytes=%d" % (n, reason, len(buf)))

    def summary(self, label):
        with self.lock:
            self.log("%s connects=%d closes=%d echoed=%d ok=%d corrupt=%d missing=%d duplicate=%d reordered=%d "
                     "partial=%d last_seq=%s" % (label, self.connects, self.closes, self.echoed, self.ok, self.corrupt,
                                                self.missing, self.duplicate, self.reordered, self.partial,
                                                self.last_seq))

    def stop(self):
        self.closing.set()
        self.sock.close()
        with self.lock:
            conn = self.conn
        if conn is not None:
            self._close(conn)
        self.thread.join(2)


def main(a):
    out = open(a.log, "x", encoding="utf-8", newline="\n")
    out_lock = threading.Lock()

    def log(text):
        stamp = datetime.datetime.now(datetime.timezone.utc).isoformat(timespec="milliseconds")
        line = "%s %s" % (stamp, text)
        with out_lock:
            if out.closed:
                return
            print(line, flush=True)
            out.write(line + "\n")
            out.flush()

    log("echo start port=%d frame_bytes=%d" % (a.port, FRAME_BYTES))
    echo = Echo(a.address, a.port, log)
    echo.start()
    stop = threading.Event()
    try:
        while not stop.wait(a.report_every):
            echo.summary("summary")
    except KeyboardInterrupt:
        pass
    finally:
        echo.stop()
        echo.summary("summary final")
        with out_lock:
            out.close()


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("address", help="the hotspot's own private IPv4 address")
    p.add_argument("log", help="new log file (must not exist)")
    p.add_argument("--port", type=int, default=7777)
    p.add_argument("--report-every", type=float, default=10.0)
    args = p.parse_args()
    signal.signal(signal.SIGBREAK, signal.default_int_handler)
    main(args)
