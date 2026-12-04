"""Download the ride logs from the board's SD card over USB (no card reader needed).

    python3 tools/bike/fetch.py            # every log not yet downloaded, into ~/mfd-private/card/
    python3 tools/bike/fetch.py --latest   # only the newest log
    python3 tools/bike/fetch.py --all      # every log again, overwriting local copies

The board is found by its USB vendor ID (Espressif 0x303A), so no port name is needed; the port is opened without
resetting the board. Each file is checked against the size and CRC-32 the board reports. Then summarize it:

    python3 tools/bike/summarize.py ~/mfd-private/card/LOG00012.TXT

Logs contain routes and device data: keep them private, never in the repository.
"""
import argparse
import base64
import binascii
import sys
import time
from pathlib import Path

DEST = Path.home() / "mfd-private" / "card"
ESPRESSIF_VID = 0x303A


def find_port():
    from serial.tools import list_ports
    ports = [p.device for p in list_ports.comports() if p.vid == ESPRESSIF_VID]
    if not ports:
        sys.exit("No board found on USB. Plug the board in and try again.")
    if len(ports) > 1:
        sys.exit(f"More than one Espressif device is connected: {', '.join(ports)}. Unplug all but the board.")
    return ports[0]


def parse_fields(line):
    return dict(word.split("=", 1) for word in line.split() if "=" in word)


class Board:
    def __init__(self, port):
        import serial
        self.serial = serial.Serial(None, 115200, timeout=0.2)
        self.serial.port = port
        self.serial.dtr = False  # never reset the board
        self.serial.rts = False
        self.serial.open()
        self.pending = b""

    def lines(self, timeout):
        end = time.time() + timeout
        while time.time() < end:
            chunk = self.serial.read(65536)
            if chunk:
                end = time.time() + timeout  # keep waiting while data flows
            self.pending += chunk
            while b"\n" in self.pending:
                raw, self.pending = self.pending.split(b"\n", 1)
                yield raw.decode("ascii", "replace").strip()

    def send(self, command):
        self.serial.reset_input_buffer()
        self.pending = b""
        self.serial.write(command.encode() + b"\n")
        self.serial.flush()

    def list(self):
        self.send("sd ls")
        files = []
        for line in self.lines(5):
            if line.startswith("SD file "):
                f = parse_fields(line)
                files.append((f["name"], int(f["bytes"]), f.get("current") == "1"))
            elif line.startswith("SD ls end"):
                return files
            elif line.startswith("SD log=off"):
                sys.exit("The board has no SD card mounted (SD log=off).")
        sys.exit("No answer to 'sd ls'. Is the board running the live image with SD logging?")

    def get(self, name):
        self.send(f"sd get {name}")
        data, started, crc = bytearray(), False, 0
        for line in self.lines(10):
            if line.startswith("SD get begin"):
                started = True
            elif line.startswith("SDB ") and started:
                chunk = base64.b64decode(line[4:])
                data += chunk
                crc = binascii.crc32(chunk, crc)
            elif line.startswith("SD get end"):
                f = parse_fields(line)
                if int(f["bytes"]) != len(data) or int(f["crc32"], 16) != crc:
                    raise RuntimeError(f"{name}: transfer check failed (bytes {len(data)}/{f['bytes']}, "
                                       f"crc {crc:08x}/{f['crc32']})")
                return bytes(data)
            elif line.startswith("SD get error"):
                raise RuntimeError(line)
        raise RuntimeError(f"{name}: transfer did not finish")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--latest", action="store_true", help="only the newest log")
    parser.add_argument("--all", action="store_true", help="download every log again")
    parser.add_argument("--dest", type=Path, default=DEST, help=f"where to save (default {DEST})")
    args = parser.parse_args(argv)

    port = find_port()
    board = Board(port)
    files = sorted(board.list())
    if not files:
        print("The card has no logs yet.")
        return 0
    if args.latest:
        files = files[-1:]
    args.dest.mkdir(parents=True, exist_ok=True)
    print(f"Board on {port}; {len(files)} log(s) on the card; saving to {args.dest}")
    for name, size, current in files:
        target = args.dest / name
        if target.exists() and target.stat().st_size == size and not args.all and not current:
            print(f"  {name}: already downloaded")
            continue
        started = time.time()
        data = board.get(name)
        target.write_bytes(data)
        note = " (still being written: a snapshot)" if current else ""
        print(f"  {name}: {len(data) / 1024:.0f} KB in {time.time() - started:.1f} s, checked{note}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
