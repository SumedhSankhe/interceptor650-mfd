"use strict";

// Rider-clock placement study: render the candidate top-center clock in each face and
// mode, then check circular clipping and overlap with telemetry, navigation and warnings.
// Optional contact sheets are written to CLOCK_SCREENSHOTS. Candidate only; not a final layout.
const assert = require("node:assert/strict");
const { spawn } = require("node:child_process");
const { once } = require("node:events");
const { mkdir } = require("node:fs/promises");
const path = require("node:path");
const { createInterface } = require("node:readline");
const { chromium } = require("@playwright/test");

const faces = { minimal: "Cool minimalist", warm: "Warm minimalist", instrument: "Instrument-inspired" };
const variants = ["production", "diagnostic"];
// 2026-11-30 Pacific standard time. 12:58 PM is a wide 12-hour value.
const times = {
  "12h-wide": { time: 1796072280, hour: "12", text: "12:58 PM" },
  "24h-evening": { time: 1796108280, hour: "24", text: "22:58" },
  unknown: { time: "none", hour: "24", text: "--:--" },
  unverified: { time: 1796072280, hour: "24", text: "--:--", quality: "unverified" },
  "no-zone": { time: 1796072280, hour: "12", text: "--:--", zone: "none" },
};
// Layouts with the most content near the header and footer, including the ECU warning.
const layouts = {
  telemetry: { mode: "telemetry", telemetry: "normal", nav: "active" },
  "telemetry-ecu-loss": { mode: "telemetry", telemetry: "ecu-loss", nav: "active" },
  navigation: { mode: "navigation", telemetry: "normal", nav: "active", maneuver: "roundabout" },
  "navigation-lost": { mode: "navigation", telemetry: "normal", nav: "disconnected" },
  hybrid: { mode: "hybrid", telemetry: "normal", nav: "active", maneuver: "uturn" },
  "hybrid-ecu-loss": { mode: "hybrid", telemetry: "ecu-loss", nav: "active" },
};
const inset = 226; // Same circular inset as the gallery capture checks.
const ringClearance = 217 - 1.5; // Inner edge of the instrument arc stroke.

async function run() {
  const python = process.env.SIMULATOR_PYTHON || (process.platform === "win32" ? "python" : "python3");
  const server = spawn(python, [path.join(__dirname, "serve_gallery.py"), "--port", "0"], {
    stdio: ["ignore", "pipe", "pipe"],
  });
  const lines = createInterface({ input: server.stdout });
  let serverLog = "";
  server.stderr.on("data", (chunk) => { serverLog = (serverLog + chunk).slice(-2000); });
  let browser;
  try {
    const [line] = await Promise.race([
      once(lines, "line", { signal: AbortSignal.timeout(10000) }),
      once(server, "exit").then(([code]) => { throw new Error(`Gallery server exited (${code})`); }),
    ]);
    const url = line.replace("Open ", "");
    browser = await chromium.launch();
    const page = await browser.newPage({ viewport: { width: 1600, height: 1000 }, deviceScaleFactor: 1 });
    const output = process.env.CLOCK_SCREENSHOTS;
    if (output) await mkdir(output, { recursive: true });
    const gaps = [];
    const nearest = {};
    let checks = 0;

    for (const [timeName, time] of Object.entries(times)) {
      for (const [layoutName, layout] of Object.entries(layouts)) {
        const rows = [];
        for (const variant of variants) {
          const query = new URLSearchParams({ ...layout, clock: variant, time: String(time.time), hour: time.hour,
            quality: time.quality || "trusted", zone: time.zone || "us-pacific", appearance: "day" });
          const response = await page.request.get(`${url}/designs.json?${query}`);
          assert.equal(response.status(), 200, query.toString());
          const body = await response.json();
          rows.push({ variant, svgs: Object.keys(faces).map((design) => body.displays[design]) });
        }
        await page.setContent(sheetHtml(timeName, layoutName, rows));
        const results = await page.locator("svg").evaluateAll(measure, { inset, ringClearance });
        for (const result of results) {
          const label = `${result.design} ${result.variant} ${layoutName} ${timeName}`;
          assert.deepEqual(result.clock, [time.text], label);
          assert.equal(result.mock.length, result.variant === "diagnostic" ? 1 : 0, label);
          assert.deepEqual(result.outside, [], `outside circular inset: ${label}`);
          assert.deepEqual(result.overlaps, [], `overlap: ${label}`);
          assert.equal(result.ring, true, `clock crosses instrument ring: ${label}`);
          gaps.push(result.gap);
          for (const [name, gap] of Object.entries(result.nearest)) {
            if (!(name in nearest) || gap.px < nearest[name].px) nearest[name] = { ...gap, case: label };
          }
          checks += 1;
        }
        if (output && (timeName === "12h-wide" || layoutName === "hybrid-ecu-loss")) {
          await page.screenshot({ path: path.join(output, `${timeName}-${layoutName}.png`), fullPage: true });
        }
      }
    }
    const invalid = await page.request.get(`${url}/designs.json?clock=sideways`);
    assert.equal(invalid.status(), 400);
    console.log(`Chromium ${browser.version()}: ${checks} clock placement checks passed; ` +
      `smallest clearance ${Math.min(...gaps).toFixed(1)} px (font boxes, not ink).`);
    for (const [name, gap] of Object.entries(nearest)) {
      console.log(`  ${name}: ${gap.px.toFixed(1)} px to ${gap.to} (${gap.case})`);
    }
  } catch (error) {
    console.error(serverLog);
    throw error;
  } finally {
    await browser?.close();
    lines.close();
    server.kill();
  }
}

function sheetHtml(timeName, layoutName, rows) {
  const names = Object.values(faces);
  return `<!doctype html><meta charset="utf-8"><title>${timeName} ${layoutName}</title><style>
    body{margin:16px;background:#181916;color:#f5f2e8;font:16px "Segoe UI",sans-serif}
    h1{margin:0 0 10px;font-size:20px}section{display:flex;gap:16px;margin-bottom:13px}
    figure{margin:0;text-align:center}figcaption{padding:0 0 7px;color:#ded4c3}
    svg{display:block;width:466px;height:466px}</style>
    <h1>Rider clock candidate · ${layoutName} · ${timeName} · simulated time, owner review pending</h1>
    ${rows.map(({ variant, svgs }) => `<section data-variant="${variant}">${svgs.map((svg, i) =>
      `<figure><figcaption>${names[i]} · ${variant}</figcaption>${svg}</figure>`).join("")}</section>`).join("")}`;
}

// Runs in the page: bounding boxes in SVG user units, with transforms applied.
function measure(svgs, { inset, ringClearance }) {
  const corners = (node) => {
    const box = node.getBBox();
    const matrix = node.transform?.baseVal.consolidate()?.matrix ?? new DOMMatrix();
    return [[box.x, box.y], [box.x + box.width, box.y], [box.x, box.y + box.height],
      [box.x + box.width, box.y + box.height]].map(([x, y]) => new DOMPoint(x, y).matrixTransform(matrix));
  };
  const rect = (node) => {
    const points = corners(node);
    const xs = points.map((p) => p.x), ys = points.map((p) => p.y);
    return { left: Math.min(...xs), right: Math.max(...xs), top: Math.min(...ys), bottom: Math.max(...ys) };
  };
  const intersects = (a, b) => a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
  const distance = (a, b) => Math.max(0, b.left - a.right, a.left - b.right, b.top - a.bottom, a.top - b.bottom);
  return svgs.map((svg) => {
    const role = (name) => [...svg.querySelectorAll(`[data-role="${name}"]`)];
    const added = [...role("clock"), ...role("mock")];
    const others = [...svg.querySelectorAll("text, [data-role=maneuver], [data-role=tick]")]
      .filter((node) => !added.includes(node));
    const overlaps = [];
    let gap = Infinity;
    const nearest = {};
    for (const node of added) {
      const box = rect(node);
      const kind = node.dataset.role;
      for (const other of others) {
        const otherBox = rect(other);
        const otherName = other.textContent || other.dataset.role;
        if (intersects(box, otherBox)) overlaps.push(`${node.textContent} × ${otherName}`);
        const separation = distance(box, otherBox);
        gap = Math.min(gap, separation);
        if (!(kind in nearest) || separation < nearest[kind].px) nearest[kind] = { px: separation, to: otherName };
      }
    }
    const outside = added.filter((node) => corners(node).some((p) => Math.hypot(p.x - 233, p.y - 233) > inset))
      .map((node) => node.textContent);
    const clock = role("clock");
    const ring = svg.dataset.design !== "instrument" ||
      clock.every((node) => corners(node).every((p) => Math.hypot(p.x - 233, p.y - 233) < ringClearance));
    return {
      design: svg.dataset.design, variant: svg.closest("section").dataset.variant,
      clock: clock.map((node) => node.textContent), mock: role("mock").map((node) => node.textContent),
      outside, overlaps, ring, gap, nearest,
    };
  });
}

run().catch((error) => {
  console.error(error);
  process.exitCode = 1;
});
