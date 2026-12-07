"""Decode the raw IMU record the board writes next to a ride log (#150): LOGnnnnn.IMU.

    python3 tools/imu/decode_imu_log.py ~/mfd-private/card/LOG00012.IMU              # summary
    python3 tools/imu/decode_imu_log.py LOG00012.IMU --csv LOG00012-imu.csv          # one row per sample

Fetch the file with tools/bike/fetch.py (it lists every file in /LOGS). The format is defined in
firmware/include/mfd/imu_log.hpp: a text header of key=value lines ending with "data=blocks", then binary blocks
(sync 0xA5, count, sequence, host milliseconds, first and last sensor timestamp, temperature, samples lost before the
block, n x 12 bytes of raw i16 counts, CRC-16/CCITT-FALSE). The raw counts are the data; this tool converts them with
the scale in the file's own header and reports damage (CRC failures, skipped blocks, samples the board dropped).

The axes are the sensor's, not the motorcycle's: the mounting orientation has not been calibrated, and nothing here is
lean, acceleration or vibration. Logs hold routes and device data: keep them out of the repository.
"""
import argparse
import csv
import math
import struct
import sys
from dataclasses import dataclass, field

SYNC = 0xA5
BLOCK_HEADER = 17
SAMPLE_BYTES = 12
CRC_BYTES = 2
TERMINATOR = b"data=blocks\n"
SUPPORTED_FORMAT = "1"


def crc16(data, crc=0xFFFF):
    """CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF, no reflection, no final xor). check("123456789") == 0x29B1."""
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


class FormatError(Exception):
    pass


@dataclass
class Block:
    offset: int
    seq: int
    count: int
    host_ms: int
    ts_first: int
    ts_last: int
    temperature: int
    lost: int
    samples: list  # (ax, ay, az, gx, gy, gz) raw counts


@dataclass
class Log:
    header: dict
    blocks: list = field(default_factory=list)
    bad_bytes: int = 0       # bytes that were not part of any valid block
    bad_regions: int = 0     # separate stretches of such bytes (each one is at least one damaged block)
    seq_gaps: int = 0        # places where the block number did not advance by one
    missing_blocks: int = 0  # blocks skipped at those places (modulo 65536)

    @property
    def acc_lsb_per_g(self):
        return int(self.header["acc_lsb_per_g"])

    @property
    def gyr_lsb_per_dps(self):
        return int(self.header["gyr_lsb_per_dps"])

    @property
    def temperature_lsb_per_c(self):
        return int(self.header["temperature_lsb_per_c"])

    @property
    def lost_samples(self):
        return sum(b.lost for b in self.blocks)


def parse_header(data):
    end = data.find(TERMINATOR)
    if end < 0:
        raise FormatError("no 'data=blocks' line: not an IMU record, or the header is damaged")
    text = data[: end + len(TERMINATOR)].decode("ascii")
    header = {}
    for line in text.splitlines():
        if "=" in line:
            key, value = line.split("=", 1)
            header[key] = value
    if header.get("mfd_imu_log") != SUPPORTED_FORMAT:
        raise FormatError(f"unsupported format version {header.get('mfd_imu_log')!r}")
    for key in ("acc_lsb_per_g", "gyr_lsb_per_dps", "temperature_lsb_per_c", "odr_hz", "block_samples", "sample_bytes"):
        if key not in header:
            raise FormatError(f"header lacks {key}")
    if int(header["sample_bytes"]) != SAMPLE_BYTES:
        raise FormatError("unexpected sample size")
    return header, end + len(TERMINATOR)


def block_at(data, offset):
    """The valid block starting at offset, or None."""
    if offset + BLOCK_HEADER + CRC_BYTES > len(data) or data[offset] != SYNC or data[offset + 1] == 0:
        return None
    count = data[offset + 1]
    body = BLOCK_HEADER + count * SAMPLE_BYTES
    if offset + body + CRC_BYTES > len(data):
        return None
    if struct.unpack_from("<H", data, offset + body)[0] != crc16(data[offset : offset + body]):
        return None
    seq, host_ms = struct.unpack_from("<HI", data, offset + 2)
    ts_first = int.from_bytes(data[offset + 8 : offset + 11], "little")
    ts_last = int.from_bytes(data[offset + 11 : offset + 14], "little")
    temperature = struct.unpack_from("<h", data, offset + 14)[0]
    lost = data[offset + 16]
    samples = [struct.unpack_from("<6h", data, offset + BLOCK_HEADER + i * SAMPLE_BYTES) for i in range(count)]
    return Block(offset, seq, count, host_ms, ts_first, ts_last, temperature, lost, samples), body + CRC_BYTES


def parse(data):
    header, offset = parse_header(data)
    log = Log(header)
    in_bad = False
    while offset < len(data):
        found = block_at(data, offset)
        if found:
            block, length = found
            if log.blocks:
                step = (block.seq - log.blocks[-1].seq) & 0xFFFF
                if step != 1:
                    log.seq_gaps += 1
                    log.missing_blocks += (step - 1) & 0xFFFF
            log.blocks.append(block)
            offset += length
            in_bad = False
        else:
            # Resynchronise: skip a byte at a time to the next valid block.
            log.bad_bytes += 1
            if not in_bad:
                log.bad_regions += 1
                in_bad = True
            offset += 1
    return log


def rows(log):
    """Yield one dict per sample: block and sample index, host time of the block, the raw counts and the converted
    values. The timestamp is the sensor's own 24-bit counter, unwrapped across the file; its unit is not stated."""
    acc, gyr, temp_lsb = log.acc_lsb_per_g, log.gyr_lsb_per_dps, log.temperature_lsb_per_c
    n = 0
    for block in log.blocks:
        for i, s in enumerate(block.samples):
            yield {
                "n": n,
                "block": block.seq,
                "in_block": i,
                "block_host_ms": block.host_ms,
                "ax": s[0], "ay": s[1], "az": s[2], "gx": s[3], "gy": s[4], "gz": s[5],
                "ax_g": s[0] / acc, "ay_g": s[1] / acc, "az_g": s[2] / acc,
                "gx_dps": s[3] / gyr, "gy_dps": s[4] / gyr, "gz_dps": s[5] / gyr,
                "block_temp_c": block.temperature / temp_lsb,
            }
            n += 1


def unwrap_ts(values):
    out, base, last = [], 0, None
    for v in values:
        if last is not None and v < last and last - v > 0x800000:
            base += 1 << 24
        out.append(base + v)
        last = v
    return out


def repeated_samples(log):
    count, previous = 0, None
    for block in log.blocks:
        for s in block.samples:
            if s == previous:
                count += 1
            previous = s
    return count


def stats(values):
    n = len(values)
    mean = sum(values) / n
    var = sum((v - mean) ** 2 for v in values) / n
    return mean, math.sqrt(var), min(values), max(values)


def summary(log):
    lines = []
    h = log.header
    lines.append(f"format {h['mfd_imu_log']}  sensor {h.get('sensor')}  address {h.get('address')}  "
                 f"who_am_i {h.get('who_am_i')}  revision {h.get('revision')}  app {h.get('app')}")
    lines.append(f"range +-{h.get('acc_range_g')} g ({log.acc_lsb_per_g} counts/g), +-{h.get('gyr_range_dps')} dps "
                 f"({log.gyr_lsb_per_dps} counts/dps), output rate {h['odr_hz']} Hz, config_verified={h.get('config_verified')}")
    samples = sum(b.count for b in log.blocks)
    lines.append(f"blocks {len(log.blocks)}  samples {samples}  damaged regions {log.bad_regions} "
                 f"({log.bad_bytes} bytes)  block-number gaps {log.seq_gaps} ({log.missing_blocks} blocks missing)  "
                 f"samples dropped by the board {log.lost_samples}")
    if not log.blocks:
        return "\n".join(lines)
    first, last = log.blocks[0], log.blocks[-1]
    span_ms = (last.host_ms - first.host_ms) & 0xFFFFFFFF
    lines.append(f"host time span {span_ms / 1000:.1f} s between the first and last block")
    if len(log.blocks) > 1 and span_ms > 0:
        before_last = samples - last.count
        lines.append(f"mean rate from host time {1000.0 * before_last / span_ms:.2f} Hz "
                     f"(declared {float(h['odr_hz']):g} Hz)")
    ts = unwrap_ts([v for b in log.blocks for v in (b.ts_first, b.ts_last)])
    if samples > 1 and not log.seq_gaps and not log.bad_bytes:
        ticks = (ts[-1] - ts[0]) / (samples - 1)  # first sample to last sample
        lines.append(f"sensor timestamp advances {ticks:.2f} counts per sample (unit not stated by the vendor files)")
    data = list(rows(log))
    # A sample whose six counts equal the one before it is either a re-read of one sensor sample (the board polls
    # twice per output period) or two equal readings. Many of them, together with a host rate above the declared one,
    # means the data-ready flag does not clear on read.
    repeats = repeated_samples(log)
    lines.append(f"identical consecutive samples {repeats} of {max(0, samples - 1)}")
    names = [("ax_g", "g"), ("ay_g", "g"), ("az_g", "g"), ("gx_dps", "dps"), ("gy_dps", "dps"), ("gz_dps", "dps")]
    lines.append("axis      mean        std        min        max   (raw counts converted with the header's scale)")
    for name, unit in names:
        m, sd, lo, hi = stats([r[name] for r in data])
        lines.append(f"{name:<8} {m:9.4f} {sd:10.4f} {lo:10.4f} {hi:10.4f} {unit}")
    t = [b.temperature / log.temperature_lsb_per_c for b in log.blocks]
    lines.append(f"sensor temperature {min(t):.1f} to {max(t):.1f} degC (per block)")
    return "\n".join(lines)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("file")
    ap.add_argument("--csv", help="write one row per sample to this file")
    args = ap.parse_args(argv)
    with open(args.file, "rb") as f:
        data = f.read()
    try:
        log = parse(data)
    except FormatError as e:
        print(f"{args.file}: {e}", file=sys.stderr)
        return 2
    if args.csv:
        table = list(rows(log))
        with open(args.csv, "w", newline="") as f:
            if table:
                w = csv.DictWriter(f, fieldnames=list(table[0]))
                w.writeheader()
                w.writerows(table)
    print(summary(log))
    return 1 if (log.bad_bytes or log.seq_gaps) else 0


if __name__ == "__main__":
    sys.exit(main())
