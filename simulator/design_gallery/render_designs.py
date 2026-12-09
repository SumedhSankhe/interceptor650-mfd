"""Experimental 466 px faces. Consume the simulator's projected snapshot."""

from html import escape
from math import cos, radians, sin

from render import GLYPHS, MANEUVER_LABELS, MIRRORED, MODES, NAV_STATES


# background, panel, primary, secondary, accent, decorative line
PALETTES = {
    "instrument": {
        "day": ("#10100e", None, "#fff6df", "#d9caa9", "#ffc080", "#71604c"),
        "night": ("#080706", None, "#efd2aa", "#c09c77", "#e49c62", "#55402d"),
    },
    "minimal": {
        "day": ("#080c0d", None, "#f2faf8", "#becbcc", "#a9f5da", None),
        "night": ("#050909", None, "#c7dad6", "#9db0ac", "#9fceb9", None),
    },
    "technical": {
        "day": ("#07111b", "#0f1e2d", "#edf6ff", "#bbcedf", "#87d9ff", "#3f647b"),
        "night": ("#060b12", "#101923", "#c9dced", "#9fb7ca", "#84bbdc", "#35546a"),
    },
}

PALETTES["warm"] = PALETTES["instrument"]

DESIGNS = {
    "instrument": "Instrument-inspired",
    "minimal": "Minimalist digital",
    "warm": "Warm minimalist",
    "technical": "Technical digital",
}

# Diagnostic identification retained beside the rider clock in bench builds.
MOCK_LABELS = {
    "instrument": "MOCK / INSTRUMENT",
    "minimal": "MOCK / COOL",
    "warm": "MOCK / WARM",
    "technical": "MOCK / TECHNICAL",
}

# Candidate placement for owner review, not a production decision. The clock uses the
# top-center header; diagnostic builds move the mock/design label to a lower footer line.
CLOCK_VARIANTS = ("production", "diagnostic")
CLOCK_BASELINE = 72
CLOCK_SIZE = 30
MOCK_BASELINE = 444
MOCK_SIZE = 13

NAV_COPY = {
    "arrived": ("Arrived", "Destination reached"),
    "rerouting": ("Rerouting", "Waiting for new route"),
    "disconnected": ("No guidance", "Phone offline"),
    "stale": ("No guidance", "Guidance expired"),
    "idle": ("No route", "Start on phone"),
    "unavailable": ("No guidance", "Route unavailable"),
}


def measurements(data):
    temp = ("°C", "°F")[data["temperature_unit"]]
    for name, reading, unit in zip(("Oil temp", "Intake", "Voltage"), data["telemetry"],
                                   (temp, temp, "V")):
        current = reading["quality"] in ("VALID", "SIMULATED") and reading["value"] is not None
        value = reading["display_value"]
        quality = reading["quality"].capitalize()
        # Source and quality come from the runtime. The dash reserves the value position.
        status = reading["source"].capitalize() if current else quality
        yield name, value, unit if current else "", status, current


class Face:
    def __init__(self, design, appearance, mode):
        self.bg, self.panel, self.fg, self.secondary, self.accent, self.line = PALETTES[design][appearance]
        label = f"{DESIGNS[design]} · {mode} · {appearance} · synthetic data"
        self.parts = [
            '<svg xmlns="http://www.w3.org/2000/svg" width="466" height="466" viewBox="0 0 466 466"'
            f' role="img" aria-label="{label}" data-design="{design}" data-mode="{mode}">',
            f'<circle cx="233" cy="233" r="233" fill="{self.bg}"/>',
        ]

    def text(self, x, y, value, size, *, color=None, weight=700, anchor="middle",
             family="Arial, sans-serif", spacing=0, role=""):
        self.parts.append(
            f'<text x="{x}" y="{y}" text-anchor="{anchor}" font-family="{family}" font-size="{size}"'
            f' font-weight="{weight}" letter-spacing="{spacing}" fill="{color or self.fg}"'
            f' data-role="{role}">{escape(str(value))}</text>'
        )

    def path(self, d, color, width=2, *, attrs=""):
        self.parts.append(
            f'<path d="{d}" fill="none" stroke="{color}" stroke-width="{width}"'
            f' stroke-linecap="round" stroke-linejoin="round"{attrs}/>'
        )

    def rect(self, x, y, w, h, color, radius=0, *, role=""):
        self.parts.append(
            f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{radius}" fill="{color}" data-role="{role}"/>'
        )

    def turn(self, navigation, x, y, scale):
        kind = navigation["maneuver"]
        transform = f"translate({x} {y}) scale({scale}) translate(-233 -150)"
        if kind in MIRRORED:
            transform += " translate(466 0) scale(-1 1)"
        self.path(GLYPHS[kind], self.accent, 12,
                  attrs=f' transform="{transform}" data-role="maneuver"')
        if navigation["exit_number"] is not None:
            self.text(x, y + 12 * scale, navigation["exit_number"], 22 * scale, role="exit")

    def finish(self):
        return "\n".join([*self.parts, "</svg>"]) + "\n"


def point(radius, angle):
    a = radians(angle)
    return f"{233 + radius * sin(a):.2f} {233 - radius * cos(a):.2f}"


def instrument_ring(face, metrics, mode):
    # Each arc is a fixed category. A solid segment indicates a present value.
    # No angle, arc length or ticks encode a measurement or a limit.
    segments = ((-67, 67), (210, 259), (101, 150))
    for index, (start, end) in enumerate(segments):
        d = f"M{point(217, start)} A217 217 0 0 1 {point(217, end)}"
        present = mode == "telemetry" and metrics[index][-1]
        dash = ' stroke-dasharray="2 8"' if mode == "telemetry" and not present else ""
        face.path(d, face.accent if present else face.line, 3, attrs=dash)
        for angle in range(start + 5, end, 8):
            face.path(f"M{point(203, angle)} L{point(209, angle)}", face.line, attrs=' data-role="tick"')


def pair(face, metrics, y, *, value_size, x=(147, 319), family="Arial, sans-serif"):
    for center, (name, value, unit, status, _) in zip(x, metrics):
        face.text(center, y, name.upper(), 21, color=face.secondary, spacing=0.6)
        face.text(center, y + 39, value + unit, value_size, family=family, role="metric")
        face.text(center, y + 66, status, 20, color=face.secondary, role="quality")


def navigation_text(navigation):
    state = NAV_STATES[navigation["state"]]
    if state != "active":
        return NAV_COPY[state]
    caption = MANEUVER_LABELS[navigation["maneuver"]].capitalize()
    if navigation["exit_number"] is not None:
        caption += f" · Exit {navigation['exit_number']}"
    return navigation["display_distance"], caption


def center_navigation(face, nav, copy, *, arrow_y, scale, value_y, size, caption_y,
                      state_y, family="Arial, sans-serif"):
    if NAV_STATES[nav["state"]] == "active":
        face.turn(nav, 233, arrow_y, scale)
        # Long imperial distances still fit at their prescribed positions.
        size = min(size, int(530 / len(copy[0])))
        face.text(233, value_y, copy[0], size, family=family, role="distance")
        face.text(233, caption_y, copy[1], 23, color=face.secondary, role="maneuver-label")
    else:
        face.text(233, state_y, copy[0], 43, family=family, role="navigation-state")
        face.text(233, state_y + 34, copy[1], 23, color=face.secondary, role="navigation-detail")


def instrument(face, mode, metrics, nav, copy):
    family = "Georgia, serif"
    instrument_ring(face, metrics, mode)
    if mode == "telemetry":
        name, value, unit, status, _ = metrics[0]
        face.text(233, 106, name.upper(), 23, color=face.secondary, spacing=2.6)
        face.text(233, 225, value, 101, family=family, role="metric")
        face.text(233, 266, " · ".join(filter(None, (unit, status))), 24,
                  color=face.secondary, role="quality")
        face.path("M130 287 H336", face.line)
        pair(face, metrics[1:], 309, value_size=40, family=family)
    elif mode == "navigation":
        center_navigation(face, nav, copy, arrow_y=169, scale=1.27, value_y=294, size=66,
                          caption_y=335, state_y=236, family=family)
    else:
        center_navigation(face, nav, copy, arrow_y=136, scale=0.91, value_y=231, size=59,
                          caption_y=262, state_y=179, family=family)
        face.path("M109 282 H357", face.line)
        pair(face, (metrics[0], metrics[2]), 313, value_size=39, family=family)


def minimal(face, mode, metrics, nav, copy):
    if mode == "telemetry":
        name, value, unit, status, _ = metrics[0]
        face.text(233, 106, name, 26, color=face.secondary)
        face.text(233, 239, value, 132, role="metric")
        face.text(233, 280, " · ".join(filter(None, (unit, status))), 30,
                  color=face.secondary, role="quality")
        pair(face, metrics[1:], 323, value_size=43)
    elif mode == "navigation":
        center_navigation(face, nav, copy, arrow_y=160, scale=1.43, value_y=299, size=76,
                          caption_y=343, state_y=235)
    else:
        center_navigation(face, nav, copy, arrow_y=133, scale=0.94, value_y=235, size=67,
                          caption_y=266, state_y=183)
        pair(face, (metrics[0], metrics[2]), 323, value_size=42)


def tech_row(face, left, right, y, metric, *, primary=False):
    name, value, unit, status, current = metric
    face.rect(left, y - 41, right - left, 77, face.panel, 8)
    # Three fixed cells indicate availability. Adjacent text retains the exact reason.
    for step in range(3):
        face.rect(left + 11, y - 15 + 10 * step, 5, 6, face.accent if current else face.line)
    face.text(left + 24, y - 3, name.upper(), 20, anchor="start", spacing=0.4, color=face.secondary)
    face.text(left + 24, y + 22, status, 20, anchor="start", color=face.secondary, role="quality")
    face.text(right - 13, y + 13, value + unit, 44 if primary else 37, anchor="end",
              family="Consolas, monospace", role="metric")


def technical(face, mode, metrics, nav, copy):
    if mode == "telemetry":
        face.text(233, 95, "ENGINE DATA", 21, color=face.accent, spacing=2.7)
        tech_row(face, 71, 395, 159, metrics[0], primary=True)
        tech_row(face, 58, 408, 246, metrics[1])
        tech_row(face, 83, 383, 333, metrics[2])
        return

    hybrid = mode == "hybrid"
    face.text(233, 91, "ROUTE GUIDANCE", 21, color=face.accent, spacing=2)
    top = 112 if hybrid else 131
    face.rect(64, top, 338, 130 if hybrid else 176, face.panel, 12)
    if NAV_STATES[nav["state"]] == "active":
        face.turn(nav, 145, top + (55 if hybrid else 74), 0.76)
        face.path(f"M201 {top + 17} V{top + 88}", face.line)
        size = min(51, int(273 / len(copy[0])))
        face.text(218, top + 73, copy[0], size, family="Consolas, monospace", anchor="start",
                  role="distance")
        face.text(233, top + (112 if hybrid else 145), copy[1], 23, color=face.secondary,
                  role="maneuver-label")
    else:
        face.text(233, top + (61 if hybrid else 85), copy[0], 41, role="navigation-state")
        face.text(233, top + (98 if hybrid else 128), copy[1], 23, color=face.secondary,
                  role="navigation-detail")
    if hybrid:
        tech_row(face, 63, 403, 291, metrics[0], primary=True)
        tech_row(face, 92, 374, 373, metrics[2])


RENDERERS = {"instrument": instrument, "minimal": minimal, "warm": minimal, "technical": technical}


def rider_clock(face, design, clock, variant):
    family = "Georgia, serif" if design == "instrument" else "Arial, sans-serif"
    shown = clock["availability"] == "shown"
    text = clock["text"] + (" " + clock["suffix"] if clock["suffix"] else "")
    # Unavailable time is dimmed and never shows digits.
    face.text(233, CLOCK_BASELINE, text, CLOCK_SIZE, family=family,
              color=face.fg if shown else face.secondary, role="clock")
    if variant == "diagnostic":
        face.text(233, MOCK_BASELINE, MOCK_LABELS[design], MOCK_SIZE, color=face.accent, weight=400, role="mock")


def render_design(data, design, appearance, clock=None):
    mode = MODES[data["mode"]]
    nav = data["navigation"]
    metrics = tuple(measurements(data))
    face = Face(design, appearance, mode)
    RENDERERS[design](face, mode, metrics, nav, navigation_text(nav))
    # A disconnected ECU and its remaining independent readings can coexist.
    if mode != "navigation" and data["diagnostics"]["ecu"] == "disconnected":
        y = 435 if design == "technical" and mode == "hybrid" else 423
        face.text(233, y, "ECU offline", 22, color=face.secondary, role="ecu")
    if clock is not None:
        if clock not in CLOCK_VARIANTS:
            raise ValueError("Unknown clock variant")
        rider_clock(face, design, data["rider_clock"], clock)
    return face.finish()
