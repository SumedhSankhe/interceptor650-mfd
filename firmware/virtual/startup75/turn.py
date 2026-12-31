"""Make the pre-turned startup asset: the approved frames (approved.bin) as the round panel shows them with the housing rotation, so the board
sends them without LVGL and without rotating them (startup_animation.c, MFD_STARTUP_TURNED). The turn is the board's own bilinear filter
(display_rotation.hpp, rotate_area_reference), ported to numpy; startup_turned_test.cpp checks every frame against the C++ code.

Same container as pack.py: per frame {compressed, raw, areas = 0, crc of the turned canvas} and a zlib stream of spans, a uint32 token
(first pixel << 9 | count) and count RGB565 pixels in panel byte order, XORed against the previous canvas. No dirty rectangles: the
board marks 32 x 12 tiles from the spans. Needs numpy; --zopfli needs the zopfli package."""
import argparse
from concurrent.futures import ProcessPoolExecutor
from functools import partial
import math
import os
from pathlib import Path
import struct
import zlib

import numpy as np

import pack

SIDE = 466
GAP = 4  # unchanged pixels bridged inside a row: a new token costs as much as two pixels


def q16(v):
    return int(v * 65536.0 + (-0.5 if v < 0 else 0.5))


def mapping(degrees):
    """For each panel pixel: the four source indices, the two 5-bit weights, and whether it is inside the round panel."""
    theta = math.radians(90 + degrees)
    c, s = q16(math.cos(theta)), q16(math.sin(theta))
    dy, dx = np.mgrid[0:SIDE, 0:SIDE].astype(np.int64) * 2 - (SIDE - 1)
    centre = (SIDE - 1) * 32768
    # C++ divides the start of a row, then adds the step per pixel. The sums are even or odd alike along a row, so the row start decides.
    half = lambda a: np.where(a >= 0, a // 2, -((-a) // 2))
    x0 = half(c * dx[:, :1] + s * dy[:, :1])
    y0 = half(-s * dx[:, :1] + c * dy[:, :1])
    i = np.arange(SIDE, dtype=np.int64)
    fx, fy = centre + x0 + c * i, centre + y0 - s * i
    clamp = lambda v: np.clip(v, 0, SIDE - 1)
    xa, ya = fx >> 16, fy >> 16
    rows, rows1, cols, cols1 = clamp(ya) * SIDE, clamp(ya + 1) * SIDE, clamp(xa), clamp(xa + 1)
    inside = dx * dx + dy * dy <= SIDE * SIDE
    return (rows + cols, rows + cols1, rows1 + cols, rows1 + cols1), ((fx & 0xFFFF) >> 11), ((fy & 0xFFFF) >> 11), inside


def mix(p, q, a):
    mask = np.uint32(0x07E0F81F)
    p, q = (p | p << 16) & mask, (q | q << 16) & mask
    m = (q + ((p - q) * a >> 5)) & mask  # uint32 wraps as in C++
    return (m | m >> 16) & np.uint32(0xFFFF)


def turn(canvas, m):
    (i00, i01, i10, i11), ax, ay, inside = m
    v = canvas.byteswap().astype(np.uint32)
    ax, ay = ax.astype(np.uint32), ay.astype(np.uint32)
    out = mix(mix(v[i11], v[i10], ax), mix(v[i01], v[i00], ax), ay).astype(np.uint16).byteswap()
    out[~inside] = 0
    return out


def canvases(source):
    canvas = np.zeros(SIDE * SIDE, np.uint16)
    at = 0
    while at < len(source):
        compressed, raw, areas, crc = pack.HEADER.unpack_from(source, at)
        at += pack.HEADER.size + areas * 8
        data = zlib.decompress(source[at:at + compressed])
        at += compressed
        off = 0
        while off < raw:
            token, = struct.unpack_from("<I", data, off)
            n = token & 511
            canvas[token >> 9:(token >> 9) + n] = np.frombuffer(data, np.uint16, n, off + 4)
            off += 4 + 2 * n
        assert zlib.crc32(canvas.tobytes()) == crc
        yield canvas


def spans(old, new):
    out = bytearray()
    diff = old ^ new
    for y in np.flatnonzero(diff.any(axis=1)):
        xs = np.flatnonzero(diff[y])
        cuts = np.flatnonzero(np.diff(xs) > GAP)
        for a, b in zip(np.r_[xs[0], xs[cuts + 1]], np.r_[xs[cuts], xs[-1]]):
            out += struct.pack("<I", (int(y) * SIDE + int(a)) << 9 | int(b - a + 1)) + diff[y, a:b + 1].tobytes()
    return bytes(out)


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--degrees", type=int, default=60)
    ap.add_argument("--zopfli", type=int, metavar="ITERATIONS")
    ap.add_argument("--output", type=Path)
    args = ap.parse_args()
    m = mapping(args.degrees)
    old = np.zeros((SIDE, SIDE), np.uint16)
    raws, crcs, changed = [], [], []
    for canvas in canvases((Path(__file__).parent / "approved.bin").read_bytes()):
        new = turn(canvas, m)
        raws.append(spans(old, new))
        crcs.append(zlib.crc32(new.tobytes()))
        changed.append(int((new != old).sum()))
        old = new
    with ProcessPoolExecutor(max(1, (os.cpu_count() or 2) // 2)) as pool:
        blocks = list(pool.map(partial(pack.deflate, level=9, zopfli_iterations=args.zopfli), raws))
    out = b"".join(pack.HEADER.pack(len(b) if r else 0, len(r), 0, c) + (b if r else b"") for b, r, c in zip(blocks, raws, crcs))
    if args.output:
        args.output.write_bytes(out)
    print(f"frames={len(raws)} bytes={len(out)} raw_total={sum(map(len, raws))} raw_max={max(map(len, raws))} "
          f"changed_max={max(changed)} still={changed.count(0)}")
