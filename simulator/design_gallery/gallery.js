"use strict";

const presets = {
  "normal-telemetry": ["telemetry", "normal", "active"],
  "active-navigation": ["navigation", "normal", "active"],
  "active-hybrid": ["hybrid", "normal", "active"],
  "stale-telemetry": ["telemetry", "stale", "active"],
  "missing-telemetry": ["telemetry", "missing", "active"],
  "unsupported-telemetry": ["telemetry", "unsupported", "active"],
  "ecu-disconnected": ["hybrid", "ecu-loss", "active"],
  "phone-disconnected": ["hybrid", "normal", "disconnected"],
  rerouting: ["navigation", "normal", "rerouting"],
  arrived: ["navigation", "normal", "arrived"],
  "combined-degraded": ["hybrid", "stale", "disconnected"],
  "stale-navigation": ["navigation", "normal", "stale"],
};

const get = (id) => document.getElementById(id);
const settings = get("settings");
const faces = get("faces");
const figures = [...faces.querySelectorAll("figure")];
let pending;

function chooseDesign() {
  const selection = get("design").value;
  faces.classList.toggle("single", selection !== "compare");
  get("comparison-title").textContent = selection === "compare"
    ? "Side by side" : get("design").selectedOptions[0].textContent;
  for (const figure of figures) {
    figure.hidden = selection !== "compare" && selection !== figure.dataset.concept;
  }
}

function resize() {
  const ruler = Number(get("ruler").value);
  const physical = get("physical").checked;
  get("ruler-line").style.width = `${ruler}px`;
  get("ruler-output").value = `${ruler} CSS px`;
  faces.style.setProperty("--face-width", `${ruler * 36.322 / 50}px`);
  faces.classList.toggle("physical", physical);
  get("preview-size").textContent = physical ? "36.32 mm if calibrated" : "Fit to window";
}

async function redraw() {
  pending?.abort();
  const request = new AbortController();
  pending = request;
  const params = new URLSearchParams(new FormData(settings));
  const mode = get("mode").selectedOptions[0].textContent;
  const scenario = get("preset").selectedOptions[0].textContent;
  const appearance = params.get("appearance") === "day" ? "Day" : "Night";
  get("preview-summary").textContent = [mode, scenario, appearance].join(" · ");
  // Never leave the old turn or readings visible after selecting another input.
  for (const figure of figures) figure.querySelector(".display").replaceChildren();
  get("ecu").textContent = get("phone").textContent = "—";
  if (!settings.checkValidity()) {
    get("loading").textContent = "Enter a value in the range shown for each input.";
    faces.setAttribute("aria-busy", "false");
    return;
  }
  faces.setAttribute("aria-busy", "true");
  get("loading").textContent = "Loading synthetic snapshot…";
  try {
    const response = await fetch(`designs.json?${params}`, { signal: request.signal });
    if (!response.ok) throw new Error(`Fixture request failed (${response.status})`);
    const state = await response.json();
    if (request.signal.aborted) return;
    for (const figure of figures) {
      figure.querySelector(".display").innerHTML = state.displays[figure.dataset.concept];
    }
    get("ecu").textContent = state.ecu;
    get("phone").textContent = state.phone;
    get("loading").textContent = "";
  } catch (error) {
    if (request.signal.aborted) return;
    get("loading").textContent = `${error.message}. Check the gallery server and fixture build.`;
  } finally {
    if (!request.signal.aborted) faces.setAttribute("aria-busy", "false");
  }
}

settings.addEventListener("submit", (event) => event.preventDefault());
settings.addEventListener("change", (event) => {
  if (event.target.id === "design") {
    chooseDesign();
    return;
  }
  if (event.target.id === "physical") {
    if (get("physical").checked) get("scale-controls").open = true;
    resize();
    return;
  }
  if (event.target.id === "preset") {
    const preset = presets[get("preset").value];
    if (preset) {
      [get("mode").value, get("telemetry").value, get("nav").value] = preset;
      get("maneuver").value = "right";
      get("distance").value = "400";
      get("exit").value = "2";
      get("units").value = "metric";
      get("temperature").value = "C";
    } else {
      get("fixture-controls").open = true;
    }
  } else if (event.target.name !== "appearance") {
    get("preset").value = "custom";
  }
  redraw();
});
get("ruler").addEventListener("input", resize);
chooseDesign();
resize();
redraw();
