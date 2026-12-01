"""Export the integrated ride timeline as static frames for the project microsite.

The microsite cannot run the C++ fixture or the loopback simulator server, so this tool
replays the existing deterministic timeline once and stores the outputs of the existing
renderers. It does not model telemetry itself: every value comes from
``simulator/fixture.cpp`` through ``simulator/render.py`` and
``simulator/design_gallery/render_designs.py``.

Build the fixture first (see simulator/README.md), then run from the repository root:

    python site/tools/export_demo.py            # write site/data/demo.json
    python site/tools/export_demo.py --check    # fail if site/data/demo.json is out of date
"""

import argparse
import html
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SIMULATOR = ROOT / "simulator"
OUTPUT = ROOT / "site" / "data" / "demo.json"

sys.path.insert(0, str(SIMULATOR))
sys.path.insert(0, str(SIMULATOR / "design_gallery"))

from render import FIXTURE, MODES, NAV_STATES, render_snapshot, runtime_snapshot  # noqa: E402
from render_designs import DESIGNS, render_design  # noqa: E402

STEPS = 18
# The three faces the owner reviewed on the physical panel, plus the Phase 1 baseline renderer.
FACES = (
    ("simulator", "Phase 1 simulator", None),
    ("minimal", DESIGNS["minimal"], "minimal"),
    ("warm", DESIGNS["warm"], "warm"),
    ("instrument", DESIGNS["instrument"], "instrument"),
)
APPEARANCES = ("day", "night")


def step_titles():
    """Reuse the step names shown by the desktop simulator controls."""
    page = (SIMULATOR / "index.html").read_text(encoding="utf-8")
    select = re.search(r'<select id="step">(.*?)</select>', page, re.S)
    if not select:
        raise SystemExit("Could not find the replay step selector in simulator/index.html")
    titles = {}
    for value, label in re.findall(r'<option value="(\d+)">\d+ · ([^<]+)</option>', select.group(1)):
        titles[int(value)] = html.unescape(label.strip())
    if sorted(titles) != list(range(STEPS)):
        raise SystemExit(f"Expected {STEPS} replay steps, found {sorted(titles)}")
    return titles


def export():
    if not FIXTURE.is_file():
        raise SystemExit("Build the C++ fixture first; see simulator/README.md")
    titles = step_titles()
    pool, index = [], {}

    def intern(svg):
        if svg not in index:
            index[svg] = len(pool)
            pool.append(svg)
        return index[svg]

    frames = {face: {appearance: {mode: [] for mode in MODES} for appearance in APPEARANCES}
              for face, _, _ in FACES}
    steps = []
    for step in range(STEPS):
        snapshots = {mode: runtime_snapshot(mode=mode, replay="timeline", step=step) for mode in MODES}
        def runtime_state(data):
            # The settings record differs by design: telemetry is the default display mode, so
            # selecting it reports "defaults" while other modes report a restored record.
            return {key: value for key, value in data["diagnostics"].items() if key != "settings"}

        diagnostics = runtime_state(snapshots["hybrid"])
        for mode, data in snapshots.items():
            # The display mode only selects the projection; the replayed runtime must be identical.
            if runtime_state(data) != diagnostics or data["telemetry"] != snapshots["hybrid"]["telemetry"]:
                raise SystemExit(f"Step {step}: runtime state differs between display modes")
            for face, _, design in FACES:
                for appearance in APPEARANCES:
                    if design is None:
                        svg = render_snapshot(data)  # The baseline renderer has a single appearance.
                    else:
                        svg = render_design(data, design, appearance)
                    frames[face][appearance][mode].append(intern(svg))
        hybrid = snapshots["hybrid"]
        navigation = hybrid["navigation"]
        steps.append({
            "step": step,
            "title": titles[step],
            "telemetry": [{"name": name, **reading} for name, reading in
                          zip(("Oil temperature", "Intake air temperature", "Voltage"), hybrid["telemetry"])],
            "navigation": {"state": NAV_STATES[navigation["state"]],
                           "display_distance": navigation["display_distance"],
                           "exit_number": navigation["exit_number"]},
            "diagnostics": diagnostics,
        })

    return {
        "schema": 1,
        "notice": ("Simulated data. Deterministic replay of the host runtime fixture with mock "
                   "telemetry; not measured on a motorcycle."),
        "sources": {
            "runtime": "simulator/fixture.cpp",
            "baseline_renderer": "simulator/render.py",
            "faces": "simulator/design_gallery/render_designs.py",
            "step_titles": "simulator/index.html",
            "exporter": "site/tools/export_demo.py",
        },
        "modes": list(MODES),
        "appearances": list(APPEARANCES),
        "faces": [{"id": face, "name": name} for face, name, _ in FACES],
        "steps": steps,
        "frames": frames,
        "svgs": pool,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true", help="compare with the committed export")
    args = parser.parse_args()
    text = json.dumps(export(), ensure_ascii=False, separators=(",", ":"), sort_keys=True) + "\n"
    if args.check:
        current = OUTPUT.read_text(encoding="utf-8") if OUTPUT.is_file() else ""
        if current != text:
            raise SystemExit(f"{OUTPUT.relative_to(ROOT)} is out of date; run site/tools/export_demo.py")
        print(f"{OUTPUT.relative_to(ROOT)} is current")
        return
    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    OUTPUT.write_text(text, encoding="utf-8", newline="\n")
    data = json.loads(text)
    print(f"Wrote {OUTPUT.relative_to(ROOT)}: {len(data['steps'])} steps, "
          f"{len(data['svgs'])} unique frames, {len(text.encode()):,} bytes")


if __name__ == "__main__":
    main()
