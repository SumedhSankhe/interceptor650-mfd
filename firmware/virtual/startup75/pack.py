"""Build lossless frame-independent streams and audit the frozen frame payloads."""
import argparse
import hashlib
from pathlib import Path
import struct
import zlib

HEADER = struct.Struct("<4I")

def repack(source, level, xor=False):
    canvas = bytearray(466 * 466 * 2)
    at = 0
    out = bytearray()
    sizes = []
    while at < len(source):
        compressed, raw, areas, crc = HEADER.unpack_from(source, at)
        at += HEADER.size
        bounds = source[at:at+areas*8]
        at += len(bounds)
        data = zlib.decompress(source[at:at+compressed])
        at += compressed
        assert len(data) == raw
        encoded = bytearray(data)
        off = 0
        while off < len(data):
            token, = struct.unpack_from("<I", data, off)
            begin, count = (token >> 9)*2, (token & 511)*2
            off += 4
            replacement = data[off:off+count]
            assert len(replacement) == count and begin+count <= len(canvas)
            if xor:
                old = canvas[begin:begin+count]
                encoded[off:off+count] = bytes(a ^ b for a, b in zip(old, replacement))
            canvas[begin:begin+count] = replacement
            off += count
        assert zlib.crc32(canvas) == crc
        data = bytes(encoded)
        block = zlib.compress(data, level)
        assert zlib.decompress(block) == data
        out.extend(HEADER.pack(len(block), raw, areas, crc) + bounds + block)
        sizes.append(raw)
    assert at == len(source) and len(sizes) == 150
    return out, sizes

if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("source", type=Path)
    parser.add_argument("--level", type=int, default=9)
    parser.add_argument("--output", type=Path)
    parser.add_argument('--xor', action='store_true')
    args = parser.parse_args()
    data, sizes = repack(args.source.read_bytes(), args.level, args.xor)
    if args.output:
        args.output.write_bytes(data)
    print(len(data), hashlib.sha256(data).hexdigest(), sum(sizes), max(sizes))
