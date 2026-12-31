"""Prepare pictures for the Pictures screen and send them to the board's SD card over USB (firmware built with MFD_PICTURES).

    python tools/pictures/pictures.py convert PHOTO [PHOTO ...] --out DIR [--crop X,Y,SIZE]
    python tools/pictures/pictures.py send COM3 DIR/PIC01.565 [...]
    python tools/pictures/pictures.py list COM3
    python tools/pictures/pictures.py delete COM3 PIC01.565

convert crops each photo to a square (centred unless --crop is given, which takes one photo), scales it to the 466 px round
panel and writes PIC01.565, PIC02.565, ...: 466 x 466 RGB565 pixels, high byte first, no header.
Pictures are personal: DIR must be outside a git working tree, and the script refuses one inside it.
Needs Pillow (convert) and pyserial (the rest). The port is opened without resetting the board.
"""
import argparse
import re
import sys
import time
import zlib
from pathlib import Path

PANEL = 466
BYTES = PANEL * PANEL * 2
PIECE = 240  # as piece_bytes in firmware/waveshare/main/pictures.cpp
NAME = re.compile(r"[A-Z0-9]{1,8}\.565")


def rgb565(rgb: bytes) -> bytes:
    out = bytearray(len(rgb) // 3 * 2)
    for i in range(len(rgb) // 3):
        r, g, b = rgb[3 * i:3 * i + 3]
        value = (r >> 3) << 11 | (g >> 2) << 5 | b >> 3
        out[2 * i], out[2 * i + 1] = value >> 8, value & 255
    return bytes(out)


def convert(photos, out: Path, crop) -> None:
    from PIL import Image, ImageOps

    out = out.resolve()
    if any((folder / ".git").exists() for folder in (out, *out.parents)):
        raise SystemExit(f"{out} is inside a git working tree; choose a folder outside it")
    if crop and len(photos) != 1:
        raise SystemExit("--crop takes one photo")
    out.mkdir(parents=True, exist_ok=True)
    for number, photo in enumerate(photos, 1):
        image = ImageOps.exif_transpose(Image.open(photo)).convert("RGB")
        size = crop[2] if crop else min(image.size)
        x, y = crop[:2] if crop else ((image.width - size) // 2, (image.height - size) // 2)
        image = image.crop((x, y, x + size, y + size)).resize((PANEL, PANEL), Image.LANCZOS)
        target = out / (photo.stem.upper() + ".565" if NAME.fullmatch(photo.stem.upper() + ".565") else f"PIC{number:02d}.565")
        target.write_bytes(rgb565(image.tobytes()))
        print(target)


def connect(port: str):
    import serial

    link = serial.Serial()
    link.port, link.baudrate, link.timeout = port, 115200, 0.2
    link.dtr = link.rts = False
    link.open()
    return link


def wait_for(link, pattern: str, seconds: float):
    end = time.monotonic() + seconds
    line = b""
    while time.monotonic() < end:
        line += link.readline()
        if not line.endswith(b"\n"):
            continue
        text, line = line.decode("ascii", "replace").strip(), b""
        found = re.search(pattern, text)
        if found:
            return found
        if text.startswith("PIC") and ("error" in text or "usage" in text or "result=" in text):
            raise SystemExit(text)
    raise SystemExit(f"no answer matching {pattern!r} from the board")


def send(link, path: Path) -> None:
    data = path.read_bytes()
    if len(data) != BYTES or not NAME.fullmatch(path.name):
        raise SystemExit(f"{path.name}: needs {BYTES} bytes and a name of up to 8 of A-Z 0-9 with .565")
    start = time.monotonic()
    link.write(f"\npic put {path.name} {zlib.crc32(data):08x}\n".encode())
    wait_for(link, r"PICP ready", 10)
    for number, at in enumerate(range(0, BYTES, PIECE), 1):
        link.write(data[at:at + PIECE])
        wait_for(link, rf"PICP {number}$", 10)
    print(wait_for(link, r"PIC put name=\S+ result=ok", 20).group(0), f"{time.monotonic() - start:.1f} s")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    c = commands.add_parser("convert")
    c.add_argument("photos", nargs="+", type=Path)
    c.add_argument("--out", required=True, type=Path)
    c.add_argument("--crop", type=lambda text: tuple(int(v) for v in text.split(",")))
    for name in ("send", "list", "delete"):
        c = commands.add_parser(name)
        c.add_argument("port")
        if name != "list":
            c.add_argument("files", nargs="+")
    a = parser.parse_args()
    if a.command == "convert":
        return convert(a.photos, a.out, a.crop)
    with connect(a.port) as link:
        if a.command == "send":
            for name in a.files:
                send(link, Path(name))
        elif a.command == "delete":
            for name in a.files:
                link.write(f"\npic del {name}\n".encode())
                print(wait_for(link, r"PIC del .*", 10).group(0))
        else:
            link.write(b"\npic ls\n")
            while True:
                line = wait_for(link, r"PIC (file|ls end) .*", 10)
                print(line.group(0))
                if line.group(1) == "ls end":
                    break


if __name__ == "__main__":
    sys.exit(main())
