#!/usr/bin/env python3
"""Speed measurements against a board running the maint-bench image (MFD_MAINT_BENCH), with every downloaded byte checked
against content regenerated on the PC (bench_content.py), not against another copy fetched the same way.

    python tools/maint/speed_bench.py file10 | set | clear | small   [--host 192.168.4.1]

Prepare the files first from the board's console: `mkbench file 10000000` or `mkbench set`.
Prints one JSON line per measurement: bytes, seconds, KiB/s, verification result."""
import argparse
import hashlib
import json
import sys
import time

import bench_content as bc
import maint_client as mc


def fetch(host, name):
    start = time.monotonic()
    conn, resp = mc.request(host, "GET", "/log/" + name, timeout=30)
    first = None
    data = bytearray()
    status = resp.status
    while True:
        chunk = resp.read(65536)
        if first is None:
            first = time.monotonic() - start
        if not chunk:
            break
        data += chunk
    conn.close()
    return status, bytes(data), time.monotonic() - start, first


def verify(name, seed, size, data):
    expect = hashlib.sha256(bc.content(seed, size)).hexdigest()
    return len(data) == size and hashlib.sha256(data).hexdigest() == expect


def main():
    p = argparse.ArgumentParser()
    p.add_argument("what", choices=["file10", "set", "clear", "small", "tar"])
    p.add_argument("--host", default="192.168.4.1")
    a = p.parse_args()
    if a.what == "file10":
        listing = mc.get_json(a.host, "/logs")[1]
        size = next(f["bytes"] for f in listing["files"] if f["name"] == "LOG90000.TXT")
        status, data, secs, first = fetch(a.host, "LOG90000.TXT")
        print(json.dumps({"what": "file10", "bytes": len(data), "listed": size, "seconds": round(secs, 3),
                          "first_byte_s": round(first, 3), "kib_per_s": round(len(data) / 1024 / secs, 1),
                          "verified_against_pc_generator": verify("LOG90000.TXT", 0, size, data)}))
    elif a.what == "tar":
        import io, tarfile
        start = time.monotonic()
        conn, resp = mc.request(a.host, "GET", "/all.tar", timeout=60)
        announced = int(resp.getheader("Content-Length"))
        data = bytearray()
        while True:
            chunk = resp.read(65536)
            if not chunk:
                break
            data += chunk
        secs = time.monotonic() - start
        conn.close()
        files = {name: (seed, size) for name, seed, size in bc.set_files()}
        members = bad = other = 0
        with tarfile.open(fileobj=io.BytesIO(bytes(data))) as t:
            for m in t:
                if m.name not in files:  # a log the live image wrote after power-on: not checkable against the generator
                    other += 1
                    continue
                members += 1
                seed, size = files[m.name]
                if m.size != size or not verify(m.name, seed, size, t.extractfile(m).read()):
                    bad += 1
        print(json.dumps({"what": "tar", "announced": announced, "bytes": len(data), "seconds": round(secs, 3),
                          "kib_per_s": round(len(data) / 1024 / secs, 1), "members_checked": members, "bad_members": bad, "other_members": other}))
    elif a.what == "small":
        for k in (1, 2, 3):  # the smallest generated files: time is almost all per-request overhead
            name, seed, size = bc.set_files()[k - 1]
        files = sorted(bc.set_files(), key=lambda f: f[2])[:5]
        for name, seed, size in files:
            status, data, secs, first = fetch(a.host, name)
            print(json.dumps({"what": "small", "name": name, "bytes": len(data), "seconds": round(secs, 4),
                              "first_byte_s": round(first, 4), "verified": verify(name, seed, size, data)}))
    elif a.what == "set":
        files = bc.set_files()
        total = 0
        bad = 0
        times = []
        t0 = time.monotonic()
        for name, seed, size in files:
            status, data, secs, first = fetch(a.host, name)
            total += len(data)
            times.append((size, secs))
            if status != 200 or len(data) != size:
                bad += 1
            else:
                # Verification costs PC time; keep it out of the transfer timing by checking after the clock stops.
                times[-1] = (size, secs, data)
        elapsed = time.monotonic() - t0
        mismatches = sum(1 for (name, seed, size), t in zip(files, times) if len(t) == 3 and not verify(name, seed, size, t[2]))
        print(json.dumps({"what": "set", "files": len(files), "bytes": total, "seconds": round(elapsed, 3),
                          "kib_per_s": round(total / 1024 / elapsed, 1), "size_or_status_bad": bad,
                          "content_mismatches": mismatches, "mean_per_file_s": round(elapsed / len(files), 4)}))
    else:
        start = time.monotonic()
        conn, resp = mc.request(a.host, "POST", "/clear", headers={"X-Confirm": "clear-logs"}, timeout=300)
        body = json.loads(resp.read())
        print(json.dumps({"what": "clear", "seconds": round(time.monotonic() - start, 3), **body}))


if __name__ == "__main__":
    sys.exit(main())
