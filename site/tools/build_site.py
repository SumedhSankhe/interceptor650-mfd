"""Assemble and validate the static project microsite.

Copies ``site/`` (without its tooling) and the repository images it references into an
output directory, then checks the result:

* every local ``href``/``src`` resolves to a file in the output, and no path is root-relative,
  so the site works under https://<user>.github.io/interceptor650-mfd/;
* every in-page ``#fragment`` exists;
* every link to a repository document on GitHub names a file that exists on this checkout;
* every exported demo frame is labelled as simulated or mock data.

Run from the repository root (standard library only):

    python site/tools/build_site.py                 # build into build/site/interceptor650-mfd
    python -m http.server 8000 --bind 127.0.0.1 --directory build/site
    # open http://127.0.0.1:8000/interceptor650-mfd/ (same base path as GitHub Pages)

Pass ``--external`` to also request each external URL once (network access required).
"""

import argparse
import json
import re
import shutil
import sys
import time
import urllib.error
import urllib.request
from html.parser import HTMLParser
from pathlib import Path
from urllib.parse import unquote, urlsplit

ROOT = Path(__file__).resolve().parents[2]
SITE = ROOT / "site"
DEFAULT_OUTPUT = ROOT / "build" / "site" / "interceptor650-mfd"
REPOSITORY = "https://github.com/SumedhSankhe/interceptor650-mfd"
# The deployed address of this site (canonical and Open Graph URLs). These are checked against
# the built files rather than requested, because they exist only after deployment.
SELF = "https://sumedhsankhe.github.io/interceptor650-mfd/"

# Site path -> repository path. Source media stays in one place in the repository and is copied
# only into the deployed artifact.
ASSETS = {
    "assets/ride-replays/day/05-hybrid.mp4": "docs/research/mfd-hmi-gen3/ride-demos/day/05-hybrid.mp4",
    "assets/ride-replays/day/01-health.mp4": "docs/research/mfd-hmi-gen3/ride-demos/day/01-health.mp4",
    "assets/ride-replays/day/06-navigation.mp4": "docs/research/mfd-hmi-gen3/ride-demos/day/06-navigation.mp4",
    "assets/ride-replays/day/04-speed-rpm.mp4": "docs/research/mfd-hmi-gen3/ride-demos/day/04-speed-rpm.mp4",
    "assets/ride-replays/night/05-hybrid.mp4": "docs/research/mfd-hmi-gen3/ride-demos/night/05-hybrid.mp4",
    "assets/ride-replays/night/01-health.mp4": "docs/research/mfd-hmi-gen3/ride-demos/night/01-health.mp4",
    "assets/ride-replays/night/06-navigation.mp4": "docs/research/mfd-hmi-gen3/ride-demos/night/06-navigation.mp4",
    "assets/ride-replays/night/04-speed-rpm.mp4": "docs/research/mfd-hmi-gen3/ride-demos/night/04-speed-rpm.mp4",
    "assets/img/startup-animation.gif": "docs/media/startup-animation.gif",
    "assets/evidence/board-component-side.jpg": "docs/evidence/waveshare-board/board-component-side.jpg",
    "assets/evidence/tripper-navigation-bench.jpg": "docs/evidence/2026-11-28/tripper-navigation-bench.jpg",
    "assets/evidence/ecu-dual-connectors.jpg": "docs/evidence/2026-11-28/ecu-dual-connectors.jpg",
    "assets/evidence/diagnostic-connector-face.jpg": "docs/evidence/2026-11-28/diagnostic-connector-face.jpg",
    "assets/renders/gallery-active-hybrid.png": "simulator/design_gallery/screenshots/active-hybrid.png",
    "assets/renders/gallery-combined-degraded.png": "simulator/design_gallery/screenshots/combined-degraded.png",
    "assets/renders/runtime-degraded.png": "simulator/screenshots/phase-1d/runtime-degraded.png",
}
EXCLUDED = {"tools", "screenshots", "README.md"}
SIMULATED_MARKERS = ("synthetic data", "MOCK ONLY")


class Links(HTMLParser):
    def __init__(self):
        super().__init__(convert_charrefs=True)
        self.references, self.ids = [], set()

    def handle_starttag(self, tag, attrs):
        attrs = dict(attrs)
        if "id" in attrs:
            self.ids.add(attrs["id"])
        for name in ("href", "src", "poster", "data-night-src", "data-night-poster"):
            if attrs.get(name):
                self.references.append((tag, name, attrs[name]))
        if attrs.get("srcset"):
            for candidate in attrs["srcset"].split(","):
                self.references.append((tag, "srcset", candidate.strip().split(" ")[0]))


def build(output):
    if output.exists():
        shutil.rmtree(output)
    shutil.copytree(SITE, output, ignore=lambda folder, names: [n for n in names
                    if Path(folder) == SITE and n in EXCLUDED])
    for target, source in ASSETS.items():
        destination = output / target
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ROOT / source, destination)


def check(output, external):
    errors, urls = [], set()
    for page in sorted(output.rglob("*.html")):
        parser = Links()
        text = page.read_text(encoding="utf-8")
        parser.feed(text)
        name = page.relative_to(output).as_posix()
        for value in re_self_urls(text):
            local = output / unquote(value[len(SELF):])
            if local.is_dir() or not value[len(SELF):]:
                local = local / "index.html"
            if not local.is_file():
                errors.append(f"{name}: deployed URL has no built file: {value}")
        for tag, attribute, value in parser.references:
            parts = urlsplit(value)
            if parts.scheme in ("http", "https"):
                if not value.startswith(SELF):
                    urls.add(value)
                if value.startswith(REPOSITORY + "/blob/main/") or value.startswith(REPOSITORY + "/tree/main/"):
                    path = unquote(parts.path.split("/main/", 1)[1])
                    if not (ROOT / path).exists():
                        errors.append(f"{name}: repository path does not exist: {path}")
                continue
            if parts.scheme in ("mailto", "data"):
                continue
            if parts.scheme or value.startswith("//"):
                errors.append(f"{name}: unexpected scheme in {attribute}={value!r}")
                continue
            if value.startswith("/"):
                errors.append(f"{name}: root-relative path breaks the project base path: {value!r}")
                continue
            if parts.path:
                target = (page.parent / unquote(parts.path)).resolve()
                if target.is_dir():
                    target = target / "index.html"
                if not target.is_file() or output.resolve() not in target.parents:
                    errors.append(f"{name}: missing local file for {attribute}={value!r}")
            elif parts.fragment and parts.fragment not in parser.ids:
                errors.append(f"{name}: missing in-page anchor #{parts.fragment}")

    demo = json.loads((output / "data" / "demo.json").read_text(encoding="utf-8"))
    unlabelled = [i for i, svg in enumerate(demo["svgs"]) if not any(m in svg for m in SIMULATED_MARKERS)]
    if unlabelled:
        errors.append(f"data/demo.json: frames without a simulated-data label: {unlabelled[:10]}")
    if "Simulated data" not in demo["notice"]:
        errors.append("data/demo.json: notice must state that the data is simulated")
    for step in demo["steps"]:
        for reading in step["telemetry"]:
            if reading["value"] is not None and reading["quality"] not in ("SIMULATED", "VALID"):
                errors.append(f"data/demo.json: step {step['step']} has unexpected quality {reading['quality']}")

    if external:
        for url in sorted(urls):
            status = request_status(url)
            if isinstance(status, str):
                errors.append(f"external link failed: {url} ({status})")
            elif status >= 400:
                errors.append(f"external link returned {status}: {url}")
    return errors, len(urls)


def re_self_urls(text):
    """Deployed-site URLs in attribute values, including meta content and JSON-LD."""
    return sorted(set(re.findall(re.escape(SELF) + r'[^"\s<>]*', text)))


def request_status(url, attempts=4):
    """GET a URL; retry rate limiting and transient server errors with backoff."""
    for attempt in range(attempts):
        request = urllib.request.Request(url, method="GET", headers={"User-Agent": "site-link-check"})
        try:
            with urllib.request.urlopen(request, timeout=20) as response:
                status = response.status
        except urllib.error.HTTPError as error:
            status = error.code
        except (urllib.error.URLError, TimeoutError) as error:
            status = str(error)
        if status not in (429, 502, 503, 504) or attempt == attempts - 1:
            return status
        time.sleep(2 * (attempt + 1))
    return status


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    parser.add_argument("--external", action="store_true", help="also request each external URL")
    args = parser.parse_args()
    output = args.output.resolve()
    build(output)
    errors, external = check(output, args.external)
    if errors:
        print("\n".join(errors), file=sys.stderr)
        raise SystemExit(f"{len(errors)} site check(s) failed")
    files = sum(1 for item in output.rglob("*") if item.is_file())
    checked = "checked" if args.external else "not requested"
    print(f"Built {output} ({files} files); local links valid; {external} external URLs {checked}")


if __name__ == "__main__":
    main()
