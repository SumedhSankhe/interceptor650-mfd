#!/usr/bin/env python3
"""Regenerate the gen3 face fonts (firmware/waveshare/main/gen3_<family><size>.c).

One font per family and pixel size, 4 bits per pixel, LVGL format, with the smallest glyph set that covers everything
the firmware can draw at that size. The glyph sets come from firmware/include/mfd/gen3_text.hpp (MFD_GEN3_TEXT,
MFD_GEN3_DYNAMIC, and MFD_GEN3_ASCII for the sizes that draw printable ASCII whole), so changing a label there and
rerunning this script keeps the fonts in step. Every screen uses these fonts: no stock LVGL font is in the image.

Compression (LV_USE_FONT_COMPRESSED, owner 2026-12-13): only the sizes in COMPRESSED below are generated with
lv_font_conv's RLE compression, because only they measurably save flash (docs/verification/display/image-cleanup.md has the
per-font bytes); the others are uncompressed. The Opts line of each file records which (--no-compress or not).

Families (owner decisions, 2026-12-03):
  l  Liberation Sans Bold (--liberation: LiberationSans-Bold.ttf from liberation-fonts-ttf-2.1.5.tar.gz)
  o  Orbitron Black, the Speed and RPM digits (--orbitron: a static weight-900 instance of the Google Fonts
     Orbitron[wght].ttf, made with `fonttools varLib.instancer Orbitron[wght].ttf wght=900`)
Neither font file is in the repository; firmware/waveshare/main/font-notices.txt records their sources, SHA-256s and
licences (SIL OFL 1.1). The converter is lv_font_conv 1.5.3, as for gen2.

Usage:
  python tools/fonts/gen3_fonts.py --list
  python tools/fonts/gen3_fonts.py --commands
  python tools/fonts/gen3_fonts.py --only l --liberation PATH/LiberationSans-Bold.ttf --converter PATH/lv_font_conv.js
  python tools/fonts/gen3_fonts.py --liberation PATH/LiberationSans-Bold.ttf --orbitron PATH/Orbitron-Black.ttf \
      --converter PATH/lv_font_conv.js
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HEADER = ROOT / "firmware" / "include" / "mfd" / "gen3_text.hpp"
OUT_DIR = ROOT / "firmware" / "waveshare" / "main"
FONT_NAMES = {"l": "LiberationSans-Bold.ttf", "o": "Orbitron-Black.ttf"}
_STRING = r'"((?:[^"\\]|\\.)*)"'
# Sizes generated compressed: each saves at least 1,000 bytes of bitmap data (measured per font by generating it both
# ways, docs/verification/display/image-cleanup.md); smaller savings are not worth the extra decode work on the LVGL task.
COMPRESSED = frozenset({("l", 28), ("l", 32), ("l", 40), ("l", 42), ("l", 44), ("l", 56), ("l", 64), ("l", 76), ("o", 40), ("o", 121)})
ASCII = "".join(chr(c) for c in range(0x20, 0x7F))


def _macro_body(source: str, name: str) -> str:
    match = re.search(r"#define\s+" + name + r"\(X\)((?:[^\n]*\\\n)*[^\n]*)", source)
    if not match:
        raise SystemExit(f"{HEADER}: macro {name} not found")
    return match.group(1).replace("\\\n", "\n")


def _plain(text: str) -> str:
    if "\\" in text:
        raise SystemExit(f"{HEADER}: escape sequences are not supported in glyph tables: {text!r}")
    return text


def parse_header(path: Path = HEADER):
    """Return {(family, size): set of characters} from the two tables of gen3_text.hpp."""
    source = path.read_text(encoding="utf-8")
    sets = {}
    for _id, family, size, text in re.findall(r"X\((\w+),\s*([LO]),\s*(\d+),\s*" + _STRING + r"\)",
                                              _macro_body(source, "MFD_GEN3_TEXT")):
        sets.setdefault((family.lower(), int(size)), set()).update(_plain(text))
    for family, size, text in re.findall(r"X\(([LO]),\s*(\d+),\s*" + _STRING + r"\)",
                                         _macro_body(source, "MFD_GEN3_DYNAMIC")):
        sets.setdefault((family.lower(), int(size)), set()).update(_plain(text))
    for family, size in re.findall(r"X\(([LO]),\s*(\d+)\)", _macro_body(source, "MFD_GEN3_ASCII")):
        sets.setdefault((family.lower(), int(size)), set()).update(ASCII)
    return sets


def name(family: str, size: int) -> str:
    return f"gen3_{family}{size}"


def command(family: str, size: int, symbols: str, converter, compressed=None):
    if compressed is None:
        compressed = (family, size) in COMPRESSED
    return [*converter, "--font", FONT_NAMES[family], "--size", str(size), "--bpp", "4", "--format", "lvgl",
            f"--symbols={symbols}", *([] if compressed else ["--no-compress"]), "--lv-include", "lvgl.h", "-o",
            f"{name(family, size)}.c"]


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--liberation")
    parser.add_argument("--orbitron")
    parser.add_argument("--converter", default="lv_font_conv")
    parser.add_argument("--only", choices=sorted(FONT_NAMES), help="generate one family only (the other font file is then not needed)")
    parser.add_argument("--out", default=str(OUT_DIR))
    parser.add_argument("--list", action="store_true")
    parser.add_argument("--commands", action="store_true")
    args = parser.parse_args(argv)
    sys.stdout.reconfigure(encoding="utf-8")
    sets = parse_header()
    if args.list:
        for family, size in sorted(sets):
            chars = "".join(sorted(sets[(family, size)]))
            print(f"{name(family, size):>11}  {len(chars):>3} glyphs  {chars!r}")
        return 0
    converter = ["node", args.converter] if args.converter.endswith(".js") else [args.converter]
    if args.commands:
        for family, size in sorted(sets):
            print(" ".join(command(family, size, "".join(sorted(sets[(family, size)])), ["lv_font_conv"])))
        return 0
    wanted = {"l": args.liberation, "o": args.orbitron}
    families = [args.only] if args.only else sorted(wanted)
    for family in families:
        if not wanted[family]:
            parser.error(f"--{'liberation' if family == 'l' else 'orbitron'} is required to generate")
    with tempfile.TemporaryDirectory() as work:
        for family in families:
            shutil.copyfile(wanted[family], os.path.join(work, FONT_NAMES[family]))
        for family, size in sorted(sets):
            if family not in families:
                continue
            symbols = "".join(sorted(sets[(family, size)]))
            subprocess.run(command(family, size, symbols, converter), cwd=work, check=True)
            out = f"{name(family, size)}.c"
            shutil.copyfile(os.path.join(work, out), os.path.join(args.out, out))
            print(f"{out}  {len(symbols)} glyphs")
    return 0


if __name__ == "__main__":
    sys.exit(main())
