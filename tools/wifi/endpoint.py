"""Bounded, interface-specific responder for a private two-device Wi-Fi bench."""
import ipaddress
import socket
import struct
import threading
import time

XOR = bytes(value ^ 0x5a for value in range(256))


def read_exact(conn, count):
    data = bytearray()
    deadline = time.monotonic() + 2
    while len(data) < count:
        conn.settimeout(max(0.001, deadline - time.monotonic()))
        part = conn.recv(count - len(data))
        if not part or time.monotonic() > deadline:
            raise ValueError("incomplete frame")
        data.extend(part)
    return bytes(data)


def expected(frame):
    if not 8 <= len(frame) <= 32768:
        raise ValueError("frame size")
    seq = int.from_bytes(frame[:4], "big")
    start = 4
    if len(frame) == 96:
        maneuver, meters = struct.unpack("!BH", frame[4:7])
        if maneuver != 1 + seq % 4 or meters != 50 + seq % 1951:
            raise ValueError("navigation fixture mismatch")
        start = 7
    if any(b != (seq + i*31) % 256 for i,b in enumerate(frame[start:],start)):
        raise ValueError("payload mismatch")
    return seq


class Endpoint:
    def __init__(self, address):
        ip = ipaddress.IPv4Address(address)
        if not ip.is_private or ip.is_unspecified or ip.is_multicast or ip.is_loopback:
            raise ValueError("test interface requires a private unicast address")
        self.address = address
        self.threads = []
        self.sockets = []
        self.closing = threading.Event()
        self.drop_udp = self.cut_tcp = False
        self.bad = self.reordered = 0
        self.last_seq = 0

    def start(self):
        try:
            for kind, port in (("T",47231),("H",47232),("U",47231)):
                sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM if kind=="U" else socket.SOCK_STREAM)
                self.sockets.append(sock)
                sock.bind((self.address, port))
                sock.settimeout(0.25)
                if kind != "U":
                    sock.listen(1)
                thread = threading.Thread(target=self.serve, args=(sock,kind), daemon=True)
                thread.start()
                self.threads.append(thread)
        except BaseException:
            self.close()
            raise

    def reply(self,data):
        try:
            seq = expected(data)
        except ValueError:
            self.bad += 1
            raise
        if seq <= self.last_seq:
            self.reordered += 1
        self.last_seq = seq
        return data.translate(XOR)

    def serve(self, sock, kind):
        while not self.closing.is_set():
            try:
                if kind == "U":
                    data, peer = sock.recvfrom(1201)
                    if len(data) <= 1200 and not self.drop_udp:
                        sock.sendto(self.reply(data), peer)
                    continue
                conn, _ = sock.accept()
                with conn:
                    conn.settimeout(2)
                    if self.cut_tcp:
                        continue
                    if kind == "T":
                        size, = struct.unpack("!I",read_exact(conn,4))
                    else:
                        with conn.makefile("rb", buffering=0) as f:
                            if f.readline(64) != b"POST /bench HTTP/1.0\r\n":
                                continue
                            key, _, value = f.readline(64).partition(b": ")
                            if key != b"Content-Length" or f.readline(4) != b"\r\n":
                                continue
                            size = int(value)
                    if not 8 <= size <= 32768:
                        continue
                    response = self.reply(read_exact(conn,size))
                    if kind == "H":
                        conn.sendall(f"HTTP/1.0 200 OK\r\nContent-Length: {size}\r\n\r\n".encode())
                    conn.sendall(response)
            except (OSError, ValueError):
                continue

    def close(self):
        self.closing.set()
        for sock in self.sockets:
            sock.close()
        for thread in self.threads:
            thread.join(3)
