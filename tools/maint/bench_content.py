"""The test files the maintenance image writes with `mkbench` (MFD_MAINT_BENCH, firmware/waveshare/main/maint_server.c),
regenerated on the PC so a download can be checked against something that did not travel over Wi-Fi.

Content is a xorshift32 stream seeded by the file number, four bytes per step, little-endian."""
import hashlib

M32 = 0xFFFFFFFF


def state(seed: int) -> int:
    return (seed * 0x9E3779B1 + 1) & M32


def next_state(x: int) -> int:
    x ^= (x << 13) & M32
    x ^= x >> 17
    x ^= (x << 5) & M32
    return x & M32


def content(seed: int, size: int) -> bytes:
    out = bytearray()
    x = state(seed)
    while len(out) < size:
        x = next_state(x)
        out += x.to_bytes(4, "little")
    return bytes(out[:size])


def sha256(seed: int, size: int) -> str:
    return hashlib.sha256(content(seed, size)).hexdigest()


def set_size(k: int) -> int:
    """Size of LOG(90000+k).TXT, k = 1..329: a heavy-tailed spread of about 85 MB in all."""
    x = next_state(state(1000 + k))
    u = x >> 16
    u2 = u * u
    q = (u2 * u2) >> 32
    return 4096 + ((q * 1270000) >> 32)


def set_files():
    """(name, seed, size) of the 329 files `mkbench set` writes."""
    return [(f"LOG{90000 + k:05d}.TXT", k, set_size(k)) for k in range(1, 330)]
