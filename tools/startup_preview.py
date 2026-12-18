"""Render the startup animation asset as an animated GIF for documentation.

The source is the frozen asset the board plays, firmware/virtual/startup75/approved.bin (466 x 466, 150 frames,
60 fps, 2.5 s; docs/verification/display/startup-animation.md). Each frame is a 16-byte header (compressed size, raw size,
area count, CRC-32 of the whole canvas), the area bounds, and a zlib stream of (offset, count) runs of RGB565 pixels
in panel byte order (big-endian). Every canvas CRC is checked while decoding, so the GIF's frames are the asset's.

  python tools/startup_preview.py [--source approved.bin] [--out docs/media/startup-animation.gif]

A GIF frame delay is a multiple of 10 ms, so 60 fps cannot be kept. Every second frame is used, with delays of
30, 30 and 40 ms in turn: 75 frames in 2.5 s, the asset's own length. The last frame is held before the loop.
Pixels outside the round panel are transparent. This is the asset at its designed pace, not the board's timing:
the board's refresh path slips, and `live` follows the animation with the ribbon-away hand-off, which is not here.
Pillow only.
"""
import argparse
import struct
import zlib
from pathlib import Path

from PIL import Image, ImageDraw

SIDE = 466
HEADER = struct.Struct("<4I")
ROOT = Path(__file__).resolve().parents[1]
DELAYS_MS = (30, 30, 40)


def decode(source):
    """Yield one RGB image per frame of the asset, checking each canvas CRC."""
    canvas = bytearray(SIDE * SIDE * 2)
    at = 0
    while at < len(source):
        compressed, raw, areas, crc = HEADER.unpack_from(source, at)
        at += HEADER.size + areas * 8
        data = zlib.decompress(source[at:at + compressed])
        at += compressed
        if len(data) != raw:
            raise ValueError("frame payload length differs from its header")
        off = 0
        while off < len(data):
            token, = struct.unpack_from("<I", data, off)
            begin, count = (token >> 9) * 2, (token & 511) * 2
            off += 4
            if begin + count > len(canvas) or off + count > len(data):
                raise ValueError("pixel run outside the canvas")
            canvas[begin:begin + count] = data[off:off + count]
            off += count
        if zlib.crc32(canvas) != crc:
            raise ValueError("canvas CRC differs from the frame header")
        little = bytearray(len(canvas))
        little[0::2] = canvas[1::2]
        little[1::2] = canvas[0::2]
        yield Image.frombytes("RGB", (SIDE, SIDE), bytes(little), "raw", "BGR;16")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--source", type=Path, default=ROOT / "firmware/virtual/startup75/approved.bin")
    parser.add_argument("--out", type=Path, default=ROOT / "docs/media/startup-animation.gif")
    parser.add_argument("--hold-ms", type=int, default=2000, help="how long the last frame stays before the loop")
    args = parser.parse_args()

    frames = list(decode(args.source.read_bytes()))
    mask = Image.new("L", (SIDE, SIDE), 0)
    ImageDraw.Draw(mask).ellipse((0, 0, SIDE - 1, SIDE - 1), fill=255)
    shown = []
    for frame in frames[::2]:
        rgba = frame.convert("RGBA")
        rgba.putalpha(mask)
        shown.append(rgba)
    delays = [DELAYS_MS[i % len(DELAYS_MS)] for i in range(len(shown))]
    delays[-1] = args.hold_ms
    args.out.parent.mkdir(parents=True, exist_ok=True)
    shown[0].save(args.out, save_all=True, append_images=shown[1:], duration=delays, loop=0, disposal=2,
                  optimize=True)
    print(f"{len(frames)} frames decoded, every canvas CRC matched; {len(shown)} passed to the GIF writer, which merges identical neighbours: {args.out} "
          f"({args.out.stat().st_size} B, {sum(delays[:-1]) + DELAYS_MS[(len(shown) - 1) % 3]} ms before the hold)")


if __name__ == "__main__":
    main()
