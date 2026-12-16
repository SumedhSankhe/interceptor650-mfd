"""Bench stand-in for the phone side of the TripperDash++ link, for live-nav measurements without a phone (#210).

    python tools/mapnav/phone_sim.py stream  --video map.h264 --seconds 600
    python tools/mapnav/phone_sim.py cycles  --video map.h264 --count 10 --stream-s 180 --idle-s 150 [--wifi-profile NAME]

Joins nothing by itself unless --wifi-profile is given: then each cycle runs `netsh wlan connect name=NAME` before the session
and `netsh wlan disconnect` after it (Windows; the profile for the board's access point must already exist). Talks to the board at
192.168.1.1 the way the repository documents the app (firmware/include/mfd/k1g.hpp, k1g_session.hpp, rtp_h264.hpp):

  K1G, UDP from port 2002 to port 2000: 08/04 public-key request -> 07/00 modulus and 07/03 exponent; 08/00 with the RSA-PKCS#1
  v1.5 ciphertext of (Wi-Fi name + 32 random bytes) -> 07/01 auth (1 = OK); then a 06/04 heartbeat (battery byte) every second,
  and one 06/06 clock record after the handshake. No navigation records are sent (Nav++ shows the map without a route).
  RTP H.264, UDP to port 5000: an Annex-B file is split into access units (SPS, PPS and SEI go out with the following picture),
  packetised per RFC 6184 (single NAL unit, FU-A above --mtu), payload type 96, 90 kHz timestamps, marker on the last packet of
  each picture, paced at --fps (default 4, the app's maximum). The file loops; the same file gives the same input every run.

Prints one timestamped line per event (handshake, auth, session up/down, per-60 s packet counts). Read-only toward the board's
data; it sends nothing the board would act on beyond the handshake, heartbeats and video. Not TripperDash++ code.
"""
import argparse
import os
import random
import socket
import struct
import subprocess
import sys
import time
from datetime import datetime, timezone

BOARD = "192.168.1.1"
CONTROL_PORT, REPLY_PORT, VIDEO_PORT = 2000, 2002, 5000
MAGIC = b"K1G "


def log(msg):
    print(f"{datetime.now(timezone.utc).isoformat()} SIM {msg}", flush=True)


# ---- K1G framing (mirrors mfd::k1g::build_envelope / decode) -------------------------------------------------------------
def envelope(segments, seq):
    body = b"".join(bytes([t, s]) + struct.pack(">H", len(p)) + p for t, s, p in segments)
    total = 17 + len(body)
    head = struct.pack(">HH", total, len(segments) + 1) + b"\x00\x00\x00\x00" + b"\x02\x01\x00\x05" + MAGIC + bytes([seq & 0xFF])
    return head + body


def segments_of(packet):
    k = packet.find(MAGIC)
    if k < 0 or len(packet) < 8:
        return []
    off, out = k + len(MAGIC) + 1, []
    while off + 4 <= len(packet):
        t, s, n = packet[off], packet[off + 1], struct.unpack(">H", packet[off + 2:off + 4])[0]
        if off + 4 + n > len(packet):
            break
        out.append((t, s, packet[off + 4:off + 4 + n]))
        off += 4 + n
    return out


def rsa_pkcs1v15_encrypt(modulus, exponent, message):
    """PKCS#1 v1.5 type 2 padding and textbook RSA: no dependency beyond the standard library."""
    k = len(modulus)
    n, e = int.from_bytes(modulus, "big"), int.from_bytes(exponent, "big")
    pad = bytes(random.randint(1, 255) for _ in range(k - 3 - len(message)))
    em = b"\x00\x02" + pad + b"\x00" + message
    return pow(int.from_bytes(em, "big"), e, n).to_bytes(k, "big")


class Session:
    def __init__(self, ssid):
        self.ssid = ssid.encode()
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(("", REPLY_PORT))
        self.sock.settimeout(0.5)
        self.seq = 0
        self.acks = 0

    def send(self, segments):
        self.sock.sendto(envelope(segments, self.seq), (BOARD, CONTROL_PORT))
        self.seq = (self.seq + 1) & 0xFF

    def recv_segments(self, until):
        out = []
        while time.monotonic() < until:
            try:
                data, _ = self.sock.recvfrom(2048)
            except socket.timeout:
                continue
            except OSError:
                time.sleep(0.2)
                continue
            segs = segments_of(data)
            if not segs and data.startswith(b"\x00\x11"):
                self.acks += 1  # the 17-byte heartbeat acknowledgement
            out.extend(segs)
            if any(t == 0x07 for t, _, _ in segs):
                return out
        return out

    def handshake(self, deadline_s=30.0):
        end = time.monotonic() + deadline_s
        while time.monotonic() < end:
            self.send([(0x08, 0x04, b"")])
            segs = self.recv_segments(time.monotonic() + 2.0)
            mod = next((p for t, s, p in segs if (t, s) == (0x07, 0x00)), None)
            exp = next((p for t, s, p in segs if (t, s) == (0x07, 0x03)), None)
            if not mod or not exp:
                continue
            log(f"handshake pubkey modulus_bytes={len(mod)}")
            cipher = rsa_pkcs1v15_encrypt(mod, exp, self.ssid + os.urandom(32))
            self.send([(0x08, 0x00, cipher)])
            segs = self.recv_segments(time.monotonic() + 5.0)
            auth = next((p for t, s, p in segs if (t, s) == (0x07, 0x01)), None)
            log(f"handshake auth={auth[0] if auth else 'none'}")
            if auth and auth[0] == 1:
                now = datetime.now()
                self.send([(0x06, 0x06, bytes([now.hour, now.minute, now.second]))])
                return True
        return False

    def heartbeat(self, battery=62):
        self.send([(0x06, 0x04, bytes([battery + 100]))])
        try:
            while True:
                data, _ = self.sock.recvfrom(2048)
                if data.startswith(b"\x00\x11"):
                    self.acks += 1
        except (socket.timeout, BlockingIOError, OSError):
            pass

    def close(self):
        self.sock.close()


# ---- H.264 Annex B -> access units -> RTP (RFC 6184) ------------------------------------------------------------------------
def nal_units(data):
    starts, i = [], 0
    while True:
        i = data.find(b"\x00\x00\x01", i)
        if i < 0:
            break
        starts.append(i + 3)
        i += 3
    out = []
    for k, s in enumerate(starts):
        e = starts[k + 1] - 3 if k + 1 < len(starts) else len(data)
        nal = data[s:e]
        while nal.endswith(b"\x00"):
            nal = nal[:-1]
        if nal:
            out.append(nal)
    return out


def access_units(data):
    """Each unit ends with a picture (NAL type 1 or 5); SPS, PPS, SEI and AUD go out with the next picture."""
    units, pending = [], []
    for nal in nal_units(data):
        pending.append(nal)
        if nal[0] & 0x1F in (1, 5):
            units.append(pending)
            pending = []
    return units


def rtp_packets(unit, seq, ts, ssrc, mtu):
    pkts = []
    for n, nal in enumerate(unit):
        last_nal = n == len(unit) - 1
        if len(nal) <= mtu:
            pkts.append((nal, last_nal))
            continue
        ind, typ = (nal[0] & 0xE0) | 28, nal[0] & 0x1F
        body = nal[1:]
        for off in range(0, len(body), mtu - 2):
            chunk = body[off:off + mtu - 2]
            start, end = off == 0, off + mtu - 2 >= len(body)
            fu = (0x80 if start else 0) | (0x40 if end else 0) | typ
            pkts.append((bytes([ind, fu]) + chunk, last_nal and end))
    out = []
    for payload, marker in pkts:
        head = struct.pack(">BBHII", 0x80, (0x80 if marker else 0) | 96, seq & 0xFFFF, ts & 0xFFFFFFFF, ssrc)
        out.append(head + payload)
        seq += 1
    return out, seq


def stream(sess, units, seconds, fps, mtu, stop_on_silence=True):
    vsock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    ssrc, seq, ts = random.getrandbits(32), random.getrandbits(16), random.getrandbits(32)
    start = next_frame = next_hb = window = time.monotonic()
    frames = packets = sent_bytes = 0
    i = 0
    while time.monotonic() - start < seconds:
        now = time.monotonic()
        if now >= next_hb:
            sess.heartbeat()
            next_hb += 1.0
        if now >= next_frame:
            pkts, seq = rtp_packets(units[i % len(units)], seq, ts, ssrc, mtu)
            for p in pkts:
                try:
                    vsock.sendto(p, (BOARD, VIDEO_PORT))
                except OSError as e:
                    log(f"video send error {e}")
                    break
                packets += 1
                sent_bytes += len(p)
            frames += 1
            i += 1
            ts += 90000 // fps
            next_frame += 1.0 / fps
        if now - window >= 60:
            log(f"stream frames={frames} packets={packets} bytes={sent_bytes} acks={sess.acks}")
            window = now
        time.sleep(min(next_frame, next_hb) - time.monotonic() if min(next_frame, next_hb) > time.monotonic() else 0)
    vsock.close()
    log(f"stream_end frames={frames} packets={packets} bytes={sent_bytes} acks={sess.acks}")


def netsh(*args):
    r = subprocess.run(["netsh", "wlan", *args], capture_output=True, text=True)
    return r.returncode, (r.stdout + r.stderr).strip().replace("\n", " ")


def wait_ip(prefix="192.168.1.", timeout=40):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        try:
            s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            s.connect((BOARD, CONTROL_PORT))
            ip = s.getsockname()[0]
            s.close()
            if ip.startswith(prefix):
                return ip
        except OSError:
            pass
        time.sleep(1)
    return None


def one_session(args, units):
    if args.wifi_profile:
        rc, out = netsh("connect", f"name={args.wifi_profile}")
        log(f"wifi_connect rc={rc}")
    ip = wait_ip()
    log(f"ip={ip}")
    if not ip:
        return False
    sess = Session(args.ssid)
    ok = sess.handshake()
    log(f"session_up={1 if ok else 0}")
    if ok:
        stream(sess, units, args.stream_s, args.fps, args.mtu)
    sess.close()
    if args.wifi_profile:
        rc, out = netsh("disconnect")
        log(f"wifi_disconnect rc={rc}")
    return ok


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("mode", choices=("stream", "cycles"))
    ap.add_argument("--video", required=True, help="Annex-B H.264 file (baseline profile; loops)")
    ap.add_argument("--ssid", default="RE_V2NV_000001", help="the access point name the board checks in the session key")
    ap.add_argument("--wifi-profile", help="Windows Wi-Fi profile to connect before and disconnect after each session")
    ap.add_argument("--seconds", type=float, default=600, help="stream mode: how long to stream")
    ap.add_argument("--count", type=int, default=10)
    ap.add_argument("--stream-s", type=float, default=180)
    ap.add_argument("--idle-s", type=float, default=150)
    ap.add_argument("--fps", type=int, default=4)
    ap.add_argument("--mtu", type=int, default=1400)
    a = ap.parse_args(argv)
    with open(a.video, "rb") as f:
        units = access_units(f.read())
    log(f"video units={len(units)} keyframes={sum(1 for u in units if u[-1][0] & 0x1F == 5)}")
    if a.mode == "stream":
        a.stream_s = a.seconds
        return 0 if one_session(a, units) else 1
    for c in range(1, a.count + 1):
        log(f"cycle {c} start")
        one_session(a, units)
        log(f"cycle {c} idle {a.idle_s:.0f}s")
        time.sleep(a.idle_s)
    log("cycles done")
    return 0


if __name__ == "__main__":
    sys.exit(main())
