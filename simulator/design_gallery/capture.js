"use strict";

// Exercise the gallery controls and capture the SVGs Chromium actually displayed.
const assert = require("node:assert/strict");
const { spawn } = require("node:child_process");
const { once } = require("node:events");
const { mkdir } = require("node:fs/promises");
const path = require("node:path");
const { createInterface } = require("node:readline");
const { chromium } = require("@playwright/test");

const cases = {
  "normal-telemetry": { metrics: ["108", "32°C", "14.2V"], quality: "Mock" },
  "active-navigation": { metrics: [], distance: "400 m" },
  "active-hybrid": { metrics: ["108°C", "14.2V"], distance: "400 m" },
  "stale-telemetry": { metrics: ["—", "—", "—"], quality: "Stale" },
  "missing-telemetry": { metrics: ["—", "—", "—"], quality: "Missing", ecu: "ECU offline" },
  "unsupported-telemetry": { metrics: ["—", "32°C", "14.2V"], quality: "Unsupported" },
  "ecu-disconnected": { metrics: ["—", "12.6V"], quality: "Battery", distance: "400 m", ecu: "ECU offline" },
  "phone-disconnected": { metrics: ["108°C", "14.2V"], detail: "Phone offline" },
  rerouting: { metrics: [], detail: "Waiting for new route" },
  arrived: { metrics: [], detail: "Destination reached" },
  "combined-degraded": { metrics: ["—", "—"], quality: "Stale", detail: "Phone offline" },
  "stale-navigation": { metrics: [], detail: "Guidance expired" },
};

const names = ["Instrument-inspired", "Minimalist digital", "Warm minimalist", "Technical digital"];
const output = process.env.GALLERY_SCREENSHOTS;
const select = (page, id, value) => page.locator(`#${id}`).selectOption(value);
const ready = (page) => page.locator('#faces[aria-busy="false"] svg').first().waitFor({ state: "attached" });

async function run() {
  const server = spawn(process.env.SIMULATOR_PYTHON || "python", [path.join(__dirname, "serve_gallery.py"), "--port", "0"], {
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
    const page = await browser.newPage({ viewport: { width: 1440, height: 940 }, deviceScaleFactor: 1 });
    const errors = [];
    page.on("pageerror", (error) => errors.push(error.message));
    page.on("console", (message) => { if (message.type() === "error") errors.push(message.text()); });
    await page.goto(url);
    await ready(page);
    const sheet = output && await browser.newPage({ viewport: { width: 1944, height: 1096 }, deviceScaleFactor: 1 });
    if (output) {
      await mkdir(output, { recursive: true });
      await page.screenshot({ path: path.join(output, "gallery.png") });
    }

    for (const [scenario, expectation] of Object.entries(cases)) {
      await select(page, "preset", scenario);
      const appearances = [];
      for (const appearance of ["day", "night"]) {
        await page.locator(`input[name=appearance][value=${appearance}]`).check();
        await ready(page);
        appearances.push(await inspect(page, appearance, expectation));
      }
      if (sheet) await saveSheet(sheet, scenario, appearances);
    }

    await checkControls(page);
    assert.deepEqual(errors, [], "gallery page or console errors");
    const invalid = await page.request.get(`${url}/designs.json?telemetry=invalid`);
    assert.equal(invalid.status(), 400);
    console.log(`Chromium ${browser.version()}: 96 face checks, a palette-only comparison, nine maneuvers, distance bounds, layout and calibration passed.`);
  } catch (error) {
    console.error(serverLog);
    throw error;
  } finally {
    await browser?.close();
    lines.close();
    server.kill();
  }
}

async function inspect(page, appearance, expected) {
  const results = await page.locator("#faces svg").evaluateAll((faces) => faces.map((face) => {
    const role = (name) => [...face.querySelectorAll(`[data-role="${name}"]`)].map((node) => node.textContent);
    const bounds = [...face.querySelectorAll("text, [data-role=maneuver]")].filter((node) => {
      const box = node.getBBox();
      const matrix = node.transform.baseVal.consolidate()?.matrix ?? new DOMMatrix();
      return [[box.x, box.y], [box.x + box.width, box.y],
        [box.x, box.y + box.height], [box.x + box.width, box.y + box.height]].some(([x, y]) => {
        const point = new DOMPoint(x, y).matrixTransform(matrix);
        return Math.hypot(point.x - 233, point.y - 233) > 226;
      });
    });
    const geometry = face.cloneNode(true);
    geometry.removeAttribute("aria-label");
    geometry.removeAttribute("data-design");
    for (const element of geometry.querySelectorAll("[fill], [stroke]")) {
      element.removeAttribute("fill");
      element.removeAttribute("stroke");
    }
    return {
      design: face.dataset.design, width: face.viewBox.baseVal.width, name: face.getAttribute("aria-label"),
      distance: role("distance"), maneuver: role("maneuver").length,
      detail: role("navigation-detail"), metric: role("metric"), quality: role("quality"), ecu: role("ecu"),
      outOfBounds: bounds.map((node) => node.textContent),
      geometry: geometry.outerHTML,
      colors: [...new Set([...face.querySelectorAll("[fill], [stroke]")]
        .flatMap((node) => [node.getAttribute("fill"), node.getAttribute("stroke")])
        .filter((color) => color?.startsWith("#")))],
      svg: face.outerHTML,
    };
  }));
  assert.equal(results.length, names.length);
  const byDesign = Object.fromEntries(results.map((result) => [result.design, result]));
  assert.equal(byDesign.warm.geometry, byDesign.minimal.geometry, "warm variant geometry");
  assert.notDeepEqual(byDesign.warm.colors, byDesign.minimal.colors, "warm variant distinct palette");
  assert.ok(byDesign.warm.colors.every((color) => byDesign.instrument.colors.includes(color)),
    "warm variant uses instrument palette");
  for (const result of results) {
    assert.equal(result.width, 466);
    assert.match(result.name, new RegExp(appearance));
    assert.deepEqual(result.outOfBounds, [], `outside circular inset in ${result.name}`);
    assert.deepEqual(result.distance, expected.distance ? [expected.distance] : []);
    assert.equal(result.maneuver, expected.distance ? 1 : 0);
    assert.deepEqual(result.detail, expected.detail ? [expected.detail] : []);
    assert.deepEqual(result.metric.map((value, i) => (
      expected.metrics[i] === "108" ? value.replace("°C", "") : value
    )), expected.metrics, result.name);
    if (expected.quality) assert.ok(result.quality.some((value) => value.includes(expected.quality)), result.name);
    assert.deepEqual(result.ecu, expected.ecu ? [expected.ecu] : []);
  }
  return results.map((result) => result.svg);
}

async function saveSheet(sheet, scenario, appearances) {
  const states = appearances.map((faces, i) => {
    const label = i === 0 ? "Day" : "Night";
    return `<section>${faces.map((svg, index) => `<figure><figcaption>${names[index]} · ${label}</figcaption>${svg}</figure>`).join("")}</section>`;
  }).join("");
  await sheet.setContent(`<!doctype html><meta charset="utf-8"><title>${scenario}</title><style>
    body{margin:16px;background:#181916;color:#f5f2e8;font:16px "Segoe UI",sans-serif}
    h1{margin:0 0 10px;font-size:22px;text-transform:capitalize}
    section{display:flex;gap:16px;margin-bottom:13px}
    figure{margin:0;text-align:center}figcaption{padding:0 0 7px;color:#ded4c3}
    svg{display:block;width:466px;height:466px}
    </style><h1>${scenario.replaceAll("-", " ")}</h1>${states}`);
  await sheet.screenshot({ path: path.join(output, `${scenario}.png`), fullPage: true });
}

async function checkControls(page) {
  await select(page, "preset", "active-hybrid");
  await ready(page);
  await select(page, "design", "warm");
  assert.equal(await page.locator("#faces figure:visible").count(), 1);
  assert.equal(await page.locator("#faces figure:visible").getAttribute("data-concept"), "warm");
  await page.locator("#physical").check();
  assert.equal(await page.locator("#scale-controls").getAttribute("open"), "");
  await page.locator("#ruler").fill("200");
  const widths = await page.locator("figure:visible .display").evaluate((node) => ({
    face: node.getBoundingClientRect().width,
    ruler: document.getElementById("ruler-line").getBoundingClientRect().width,
  }));
  assert.ok(Math.abs(widths.face / widths.ruler - 36.322 / 50) < 0.001);
  await page.locator("#physical").uncheck();
  await select(page, "design", "compare");
  await select(page, "preset", "custom");
  const paths = new Set();
  for (const kind of ["right", "left", "straight", "uturn", "roundabout", "slight-left", "slight-right", "keep-left", "keep-right"]) {
    await select(page, "maneuver", kind);
    await ready(page);
    await inspect(page, "night", cases["active-hybrid"]);
    const glyph = page.locator('[data-design=instrument] [data-role=maneuver]');
    paths.add(`${await glyph.getAttribute("d")} ${await glyph.getAttribute("transform")}`);
    if (kind === "roundabout") assert.equal(await page.locator('[data-role=exit]').count(), names.length);
  }
  assert.equal(paths.size, 9);
  await page.locator("#distance").fill("0");
  await page.locator("#distance").press("Tab");
  await ready(page);
  await inspect(page, "night", { ...cases["active-hybrid"], distance: "0 m" });
  await page.locator("#distance").fill("4294967295");
  await page.locator("#distance").press("Tab");
  await select(page, "units", "imperial");
  await select(page, "temperature", "F");
  await ready(page);
  await inspect(page, "night", { distance: "2668769 mi", metrics: ["226°F", "14.2V"] });
  await page.setViewportSize({ width: 320, height: 900 });
  assert.ok(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth), "narrow gallery overflow");
}

run().catch((error) => {
  console.error(error);
  process.exitCode = 1;
});
