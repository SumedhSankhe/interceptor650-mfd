#!/usr/bin/env python3
"""Regenerate the gen3 face icons (firmware/waveshare/main/gen3_icons.c).

The icons are the SVG drawings of the gen3 render gallery (docs/research/mfd-hmi-gen3/gallery.html). Each is drawn
white on black at its final pixel size by headless Microsoft Edge (or any Chromium given with --browser), and the
screenshot's luminance becomes an 8-bit alpha mask (LVGL LV_IMG_CF_ALPHA_8BIT). The face recolours a mask to the
palette, so one mask serves night and day.

Oil temperature follows the ISO oil-can-and-thermometer symbol the owner supplied (2026-12-03).

Usage:
  python tools/icons/gen3_icons.py [--browser PATH/msedge.exe]
"""
import argparse
import struct
import subprocess
import sys
import tempfile
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "firmware" / "waveshare" / "main" / "gen3_icons.c"
EDGE = r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe"

# name, pixel size, SVG (white on black; strokes use currentColor = white)
ICONS = [
    ("oil", 40, '<svg viewBox="0 0 600 600"><g fill="none" stroke="currentColor" stroke-width="34"><polygon points="40,302 150,352 126,420 20,368"/><line x1="150" y1="372" x2="236" y2="372"/><polyline points="122,420 122,502 385,502 556,336"/><line x1="342" y1="402" x2="550" y2="334"/><line x1="552" y1="334" x2="582" y2="368"/></g><g fill="currentColor"><rect x="258" y="55" width="50" height="290"/><circle cx="283" cy="370" r="47"/><rect x="308" y="108" width="107" height="32"/><rect x="308" y="185" width="107" height="32"/><rect x="308" y="262" width="107" height="32"/><path d="M576 392 C566 420 552 446 552 466 a24 24 0 0 0 48 0 C600 446 586 420 576 392Z"/></g></svg>'),
    ("air", 40, '<svg viewBox="0 0 100 100"><g fill="none" stroke="currentColor" stroke-width="6" stroke-linecap="round"><path d="M41 62 V18 a8 8 0 0 1 16 0 V62 a15 15 0 1 1 -16 0Z"/><line x1="49" y1="30" x2="49" y2="66"/><circle cx="15" cy="15" r="6"/><path d="M15 3v3M15 24v3M3 15h3M24 15h3M7 7l2 2M21 21l2 2M7 23l2-2M21 9l2-2M14 42h18M14 50h18M14 58h18M62 44h24a7 7 0 1 0 -7 -7M62 54h30M62 64h20a7 7 0 1 1 -7 7"/></g><g fill="currentColor"><circle cx="49" cy="74" r="7"/><circle cx="7" cy="42" r="2.5"/><circle cx="7" cy="50" r="2.5"/><circle cx="7" cy="58" r="2.5"/></g></svg>'),
    ("battery", 40, '<svg viewBox="0 0 100 100"><g fill="none" stroke="currentColor" stroke-width="7" stroke-linejoin="round"><rect x="10" y="32" width="80" height="52" rx="4"/><path d="M22 32V22h16v10M62 32V22h16v10M22 58h16M30 50v16M62 58h16"/></g></svg>'),
    ("clock", 40, '<svg viewBox="0 0 100 100"><g fill="none" stroke="currentColor" stroke-width="7" stroke-linecap="round"><circle cx="50" cy="54" r="36"/><path d="M50 32v22l14 10M40 8h20M50 8v10"/></g></svg>'),
    ("ecu", 52, '<svg viewBox="0 0 100 100"><g fill="none" stroke="currentColor" stroke-width="5" stroke-linecap="round"><rect x="20" y="20" width="60" height="60" rx="6"/><path d="M32 20V8M44 20V8M56 20V8M68 20V8M32 80V92M44 80V92M56 80V92M68 80V92M20 32H8M20 44H8M20 56H8M20 68H8M80 32H92M80 44H92M80 56H92M80 68H92"/></g><text x="50" y="58" text-anchor="middle" font-family="Arial" font-size="22" font-weight="700" fill="currentColor">ECU</text></svg>'),
    # Navigation and Hybrid (gen3 PR 3)
    ("flag", 25, '<svg viewBox="0 0 24 24"><path d="M5 21V4M5 4h11l-2 4 2 4H5" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linejoin="round"/></svg>'),
    ("call", 30, '<svg viewBox="0 0 24 24"><path d="M5 4h4l2 5l-2.5 1.5a11 11 0 0 0 5 5l1.5-2.5l5 2v4a2 2 0 0 1-2 2A16 16 0 0 1 3 6a2 2 0 0 1 2-2" fill="none" stroke="currentColor" stroke-width="2" stroke-linejoin="round"/></svg>'),
    ("lowbat", 32, '<svg viewBox="0 0 24 24"><path d="M6 7h11a2 2 0 0 1 2 2v1h1v4h-1v1a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2V9a2 2 0 0 1 2-2M7.5 10v4" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg>'),
    ("nodata", 30, '<svg viewBox="0 0 24 24"><path d="M4 18v-2M9 18v-5M14 18v-8M19 18V6M3 3l18 18" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round"/></svg>'),
    ("phoneoff", 26, '<svg viewBox="0 0 24 24"><path d="M7 3h10a1 1 0 0 1 1 1v16a1 1 0 0 1-1 1H7a1 1 0 0 1-1-1V4a1 1 0 0 1 1-1M11 18h2M3 3l18 18" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg>'),
    ("phoneoff_big", 104, '<svg viewBox="0 0 24 24"><path d="M7 3h10a1 1 0 0 1 1 1v16a1 1 0 0 1-1 1H7a1 1 0 0 1-1-1V4a1 1 0 0 1 1-1M11 18h2M3 3l18 18" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"/></svg>'),
]
# Bike status (mfd/bike_status.hpp): the warning-light lamp, an engine outline drawn for this project, in the
# style of the common engine warning symbol. 36 px in the Telemetry status row, 28 px elsewhere.
ENGINE = ('<svg viewBox="0 0 100 100"><g fill="none" stroke="currentColor" stroke-width="7" stroke-linejoin="round" '
          'stroke-linecap="round"><path d="M26 40H58L66 48H76V42H88V80H76V72H68L60 82H34L26 74Z"/>'
          '<path d="M36 40V30H50V40M28 30H58M26 54H12M12 44V66"/></g></svg>')
ICONS += [("oil_small", 28, ICONS[0][2]), ("battery_small", 28, ICONS[2][2]), ("engine", 36, ENGINE),
          ("engine_small", 28, ENGINE)]
# Phone alerts (docs/research/phone-alerts.md): STAND-IN app icons, plain line drawings made for this project, not the
# apps' logos (the final icons are the official logos, Stage 4, each with a NOTICE entry). Three sizes of each: 40 px in
# the Navigation bottom line, 64 px in the Hybrid lower half, 96 px on Speed and RPM and the Telemetry takeover.
MSG_IMESSAGE = ('<svg viewBox="0 0 100 100"><path d="M50 14C26 14 8 29 8 48c0 10 5 19 13 25-1 7-4 13-8 17 9-1 17-4 23-9 '
                '4 1 9 2 14 2 24 0 42-15 42-34S74 14 50 14Z" fill="none" stroke="currentColor" stroke-width="7" '
                'stroke-linejoin="round"/></svg>')
MSG_WHATSAPP = ('<svg viewBox="0 0 100 100"><g fill="none" stroke="currentColor" stroke-linejoin="round" '
                'stroke-linecap="round"><path d="M50 10a38 38 0 1 1-18 71l-19 6 7-18A38 38 0 0 1 50 10Z" stroke-width="7"/>'
                '<g transform="translate(30 27) scale(1.7)"><path d="M5 4h4l2 5l-2.5 1.5a11 11 0 0 0 5 5l1.5-2.5l5 2v4a2 2 '
                '0 0 1-2 2A16 16 0 0 1 3 6a2 2 0 0 1 2-2" stroke-width="2.6"/></g></g></svg>')
MSG_TEAMS = ('<svg viewBox="0 0 100 100"><g fill="none" stroke="currentColor" stroke-linecap="round" '
             'stroke-linejoin="round"><rect x="12" y="14" width="76" height="72" rx="12" stroke-width="7"/>'
             '<path d="M32 38h36M50 38v32" stroke-width="9"/></g></svg>')
for _app, _svg in (("whatsapp", MSG_WHATSAPP), ("imessage", MSG_IMESSAGE), ("teams", MSG_TEAMS)):
    ICONS += [(f"msg_{_app}_s", 40, _svg), (f"msg_{_app}_m", 64, _svg), (f"msg_{_app}_l", 96, _svg)]
# Incoming call (Stage 2): a plain handset for the regular phone app and any app without an icon of its own, 96 px on the
# full-screen call alert. Same drawing as the handset in the WhatsApp stand-in, scaled to fill the box.
CALL_HANDSET = ('<svg viewBox="0 0 100 100"><g transform="translate(8 8) scale(3.5)"><path d="M5 4h4l2 5l-2.5 1.5a11 11 0 0 0 5 5l1.5-2.5l5 2v4a2 2 '
                '0 0 1-2 2A16 16 0 0 1 3 6a2 2 0 0 1 2-2" fill="none" stroke="currentColor" stroke-width="1.9" '
                'stroke-linecap="round" stroke-linejoin="round"/></g></svg>')
ICONS += [("call_handset_l", 96, CALL_HANDSET)]
# Missed-call badge (Stage 3): the same handset at 18 px, beside the clock on every screen, drawn in the accent colour.
CALL_HANDSET_BADGE = ('<svg viewBox="0 0 24 24"><path d="M5 4h4l2 5l-2.5 1.5a11 11 0 0 0 5 5l1.5-2.5l5 2v4a2 2 '
                      '0 0 1-2 2A16 16 0 0 1 3 6a2 2 0 0 1 2-2" fill="none" stroke="currentColor" stroke-width="2.3" '
                      'stroke-linecap="round" stroke-linejoin="round"/></svg>')
ICONS += [("call_handset_s", 18, CALL_HANDSET_BADGE)]
# Alpha depth in bits per pixel for icons that are not 8. A single-colour flat glyph needs few levels; the flash saved is
# what keeps live-alerts inside its slot. The icons of Stage 1 and earlier stay at 8 (their renders are byte-stable).
DEPTH = {"call_handset_l": 4, "call_handset_s": 4}
GAP = 8


def page():
    x, parts = GAP, []
    for name, size, svg in ICONS:
        body = svg.replace("<svg ", f'<svg width="{size}" height="{size}" style="position:absolute;left:{x}px;top:{GAP}px" ', 1)
        parts.append(body)
        x += size + GAP
    return ('<!doctype html><html><body style="margin:0;background:#000;color:#fff;width:100vw;height:100vh">'
            + "".join(parts) + "</body></html>")


def read_png(path: Path):
    """(width, height, rows of (r, g, b)) for an 8-bit, non-interlaced RGB or RGBA PNG."""
    data = path.read_bytes()
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    pos, idat, w, h, bpp = 8, b"", 0, 0, 3
    while pos < len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        chunk = data[pos + 8:pos + 8 + length]
        if kind == b"IHDR":
            w, h, depth, colour, _, _, interlace = struct.unpack(">IIBBBBB", chunk)
            assert depth == 8 and colour in (2, 6) and interlace == 0, (depth, colour, interlace)
            bpp = 3 if colour == 2 else 4
        elif kind == b"IDAT":
            idat += chunk
        pos += 12 + length
    raw, stride, rows, prev = zlib.decompress(idat), w * bpp, [], bytearray(w * bpp)
    for y in range(h):
        f, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b, c = prev[i], prev[i - bpp] if i >= bpp else 0
            if f == 1: line[i] = (line[i] + a) & 255
            elif f == 2: line[i] = (line[i] + b) & 255
            elif f == 3: line[i] = (line[i] + (a + b) // 2) & 255
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append([tuple(line[x * bpp:x * bpp + 3]) for x in range(w)])
        prev = line
    return w, h, rows


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--browser", default=EDGE)
    args = parser.parse_args(argv)
    width = GAP + sum(size + GAP for _, size, _ in ICONS)
    height = 2 * GAP + max(size for _, size, _ in ICONS)
    with tempfile.TemporaryDirectory() as work:
        html, png = Path(work) / "icons.html", Path(work) / "icons.png"
        html.write_text(page(), encoding="utf-8")
        subprocess.run([args.browser, "--headless=new", "--disable-gpu", "--hide-scrollbars",
                        "--force-device-scale-factor=1", f"--window-size={max(width, 500)},{max(height, 100)}",
                        f"--screenshot={png}", html.as_uri()], check=True, capture_output=True)
        # On Windows the Edge launcher can return before the headless instance has written the screenshot.
        for _ in range(200):
            if png.exists() and png.stat().st_size:
                time.sleep(0.5)  # let the write finish
                break
            time.sleep(0.1)
        _, _, rows = read_png(png)
    out = ["/* Generated by tools/icons/gen3_icons.py: gen3 face icons as alpha masks (8-bit unless noted). Do not edit. */",
           '#include "lvgl.h"', ""]
    x = GAP
    for name, size, _ in ICONS:
        alpha = [round(0.299 * r + 0.587 * g + 0.114 * b) for y in range(GAP, GAP + size)
                 for (r, g, b) in rows[y][x:x + size]]
        bits = DEPTH.get(name, 8)
        if bits == 8:
            rows_out, cf = [alpha[i:i + size] for i in range(0, len(alpha), size)], "LV_IMG_CF_ALPHA_8BIT"
        else:  # LVGL ALPHA_nBIT: rows padded to a byte, first pixel in the high bits, level v is opacity v * 255 / (2^n - 1)
            top, per = (1 << bits) - 1, 8 // bits
            rows_out = []
            for i in range(0, len(alpha), size):
                row = [round(v * top / 255) for v in alpha[i:i + size]]
                row += [0] * (-len(row) % per)
                rows_out.append([sum(row[j + k] << (8 - bits * (k + 1)) for k in range(per)) for j in range(0, len(row), per)])
            cf = f"LV_IMG_CF_ALPHA_{bits}BIT"
        total = sum(len(r) for r in rows_out)
        out.append(f"static const uint8_t gen3_icon_{name}_map[{total}] = {{")
        for r in rows_out:
            out.append("    " + ",".join(str(v) for v in r) + ",")
        out += ["};", f"const lv_img_dsc_t gen3_icon_{name} = {{",
                f"    .header = {{.cf = {cf}, .always_zero = 0, .reserved = 0, .w = {size}, .h = {size}}},",
                f"    .data_size = {total},", f"    .data = gen3_icon_{name}_map,", "};", ""]
        x += size + GAP
    OUT.write_text("\n".join(out), encoding="utf-8", newline="\n")
    print(f"{OUT.relative_to(ROOT)}: {', '.join(n for n, _, _ in ICONS)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
