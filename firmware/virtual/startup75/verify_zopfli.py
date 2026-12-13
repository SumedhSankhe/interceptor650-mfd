"""Check that the committed Zopfli startup asset (startup_animation.zopfli.bin) decodes to exactly what the build's own
zlib asset (pack.py approved.bin --level 9 --xor) decodes to, frame by frame: the same 16-byte header fields except the
compressed length, the same dirty-rectangle bounds, and inflated payloads that are byte-identical. Needs only the
Python standard library. Usage: python firmware/virtual/startup75/verify_zopfli.py"""
import sys
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import pack  # noqa: E402


def frames(blob):
    at = 0
    while at < len(blob):
        compressed, raw, areas, crc = pack.HEADER.unpack_from(blob, at)
        at += pack.HEADER.size
        bounds = blob[at:at + areas * 8]
        at += len(bounds)
        stream = blob[at:at + compressed]
        at += compressed
        yield (raw, areas, crc), bounds, stream
    assert at == len(blob), "trailing bytes"


def main():
    reference, _ = pack.repack((HERE / "approved.bin").read_bytes(), 9, True)
    committed = (HERE / "startup_animation.zopfli.bin").read_bytes()
    count = 0
    for (head_a, bounds_a, stream_a), (head_b, bounds_b, stream_b) in zip(frames(reference), frames(committed)):
        assert head_a == head_b, f"frame {count}: header {head_a} != {head_b}"
        assert bounds_a == bounds_b, f"frame {count}: bounds differ"
        data_b = zlib.decompressobj().decompress(stream_b)
        assert zlib.decompress(stream_a) == data_b, f"frame {count}: payload differs"
        assert zlib.crc32(zlib.decompress(stream_a)) == zlib.crc32(data_b)
        count += 1
    assert count == 150 == sum(1 for _ in frames(committed)), "frame count"
    print(f"{count} frames byte-identical after inflate; zlib-9 asset {len(reference)} B, Zopfli asset {len(committed)} B "
          f"({len(reference) - len(committed)} B smaller)")


if __name__ == "__main__":
    main()
