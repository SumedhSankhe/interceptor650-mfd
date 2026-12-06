# Project microsite

A framework-free static site (HTML, CSS and JavaScript) that presents the project publicly. The intended address is https://sumedhsankhe.github.io/interceptor650-mfd/. It summarises the repository; the documents it links to remain authoritative.

## Contents

| Path | Purpose |
|---|---|
| `index.html` | Single page: overview, Gen 3 ride replays, gallery, simulator, hardware, architecture and next milestones |
| `assets/css/site.css` | Styles. Colour tokens, theme attributes, container and breakpoint follow the [portfolio](https://github.com/SumedhSankhe/sumedhsankhe.github.io) stylesheet |
| `assets/fonts/` | Self-hosted Fredoka (display) and Nunito (body) latin variable subsets from Fontsource 5.3.0, with their SIL Open Font License 1.1 texts |
| `assets/js/site.js` | Theme, colourblind mode, mobile menu, section highlighting, fade-in and image lightbox |
| `assets/js/demo.js` | Viewer for `data/demo.json`; it does not compute telemetry |
| `data/demo.json` | Generated frames for the interactive demonstration |
| `tools/export_demo.py` | Generates `data/demo.json` from the existing simulator |
| `tools/build_site.py` | Assembles the deployable site and checks links and simulated-data labels |
| `tools/check_browser.js` | Browser checks across themes and viewports; optional review screenshots |
| `screenshots/` | Review captures from `check_browser.js`; not deployed |

Repository media (evidence photographs, renderer screenshots, selected Gen 3 ride replays and the startup animation preview) is copied into the site at build time by `build_site.py` (`ASSETS`), so they exist once in the repository.

The Gen 3 ride replays use recorded data and the browser renderer. The December 3 ride used Gen 2 firmware. Clip posters are still frames from the videos. `assets/img/startup-still.jpg` is the last frame of the startup animation, shown in its place when the viewer asks for reduced motion.

## Simulator demonstration data

The demonstration replays the deterministic 18-step ride timeline of the host simulator. `export_demo.py` runs `simulator/fixture.cpp` for every step and display mode, renders each snapshot with `simulator/render.py` (Phase 1 baseline) and `simulator/design_gallery/render_designs.py` (Cool minimalist, Warm minimalist and Instrument-inspired, day and night), deduplicates the SVG frames and writes them with the runtime diagnostics. Step names come from `simulator/index.html`. Every frame carries the renderer's own mock or synthetic-data label, and the page states that all values are simulated.

Regenerate after changing the runtime fixture, renderers, faces or step names:

```sh
# build the fixture as described in simulator/README.md, then from the repository root
python site/tools/export_demo.py
python site/tools/export_demo.py --check   # what CI runs
```

## Build and preview

The site uses only relative paths so it works under the `/interceptor650-mfd/` project path. Preview it under the same path:

```sh
python site/tools/build_site.py
python -m http.server 8411 --bind 127.0.0.1 --directory build/site
# open http://127.0.0.1:8411/interceptor650-mfd/
```

`build_site.py` fails on a missing local file, a root-relative path, a missing in-page anchor, a GitHub `blob/main` link to a file that does not exist in this checkout, or an unlabelled demo frame. Add `--external` to request every external URL once.

With the preview running, and the simulator's browser dependencies installed (`cd simulator && npm ci && npx playwright install chromium`):

```sh
node site/tools/check_browser.js --base http://127.0.0.1:8411/interceptor650-mfd/ --screenshots site/screenshots
```

It checks eight theme and viewport combinations (light, dark, colourblind and system preference; 1440, 820, 390 and 320 px wide) for horizontal overflow, console errors, failed or external requests, image decoding, simulated-data labels, the skip link, the keyboard-operated timeline slider, the mobile menu, the preference toggles and the lightbox.

## Deployment

[`.github/workflows/pages.yml`](../.github/workflows/pages.yml) runs the export check, build and browser checks on pull requests and pushes to `main` that touch the site, simulator, portable headers, evidence, `docs/media` or Gen 3 ride replay assets. It deploys only when started manually on `main` (Actions → Project microsite → Run workflow), and only after the repository's Pages source is set to GitHub Actions. Both steps are owner decisions; nothing deploys automatically.

## Content rules

- Keep the copy short; the linked documents carry the detail. Mark anything not yet verified or implemented with an asterisk (`.mark`, with its visually hidden text) and keep the section's footnote. State plainly wherever mock data appears that it is simulated.
- Take figures from the verification records with their dates. Do not round them into stronger claims, and do not invent values.
- Keep identifiers, VINs, credentials, device names and location metadata out of the site. Photographs must be cropped and re-encoded without EXIF data before they are committed.
- Do not add analytics, cookies, third-party scripts or externally hosted fonts. Fonts are self-hosted under `assets/fonts/` with their licences; keep any new font openly licensed and local. The site shares an origin with the portfolio and reuses its `theme` and `colorblindMode` localStorage keys so preferences carry across; it does not read or set the portfolio's analytics consent.
- When the project state changes materially, update the affected sections here with the dated records, not in the root README.
