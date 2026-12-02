#!/usr/bin/env python3
"""Regenerate the gen2 face fonts (firmware/waveshare/main/gen2_<size>.c).

One font per pixel size, Liberation Sans Bold, 4 bits per pixel, LVGL format, uncompressed, with the smallest
glyph set that covers everything the face can draw at that size. The glyph sets come from
firmware/include/mfd/gen2_text.hpp (the single place that holds every label and the characters of formatted
values), so changing a label there and rerunning this script keeps the fonts in step.

Letter spacing is applied by LVGL style letter-space in the face, never baked into a font.

Inputs (neither is in the repository; both were downloaded into directories outside it, see
firmware/waveshare/main/font-notices.txt for the exact source, version and SHA-256):
  --font       LiberationSans-Bold.ttf from liberation-fonts-ttf-2.1.5.tar.gz (SIL OFL 1.1)
  --converter  lv_font_conv 1.5.3, as the path of its lv_font_conv.js (run with node), or a command on PATH

Usage:
  python tools/fonts/gen2_fonts.py --list
      print every size, its glyph count and its symbols (nothing is run)
  python tools/fonts/gen2_fonts.py --commands
      print the exact lv_font_conv command for every size
  python tools/fonts/gen2_fonts.py --font PATH/LiberationSans-Bold.ttf --converter PATH/lv_font_conv.js
      generate every gen2_<size>.c into firmware/waveshare/main

The converter runs in a scratch directory with the font copied to a fixed name, so the "Opts:" comment at the top of
each generated file records the same command whatever the paths on the machine.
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
HEADER = ROOT / "firmware" / "include" / "mfd" / "gen2_text.hpp"
OUT_DIR = ROOT / "firmware" / "waveshare" / "main"
FONT_NAME = "LiberationSans-Bold.ttf"
CONVERTER_VERSION = "1.5.3"

# Sizes the exception slot and the lower-pair notes share with the status words, and so on. These mirror the
# comments in gen2_text.hpp.
STATUS_SIZES = (23, 17)
CAPTION_SIZES = (24, 21)
HEADLINE_SIZES = (42, 38)
REASON_SIZES = (23, 21)


def _macro_body(source: str, name: str) -> str:
    """The text of `#define NAME(X) ...` including backslash-continued lines."""
    match = re.search(r"#define\s+" + name + r"\(X\)((?:[^\n]*\\\n)*[^\n]*)", source)
    if not match:
        raise SystemExit(f"{HEADER}: macro {name} not found")
    return match.group(1).replace("\\\n", "\n")


_STRING = r'"((?:[^"\\]|\\.)*)"'


def _unescape(text: str) -> str:
    if "\\" in text:
        raise SystemExit(f"{HEADER}: escape sequences are not supported in glyph tables: {text!r}")
    return text


def parse_header(path: Path = HEADER):
    """Return {size: set of characters} from the five tables of gen2_text.hpp."""
    source = path.read_text(encoding="utf-8")
    sizes = {}

    def add(size, text):
        sizes.setdefault(size, set()).update(_unescape(text))

    for _id, size, text in re.findall(r"X\((\w+),\s*(\d+),\s*" + _STRING + r"\)", _macro_body(source, "MFD_GEN2_TEXT")):
        add(int(size), text)
    for _id, text in re.findall(r"X\((\w+),\s*" + _STRING + r"\)", _macro_body(source, "MFD_GEN2_STATUS")):
        for size in STATUS_SIZES:
            add(size, text)
    for _id, text in re.findall(r"X\((\w+),\s*" + _STRING + r"\)", _macro_body(source, "MFD_GEN2_CAPTIONS")):
        for size in CAPTION_SIZES:
            add(size, text)
    exit_word = re.search(r'#define\s+MFD_GEN2_EXIT_WORD\s+' + _STRING, source)
    if not exit_word:
        raise SystemExit("MFD_GEN2_EXIT_WORD not found")
    for size in CAPTION_SIZES:
        add(size, exit_word.group(1) + ", ")
    for _id, headline, reason in re.findall(r"X\((\w+),\s*" + _STRING + r",\s*" + _STRING + r"\)",
                                            _macro_body(source, "MFD_GEN2_NAV_STATES")):
        for size in HEADLINE_SIZES:
            add(size, headline)
        for size in REASON_SIZES:
            add(size, reason)
    for size, text in re.findall(r"X\((\d+),\s*" + _STRING + r"\)", _macro_body(source, "MFD_GEN2_DYNAMIC")):
        add(int(size), text)
    return sizes


def symbols_for(chars) -> str:
    """The --symbols argument: the characters in code point order, each once."""
    return "".join(sorted(chars))


def command(size: int, symbols: str, converter):
    """The exact lv_font_conv argument list for one size (run with the font in the working directory)."""
    return [*converter, "--font", FONT_NAME, "--size", str(size), "--bpp", "4", "--format", "lvgl",
            f"--symbols={symbols}", "--no-compress", "--lv-include", "lvgl.h", "-o", f"gen2_{size}.c"]


def converter_args(value: str):
    return ["node", value] if value.endswith(".js") else [value]


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--font")
    parser.add_argument("--converter", default="lv_font_conv")
    parser.add_argument("--out", default=str(OUT_DIR))
    parser.add_argument("--list", action="store_true")
    parser.add_argument("--commands", action="store_true")
    args = parser.parse_args(argv)
    sys.stdout.reconfigure(encoding="utf-8")

    sizes = parse_header()
    if args.list:
        for size in sorted(sizes):
            print(f"{size:>4} px  {len(sizes[size]):>3} glyphs  {symbols_for(sizes[size])!r}")
        return 0
    converter = converter_args(args.converter)
    if args.commands:
        for size in sorted(sizes):
            print(" ".join(f'"{a}"' if " " in a or a.startswith("--symbols") else a
                           for a in command(size, symbols_for(sizes[size]), ["lv_font_conv"])))
        return 0
    if not args.font:
        parser.error("--font is required to generate")
    with tempfile.TemporaryDirectory() as work:
        shutil.copyfile(args.font, os.path.join(work, FONT_NAME))
        for size in sorted(sizes):
            subprocess.run(command(size, symbols_for(sizes[size]), converter), cwd=work, check=True)
            shutil.copyfile(os.path.join(work, f"gen2_{size}.c"), os.path.join(args.out, f"gen2_{size}.c"))
            print(f"gen2_{size}.c  {len(sizes[size])} glyphs")
    return 0


if __name__ == "__main__":
    sys.exit(main())
