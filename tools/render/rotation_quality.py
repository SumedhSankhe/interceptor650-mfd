#!/usr/bin/env python3
"""Image quality of the display rotation against a 4 x 4 supersampled reference (PSNR and SSIM), on the physical frame.

Usage: python3 tools/render/rotation_quality.py FRAMES_DIR ROTATED_DIR [DEG]
FRAMES_DIR holds the logical frames "<name>.rgb565"; ROTATED_DIR holds "<name>.nearest", ".ref" and ".fast" written by
rotate_frames (same angle DEG, default 60). The reference averages 16 sub-pixel samples per output pixel, each taken from
the nearest source pixel (the source pixels are squares), through the same mapping as the board (wiring 90 + DEG
clockwise). Only pixels at least 3 px inside the round panel are scored.
"""
import sys
from pathlib import Path
import numpy as np

N = 466


def load(path):
    v = np.fromfile(path, dtype="<u2").reshape(N, N).astype(np.uint16)
    r = ((v >> 11) << 3) | (v >> 13)
    g = (((v >> 5) & 63) << 2) | ((v >> 9) & 3)
    b = ((v & 31) << 3) | ((v >> 2) & 7)
    return np.stack([r, g, b], -1).astype(np.float64)


def reference(logical, deg):
    th = np.radians(90 + deg)
    c, s = np.cos(th), np.sin(th)
    ys, xs = np.mgrid[0:N, 0:N].astype(np.float64)
    off = (np.arange(4) + 0.5) / 4 - 0.5
    acc = np.zeros((N, N, 3))
    for oy in off:
        for ox in off:
            dx, dy = xs + ox - (N - 1) / 2, ys + oy - (N - 1) / 2
            sx = (N - 1) / 2 + dx * c + dy * s
            sy = (N - 1) / 2 - dx * s + dy * c
            ix = np.clip(np.floor(sx + 0.5).astype(int), 0, N - 1)
            iy = np.clip(np.floor(sy + 0.5).astype(int), 0, N - 1)
            acc += logical[iy, ix]
    return acc / 16


def box(a, k=7):
    p = k // 2
    pad = np.pad(a, p, mode="edge")
    c = np.cumsum(np.cumsum(pad, 0), 1)
    c = np.pad(c, ((1, 0), (1, 0)))
    return (c[k:, k:] - c[:-k, k:] - c[k:, :-k] + c[:-k, :-k]) / (k * k)


def ssim(a, b, mask):
    # luma, 7 x 7 uniform windows, the usual constants for an 8-bit range
    la, lb = a @ [0.299, 0.587, 0.114], b @ [0.299, 0.587, 0.114]
    c1, c2 = (0.01 * 255) ** 2, (0.03 * 255) ** 2
    ma, mb = box(la), box(lb)
    va, vb, cov = box(la * la) - ma * ma, box(lb * lb) - mb * mb, box(la * lb) - ma * mb
    m = ((2 * ma * mb + c1) * (2 * cov + c2)) / ((ma * ma + mb * mb + c1) * (va + vb + c2))
    return float(m[mask].mean())


def psnr(a, b, mask):
    mse = float(((a - b) ** 2)[mask].mean())
    return 99.0 if mse == 0 else 10 * np.log10(255 * 255 / mse)


def main():
    frames, rotated = Path(sys.argv[1]), Path(sys.argv[2])
    deg = int(sys.argv[3]) if len(sys.argv) > 3 else 60
    ys, xs = np.mgrid[0:N, 0:N]
    mask = (xs - (N - 1) / 2) ** 2 + (ys - (N - 1) / 2) ** 2 <= (N / 2 - 3) ** 2
    print(f"{'frame':34s} {'filter':8s} {'PSNR dB':>8s} {'SSIM':>7s}")
    for f in sorted(frames.glob("*.rgb565")):
        ref = reference(load(f), deg)
        for kind in ("nearest", "ref", "fast"):
            out = load(rotated / f"{f.stem}.{kind}")
            print(f"{f.stem:34s} {kind:8s} {psnr(out, ref, mask):8.2f} {ssim(out, ref, mask):7.4f}")


if __name__ == "__main__":
    main()
