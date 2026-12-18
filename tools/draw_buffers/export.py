"""Export numeric evidence for the draw-buffer qualification (docs/verification/display/draw-buffers.md).

    export.py RUNS_DIR OUTPUT_DIR

Writes summaries.json (every capture in RUNS_DIR summarized with summarize.py: numeric fields, no label
text, no host data) and judge.json (judge.py over every configuration). Raw serial captures and binaries
stay private. Radio captures (*.jsonl) are not exported here; their existing exporters apply.
"""
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from judge import judge  # noqa: E402
from matrix import CONFIGS  # noqa: E402
from summarize import summarize, summarize_dual  # noqa: E402


def main():
    runs, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    summaries = {}
    for path in sorted(runs.glob("*.log")):
        name = path.stem
        if "-boot" in name:
            summaries[name] = summarize(path, False, True)
        elif name.startswith("dual-"):
            summaries[name] = summarize_dual(path)
        else:
            partial = "-O" not in name and "-I" not in name and not name.startswith("restore")
            summaries[name] = summarize(path, partial, name.startswith("restore") or name.endswith("-touch"))
    (out / "summaries.json").write_text(json.dumps(summaries, indent=1) + "\n", encoding="utf-8")
    verdicts = [judge(runs, config) for config in CONFIGS]
    (out / "judge.json").write_text(json.dumps(verdicts, indent=1) + "\n", encoding="utf-8")
    print("%d summaries, %d verdicts" % (len(summaries), len(verdicts)))


if __name__ == "__main__":
    main()
