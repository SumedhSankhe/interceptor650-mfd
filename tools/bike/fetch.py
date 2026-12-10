"""Download the ride logs from the board's SD card over USB (no card reader needed).

    python3 tools/bike/fetch.py            # every log not yet downloaded, into ~/mfd-private/card/
    python3 tools/bike/fetch.py --latest   # only the newest log: its LOGnnnnn.TXT and LOGnnnnn.IMU, if both exist
    python3 tools/bike/fetch.py --last 5   # only the five newest logs (a ride and the resets in it)
    python3 tools/bike/fetch.py --all      # every log again, overwriting local copies of the same boot

The board is found by its USB vendor ID (Espressif 0x303A), so no port name is needed; the port is opened without
resetting the board. Files are saved as received: there is no size or CRC check and no retry (owner, 2026-12-08). A
transfer can come down short by a whole 1,536-byte line (#161); the analysis tools read what is there. The whole
procedure is in docs/log-download.md. Then summarize it:

    python3 tools/bike/summarize.py ~/mfd-private/card/LOG00012.TXT      (also reads LOG00012.IMU beside it)

One boot is one *stem*: the files LOGnnnnn.* the board wrote for it (ADR-019). Files are grouped by stem, and "newest"
means the highest stem number on the card. Stem numbers repeat after the card's logs are cleared over Wi-Fi, so a
download whose boot id (the id on the text log's reset-reason line, and in the IMU header) differs from the local copy of
the same stem is saved under a new stem, LOGnnnnn-<boot id>, instead of overwriting it. A file without a boot id (written
before ADR-019) is treated as the same boot only if the local copy is the start of the downloaded one (a log that grew);
otherwise it is saved as LOGnnnnn-x<crc32>. A file is skipped as "already downloaded" when a saved copy has the same name
(or its collision copy) and exactly the same size; that test cannot tell two boots of equal size apart, so use --all to
check a card you have cleared. Never run two fetches on the same port: they take bytes from each other.

Logs contain routes and device data: keep them private, never in the repository.
"""
import argparse
import base64
import binascii
import re
import sys
import time
from collections import OrderedDict
from pathlib import Path

DEST = Path.home() / "mfd-private" / "card"
ESPRESSIF_VID = 0x303A
BOOT_ID = re.compile(r"\bboot_id=([0-9a-f]{8})\b")
IMU_TERMINATOR = b"data=blocks\n"
TEXT_SCAN_BYTES = 64 * 1024  # the reset-reason line is the first board line of a text log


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
        data, started = bytearray(), False
        for line in self.lines(10):
            if line.startswith("SD get begin"):
                started = True
            elif line.startswith("SDB ") and started:
                data += base64.b64decode(line[4:])
            elif line.startswith("SD get end"):
                return bytes(data)  # as received: no size or CRC check (#161 can drop one 1,536-byte line)
            elif line.startswith("SD get error"):
                raise RuntimeError(line)
        raise RuntimeError(f"{name}: transfer did not finish")


# ---- stems and boot ids (ADR-019) -------------------------------------------------------------------------------

def stem_of(name):
    return name.rsplit(".", 1)[0]


def stem_sort_key(stem):
    """LOG00012 sorts by its number (so LOG100000 comes after LOG99999); other names sort after, by name."""
    m = re.fullmatch(r"LOG(\d+)", stem)
    return (0, int(m.group(1)), "") if m else (1, 0, stem)


def group_by_stem(files):
    """files: (name, size, current) from the card. Returns an OrderedDict stem -> [(name, size, current)], oldest stem
    first, the files of one stem in name order (.IMU before .TXT)."""
    groups = {}
    for entry in files:
        groups.setdefault(stem_of(entry[0]), []).append(entry)
    return OrderedDict((stem, sorted(groups[stem])) for stem in sorted(groups, key=stem_sort_key))


def boot_id_of(name, data):
    """The boot id (8 lower-case hex digits) a file carries, or None: the 'boot_id=' of the health reset-reason line near
    the top of a text log, the 'boot_id=' key of an IMU header. Anything else, or a file from before ADR-019: None."""
    if name.upper().endswith(".IMU"):
        end = data.find(IMU_TERMINATOR, 0, 4096)
        if end < 0:
            return None
        header = data[:end].decode("ascii", "replace")
        m = re.search(r"(?m)^boot_id=([0-9a-f]{8})$", header)
        return m.group(1) if m else None
    head = data[:TEXT_SCAN_BYTES].decode("ascii", "replace")
    for line in head.splitlines():
        if "health reset_reason=" in line:
            m = BOOT_ID.search(line)
            return m.group(1) if m else None
    return None


def group_boot_id(blobs):
    """The boot id of a set of files {name: bytes} of one stem: the first id found, .TXT first (it is the log of record)."""
    for name in sorted(blobs, key=lambda n: (not n.upper().endswith(".TXT"), n)):
        found = boot_id_of(name, blobs[name])
        if found:
            return found
    return None


def read_local(dest, stem):
    """The files already saved for a stem, {name: bytes}."""
    out = {}
    for path in dest.glob(f"{stem}.*"):
        if path.is_file():
            out[path.name] = path.read_bytes()
    return out


def is_same_boot(local, fresh):
    """Do the local files of a stem and the freshly downloaded ones belong to the same boot? Same boot id if both have
    one; different ids are never the same boot; when either lacks an id, the same boot only if every local file is the
    start of the downloaded file of that name (an append-only log that grew since the last download)."""
    local_id, fresh_id = group_boot_id(local), group_boot_id(fresh)
    if local_id and fresh_id:
        return local_id == fresh_id
    return all(name not in fresh or fresh[name].startswith(blob) for name, blob in local.items())


def new_stem(stem, fresh):
    """The stem a colliding download is saved under: LOGnnnnn-<boot id>, or LOGnnnnn-x<crc32> without an id."""
    boot = group_boot_id(fresh)
    if boot:
        return f"{stem}-{boot}"
    name = sorted(fresh)[0]
    return f"{stem}-x{binascii.crc32(fresh[name]):08x}"


def find_copy(dest, stem, name, size):
    """A saved file for `name` of this stem, or of a collision copy LOGnnnnn-<id> of it, with exactly `size` bytes."""
    ext = name[len(stem):]
    for path in sorted(dest.glob(f"{stem}*{ext}")):
        if path.is_file() and path.name[len(stem)] in ".-" and path.stat().st_size == size:
            return path
    return None


def fetch_stem(board, dest, stem, entries, force, say=print):
    """Download one stem's files. Returns the list of paths written. A file already saved in full is skipped unless
    `force`. A stem whose saved copy is a different boot is saved under a new stem (see the module docstring)."""
    skipped, fresh = {}, {}
    for name, size, current in entries:
        copy = None if force or current else find_copy(dest, stem, name, size)
        if copy:
            skipped[name] = copy
        else:
            started = time.time()
            fresh[name] = board.get(name)
            say(f"  {name}: {len(fresh[name]) / 1024:.0f} KB in {time.time() - started:.1f} s"
                + (" (still being written: a snapshot)" if current else ""))
    if not fresh:
        say(f"  {stem}: already downloaded ({', '.join(p.name for p in skipped.values())})")
        return []
    target = None  # the stem to save under
    if skipped and is_same_boot({n: p.read_bytes() for n, p in skipped.items()}, fresh):
        target = stem_of(next(iter(skipped.values())).name)  # beside the files of the same boot already saved
    else:
        for name in skipped:  # they belong to another boot: this boot's whole stem is fetched again
            fresh[name] = board.get(name)
            say(f"  {name}: {len(fresh[name]) / 1024:.0f} KB (stem collision: fetched again)")
        local = read_local(dest, stem)
        same = {n: b for n, b in local.items() if n in fresh}
        target = stem if not same or is_same_boot(same, fresh) else new_stem(stem, fresh)
    if target != stem:
        reason = "collides with a different boot" if not skipped else "beside the copy already saved"
        say(f"  {stem}: saving as {target} ({reason}; boot id {group_boot_id(fresh) or 'not recorded'}); "
            f"other copies are left untouched")
    written = []
    for name, blob in fresh.items():
        out = dest / (target + name[len(stem):])
        out.write_bytes(blob)
        written.append(out)
    return written


def run(board, dest, latest=False, everything=False, say=print, last=None):
    """List the card, group by stem, download. Returns the list of paths written."""
    groups = group_by_stem(board.list())
    if not groups:
        say("The card has no logs yet.")
        return []
    stems = list(groups)
    if latest:
        stems = stems[-1:]  # the highest stem number: all of its files
    elif last:
        stems = stems[-last:]  # the N highest stem numbers, oldest first
    dest.mkdir(parents=True, exist_ok=True)
    say(f"{sum(len(groups[s]) for s in stems)} file(s) in {len(stems)} stem(s) on the card; saving to {dest}")
    written = []
    for stem in stems:
        written += fetch_stem(board, dest, stem, groups[stem], everything, say)
    return written


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--latest", action="store_true", help="only the newest stem (its .TXT and .IMU)")
    parser.add_argument("--last", type=int, metavar="N", help="only the N newest stems (for example a ride and its resets)")
    parser.add_argument("--all", action="store_true", help="download every log again")
    parser.add_argument("--dest", type=Path, default=DEST, help=f"where to save (default {DEST})")
    args = parser.parse_args(argv)

    port = find_port()
    print(f"Board on {port}")
    run(Board(port), args.dest, latest=args.latest, everything=args.all, last=args.last)
    return 0


if __name__ == "__main__":
    sys.exit(main())
