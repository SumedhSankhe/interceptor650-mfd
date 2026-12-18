"""Session-drift figures for a timing capture the verifier rejects because of a cut USB line.

    tolerant_drift.py CAPTURE [CAPTURE ...]

Prints, per capture, the number of cut bench lines and the full-panel `refresh_us` count, median, p95
(nearest rank) and maximum per face. A full refresh is attributed to the face of the preceding bench line.
Used only for the reported (not gated) drift check in docs/verification/display/draw-buffers.md.
"""
import json
import re
import statistics
import sys

from summarize import nearest_rank


def drift(path):
    design, cut, faces = None, 0, {0: [], 1: [], 2: []}
    with open(path, encoding="utf-8", errors="replace") as capture:
        for line in capture:
            bench = re.search(r"bench: tick=\d+ design=(\d)", line)
            if bench:
                design = int(bench.group(1))
                cut += " labels=" not in line
            full = re.search(r"refresh_ms=\d+ pixels=217156 refresh_us=(\d+)", line)
            if full and design is not None:
                faces[design].append(int(full.group(1)))
    return {"capture": path.replace("\\", "/").rsplit("/", 1)[-1], "cut_bench_lines": cut,
            "refresh_us": {str(d): {"n": len(v), "median": statistics.median(v), "p95": nearest_rank(v, 95),
                                    "max": max(v)} for d, v in faces.items() if v}}


if __name__ == "__main__":
    print(json.dumps([drift(p) for p in sys.argv[1:]], indent=1))
