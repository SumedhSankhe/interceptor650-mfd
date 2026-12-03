"""Run startup-animation cases on the physical board over native USB. Logs may contain private data.

For each case: write the four settings bytes at flash offset 0x700000, reset, and capture the serial
output until BENCH_DONE. Needs esptool and pyserial; close other serial monitors first.

  board_run.py PORT OUTPUT_DIR NAME depth,core,verify,load [...]   (baseline image: mode,0,0,0)
"""
import argparse
from pathlib import Path
import subprocess
import sys
import tempfile
import time

import serial
from esptool.reset import HardReset

OFFSET = "0x700000"

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("port")
parser.add_argument("output", type=Path)
parser.add_argument("name", help="image name, used in the log file names")
parser.add_argument("cases", nargs="+")
parser.add_argument("--seconds", type=int, default=40)
parser.add_argument("--after", type=float, default=0, help="keep capturing this long after BENCH_DONE")
args = parser.parse_args()
args.output.mkdir(parents=True, exist_ok=True)

for case in args.cases:
    settings = bytes(map(int, case.split(",")))
    assert len(settings) == 4
    stem = args.name + "-" + case.replace(",", "-")
    attempt = 1
    while (log_path := args.output / f"{stem}-{attempt}.log").exists():
        attempt += 1
    with tempfile.TemporaryDirectory() as tmp:
        blob = Path(tmp) / "settings.bin"
        blob.write_bytes(settings)
        subprocess.run([sys.executable, "-m", "esptool", "--chip", "esp32s3", "-p", args.port, "--after", "no-reset",
                        "write-flash", OFFSET, str(blob)], check=True, stdout=subprocess.DEVNULL)
    done = None
    pending = b""
    with log_path.open("wb") as log, serial.Serial(port=None, baudrate=115200, timeout=0.2) as port:
        port.port = args.port
        port.dtr = port.rts = False
        port.open()
        HardReset(port, uses_usb=True).reset()
        deadline = time.monotonic() + args.seconds
        while time.monotonic() < (done + args.after if done else deadline):
            try:
                if not port.is_open:
                    port.open()
                data = port.read(4096)
            except serial.SerialException:
                port.close()
                time.sleep(0.1)
                continue
            log.write(data)
            pending += data
            *lines, pending = pending.split(b"\n")
            for line in lines:
                text = line.decode(errors="replace").strip()
                if text.startswith(("RESULT", "LOAD", "CLEAN", "BATCH")) or "first dashboard refresh" in text:
                    print(stem, text, flush=True)
                if "BENCH_DONE" in text and not done:
                    done = time.monotonic()
    if not done:
        print("INCOMPLETE", log_path.name, flush=True)
