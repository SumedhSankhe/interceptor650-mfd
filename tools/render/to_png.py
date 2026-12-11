#!/usr/bin/env python3
"""Convert the raw 466 x 466 RGB565 frames of tools/render/gen3_render.cpp to PNG, black outside the round panel.

Usage: python3 tools/render/to_png.py RAW_DIR OUT_DIR
"""
import struct
import sys
import zlib
from pathlib import Path

SIZE = 466
RADIUS = 233


def png(path, rows):
    raw = b"".join(b"\x00" + bytes(r) for r in rows)
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", SIZE, SIZE, 8, 2, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def convert(src, dst):
    data = src.read_bytes()
    assert len(data) == SIZE * SIZE * 2, (src, len(data))
    rows = []
    for y in range(SIZE):
        row = bytearray()
        for x in range(SIZE):
            (v,) = struct.unpack_from("<H", data, 2 * (y * SIZE + x))
            r, g, b = (v >> 11) << 3 | (v >> 13), ((v >> 5) & 63) << 2 | ((v >> 9) & 3), (v & 31) << 3 | ((v >> 2) & 7)
            if (x + 0.5 - RADIUS) ** 2 + (y + 0.5 - RADIUS) ** 2 > RADIUS ** 2:
                r = g = b = 40  # outside the panel
            row += bytes((r, g, b))
        rows.append(row)
    png(dst, rows)


def main(argv):
    src, out = Path(argv[1]), Path(argv[2])
    out.mkdir(parents=True, exist_ok=True)
    for f in sorted(src.glob("*.rgb565")):
        convert(f, out / (f.stem + ".png"))
        print(out / (f.stem + ".png"))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
