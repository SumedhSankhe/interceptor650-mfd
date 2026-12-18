"""Summarise draw-buffer study console logs (docs/evidence/2026-11-30-psram-study/*.txt).

    python firmware/virtual/psram_study_summary.py docs/evidence/2026-11-30-psram-study

Prints one Markdown row per configuration: draw-buffer allocation, flush sources, driver staging,
DMA-capable heap at the end, endurance heap range and median LVGL refresh per face. Refresh times
come from the emulator and are not timing-faithful (docs/verification/build/virtual.md).
"""
import re
import statistics
import sys
from pathlib import Path


def kv(line):
    return {k: v for k, v in re.findall(r"(\w+)=(\S+)", line)}


def summarise(path):
    text = path.read_text(encoding="utf-8", errors="replace")
    faults = len(re.findall(r"Guru Meditation|assert failed|abort\(\) was called|Task watchdog got triggered"
                            r"|DMA TX underflow detected|ESP_ERROR_CHECK failed", text))
    buf_line = re.search(r"draw buffers: (.*)", text)
    flush_lines = [l for l in text.splitlines() if " flush: flushes=" in l]
    if not buf_line or not flush_lines:
        return {"name": path.stem, "faults": faults, "error": "no buffer or flush report"}
    bufs = kv(buf_line.group(1))
    flush = kv(flush_lines[-1])
    ticks, refresh = [], {0: [], 1: [], 2: []}
    lines = text.splitlines()
    for i, line in enumerate(lines):
        if " bench: tick=" in line:
            ticks.append(kv(line.split(" labels=")[0]))
        m = re.search(r"refresh_ms=(\d+) pixels=(\d+)", line)
        if m and ticks and int(m.group(2)) == 466 * 466:
            refresh[int(ticks[-1]["design"])].append(int(m.group(1)))
    if not ticks:
        return {"name": path.stem, "faults": faults, "error": "no endurance ticks"}
    free = [int(t["free"]) for t in ticks]
    return {
        "name": path.stem,
        "rows": bufs["rows"], "count": bufs["count"], "where": bufs["where"], "tx": bufs["psram_tx"],
        "internal_used": int(bufs["internal_used"]),
        "ticks": len(ticks), "faults": faults,
        "flushes": int(flush["flushes"]), "from_bufs": int(flush["buf1"]) + int(flush["buf2"]),
        "max_buf_bytes": int(flush["max_buf_bytes"]), "tx_psram": int(flush["tx_psram"]),
        "staged": int(flush["staged"]), "stage_max": int(flush["stage_max"]),
        "dma_free": int(flush["dma_free"]), "dma_largest": int(flush["dma_largest"]),
        "dma_largest_min": int(flush["dma_largest_min"]),
        "free_min": min(free), "free_max": max(free), "low_water": min(int(t["min"]) for t in ticks),
        "largest_min": min(int(t["largest"]) for t in ticks),
        "psram_min": min(int(t["psram"]) for t in ticks),
        "refresh": "/".join(str(statistics.median(refresh[d])) if refresh[d] else "-" for d in range(3)),
    }


def main(directory):
    cols = ["name", "rows", "count", "where", "tx", "internal_used", "ticks", "faults", "flushes", "from_bufs",
            "max_buf_bytes", "tx_psram", "staged", "stage_max", "dma_free", "dma_largest", "dma_largest_min", "free_min", "free_max",
            "low_water", "largest_min", "psram_min", "refresh"]
    print("| " + " | ".join(cols) + " |")
    print("|" + "---|" * len(cols))
    for path in sorted(Path(directory).glob("*.txt")):
        row = summarise(path)
        print("| " + " | ".join(str(row.get(c, row.get("error", "-"))) for c in cols) + " |")


if __name__ == "__main__":
    main(sys.argv[1])
