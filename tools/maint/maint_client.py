#!/usr/bin/env python3
"""Desktop client for the board's Wi-Fi maintenance page (issue #116). Standard library only.

Join the board's access point first (its name and password are on the board's screen). Then:

    python tools/maint/maint_client.py status
    python tools/maint/maint_client.py list
    python tools/maint/maint_client.py get LOG00001.TXT OUTDIR      # checks the size, prints SHA-256, time and rate
    python tools/maint/maint_client.py crashes                      # the saved crash dumps
    python tools/maint/maint_client.py get CD00428.BIN OUTDIR       # one crash dump, or its .TXT summary
    python tools/maint/maint_client.py clear
    python tools/maint/maint_client.py update interceptor650_mfd.bin [--sums SHA256SUMS | --sha256 HEX | --no-digest]
    python tools/maint/maint_client.py exit
    python tools/maint/maint_client.py rollback                     # boot the other update slot, if it holds a confirmed image

--host defaults to 192.168.4.1. Downloaded logs and anything else this prints may contain private data; keep them
outside the repository.
"""
import argparse
import hashlib
import http.client
import json
import re
import sys
import time
from pathlib import Path

APP_NAME = "interceptor650_mfd.bin"


def sums_digest(text: str, name: str = APP_NAME):
    """The SHA-256 of `name` from a release SHA256SUMS file ("<64 hex>  <name>"), or None."""
    for line in text.splitlines():
        m = re.fullmatch(r"([0-9a-fA-F]{64})[ \t]+\*?(\S+)[ \t]*", line)
        if m and Path(m.group(2)).name == name:
            return m.group(1).lower()
    return None


PORT = 80
ACTION = {"X-Mfd-Action": "maintenance"}  # the board refuses any state-changing request without this header


def request(host, method, path, body=None, headers=None, timeout=60):
    conn = http.client.HTTPConnection(host, PORT, timeout=timeout)
    h = dict(ACTION) if method == "POST" else {}
    h.update(headers or {})
    conn.request(method, path, body=body, headers=h)
    return conn, conn.getresponse()


def get_json(host, path):
    conn, resp = request(host, "GET", path)
    data = resp.read()
    conn.close()
    return resp.status, json.loads(data)


def routes(name):
    """The list and download addresses for a card file: crash dumps (CDnnnnn) have their own folder on the card."""
    return ("/crashes", "/crash/") if name.startswith("CD") else ("/logs", "/log/")


def cmd_get(args):
    out = Path(args.outdir)
    out.mkdir(parents=True, exist_ok=True)
    target = out / args.name
    if target.exists():
        sys.exit(f"{target} exists; choose a new directory")
    list_path, file_path = routes(args.name)
    _, listing = get_json(args.host, list_path)
    size = next((f["bytes"] for f in listing["files"] if f["name"] == args.name), None)
    sha = hashlib.sha256()
    start = time.monotonic()
    conn, resp = request(args.host, "GET", f"{file_path}{args.name}", timeout=30)
    if resp.status != 200:
        sys.exit(f"HTTP {resp.status}: {resp.read()[:200]!r}")
    total = 0
    with target.open("wb") as f:
        while chunk := resp.read(65536):
            f.write(chunk)
            sha.update(chunk)
            total += len(chunk)
    elapsed = time.monotonic() - start
    conn.close()
    ok = size is not None and total == size
    print(json.dumps({"name": args.name, "bytes": total, "listed_bytes": size, "size_ok": ok, "sha256": sha.hexdigest(),
                      "seconds": round(elapsed, 3), "kbytes_per_s": round(total / 1024 / elapsed, 1)}))
    return 0 if ok else 1


def cmd_update(args):
    data = Path(args.image).read_bytes()
    digest = hashlib.sha256(data).hexdigest()
    headers = {"Content-Type": "application/octet-stream"}
    expected = None
    if args.sums:
        expected = sums_digest(Path(args.sums).read_text())
        if not expected:
            sys.exit(f"no {APP_NAME} line in {args.sums}")
    elif args.sha256:
        expected = args.sha256.lower()
    elif not args.no_digest:
        expected = digest  # the file's own digest: catches transfer damage, not a wrong file
    # --no-digest is accepted only by the bench image; the board refuses an update without a digest otherwise.
    if expected:
        headers["X-Sha256"] = expected
    print(json.dumps({"image": Path(args.image).name, "bytes": len(data), "sha256": digest, "sent_digest": expected}))
    start = time.monotonic()
    try:
        conn, resp = request(args.host, "POST", "/update", body=data, headers=headers, timeout=300)
        body = resp.read().decode(errors="replace")
        print(resp.status, body)
        print(json.dumps({"seconds": round(time.monotonic() - start, 3)}))
        return 0 if resp.status == 200 else 1
    except (ConnectionError, TimeoutError, OSError) as e:
        print("connection ended:", e)
        return 2


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--host", default="192.168.4.1")
    sub = p.add_subparsers(dest="cmd", required=True)
    sub.add_parser("status")
    sub.add_parser("list")
    sub.add_parser("crashes")
    g = sub.add_parser("get")
    g.add_argument("name")
    g.add_argument("outdir")
    sub.add_parser("clear")
    u = sub.add_parser("update")
    u.add_argument("image")
    grp = u.add_mutually_exclusive_group()
    grp.add_argument("--sums")
    grp.add_argument("--sha256")
    grp.add_argument("--no-digest", action="store_true")
    sub.add_parser("exit")
    sub.add_parser("rollback")
    args = p.parse_args()
    if args.cmd == "status":
        print(json.dumps(get_json(args.host, "/status")[1], indent=1))
    elif args.cmd == "list":
        print(json.dumps(get_json(args.host, "/logs")[1], indent=1))
    elif args.cmd == "crashes":
        print(json.dumps(get_json(args.host, "/crashes")[1], indent=1))
    elif args.cmd == "get":
        return cmd_get(args)
    elif args.cmd == "clear":
        conn, resp = request(args.host, "POST", "/clear", headers={"X-Confirm": "clear-logs"})
        print(resp.status, resp.read().decode())
    elif args.cmd == "update":
        return cmd_update(args)
    elif args.cmd == "rollback":
        conn, resp = request(args.host, "POST", "/rollback")
        print(resp.status, resp.read().decode())
    elif args.cmd == "exit":
        conn, resp = request(args.host, "POST", "/exit")
        print(resp.status, resp.read().decode())
    return 0


if __name__ == "__main__":
    sys.exit(main())
