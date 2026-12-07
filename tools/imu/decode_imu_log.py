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
class Jump:
    """One place where the sensor timestamp did not advance by one step per sample set."""
    where: str         # "in-block" or "between-blocks"
    seq: int           # block number (for between-blocks: the block after the jump)
    host_ms: int       # host time of that block's first sample
    missing: int = 0   # sets the sensor produced that are not in the file (never read)
    repeated: int = 0  # sets that appear more than once (read twice)


@dataclass
class Jumps:
    """Sensor-timestamp analysis. The timestamp is assumed to advance by `step` counts per sample set, where step is the
    median over blocks; the analysis is switched off (`step` is None, `reason` says why) when no whole step can be found,
    so a different sensor mode produces no invented numbers."""
    step: int = None
    reason: str = ""
    events: list = field(default_factory=list)
    backwards: int = 0       # timestamp went back by more than half the counter range (restart?): not counted as missing

    def total(self, where, what):
        return sum(getattr(e, what) for e in self.events if e.where == where)


@dataclass
class Log:
    header: dict
    blocks: list = field(default_factory=list)
    bad_bytes: int = 0       # bytes that were not part of any valid block
    bad_regions: int = 0     # separate stretches of such bytes (each one is at least one damaged block)
    seq_gaps: int = 0        # places where the block number did not advance by one
    missing_blocks: int = 0  # blocks skipped at those places (modulo 65536)
    jumps: "Jumps" = None    # sensor-timestamp jumps, set by parse() (see find_jumps)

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

    @property
    def boot_id(self):
        """The boot id of the header (ADR-019), or None for a file written before it existed."""
        return self.header.get("boot_id")

    @property
    def text_log(self):
        """The name of the boot's text log from the header (ADR-019), or None."""
        return self.header.get("text_log")

    @property
    def samples(self):
        return sum(b.count for b in self.blocks)

    @property
    def host_span_ms(self):
        """Board time between the first sample of the first block and the first sample of the last block (32-bit
        milliseconds, wrap handled), or 0 for fewer than two blocks."""
        return (self.blocks[-1].host_ms - self.blocks[0].host_ms) & 0xFFFFFFFF if len(self.blocks) > 1 else 0

    @property
    def measured_rate(self):
        """Sample sets per second of board time, from the samples before the last block and the host span; None if there
        are fewer than two blocks. This is the rate of what the sensor delivered, with outages included."""
        span = self.host_span_ms
        if len(self.blocks) < 2 or span <= 0:
            return None
        return 1000.0 * (self.samples - self.blocks[-1].count) / span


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


def ts_delta(a, b):
    """Counter steps from a to b on the 24-bit sensor counter, or None if b is behind a by more than half the range."""
    delta = (b - a) & 0xFFFFFF
    return None if delta >= 0x800000 else delta


def find_jumps(log):
    """Sensor-timestamp jumps inside blocks and between consecutive blocks. The board's own `lost` field and the block
    numbers only show what the writer dropped; a stretch the sensor produced but nothing read (the 0.99 s outage of the
    2026-12-07 soak) shows only here. For a block of n samples the counter should cover (n-1) steps from first to last
    sample: more is missing sets, fewer is a set read twice. Between two blocks with consecutive numbers the counter
    should advance by one step. Damaged or skipped blocks are not analysed across (they are reported as damage)."""
    jumps = Jumps()
    spans = sorted(d / (b.count - 1) for b in log.blocks if b.count > 1 and (d := ts_delta(b.ts_first, b.ts_last)) is not None)
    if not spans:
        jumps.reason = "no block with two or more samples"
        return jumps
    median = spans[len(spans) // 2]
    if round(median) < 1 or abs(median - round(median)) > 0.05:
        jumps.reason = f"the sensor timestamp advances {median:.2f} counts per sample, not a whole number: jumps not computed"
        return jumps
    jumps.step = step = round(median)
    previous = None
    for b in log.blocks:
        if b.count > 1:
            delta = ts_delta(b.ts_first, b.ts_last)
            if delta is None:
                jumps.backwards += 1
            else:
                covered = round(delta / step) + 1  # sets the counter spans, first and last sample included
                if covered > b.count:
                    jumps.events.append(Jump("in-block", b.seq, b.host_ms, missing=covered - b.count))
                elif covered < b.count:
                    jumps.events.append(Jump("in-block", b.seq, b.host_ms, repeated=b.count - covered))
        if previous is not None and ((b.seq - previous.seq) & 0xFFFF) == 1:
            delta = ts_delta(previous.ts_last, b.ts_first)
            if delta is None:
                jumps.backwards += 1
            else:
                steps = round(delta / step)
                if steps > 1:
                    jumps.events.append(Jump("between-blocks", b.seq, b.host_ms, missing=steps - 1))
                elif steps < 1:
                    jumps.events.append(Jump("between-blocks", b.seq, b.host_ms, repeated=1))
        previous = b
    return jumps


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
    log.jumps = find_jumps(log)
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


MAX_LISTED_JUMPS = 5


def jump_lines(log):
    """The sensor-timestamp section of the summary: sets the sensor produced that nothing read (missing), and sets read
    twice (repeated), inside blocks and between blocks. 'Dropped by the board' above is a different count: samples the
    writer could not keep up with."""
    j = log.jumps
    if j.step is None:
        return [f"sensor timestamp jumps: not analysed ({j.reason})"]
    rate = log.measured_rate
    out = []
    for where in ("in-block", "between-blocks"):
        events = [e for e in j.events if e.where == where]
        missing, repeated = j.total(where, "missing"), j.total(where, "repeated")
        gaps = [e for e in events if e.missing]
        text = (f"sensor timestamp jumps {where}: {len(gaps)} with missing sets ({missing} sets"
                + (f", about {missing / rate:.2f} s at the measured {rate:.2f} sets/s" if rate and missing else "")
                + f"), {sum(1 for e in events if e.repeated)} with repeated sets ({repeated} sets)")
        out.append(text)
        for e in gaps[:MAX_LISTED_JUMPS]:
            out.append(f"  block {e.seq} (board time {e.host_ms / 1000:.3f} s): {e.missing} sets never read")
        if len(gaps) > MAX_LISTED_JUMPS:
            out.append(f"  ... and {len(gaps) - MAX_LISTED_JUMPS} more")
    out.append(f"  timestamp step assumed {j.step} count(s) per sample set (the median over blocks)"
               + (f"; {j.backwards} backwards step(s) not counted" if j.backwards else ""))
    return out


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
    lines.append(f"boot_id {log.boot_id or '(not in this file)'}  text_log {log.text_log or '(not in this file)'}")
    if not log.blocks:
        return "\n".join(lines)
    lines.extend(jump_lines(log))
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
    missing = log.jumps.total("in-block", "missing") + log.jumps.total("between-blocks", "missing")
    return 1 if (log.bad_bytes or log.seq_gaps or missing) else 0


if __name__ == "__main__":
    sys.exit(main())
