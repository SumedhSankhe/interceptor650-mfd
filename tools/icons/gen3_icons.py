#!/usr/bin/env python3
"""Regenerate the gen3 face icons (firmware/waveshare/main/gen3_icons.c).

The icons are the SVG drawings of the gen3 render gallery (docs/research/mfd-hmi-gen3/gallery.html). Each is drawn
white on black at its final pixel size by headless Microsoft Edge (or any Chromium given with --browser), and the
screenshot's luminance becomes a 4-bit alpha mask (LVGL LV_IMG_CF_ALPHA_4BIT: 16 opacity levels, two pixels a byte; trial T-B
of the 2026-12-13 image cleanup, down from 8 bits, which the shapes do not need: only the edge shading has fewer levels).
The face recolours a mask to the palette, so one mask serves night and day.

Official app logos (docs/research/phone-alerts.md, Stage 4) come from the brand's own file under tools/icons/logos/ and are only
scaled: proportionally, fitted in a square box, nothing recoloured, reshaped or cropped. The same browser renders the file once
on black and once on white to recover colour and transparency. A logo of one flat colour (the WhatsApp glyph) is stored as one
4-bit alpha mask per size plus ONE shared colour constant (gen3_icon_logo_<name>_rgb, the logo's own colour, exact, not
rounded to RGB565): a third of the flash of a true-colour image, and the colour is the brand's. A logo of several colours (iMessage, Teams)
is stored as an 8-bit indexed image per size, with its alpha in the palette. Sizes of one logo share the one source, so a size
costs only its mask.

Oil temperature follows the ISO oil-can-and-thermometer symbol the owner supplied (2026-12-03).

Usage:
  python tools/icons/gen3_icons.py [--browser PATH/msedge.exe] [--logo NAME=FILE ...] [--out FILE]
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
# Incoming call (Stage 2): a plain handset for the regular phone app and any app without an icon of its own, 96 px on the
# full-screen call alert. Same drawing as the handset of the earlier WhatsApp stand-in, scaled to fill the box.
CALL_HANDSET = ('<svg viewBox="0 0 100 100"><g transform="translate(8 8) scale(3.5)"><path d="M5 4h4l2 5l-2.5 1.5a11 11 0 0 0 5 5l1.5-2.5l5 2v4a2 2 '
                '0 0 1-2 2A16 16 0 0 1 3 6a2 2 0 0 1 2-2" fill="none" stroke="currentColor" stroke-width="1.9" '
                'stroke-linecap="round" stroke-linejoin="round"/></g></svg>')
ICONS += [("call_handset_l", 96, CALL_HANDSET)]
# Call banner during a route (2026-12-13): the same handset at 40 px (Navigation bottom line) and 64 px (Hybrid lower half).
ICONS += [("call_handset_nav", 40, CALL_HANDSET), ("call_handset_hyb", 64, CALL_HANDSET)]
# Missed-call badge (Stage 3): the same handset at 18 px, beside the clock on every screen, drawn in the accent colour.
CALL_HANDSET_BADGE = ('<svg viewBox="0 0 24 24"><path d="M5 4h4l2 5l-2.5 1.5a11 11 0 0 0 5 5l1.5-2.5l5 2v4a2 2 '
                      '0 0 1-2 2A16 16 0 0 1 3 6a2 2 0 0 1 2-2" fill="none" stroke="currentColor" stroke-width="2.3" '
                      'stroke-linecap="round" stroke-linejoin="round"/></svg>')
ICONS += [("call_handset_s", 18, CALL_HANDSET_BADGE)]
# Alpha depth in bits per pixel, 4 for every icon and logo mask (trial T-B, 2026-12-13): a single-colour flat glyph needs few
# levels, and the flash saved is what keeps live-alerts inside its slot. Before the trial only the call handsets were 4-bit.
DEPTH_DEFAULT = 4
DEPTH = {}


def pack_alpha(alpha, size, bits):
    """Rows of a size x size 8-bit alpha list as LVGL ALPHA_nBIT bytes (n = 8 is the plain bytes): rows padded to a byte,
    first pixel in the high bits, level v is opacity v * 255 / (2^n - 1)."""
    if bits == 8:
        return [alpha[i:i + size] for i in range(0, len(alpha), size)], "LV_IMG_CF_ALPHA_8BIT"
    top, per = (1 << bits) - 1, 8 // bits
    rows_out = []
    for i in range(0, len(alpha), size):
        row = [round(v * top / 255) for v in alpha[i:i + size]]
        row += [0] * (-len(row) % per)
        rows_out.append([sum(row[j + k] << (8 - bits * (k + 1)) for k in range(per)) for j in range(0, len(row), per)])
    return rows_out, f"LV_IMG_CF_ALPHA_{bits}BIT"
# Official logos (Stage 4): name -> source file (SVG or PNG, as the brand supplies it). Sizes (owner, 2026-12-11: the logo may be
# small, the sender matters most): 32 px in the Navigation bottom line, 48 px in the Hybrid lower half, 72 px on Speed and RPM,
# the Telemetry takeover and the call screen. Each sits centred in the slot the 40, 64 and 96 px stand-ins use.
LOGO_DIR = ROOT / "tools" / "icons" / "logos"
# iMessage and Teams are Flaticon PNGs (128 px, RGBA), several colours each: stored as 8-bit indexed images with alpha in the
# palette (LV_IMG_CF_INDEXED_8BIT, 1 KiB palette plus one byte a pixel), which, unlike RGB565, does not depend on the board's
# LV_COLOR_16_SWAP.
LOGOS = {"whatsapp": LOGO_DIR / "Digital_Glyph_Green_RGB_2026.svg",
         "imessage": LOGO_DIR / "Flaticon_iMessage_128.png",
         "teams": LOGO_DIR / "Flaticon_Teams_128.png"}
LOGO_SIZES = (("s", 32), ("m", 48), ("l", 72))
GAP = 8


def page():
    x, parts = GAP, []
    for name, size, svg in ICONS:
        body = svg.replace("<svg ", f'<svg width="{size}" height="{size}" style="position:absolute;left:{x}px;top:{GAP}px" ', 1)
        parts.append(body)
        x += size + GAP
    return ('<!doctype html><html><body style="margin:0;background:#000;color:#fff;width:100vw;height:100vh">'
            + "".join(parts) + "</body></html>")


def shoot(browser: str, html_text: str, width: int, height: int, work: Path, name: str):
    """Screenshot of `html_text` by headless Edge/Chromium; (w, h, rows of (r, g, b))."""
    html, png = work / f"{name}.html", work / f"{name}.png"
    html.write_text(html_text, encoding="utf-8")
    subprocess.run([browser, "--headless=new", "--disable-gpu", "--hide-scrollbars", "--force-device-scale-factor=1",
                    f"--window-size={max(width, 500)},{max(height, 100)}", f"--screenshot={png}", html.as_uri()],
                   check=True, capture_output=True)
    # On Windows the Edge launcher can return before the headless instance has written the screenshot.
    for _ in range(200):
        if png.exists() and png.stat().st_size:
            time.sleep(0.5)  # let the write finish
            break
        time.sleep(0.1)
    return read_png(png)


def logo_pixels(browser: str, source: Path, sizes, work: Path):
    """For each size, rows of (r, g, b, a) of the logo fitted in a square box, from a render on black and one on white.

    On black a pixel is c*a, on white c*a + 255*(1-a), so a = 1 - (white - black) / 255 and c = black / a, per channel
    (alpha from the channel mean). Scaling is the browser's, proportional (object-fit: contain)."""
    width, height = GAP + sum(n + GAP for n in sizes), 2 * GAP + max(sizes)
    out = []
    shots = {}
    for bg in ("#000", "#fff"):
        x, parts = GAP, []
        for n in sizes:
            parts.append(f'<img src="{source.resolve().as_uri()}" style="position:absolute;left:{x}px;top:{GAP}px;'
                         f'width:{n}px;height:{n}px;object-fit:contain">')
            x += n + GAP
        text = f'<!doctype html><html><body style="margin:0;background:{bg};width:100vw;height:100vh">' + "".join(parts) + "</body></html>"
        shots[bg] = shoot(browser, text, width, height, work, "logo_" + ("b" if bg == "#000" else "w"))[2]
    x = GAP
    for n in sizes:
        rows = []
        for y in range(GAP, GAP + n):
            row = []
            for (rb, gb, bb), (rw, gw, bw) in zip(shots["#000"][y][x:x + n], shots["#fff"][y][x:x + n]):
                a = max(0.0, min(1.0, 1 - ((rw - rb) + (gw - gb) + (bw - bb)) / (3 * 255)))
                if a < 1 / 255:
                    row.append((0, 0, 0, 0))
                else:
                    row.append((min(255, round(rb / a)), min(255, round(gb / a)), min(255, round(bb / a)), round(a * 255)))
            rows.append(row)
        out.append(rows)
        x += n + GAP
    return out


def logo_colour(name, per_size):
    """The one colour of a flat logo, 0xRRGGBB, from its largest render; None when the logo has more than one colour."""
    from collections import Counter
    counts = Counter((r, g, b) for row in per_size[-1] for (r, g, b, a) in row if a == 255)
    if not counts:
        raise SystemExit(f"logo {name}: no opaque pixel to take a colour from")
    (r, g, b), n = counts.most_common(1)[0]
    for rows_px in per_size:
        for row in rows_px:
            for (pr, pg, pb, pa) in row:
                if pa >= 192 and max(abs(pr - r), abs(pg - g), abs(pb - b)) > 6:
                    return None
    return r << 16 | g << 8 | b


def quantise(pixels, count=256):
    """(palette, indexes): a palette of at most `count` (r, g, b, a) entries by median cut over the distinct colours,
    weighted by how often each occurs. Fully transparent pixels all take entry 0, (0, 0, 0, 0)."""
    from collections import Counter
    freq = Counter(p if p[3] else (0, 0, 0, 0) for p in pixels)
    boxes = [[c for c in freq if c[3]]]
    while len(boxes) < count - 1:
        splittable = [b for b in boxes if len(b) > 1]
        if not splittable:
            break
        box = max(splittable, key=lambda b: max(max(c[i] for c in b) - min(c[i] for c in b) for i in range(4)) * sum(freq[c] for c in b))
        ch = max(range(4), key=lambda i: max(c[i] for c in box) - min(c[i] for c in box))
        box.sort(key=lambda c: c[ch])
        half, run, cut = sum(freq[c] for c in box) / 2, 0, 1
        for i, c in enumerate(box[:-1]):
            run += freq[c]
            cut = i + 1
            if run >= half:
                break
        boxes.remove(box)
        boxes += [box[:cut], box[cut:]]
    palette = [(0, 0, 0, 0)]
    for box in boxes:
        weight = sum(freq[c] for c in box)
        palette.append(tuple(round(sum(c[i] * freq[c] for c in box) / weight) for i in range(4)))
    lookup = {}
    for c in freq:
        if not c[3]:
            lookup[c] = 0
        else:
            lookup[c] = min(range(1, len(palette)), key=lambda k: sum((palette[k][i] - c[i]) ** 2 for i in range(4)))
    return palette, [lookup[p if p[3] else (0, 0, 0, 0)] for p in pixels]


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
    parser.add_argument("--logo", action="append", default=[], metavar="NAME=FILE",
                        help="use FILE for the logo NAME instead of the committed source (tests)")
    parser.add_argument("--out", default=str(OUT), help="output C file (default: the firmware's gen3_icons.c)")
    args = parser.parse_args(argv)
    logos = dict(LOGOS)
    for item in args.logo:
        name, _, file = item.partition("=")
        logos[name] = Path(file)
    for name, file in logos.items():
        if not file.is_file():
            parser.error(f"logo source for {name} is missing: {file}")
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
        logo_data = {name: logo_pixels(args.browser, file, [n for _, n in LOGO_SIZES], Path(work))
                     for name, file in logos.items()}
    out = ["/* Generated by tools/icons/gen3_icons.py: gen3 face icons as 4-bit alpha masks. Do not edit."]
    for file in sorted({f.name for f in logos.values()}):
        out.append(f" * Logo: {file}")
    if logos:
        out += [" * The Logo files above are third-party artwork and trademarks of their owners, used only scaled;",
                " * they are outside this project's Apache-2.0 licence (see NOTICE). */"]
    else:
        out[-1] += " */"
    out += ['#include "lvgl.h"', ""]
    x = GAP
    for name, size, _ in ICONS:
        alpha = [round(0.299 * r + 0.587 * g + 0.114 * b) for y in range(GAP, GAP + size)
                 for (r, g, b) in rows[y][x:x + size]]
        rows_out, cf = pack_alpha(alpha, size, DEPTH.get(name, DEPTH_DEFAULT))
        total = sum(len(r) for r in rows_out)
        out.append(f"static const uint8_t gen3_icon_{name}_map[{total}] = {{")
        for r in rows_out:
            out.append("    " + ",".join(str(v) for v in r) + ",")
        out += ["};", f"const lv_img_dsc_t gen3_icon_{name} = {{",
                f"    .header = {{.cf = {cf}, .always_zero = 0, .reserved = 0, .w = {size}, .h = {size}}},",
                f"    .data_size = {total},", f"    .data = gen3_icon_{name}_map,", "};", ""]
        x += size + GAP
    names = [n for n, _, _ in ICONS]
    for name, per_size in logo_data.items():
        colour = logo_colour(name, per_size)
        if colour is not None:
            out += [f"/* The logo's own colour ({logos[name].name}); the face draws the masks below in it. */",
                    f"const uint32_t gen3_icon_logo_{name}_rgb = 0x{colour:06X};", ""]
        else:
            out += [f"/* {logos[name].name}: several colours, so 8-bit indexed images (palette of B, G, R, A entries first, then one",
                    " * index a pixel); drawn as they are, not recoloured. */", ""]
        for (tag, size), rows_px in zip(LOGO_SIZES, per_size):
            if colour is not None:
                rows_out, cf = pack_alpha([a for row in rows_px for (_, _, _, a) in row], size, DEPTH.get(f"logo_{name}_{tag}", DEPTH_DEFAULT))
            else:
                palette, idx = quantise([px for row in rows_px for px in row])
                palette += [(0, 0, 0, 0)] * (256 - len(palette))
                flat = [v for (r, g, b, a) in palette for v in (b, g, r, a)] + idx
                rows_out, cf = [flat[i:i + 32] for i in range(0, len(flat), 32)], "LV_IMG_CF_INDEXED_8BIT"
            total = sum(len(r) for r in rows_out)
            out.append(f"static const uint8_t gen3_icon_logo_{name}_{tag}_map[{total}] = {{")
            for r in rows_out:
                out.append("    " + ",".join(str(v) for v in r) + ",")
            out += ["};", f"const lv_img_dsc_t gen3_icon_logo_{name}_{tag} = {{",
                    f"    .header = {{.cf = {cf}, .always_zero = 0, .reserved = 0, .w = {size}, .h = {size}}},",
                    f"    .data_size = {total},", f"    .data = gen3_icon_logo_{name}_{tag}_map,", "};", ""]
            names.append(f"logo_{name}_{tag}")
    out_path = Path(args.out)
    out_path.write_text("\n".join(out), encoding="utf-8", newline="\n")
    print(f"{out_path}: {', '.join(names)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
