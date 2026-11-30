"""Serve only the experimental gallery over loopback."""

import argparse
import json
from http.server import ThreadingHTTPServer
from pathlib import Path
from subprocess import CalledProcessError
import sys
from urllib.parse import parse_qs, urlsplit

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

from render import FIXTURE, runtime_snapshot
from server import Handler
from render_designs import CLOCK_VARIANTS, DESIGNS, render_design


TELEMETRY = {
    "normal": ("normal", "ignition"),
    "stale": ("stale", "ignition"),
    "missing": ("normal", "power-loss"),
    "unsupported": ("unsupported", "ignition"),
    "ecu-loss": ("normal", "ecu-loss"),
}


class GalleryHandler(Handler):
    def respond(self, data, content_type):
        try:
            super().respond(data, content_type)
        except ConnectionError:
            # Changing a gallery selector may cancel the prior in-flight request.
            pass

    def do_GET(self):
        url = urlsplit(self.path)
        files = {
            "/": ("index.html", "text/html"),
            "/gallery.css": ("gallery.css", "text/css"),
            "/gallery.js": ("gallery.js", "text/javascript"),
        }
        if url.path in files:
            filename, content_type = files[url.path]
            self.respond((HERE / filename).read_bytes(), content_type + "; charset=utf-8")
        elif url.path == "/favicon.ico":
            self.send_response(204)
            self.end_headers()
        elif url.path == "/designs.json":
            self.designs(parse_qs(url.query, keep_blank_values=True))
        else:
            self.send_error(404)

    def designs(self, params):
        def select(key, default):
            return params.get(key, [default])[0]

        try:
            appearance = select("appearance", "day")
            if appearance not in ("day", "night"):
                raise ValueError("Unknown appearance")
            scenario, ride = TELEMETRY[select("telemetry", "normal")]
            # Optional rider-clock study: a simulated RTC reading rendered in a candidate placement.
            variant = select("clock", "off")
            if variant != "off" and variant not in CLOCK_VARIANTS:
                raise ValueError("Unknown clock variant")
            clock = {} if variant == "off" else {
                "clock": select("time", "1796072700"), "clock_quality": select("quality", "trusted"),
                "hour_format": select("hour", "24"), "zone": select("zone", "us-pacific")}
            data = runtime_snapshot(**clock,mode=select("mode", "hybrid"), scenario=scenario, ride=ride,
                                    nav=select("nav", "active"), maneuver=select("maneuver", "right"),
                                    distance=select("distance", "400"), exit_number=select("exit", "2"),
                                    unit=select("temperature", "C"), distance_unit=select("units", "metric"))
        except (ValueError, KeyError):
            self.send_error(400, "Invalid gallery fixture")
            return
        except CalledProcessError:
            self.send_error(500, "Simulator fixture failed")
            return
        body = {
            "displays": {design: render_design(data, design, appearance, None if variant == "off" else variant)
                         for design in DESIGNS},
            "clock": data["rider_clock"],
            "ecu": data["diagnostics"]["ecu"],
            "phone": data["diagnostics"]["phone"],
        }
        self.respond(json.dumps(body).encode(), "application/json")


if __name__ == "__main__":
    if not FIXTURE.is_file():
        raise SystemExit("Build the C++ fixture first (see simulator/README.md)")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=8766)
    args = parser.parse_args()
    with ThreadingHTTPServer(("127.0.0.1", args.port), GalleryHandler) as server:
        print(f"Open http://127.0.0.1:{server.server_port}", flush=True)
        server.serve_forever()
