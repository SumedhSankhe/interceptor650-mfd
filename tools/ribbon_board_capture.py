"""Reset the board N times and keep each boot's USB serial log (hand-off benchmark, docs/verification/display/ribbon-transition.md).

  python tools/ribbon_board_capture.py COM3 <out-dir> --boots 6 --seconds 14 --prefix ribbon

Per boot: open the port with DTR and RTS deasserted (no reset on open), send the console command `restart`, reopen the port when it re-enumerates, and write every line with the host UTC time to
<out-dir>/<prefix>-bootN.txt. Lines the board prints before the port is reopened are lost; the hand-off lines come about
3 s after reset, so they are kept (the log shows how many seconds into the boot the first line arrived). Read-only apart
from the reset. Needs pyserial.
"""
import argparse
import time
from datetime import datetime, timezone
from pathlib import Path

import serial


def open_port(name, timeout):
    end = time.time() + timeout
    while time.time() < end:
        try:
            ser = serial.Serial()
            ser.port = name
            ser.baudrate = 115200
            ser.dtr = False
            ser.rts = False
            ser.timeout = 0.2
            ser.open()
            return ser
        except (serial.SerialException, OSError):
            time.sleep(0.05)
    raise SystemExit(f"{name} did not appear")


def one_boot(name, out, seconds):
    ser = open_port(name, 10)
    ser.reset_input_buffer()
    # The RTS pulse resets the chip only on some boots (2026-12-05: it worked once, then not); the live image's
    # console "restart" command (cts_bench.c) is reliable, so send that.
    ser.write(b"\nrestart\n")
    ser.flush()
    t_reset = time.time()
    try:
        ser.close()
    except Exception:
        pass
    time.sleep(0.1)
    ser = open_port(name, 10)
    buf = b""
    with open(out, "w", encoding="utf-8") as f:
        f.write(f"# reset at host {datetime.fromtimestamp(t_reset, timezone.utc).isoformat()}\n")
        end = t_reset + seconds
        while time.time() < end:
            try:
                chunk = ser.read(4096)
            except (serial.SerialException, OSError):
                ser.close()
                ser = open_port(name, 10)
                continue
            buf += chunk
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                now = time.time()
                f.write(f"{now - t_reset:8.3f}s {line.decode('utf-8', 'replace').rstrip()}\n")
        f.flush()
    ser.close()


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("port")
    ap.add_argument("outdir")
    ap.add_argument("--boots", type=int, default=6)
    ap.add_argument("--seconds", type=float, default=14)
    ap.add_argument("--prefix", default="boot")
    a = ap.parse_args()
    Path(a.outdir).mkdir(parents=True, exist_ok=True)
    for n in range(1, a.boots + 1):
        one_boot(a.port, Path(a.outdir) / f"{a.prefix}-boot{n}.txt", a.seconds)
        print("boot", n, "done", flush=True)
        time.sleep(2)
