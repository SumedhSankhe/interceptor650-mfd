"""Connect-order bench for issue #126: phone first, then the adapter, on the live image at the desk.

Restarts the board over its USB console, lets tools/ble/phone_link.py take the pod link, then starts
tools/obd/vgate_sim.py as the adapter and records whether and when the board's adapter link becomes ready while the
phone stays linked. Optionally ends the phone link part-way (--phone-hold) to see the adapter link survive it.

    python tools/ble/order_bench.py COM3 OUTDIR [--boots 3] [--seconds 45] [--order phone-first|adapter-first]
                                   [--phone-hold S]

Each boot writes OUTDIR/<prefix>-<n>-board.log (host UTC timestamp + board line) and -phone.log; the run writes one
OUTDIR/<prefix>-sim.log (one simulator serves every boot) and one summary line per boot to stdout and
OUTDIR/<prefix>-summary.txt:
  phone_link_s, adapter_start_s, ready_s (first adapter link ready, host seconds after restart), conn_rc519 (connect
  attempts the controller refused with 0x207), conn_rc0 (attempts it accepted), stuck (attempts the watchdog ended),
  adv_held / adv_resume / links_full / hold_timeout (the #126 advertising gate's lines), adv_fail (advertising
  starts that failed), phone_drop_s.

With the PC as both phone and adapter (one radio) an accepted adapter connect cannot complete while the PC's phone
link is up: Windows does not take a second link from the board. conn_rc0 > 0 with conn_rc519 = 0 is then the
result; ready_s needs a separate phone (--real-phone) or the real adapter.
The board is never reset through DTR/RTS; the console command "restart" is used. Nothing is flashed.
"""
import argparse
import datetime
import os
import re
import subprocess
import sys
import threading
import time
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]


def utc():
    return datetime.datetime.now(datetime.timezone.utc).isoformat(timespec="milliseconds")


class Capture:
    def __init__(self, port, path):
        import serial
        self.serial = serial.Serial(None, 115200, timeout=0.1)
        self.serial.port = port
        self.serial.dtr = False
        self.serial.rts = False
        self.serial.open()
        self.out = open(path, "w", encoding="utf-8")
        self.lines = []  # (host monotonic, text)
        self.stop = False
        self.thread = threading.Thread(target=self.run, daemon=True)
        self.thread.start()

    def run(self):
        pending = b""
        while not self.stop:
            pending += self.serial.read(4096)
            while b"\n" in pending:
                raw, pending = pending.split(b"\n", 1)
                text = raw.decode("ascii", "replace").rstrip("\r")
                self.lines.append((time.monotonic(), text))
                self.out.write(f"{utc()} {text}\n")
        self.out.flush()

    def send(self, command):
        self.serial.write(command.encode() + b"\n")
        self.serial.flush()

    def first(self, pattern, since):
        rx = re.compile(pattern)
        for at, text in list(self.lines):
            if at >= since and rx.search(text):
                return at
        return None

    def count(self, pattern, since):
        rx = re.compile(pattern)
        return sum(1 for at, text in list(self.lines) if at >= since and rx.search(text))

    def close(self):
        self.stop = True
        self.thread.join(2)
        self.serial.close()
        self.out.close()


def spawn(argv, path, stdin=None):
    log = open(path, "w", encoding="utf-8")
    flags = subprocess.CREATE_NEW_PROCESS_GROUP if os.name == "nt" else 0
    return subprocess.Popen(argv, stdin=stdin, stdout=log, stderr=subprocess.STDOUT, cwd=REPO, creationflags=flags), log


def wait_file(path, text, seconds):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if text in Path(path).read_text(encoding="utf-8", errors="replace"):
            return True
        time.sleep(0.1)
    return False


def end(proc_log):
    if not proc_log:
        return
    proc, log = proc_log
    if proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(5)
        except subprocess.TimeoutExpired:
            proc.kill()
    log.close()


def wait_for(cap, pattern, since, seconds):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        at = cap.first(pattern, since)
        if at is not None:
            return at
        time.sleep(0.05)
    return None


def simulator(proc, command):
    proc.stdin.write(command.encode() + b"\n")
    proc.stdin.flush()


def boot(args, n, sim):
    stem = Path(args.outdir) / f"{args.prefix}-{n}"
    cap = Capture(args.port, f"{stem}-board.log")
    phone = None
    try:
        hold = args.phone_hold if args.phone_hold else args.seconds + 30
        phone_argv = [sys.executable, "tools/ble/phone_link.py", "--hold", str(hold), "--scan", "30"]
        phone_at = sim_at = None
        if args.order == "phone-first":
            simulator(sim, "stop")
            time.sleep(0.5)
            t0 = time.monotonic()
            cap.send("restart")
            if not args.real_phone:
                phone = spawn(phone_argv, f"{stem}-phone.log")
            phone_at = wait_for(cap, r"^CTS link=1", t0, 30)
            if args.after_phone:
                cap.send(args.after_phone)  # an experiment's console command once the phone is linked
            time.sleep(args.adapter_delay)
            simulator(sim, "adv")
            sim_at = time.monotonic()
        else:
            simulator(sim, "adv")
            time.sleep(0.5)
            t0 = time.monotonic()
            cap.send("restart")
            sim_at = t0
            wait_for(cap, r"VGATE link state=ready", t0, 30)
            if not args.real_phone:
                phone = spawn(phone_argv, f"{stem}-phone.log")
            phone_at = wait_for(cap, r"^CTS link=1", t0, 30)
        time.sleep(max(0.0, t0 + args.seconds - time.monotonic()))
        ready = cap.first(r"VGATE link state=ready", t0)
        drop = cap.first(r"^CTS link=0", t0)
        rel = lambda at: f"{at - t0:.2f}" if at is not None else "-"
        line = (f"boot={n} order={args.order} phone_link_s={rel(phone_at)} adapter_start_s={rel(sim_at)} "
                f"ready_s={rel(ready)} conn_rc519={cap.count(r'state=connecting .*rc=519', t0)} "
                f"connect_fail={cap.count(r'link event=connect_fail|why=connect_', t0)} "
                f"conn_rc0={cap.count(r'state=connecting .*rc=0$', t0)} stuck={cap.count(r'event=connect_stuck', t0)} "
                f"adapter_drops={cap.count(r'VGATE link event=disconnect', t0)} "
                f"write_fail={cap.count(r'VGATE link event=write_fail', t0)} "
                f"adv_held={cap.count(r'CTS advertising=0 held=adapter-connect', t0)} "
                f"adv_resume={cap.count(r'CTS advertising-resume ', t0)} "
                f"links_full={cap.count(r'CTS advertising=0 held=links-full', t0)} "
                f"hold_timeout={cap.count(r'CTS advertising-hold-timeout', t0)} "
                f"adv_fail={cap.count(r'CTS advertising=0 rc=', t0)} phone_drop_s={rel(drop)} "
                f"faults={cap.count(r'Guru|abort|panic|assert failed|alloc_fail', t0)}")
        return line
    finally:
        end(phone)
        cap.close()


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("port")
    parser.add_argument("outdir")
    parser.add_argument("--boots", type=int, default=3)
    parser.add_argument("--seconds", type=float, default=45.0, help="capture length per boot from the restart")
    parser.add_argument("--order", choices=["phone-first", "adapter-first"], default="phone-first")
    parser.add_argument("--phone-hold", type=float, default=0.0, help="end the phone link after S seconds (0: keep)")
    parser.add_argument("--adapter-delay", type=float, default=2.0,
                        help="phone-first: seconds between the phone link and the adapter's advertising (default 2)")
    parser.add_argument("--after-phone", default="", help="phone-first: board console command sent once the phone is linked")
    parser.add_argument("--real-phone", action="store_true",
                        help="do not start phone_link.py: wait for a real phone (the RE app) to link")
    parser.add_argument("--gap", type=float, default=5.0, help="seconds between boots (default 5)")
    parser.add_argument("--prefix", default="order")
    args = parser.parse_args(argv)
    Path(args.outdir).mkdir(parents=True, exist_ok=True)
    # One simulator for the whole run; its advertising is switched per boot. Windows held a new simulator's
    # service creation back while it had a link of its own to the board, and kept a killed simulator's service
    # registered, where the board's writes then failed (ATT 0x0E).
    sim = spawn([sys.executable, "tools/obd/vgate_sim.py", "--seed", "1", "--advertise-on-stdin"],
                Path(args.outdir) / f"{args.prefix}-sim.log", stdin=subprocess.PIPE)
    try:
        if not wait_file(Path(args.outdir) / f"{args.prefix}-sim.log", "service_ready", 30):
            print("error=sim_not_ready", flush=True)
            return 1
        with open(Path(args.outdir) / f"{args.prefix}-summary.txt", "a", encoding="utf-8") as summary:
            for n in range(1, args.boots + 1):
                line = boot(args, n, sim[0])
                print(line, flush=True)
                summary.write(f"{utc()} {line}\n")
                time.sleep(args.gap)
    finally:
        sim[0].stdin.close()  # end of input ends the simulator, which stops advertising first
        try:
            sim[0].wait(10)
        except subprocess.TimeoutExpired:
            pass
        end(sim)
    return 0


if __name__ == "__main__":
    sys.exit(main())
