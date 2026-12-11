#!/usr/bin/env python3
"""Decode an ESP32-S3 core dump of the Interceptor 650 MFD against the ELF of the build that crashed.

    python tools/coredump/decode.py DUMP (--elf ELF | --archive DIR) [--out DIR] [--local]

DUMP is a raw read of the whole coredump partition (0x620000, 0x40000 B, trailing 0xFF) or an exact-size
CDnnnnn.BIN copy. The first four bytes of either are the little-endian total length of the dump.

The dump is an ELF core file. Its ESP_CORE_DUMP_INFO note holds the first 9 hex characters of the SHA-256
of the application ELF (CONFIG_APP_RETRIEVE_LEN_ELF_SHA); the tool refuses an ELF whose SHA-256 does not
start with them, because a wrong ELF decodes to wrong frames without any error.

By default the decode runs in the pinned build container (docker); --local uses an installed esp-coredump.
Read-only: nothing is written to the board or the dump. See docs/coredump-tools.md.
"""
import argparse
import hashlib
import re
import struct
import subprocess
import sys
import zlib
from pathlib import Path

PARTITION_SIZE = 0x40000
IMAGE = "espressif/idf:v5.5.6"
ELF_NAME = "interceptor650_mfd.elf"
NOTE_NAME = b"ESP_CORE_DUMP_INFO\x00"
MIN_SHA_CHARS = 8


class DumpError(Exception):
    """A problem with the input, reported as one line without a traceback."""


def is_blank(data: bytes) -> bool:
    """True for an erased partition (or an empty file): every byte 0xFF."""
    return len(data) == 0 or data.count(0xFF) == len(data)


def trim_dump(data: bytes) -> bytes:
    """Return the first header-length bytes, after checking the length against the file and the partition."""
    if len(data) < 4:
        raise DumpError(f"file is {len(data)} bytes; a dump starts with a 4-byte length")
    total = struct.unpack_from("<I", data)[0]
    if total == 0:
        raise DumpError("header length is 0; this is not a dump")
    if total > PARTITION_SIZE:
        raise DumpError(f"header length {total} is larger than the 256 KiB partition ({PARTITION_SIZE}); "
                        "not a core dump, or the file is damaged")
    if total > len(data):
        raise DumpError(f"header length {total} is larger than the file ({len(data)} bytes); the copy is truncated")
    return data[:total]


def crc_ok(dump: bytes):
    """True/False for the trailing CRC32 (ELF data format, CRC32 over everything before it); None if unusable."""
    if len(dump) < 8:
        return None
    return zlib.crc32(dump[:-4]) == struct.unpack_from("<I", dump, len(dump) - 4)[0]


def extract_app_sha(dump: bytes):
    """Hex prefix of the application ELF SHA-256 recorded in the ESP_CORE_DUMP_INFO note, or None.

    Note layout (ELF note): namesz, descsz, type (u32 each), name padded to 4, then desc = u32 version and a
    NUL-terminated hex string of the ELF SHA-256 (the first 9 characters on this firmware)."""
    pos = dump.find(NOTE_NAME)
    if pos < 12:
        return None
    namesz, descsz, _ = struct.unpack_from("<III", dump, pos - 12)
    if namesz != len(NOTE_NAME):
        return None
    desc = pos + ((namesz + 3) & ~3)
    if desc + 4 > len(dump):
        return None
    raw = dump[desc + 4:desc + descsz]
    text = raw.split(b"\x00", 1)[0].decode("ascii", "replace").lower()
    if len(text) < MIN_SHA_CHARS or not re.fullmatch(r"[0-9a-f]+", text):
        return None
    return text


def file_sha256(path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def sha_matches(elf_sha: str, recorded: str) -> bool:
    return len(recorded) >= MIN_SHA_CHARS and elf_sha.lower().startswith(recorded.lower())


def find_elf(archive, recorded: str):
    """Search archive/<folder>/interceptor650_mfd.elf for the ELF whose SHA-256 matches. Returns a Path or None."""
    root = Path(archive)
    if not root.is_dir():
        raise DumpError(f"archive folder {root} does not exist")
    # Cheap pre-filter on the folder name (<variant>-<version>-<8 hex>); the hash decides.
    for elf in sorted(root.glob(f"*/{ELF_NAME}")):
        if sha_matches(file_sha256(elf), recorded):
            return elf
    return None


def parse_summary(text: str) -> dict:
    """Pull the headline facts out of esp-coredump's info_corefile text."""
    out = {"cause": None, "task": None, "pc": None, "pc_symbol": None, "location": None, "registers": {}}
    m = re.search(r"Crashed task handle: \S+ name: '([^']*)'", text) or re.search(r"name: '([^']*)'", text)
    if m:
        out["task"] = m.group(1)
    m = re.search(r"^exccause\s+(0x[0-9a-f]+)\s*(?:\(([^)]*)\))?", text, re.M)
    if m:
        out["cause"] = f"{m.group(2) or 'unknown'} ({m.group(1)})"
    m = re.search(r"^pc\s+(0x[0-9a-f]+)\s+0x[0-9a-f]+\s*(?:<([^>]*)>)?", text, re.M)
    if m:
        out["pc"], out["pc_symbol"] = m.group(1), m.group(2)
    m = re.search(r"^#0\s+.*? at (\S+?:\d+)\s*$", text, re.M)
    if m:
        out["location"] = m.group(1)
    section = re.search(r"CURRENT THREAD REGISTERS =+\n(.*?)\n=+ ", text, re.S)
    if section:
        for r in re.finditer(r"^(\w+)\s+(0x[0-9a-f]+)\b", section.group(1), re.M):
            out["registers"][r.group(1)] = r.group(2)
    return out


def format_summary(s: dict) -> str:
    pc = s["pc"] or "?"
    if s["pc_symbol"]:
        pc += f" {s['pc_symbol']}"
    if s["location"]:
        pc += f" ({s['location']})"
    lines = [f"exception: {s['cause'] or '?'}", f"crashed task: {s['task'] or '?'}", f"PC: {pc}"]
    if s["registers"]:
        order = ["exccause", "excvaddr", "epc1", "epc2", "epc3", "epc4", "pc", "ps", "sar"] + \
                [f"a{i}" for i in range(16)]
        shown = [f"{k}={s['registers'][k]}" for k in order if k in s["registers"]]
        lines.append("registers: " + " ".join(shown))
    return "\n".join(lines)


def docker_command(dump: Path, elf: Path) -> list:
    return ["docker", "run", "--rm", "-v", f"{dump.parent}:/dump:ro", "-v", f"{elf.parent}:/elf:ro",
            IMAGE, "esp-coredump", "info_corefile", "-t", "raw", "-c", f"/dump/{dump.name}", f"/elf/{elf.name}"]


def local_command(dump: Path, elf: Path) -> list:
    return ["esp-coredump", "--chip", "esp32s3", "info_corefile", "-t", "raw", "-c", str(dump), str(elf)]


def run_decode(cmd: list) -> str:
    """Run the decoder and return stdout. stderr (the container's 'Activating ESP-IDF' banner) is shown only on failure."""
    try:
        done = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                              encoding="utf-8", errors="replace")
    except FileNotFoundError:
        raise DumpError(f"cannot run '{cmd[0]}': not installed or not on PATH")
    if done.returncode != 0:
        raise DumpError(f"decoder failed (exit {done.returncode}):\n{done.stderr.strip()[-2000:]}")
    return done.stdout


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("dump", type=Path, help="raw coredump partition read, or a CDnnnnn.BIN file")
    src = ap.add_mutually_exclusive_group()
    src.add_argument("--elf", type=Path, help="ELF of the build that crashed")
    src.add_argument("--archive", type=Path, help="folder of build archives made by firmware/archive-build.sh")
    ap.add_argument("--out", type=Path, help="folder for <dump name>.decode.txt (default: next to the dump)")
    ap.add_argument("--local", action="store_true", help="use an installed esp-coredump instead of docker")
    args = ap.parse_args(argv)
    try:
        return run(args)
    except DumpError as e:
        print(f"decode.py: {e}", file=sys.stderr)
        return 1


def run(args) -> int:
    if not args.dump.is_file():
        raise DumpError(f"{args.dump} is not a file")
    data = args.dump.read_bytes()
    if is_blank(data):
        print("no dump: the partition is blank (all 0xFF)")
        return 0
    dump = trim_dump(data)
    print(f"dump: {len(dump)} bytes (file {len(data)} bytes)")
    if crc_ok(dump) is False:
        print("warning: trailing CRC32 does not match; the dump may be damaged", file=sys.stderr)
    recorded = extract_app_sha(dump)
    print(f"app ELF SHA-256 recorded in the dump: {recorded or 'not found'}")

    elf = args.elf
    if elf is None:
        if args.archive is None:
            raise DumpError("give --elf PATH or --archive DIR")
        if recorded is None:
            raise DumpError("the dump records no app SHA-256, so --archive cannot pick an ELF; use --elf")
        elf = find_elf(args.archive, recorded)
        if elf is None:
            raise DumpError(f"no ELF in {args.archive} has a SHA-256 starting with {recorded}; "
                            "the build that crashed was not archived (firmware/archive-build.sh)")
    elif not elf.is_file():
        raise DumpError(f"{elf} is not a file")
    elf_sha = file_sha256(elf)
    if recorded is not None and not sha_matches(elf_sha, recorded):
        raise DumpError(f"ELF MISMATCH: the dump was written by an ELF with SHA-256 starting {recorded}, "
                        f"but {elf} has SHA-256 {elf_sha}. Refusing to decode: a wrong ELF gives wrong frames. "
                        "Find the ELF of the build that crashed (--archive DIR).")
    if recorded is None:
        print("warning: no app SHA-256 in the dump; the ELF cannot be verified", file=sys.stderr)
    else:
        print(f"ELF: {elf} (SHA-256 {elf_sha[:16]}..., matches)")

    dump_path = args.dump.resolve()
    elf_path = elf.resolve()
    # The tool decodes the trimmed dump, so a partition read and a CDnnnnn.BIN copy take the same path.
    # A trimmed copy is written beside the decode only when the file is larger than the dump.
    out_dir = (args.out or args.dump.parent).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    trimmed = None
    if len(data) != len(dump):
        trimmed = out_dir / (args.dump.name + ".trimmed.tmp")
        trimmed.write_bytes(dump)
        dump_path = trimmed
    try:
        cmd = local_command(dump_path, elf_path) if args.local else docker_command(dump_path, elf_path)
        text = run_decode(cmd)
    finally:
        if trimmed is not None:
            trimmed.unlink(missing_ok=True)
    out_file = out_dir / f"{args.dump.stem}.decode.txt"
    out_file.write_text(text, encoding="utf-8")
    print(f"full decode: {out_file}")
    print(format_summary(parse_summary(text)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
