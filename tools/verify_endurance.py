"""Verify fault labels and continuity, and export only dashboard measurement fields."""
import argparse
import csv
import re
from pathlib import Path

DESIGN_LABELS = ("MOCK / COOL", "MOCK / WARM", "MOCK / INSTRUMENT")
# Rider clock: hours and minutes only, or the unavailable placeholder. 12-hour blocks add AM/PM.
CLOCK_24 = re.compile(r"^(--:--|([01]\d|2[0-3]):[0-5]\d)$")
CLOCK_12 = re.compile(r"^(--:--|(1[0-2]|[1-9]):[0-5]\d (AM|PM))$")


def verify_labels(row):
    tick = row["tick"]
    scene = tick % 22
    mode = row["mode"]
    labels = row["labels"].split("|")[1:]
    # The clock is created first and the mock/design label last; restore the earlier
    # header-first order for the content checks below.
    clock, design = labels[0], labels[-1]
    if not (CLOCK_12 if (tick // 22) % 2 else CLOCK_24).match(clock):
        raise ValueError(f"tick {tick}: clock {clock!r}")
    if design != DESIGN_LABELS[row["design"]]:
        raise ValueError(f"tick {tick}: design label {design!r}")
    if row["layout"]:
        raise ValueError(f"tick {tick}: {row['layout']} clock layout conflicts")
    labels = [design, *labels[1:-1]]
    if scene < 18:
        return
    if mode != 1:
        fields = ["oil temp", "voltage"]
        if mode == 0:
            fields.append("intake")
        for field in fields:
            index = [text.lower() for text in labels].index(field)
            value, quality = labels[index + 1:index + 3]
            unavailable = {18: "stale", 20: "missing"}.get(scene)
            if scene == 19 and field == "oil temp":
                unavailable = "unsupported"
            if unavailable:
                if (value, quality) != ("—", unavailable):
                    raise ValueError(f"tick {tick}: {field} {value} {quality}")
            elif not re.match(r"^\d", value) or "mock" not in quality:
                raise ValueError(f"tick {tick}: valid control {field} {value} {quality}")
    if mode != 0:
        # Navigation starts immediately below the face header. Verify all its
        # labels, including removal of the previous exit number and distance.
        nav = labels[1:labels.index("OIL TEMP") if mode == 2 else -1]
        if scene == 21:
            expected = ["No guidance", "Guidance expired"]
        else:
            distance = "1.5 mi" if (tick // 22) % 2 else "2.4 km"
            expected = ["2", distance, "Roundabout / Exit 2"]
        if nav != expected:
            raise ValueError(f"tick {tick}: {nav}")


FULL_PANEL = 466 * 466


def read_run(path, partial_stress=False):
    """With partial_stress, the draw-buffer study's narrow-area workload (MFD_PARTIAL_STRESS or
    MFD_FLUSH_TRACE) adds small refreshes between ticks. They are kept in each row's
    partial_ms list instead of being rejected; every tick still needs exactly one full refresh."""
    rows = []
    text = path.read_text(encoding="utf-8", errors="replace")
    if partial_stress and not text.endswith("\n"):
        # A timed capture can stop mid-line; drop the cut line rather than misread a partial field.
        text = text[:text.rfind("\n") + 1]
    if re.search(r"Guru Meditation|assert failed|abort\(\) was called|Task watchdog got triggered"
                 r"|DMA TX underflow detected|ESP_ERROR_CHECK failed", text, re.I):
        raise ValueError("Firmware fault in capture")
    if text.count("first dashboard refresh:") != 1:
        raise ValueError("Expected exactly one dashboard boot")
    for line in text.splitlines():
        if " bench: tick=" in line:
            fields, labels = line.split("bench: ")[1].split(" labels=")
            row = {key: int(value) for key, value in (item.split("=") for item in fields.split())}
            if row["tick"] != len(rows) or rows and row["us"] <= rows[-1]["us"]:
                raise ValueError("Missing tick, reset or nonmonotonic device clock")
            if rows and row["reset"] != rows[0]["reset"]:
                raise ValueError("Reset reason changed during capture")
            expected_view = ((row["tick"] // 22) % 3, (row["tick"] // 66) % 3)
            if (row["design"], row["mode"]) != expected_view:
                raise ValueError(f"Wrong view for tick {row['tick']}")
            row["labels"] = labels
            verify_labels(row)
            rows.append(row)
        elif rows and (refresh := re.search(r"refresh_ms=(\d+) pixels=(\d+)", line)):
            us = re.search(r"refresh_us=(\d+)", line)
            if partial_stress and int(refresh.group(2)) < FULL_PANEL:
                rows[-1].setdefault("partial_ms", []).append(int(refresh.group(1)))
                if us:
                    rows[-1].setdefault("partial_us", []).append(int(us.group(1)))
                continue
            if "refresh_ms" in rows[-1]:
                raise ValueError("Unexpected second refresh for tick")
            rows[-1]["refresh_ms"], rows[-1]["pixels"] = map(int, refresh.groups())
            if us:
                rows[-1]["refresh_us"] = int(us.group(1))
    # A timed serial capture may end between render and flush.
    if rows and "refresh_ms" not in rows[-1]:
        rows.pop()
    if not rows or rows[-1]["us"] - rows[0]["us"] < 600_000_000:
        raise ValueError("Less than ten continuous minutes")
    if any(row.get("pixels") != FULL_PANEL for row in rows):
        raise ValueError("Missing complete display refresh")
    covered = {(r["design"], r["mode"], r["tick"] % 22) for r in rows}
    if not all((d, m, s) in covered for d in range(3) for m in range(3) for s in range(18, 22)):
        raise ValueError("Incomplete fixture matrix")
    return rows


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("csv", type=Path)
    parser.add_argument("--partial-stress", action="store_true",
                        help="accept the draw-buffer study's small refreshes between ticks")
    args = parser.parse_args()
    samples = read_run(args.capture, args.partial_stress)
    for row in samples:
        partial = row.pop("partial_ms", [])
        row.pop("partial_us", None)
        if args.partial_stress:
            row["partial_count"] = len(partial)
    with args.csv.open("w", newline="", encoding="utf-8") as out:
        writer = csv.DictWriter(out, fieldnames=samples[0].keys(), lineterminator="\n")
        writer.writeheader()
        writer.writerows(samples)
    print(f"{len(samples)} consecutive refreshed views, {(samples[-1]['us']-samples[0]['us']) / 1e6:.3f} s")
