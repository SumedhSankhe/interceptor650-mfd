"""Check startup_animation.turned.bin: every frame decodes to its CRC, and that CRC is the one of the approved frame turned by the board's own
C++ rotation. Standard library only. Usage: verify_turned.py <compiled verify_turned.cpp>"""
from pathlib import Path
import struct
import subprocess
import sys
import zlib

import pack

HERE = Path(__file__).resolve().parent


def frames(blob, xor):
    canvas, at = bytearray(466 * 466 * 2), 0
    while at < len(blob):
        compressed, raw, areas, crc = pack.HEADER.unpack_from(blob, at)
        at += pack.HEADER.size + areas * 8
        data = zlib.decompress(blob[at:at + compressed]) if raw else b""
        at += compressed
        assert len(data) == raw
        off = 0
        while off < raw:
            token, = struct.unpack_from("<I", data, off)
            a, n = (token >> 9) * 2, (token & 511) * 2
            assert not xor or (token >> 9) // 466 == ((token >> 9) + (token & 511) - 1) // 466, "a span crosses a row"
            new = data[off + 4:off + 4 + n]
            canvas[a:a + n] = bytes(p ^ q for p, q in zip(canvas[a:a + n], new)) if xor else new
            off += 4 + n
        assert zlib.crc32(canvas) == crc
        yield bytes(canvas), crc


upright = b"".join(c for c, _ in frames((HERE / "approved.bin").read_bytes(), False))
want = [int(v) for v in subprocess.run([sys.argv[1]], input=upright, capture_output=True, check=True).stdout.split()]
got = [crc for _, crc in frames((HERE / "startup_animation.turned.bin").read_bytes(), True)]
bad = [i for i, (a, b) in enumerate(zip(want, got)) if a != b]
assert len(want) == len(got) == 150 and not bad, f"{len(bad)} frames differ, first {bad[:5]}"
print("150 turned frames match the board's rotation of the approved frames")
