"""Rebuild the frames of the ribbon-away hand-off from a ribbon-emu-dump console log (emulator, MFD_FRAME_DUMP).

The log holds "FDA x1 y1 x2 y2" (a flushed area), "FDD <base64>" data lines (RGB565 in panel byte order, big-endian)
and "FDF <n>" at the end of each refresh. Frame 0 is the full image with the strips in place.

  python tools/ribbon_frames.py <console.log> <out-dir> [--gif out.gif] [--ms 67] [--hold-ms 1000]

Writes <out-dir>/frame_NNN.png (466 x 466, circular mask, neutral corners) and, with --gif, an animated GIF whose frames
are the emulator's refreshes (not a time-corrected render: the emulator's frame times are not the board's). Pillow only.
"""
import argparse
import base64
import re
from pathlib import Path

from PIL import Image, ImageDraw

SIDE = 466
CORNER = (36, 36, 32)


def to_rgb(canvas):
    px = bytearray(SIDE * SIDE * 3)
    for i in range(SIDE * SIDE):
        v = canvas[2 * i] << 8 | canvas[2 * i + 1]
        px[3 * i] = (v >> 11 & 31) * 255 // 31
        px[3 * i + 1] = (v >> 5 & 63) * 255 // 63
        px[3 * i + 2] = (v & 31) * 255 // 31
    return Image.frombytes("RGB", (SIDE, SIDE), bytes(px))


def parse(path):
    canvas = bytearray(SIDE * SIDE * 2)
    frames = []
    area, data = None, bytearray()
    mask = Image.new("L", (SIDE, SIDE), 0)
    ImageDraw.Draw(mask).ellipse((0, 0, SIDE - 1, SIDE - 1), fill=255)
    bg = Image.new("RGB", (SIDE, SIDE), CORNER)

    def flush():
        nonlocal area, data
        if area:
            x1, y1, x2, y2 = area
            w = x2 - x1 + 1
            assert len(data) == w * (y2 - y1 + 1) * 2, (area, len(data))
            for row in range(y2 - y1 + 1):
                at = (y1 + row) * SIDE * 2 + x1 * 2
                canvas[at:at + w * 2] = data[row * w * 2:(row + 1) * w * 2]
        area, data = None, bytearray()

    for line in Path(path).read_text(errors="replace").splitlines():
        m = re.search(r"FDA (\d+) (\d+) (\d+) (\d+)\s*$", line)
        if m:
            flush()
            area = tuple(int(g) for g in m.groups())
            continue
        m = re.search(r"FDD ([A-Za-z0-9+/=]+)\s*$", line)
        if m and area:
            data += base64.b64decode(m.group(1))
            continue
        m = re.search(r"FDF (\d+)\s*$", line)
        if m:
            flush()
            frames.append((int(m.group(1)), Image.composite(to_rgb(canvas).rotate(90), bg, mask)))  # flushes are in panel orientation (LV_DISP_ROT_270)
    return frames


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("log")
    ap.add_argument("out")
    ap.add_argument("--gif")
    ap.add_argument("--ms", type=int, default=67)
    ap.add_argument("--hold-ms", type=int, default=1000)
    a = ap.parse_args()
    frames = parse(a.log)
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    for n, im in frames:
        im.save(out / f"frame_{n:03d}.png")
    print(len(frames), "frames")
    if a.gif and frames:
        ims = [im for _, im in frames]
        pal = ims[0].quantize(256, dither=Image.Dither.NONE)
        q = [im.quantize(palette=pal, dither=Image.Dither.NONE) for im in ims]
        q[0].save(a.gif, save_all=True, append_images=q[1:], duration=[a.ms] * (len(q) - 1) + [a.hold_ms], loop=0, disposal=1)
