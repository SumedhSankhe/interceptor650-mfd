# Project microsite

A framework-free static site (HTML, CSS and JavaScript) that presents the project publicly, as a technology demonstration. It has two pages: a short front page that shows the display moving and makes three claims, and a detail page for a viewer who wants more. The intended address is https://sumedhsankhe.github.io/interceptor650-mfd/. It summarises the repository; the documents it links to remain authoritative.

## Contents

| Path | Purpose |
|---|---|
| `index.html` | Front page: the display playing the startup animation and then a ride, four ride clips, three facts and one way onward |
| `how-it-works.html` | Detail page: architecture, hardware, simulator, gallery and next milestones |
| `assets/css/site.css` | Styles. Colour tokens, theme attributes, container and breakpoint follow the [portfolio](https://github.com/SumedhSankhe/sumedhsankhe.github.io) stylesheet |
| `assets/fonts/` | Self-hosted Fredoka (display) and Nunito (body) latin variable subsets from Fontsource 5.3.0, with their SIL Open Font License 1.1 texts |
| `assets/js/site.js` | Theme, colourblind mode, mobile menu, section highlighting, fade-in, image lightbox, and the moving pictures on the front page |
| `viewer.html` | Ride log viewer: reads the board's `LOGnnnnn.TXT` and `.IMU` files in the browser and plots them. Nothing is uploaded |
| `assets/js/viewer.js` | Parsing, ride grouping, summary table and plots for `viewer.html` |
| `assets/js/demo.js` | Viewer for `data/demo.json`; it does not compute telemetry |
| `assets/vendor/uplot/` | uPlot 1.6.32 (MIT) for the viewer's charts; LICENSE in the same directory, entry in `NOTICE` |
| `data/demo.json` | Generated frames for the interactive demonstration |
| `tools/export_demo.py` | Generates `data/demo.json` from the existing simulator |
| `tools/build_site.py` | Assembles the deployable site and checks links and simulated-data labels |
| `tools/check_browser.js` | Browser checks across themes and viewports; optional review screenshots |
| `screenshots/` | Review captures from `check_browser.js`; not deployed |

Repository media (evidence photographs and the startup animation preview) is copied into the site at build time by `build_site.py` (`ASSETS`), so they exist once in the repository.

The ride clips in `assets/ride-replays/` are drawn by the firmware's own display code (`tools/render`, LVGL on the host), not the browser renderer. Navigation, Telemetry and Speed and RPM replay five minutes of the 2026-12-03 ride log at 15x, decoded with the firmware's pod-frame decoder; Telemetry steps through its three pages. The Radar clip is driven by the simulator's synthetic motion (`firmware/test/radar_sim.hpp`), because no ride log has radar data from a bike. Clip posters are still frames from the videos. `assets/img/startup-still.jpg` is the last frame of the startup animation, shown in its place when the viewer asks for reduced motion.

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

It checks all three pages (the front page, the detail page and the ride log viewer) in eight theme and viewport combinations (light, dark, colourblind and system preference; 1440, 820, 390 and 320 px wide) for horizontal overflow, console errors, failed or external requests, image decoding, the skip link, the mobile menu and the preference toggles. On the front page it also checks the content rules below that a script can check: three sections, five clips in the palette of the theme, three plain facts with no links, no dates or generation names in the copy, and nothing moving by itself under reduced motion. On the detail page it also checks the simulated-data labels, the keyboard-operated timeline slider and the lightbox.

## Deployment

[`.github/workflows/pages.yml`](../.github/workflows/pages.yml) runs the export check, build and browser checks on pull requests and pushes to `main` that touch the site, simulator, portable headers, evidence, `docs/media` or Gen 3 ride replay assets. It deploys only when started manually on `main` (Actions → Project microsite → Run workflow), and only after the repository's Pages source is set to GitHub Actions. Both steps are owner decisions; nothing deploys automatically.

## Content rules

The site is a demonstration. Its job is to show the thing working and leave the viewer wanting to know more; the repository is where they find out.

**Front page**

- Motion first. The display in the hero does what the board does at power-on: the startup animation, the ribbon-away hand-off with the firmware's own strip count, timing and easing, and then a ride, and the ride clips play while they are on screen. With reduced motion nothing moves by itself and every clip keeps its controls.
- Three sections and no more: the hero, the ride clips, and three facts with one button onward. A new idea replaces something; it is not added below.
- Say what the display does in plain, specific words: concrete nouns and ordinary sentences, not slogans. The facts are not links. A viewer who wants more uses the button to the detail page, which links on to the repository.
- No dates, no internal names such as generation numbers, no status reports and no lists of what is unfinished. Those belong in `docs/PROJECT_STATE.md`.
- Every statement must be true. Do not caption a render as a photograph of the panel, and do not claim a feature the firmware does not have. Leaving something out is fine; stating something false is not.

**Detail page**

- Do not link to individual repository documents (decision records, verification records, design notes). The page links to the repository itself, the firmware downloads, and the licence and attribution files, and nothing deeper.
- It answers "how does it work" for a viewer who asked. Keep it descriptive: what each part is and does, not when it was last tested.
- Figures come from the verification records. Quote the number without rounding it into a stronger claim; the record carries its date and conditions.
- The simulator replays synthetic data and says so. `build_site.py` and `check_browser.js` enforce that label.

**Both pages**

- Keep identifiers, VINs, credentials, device names and location metadata out of the site. Photographs must be cropped and re-encoded without EXIF data before they are committed.
- Do not add analytics, cookies, third-party scripts or externally hosted fonts. Fonts are self-hosted under `assets/fonts/` with their licences; keep any new font openly licensed and local. The site shares an origin with the portfolio and reuses its `theme` and `colorblindMode` localStorage keys so preferences carry across; it does not read or set the portfolio's analytics consent.
- The footer keeps the line that the project is independent and not affiliated with Royal Enfield.
- When the project changes materially, update the affected page here, not the root README.
