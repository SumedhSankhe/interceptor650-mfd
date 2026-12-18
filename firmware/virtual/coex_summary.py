#!/usr/bin/env python3
"""Summarise combined-radio evidence directories (docs/verification/radio/virtual-coex.md).

    python firmware/virtual/coex_summary.py <evidence-dir>... [--csv out.csv]

Reads console.txt, peers.txt, hotspot.txt and run.txt from each directory and prints one block per
run. Values are virtual: allocation and state results are meaningful, timing is not.
"""
import argparse
import csv
import re
import statistics
import sys
from pathlib import Path

KV = re.compile(r"(\w+)=(\S+)")


def kv(line):
    return dict(KV.findall(line))


def num(v):
    try:
        return int(v)
    except (TypeError, ValueError):
        return None


def summarise(d):
    d = Path(d)
    con = (d / "console.txt").read_text(errors="replace") if (d / "console.txt").exists() else ""
    peers = (d / "peers.txt").read_text(errors="replace") if (d / "peers.txt").exists() else ""
    hot = (d / "hotspot.txt").read_text(errors="replace") if (d / "hotspot.txt").exists() else ""
    run = kv((d / "run.txt").read_text(errors="replace")) if (d / "run.txt").exists() else {}
    lines = con.splitlines()
    coex = [ln[ln.index("COEX ") + 5:] for ln in lines if "COEX " in ln]
    r = {"run": d.name, "app_bin_bytes": run.get("app_bin_bytes")}
    r["elf_associated"] = int(any("is its build" in ln for ln in lines))
    m = re.search(r"BLE: (\d+) functions intercepted", con)
    r["ble_intercepted"] = int(m.group(1)) if m else 0
    m = re.search(r"draw buffers: rows=(\d+) count=(\d+) bytes=(\d+) where=(\w+) psram_tx=([\w-]+) internal_used=(\d+)", con)
    if m:
        r.update(rows=m[1], buffers=m[2], where=m[4], psram_tx=m[5], draw_internal_used=m[6])
    cfg = next((kv(c) for c in coex if c.startswith("config mode=")), {})
    r["mode"] = cfg.get("mode")
    r["boots"] = sum(1 for c in coex if c.startswith("config mode="))
    for c in coex:
        if c.startswith("init name="):
            f = kv(c)
            r["init_" + f["name"]] = f.get("err", f.get("rc"))
    # Interleaved log output can truncate a line; keep only complete memory samples.
    mem = [m for m in (kv(c) for c in coex if c.startswith("mem phase=")) if "alloc_fail" in m and "psram_largest" in m]
    for phase in ("before_radio_init", "after_nimble_init", "after_wifi_init", "after_radio_init", "ble_sync",
                  "wifi_ip", "obd_ready", "phone_ready"):
        f = next((x for x in mem if x["phase"] == phase), None)
        if f:
            r[f"{phase}_int_free"] = num(f["int_free"])
            r[f"{phase}_int_largest"] = num(f["int_largest"])
    per = [x for x in mem if x["phase"] == "periodic"] or mem
    if per:
        r["int_free_min_sampled"] = min(num(x["int_free"]) for x in per)
        r["int_lifetime_min"] = min(num(x["int_min"]) for x in mem)
        r["int_largest_min"] = min(num(x["int_largest"]) for x in per)
        r["dma_free_min"] = min(num(x["dma_free"]) for x in per)
        r["dma_largest_min"] = min(num(x["dma_largest"]) for x in per)
        r["psram_free_min"] = min(num(x["psram_free"]) for x in per)
        r["psram_largest_min"] = min(num(x["psram_largest"]) for x in per)
    r["alloc_fail"] = max([num(x["alloc_fail"]) for x in mem] + [len(re.findall(r"COEX alloc_fail n=", con)), 0])
    r["alloc_fail_lines"] = sum(1 for ln in lines if "COEX alloc_fail" in ln)
    # Only complete status lines (interleaved output can truncate one); the last of each boot.
    boots, cur = [], None
    for c in coex:
        if c.startswith("config mode="):
            cur = None
            boots.append(cur)
        elif c.startswith("status t_s=") and "alloc_fail_max=" in c:
            if not boots:
                boots.append(None)
            boots[-1] = kv(c)
    st = [b for b in boots if b]
    if len(st) > 1:
        for k in ("t_s", "obd", "m_ok", "obd_rx", "phone", "ph_rx", "w_ok"):
            r["boot1_last_" + k] = st[0].get(k)
    if st:
        last = st[-1]
        for k in ("t_s", "wifi", "w_ok", "w_bad", "w_timeout", "w_closed", "w_assoc", "w_drops", "obd", "obd_rx",
                  "obd_missing", "obd_dup", "obd_reorder", "obd_corrupt", "m_sent", "m_ok", "m_bad", "m_timeout",
                  "m_stale", "m_aborted", "m_enomem", "obd_conn", "obd_drops", "obd_conn_fail", "obd_stuck", "phone", "ph_rx", "ph_missing", "ph_corrupt",
                  "ph_tx_ok", "ph_tx_enomem", "ph_tx_nombuf", "ph_conn", "ph_drops", "exh_enomem", "exh_nombuf"):
            r["last_" + k] = last.get(k)
    r["transitions"] = sum(1 for c in coex if c.startswith("link "))
    r["faults_logged"] = sum(1 for c in coex if c.startswith("fault "))
    ticks = [kv(ln) for ln in lines if "bench: tick=" in ln]
    r["dashboard_ticks"] = len(ticks)
    us = [num(t.get("us")) for t in ticks if num(t.get("us")) is not None]
    gaps = [b - a for a, b in zip(us, us[1:]) if b > a]
    r["tick_gap_max_ms"] = round(max(gaps) / 1000) if gaps else None
    r["tick_layout_conflicts"] = sum(num(t.get("layout")) or 0 for t in ticks)
    refresh = [int(x) for x in re.findall(r"refresh_ms=(\d+)", con)]
    r["refreshes"] = len(refresh)
    r["refresh_median_ms_emulated"] = statistics.median(refresh) if refresh else None
    # Firmware aborts (asserts, panics) and task-watchdog reports, counted separately.
    r["panics"] = len(re.findall(r"Firmware abort on|Guru Meditation|abort\(\) was called", con))
    r["watchdog"] = len(re.findall(r"task_wdt: Task watchdog got triggered", con))
    r["resets_seen"] = len(re.findall(r"rst:0x", con))
    psum = [ln for ln in peers.splitlines() if " summary " in ln]  # the final one when the runner stopped the peers
    if psum:
        r.update({"peer_" + k: v for k, v in kv(psum[-1]).items() if k != "t"})
    hsum = [ln for ln in hot.splitlines() if " summary " in ln]
    if hsum:
        r.update({"hotspot_" + k: v for k, v in kv(hsum[-1]).items() if k != "t"})
    return r


def main():
    p = argparse.ArgumentParser()
    p.add_argument("dirs", nargs="+")
    p.add_argument("--csv")
    a = p.parse_args()
    rows = [summarise(d) for d in a.dirs]
    for r in rows:
        print(f"== {r['run']}")
        print("   " + " ".join(f"{k}={v}" for k, v in r.items() if k != "run" and v not in (None, "")))
    if a.csv:
        keys = []
        for r in rows:
            keys += [k for k in r if k not in keys]
        with open(a.csv, "w", newline="") as f:
            w = csv.DictWriter(f, keys)
            w.writeheader()
            w.writerows(rows)
    return 0


if __name__ == "__main__":
    sys.exit(main())
