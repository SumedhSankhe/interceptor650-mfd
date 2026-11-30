"""Host side of the PCF85063A qualification console (firmware built with -DMFD_RTC_BENCH=ON).

The development machine's UTC clock is the reference. Record its synchronization status
(for example `w32tm /query /status`) beside every capture; this tool does not verify it.
"""
import argparse
import csv
import math
import sys
import time
from pathlib import Path

# NXP PCF85063A data sheet Rev. 7.3: the first increment follows STOP release by
# 0.507813-0.507935 s. Releasing at U + 1 - 0.507874 makes the RTC reach U + 1 on time.
FIRST_INCREMENT_S = 0.507874
FIELDS = ("host_utc_ns", "host_monotonic_ns", "rtc_unix", "device_us", "state", "polls")


def parse_line(line):
    """Return (event, fields) for an "RTC ..." reply, otherwise None."""
    if not line.startswith("RTC "):
        return None
    words = line[4:].split()
    event = words[0] if words and "=" not in words[0] else ""
    fields = dict(word.split("=", 1) for word in words if "=" in word)
    return event, fields


def set_schedule(host_now_s, latency_s=0.002, lead_s=1.5):
    """Choose the UTC second to write and the host time at which to send the command."""
    target = math.floor(host_now_s + lead_s)
    return target, target + 1 - FIRST_INCREMENT_S - latency_s


def fit_drift(samples):
    """Least-squares rate of (host - RTC) offset against host time.

    samples: (host_utc_s, rtc_unix) pairs taken when the RTC seconds register changed.
    Returns ppm (positive means the RTC runs slow), the mean offset in ms and the
    largest residual in ms. Detection latency is a constant offset and cancels in the slope.
    """
    if len(samples) < 2:
        raise ValueError("At least two edge samples are required")
    xs = [host for host, _ in samples]
    ys = [host - rtc for host, rtc in samples]
    mx, my = sum(xs) / len(xs), sum(ys) / len(ys)
    sxx = sum((x - mx) ** 2 for x in xs)
    if sxx == 0:
        raise ValueError("Samples must span time")
    slope = sum((x - mx) * (y - my) for x, y in zip(xs, ys)) / sxx
    residual = max(abs(y - (my + slope * (x - mx))) for x, y in zip(xs, ys))
    return slope * 1e6, my * 1e3, residual * 1e3


def device_drift(rows):
    """Rate of the ESP32 monotonic timer relative to RTC edges, in ppm (positive: timer fast)."""
    pairs = [(int(row["rtc_unix"]), int(row["device_us"]) / 1e6) for row in rows]
    return fit_drift([(device, rtc) for rtc, device in pairs])[0]


class Console:
    def __init__(self, port):
        import serial  # pyserial 3.5 in the bench environment

        # Keep DTR and RTS deasserted while opening: on the ESP32-S3 USB Serial/JTAG port an
        # asserted RTS resets the chip, which would restart the session under test.
        self.serial = serial.Serial(None, 115200, timeout=0.2)
        self.serial.port = port
        self.serial.dtr = False
        self.serial.rts = False
        self.serial.open()

    def command(self, text, event, timeout=5.0):
        self.serial.write(text.encode() + b"\n")
        self.serial.flush()
        return self.wait(event, timeout)

    def wait(self, event, timeout=5.0):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            raw = self.serial.readline()
            received = time.time_ns(), time.monotonic_ns()
            parsed = parse_line(raw.decode("utf-8", "replace").strip())
            if parsed and parsed[0] == event:
                return parsed[1], received
        raise TimeoutError(f"No RTC {event} reply")


def wait_until(host_s):
    while (remaining := host_s - time.time()) > 0.02:
        time.sleep(remaining - 0.02)
    while time.time() < host_s:
        pass


def parse_args(argv=None):
    """`analyze CSV` needs no port; every other action is `PORT action ...`."""
    argv = sys.argv[1:] if argv is None else argv
    if argv[:1] == ["analyze"]:
        argv = ["-", *argv]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", help="Serial port (omit for analyze)")
    sub = parser.add_subparsers(dest="action", required=True)
    sub.add_parser("status")
    setter = sub.add_parser("set")
    setter.add_argument("--latency", type=float, default=0.002, help="Estimated command latency in seconds")
    sample = sub.add_parser("sample")
    sample.add_argument("--count", type=int, default=10)
    sample.add_argument("--interval", type=float, default=10.0)
    sample.add_argument("csv", type=Path)
    poke = sub.add_parser("poke")
    poke.add_argument("register")
    poke.add_argument("value")
    sub.add_parser("restart")
    analyze = sub.add_parser("analyze")
    analyze.add_argument("csv", type=Path)
    return parser.parse_args(argv)


def main():
    args = parse_args()

    if args.action == "analyze":
        with args.csv.open(newline="", encoding="utf-8") as handle:
            rows = list(csv.DictReader(handle))
        ppm, offset, residual = fit_drift([(int(r["host_utc_ns"]) / 1e9, int(r["rtc_unix"])) for r in rows])
        span = (int(rows[-1]["host_utc_ns"]) - int(rows[0]["host_utc_ns"])) / 1e9
        print(f"{len(rows)} edges over {span:.1f} s: RTC rate {ppm:+.2f} ppm vs host UTC, "
              f"mean offset {offset:.1f} ms, largest residual {residual:.1f} ms; "
              f"ESP32 timer {device_drift(rows):+.2f} ppm vs RTC")
        return

    console = Console(args.port)
    if args.action == "status":
        print(console.command("get", "get")[0])
    elif args.action == "set":
        target, send_at = set_schedule(time.time(), args.latency)
        wait_until(send_at)
        reply, _ = console.command(f"set {target}", "set")
        print(f"requested {target} sent at host {send_at:.6f}: {reply}")
        print(console.wait("after-set")[0])
        edge, (host_ns, _) = console.command("edge", "edge")
        print(f"first edge {edge}: host - RTC = {(host_ns / 1e9 - int(edge['unix'])) * 1e3:.1f} ms")
    elif args.action == "sample":
        with args.csv.open("x", newline="", encoding="utf-8") as handle:
            writer = csv.DictWriter(handle, fieldnames=FIELDS, lineterminator="\n")
            writer.writeheader()
            for index in range(args.count):
                edge, (host_ns, monotonic_ns) = console.command("edge", "edge")
                if "unix" not in edge:
                    raise RuntimeError(f"Edge failed: {edge}")
                writer.writerow({"host_utc_ns": host_ns, "host_monotonic_ns": monotonic_ns, "rtc_unix": edge["unix"],
                                 "device_us": edge["us"], "state": edge["state"], "polls": edge["polls"]})
                handle.flush()
                print(f"{index + 1}/{args.count}: host - RTC = {(host_ns / 1e9 - int(edge['unix'])) * 1e3:.1f} ms "
                      f"state={edge['state']}")
                if index + 1 < args.count:
                    time.sleep(args.interval)
    elif args.action == "poke":
        print(console.command(f"poke {args.register} {args.value}", "poke")[0])
        print(console.wait("after-poke")[0])
    elif args.action == "restart":
        console.command("restart", "restart")
        print(console.wait("boot", timeout=15)[0])


if __name__ == "__main__":
    main()
