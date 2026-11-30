"""Capture native USB serial across a normal reset. Output may contain private data."""
import argparse
import time
from pathlib import Path

import serial
from esptool.reset import HardReset


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port")
    parser.add_argument("output", type=Path)
    parser.add_argument("--seconds", type=int, default=15)
    args = parser.parse_args()
    if args.seconds < 1:
        parser.error("--seconds must be positive")
    with args.output.open("xb") as log, serial.Serial(port=None, baudrate=115200, timeout=0.2) as port:
        port.port = args.port
        port.dtr = port.rts = False
        port.open()
        HardReset(port, uses_usb=True).reset()
        deadline = time.monotonic() + args.seconds
        while time.monotonic() < deadline:
            try:
                if not port.is_open:
                    port.open()
                log.write(port.read(4096))
            except serial.SerialException:
                port.close()
                time.sleep(0.1)
        print(f"Captured {log.tell()} bytes")


if __name__ == "__main__":
    main()
