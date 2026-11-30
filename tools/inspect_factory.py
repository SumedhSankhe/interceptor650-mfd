"""Inspect a local ESP-IDF flash backup at the standard partition table offset."""
import argparse
import hashlib
import struct
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("--table", type=lambda value: int(value, 0), default=0x8000)
    args = parser.parse_args()
    data = args.image.read_bytes()
    print(f"{len(data)} bytes, SHA-256 {hashlib.sha256(data).hexdigest()}")
    for pos in range(args.table, args.table + 0xC00, 32):
        row = data[pos:pos + 32]
        if row.startswith(b"\xeb\xeb"):
            if hashlib.md5(data[args.table:pos]).digest() != row[16:]:
                raise ValueError("Partition table checksum mismatch")
            print("Partition table MD5 verified")
            return
        if row == b"\xff" * 32 and pos > args.table:
            print("End of table without MD5")
            return
        magic, kind, subtype, offset, size, label, flags = struct.unpack("<HBBII16sI", row)
        if magic != 0x50AA or offset + size > len(data):
            raise ValueError(f"Invalid partition at {pos:#x}")
        print(label.rstrip(b"\0").decode(), hex(kind), hex(subtype), hex(offset), hex(size))
        desc = offset + 32
        if kind == 0 and data[desc:desc + 4] == bytes.fromhex("3254cdab"):
            for name, start, length in (("version", 16, 32), ("project", 48, 32),
                                        ("time", 80, 16), ("date", 96, 16), ("idf", 112, 32)):
                field = data[desc + start:desc + start + length].split(b"\0")[0]
                print(f"  {name}: {field.decode(errors='replace')}")
    raise ValueError("Unterminated partition table")


if __name__ == "__main__":
    main()
