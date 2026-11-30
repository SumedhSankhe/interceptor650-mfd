# Physical MFD dashboard, November 29, 2026

USB-powered Waveshare ESP32-S3-Touch-AMOLED-1.43, standard-model layout matched against the vendor example and the published V1.2 schematic. The printed PCB revision is obscured. The owner authorized proceeding on the model and layout match. The factory backup was checked against the original SHA-256 and full 16 MiB length immediately before the first flash. ROM communication on COM3 succeeded. See [target and recovery instructions](../firmware/waveshare/README.md).

## Bench results

| Check | Result | Observation |
| --- | --- | --- |
| Build and flash | PASS | ESP-IDF 5.5.6, vendor LVGL 8.3.11, SH8601 driver 2.0.1. Flash hashes verified. App is 903,216 bytes in a 3,145,728-byte app partition (28.7%). |
| Memory and panel | PASS | Boot detected 8 MiB octal PSRAM and passed the SPI SRAM test. Runtime selector returned 0xff, selecting the vendor alternate initialization sequence through the SH8601 driver. |
| Mock timeline | PASS | Serial capture included steps 0–17 and wraparound. Final 26-second run showed no panic, allocation failure or watchdog reset. |
| Physical telemetry | PASS | Photographs show SIMULATOR / MOCK ONLY and updating oil temperatures (97, 103, 104 and 107 °C), 32 °C intake and 14.1 V. The upright labels and ECU/phone indicators fit inside the circle in these frames. |
| LVGL timing | Measured | First completed dashboard refresh at boot-log timestamp 1.222 s after USB reset. Application timer read 717,135 µs. Refresh duration 50 ms for 217,156 pixels. True power-on-to-visible timing requires a separate cold-start observation. |
| Memory headroom | Measured | Internal free heap 79,287–92,479 bytes, minimum 46,564 bytes. PSRAM free and minimum 7,576,668 bytes during this run. |
| Desktop regressions | PASS | Four C++ test executables, seven renderer tests and twenty Chromium tests passed. |
| Physical navigation and hybrid, initial renderer | PASS for mode changes and content | Photos show a 400 m roundabout with exit 2 and a disconnected phone alongside continuing oil and voltage data. The first maneuver icon had poor contrast. Applied opaque accent recoloring. |

The adapter renders portable application snapshots from the existing simulator fixture. On the bench, the ECU and phone status messages refer to synthetic links. Source and restore commands are in the target README. No security settings were changed.

## Design comparison

The initial telemetry photographs document the baseline renderer. The next
iteration follows the design gallery in PR #18. On the same mock timeline,
vertical swipes select Cool minimalist, Warm minimalist and Instrument-inspired,
in that order. Horizontal swipes select the application mode. The first two
faces use matched geometry and display drive. The third uses fixed category arcs,
radial marks, and serif numeric glyphs. Final production selection is open.
The flashed three-face build occupies 1,110,704 bytes (35.3% of the 3 MiB
application partition). The 30-second USB-reset capture contained all 18 steps
and all three application modes. The first dashboard refresh completed at the
1.256 s boot-log mark and took 52 ms. Internal free heap ranged from 77,667 to
92,159 bytes, with a minimum of 53,432 bytes. External free heap and minimum
were 7,378,996 bytes. No panic, watchdog reset or allocation failure appeared.
These numbers supersede the initial renderer measurements above for this build.

A separate passive serial capture during operator interaction recorded designs
0, 1 and 2 and modes 0, 1 and 2. The owner reported liking all three designs.
Keep all three available for comparison; no production favorite was selected.

Cold start: the operator disconnected USB and reconnected after the power-cycle
prompt. The board reported ESP_RST_POWERON (1) and first_dashboard_ms=1258.
Telemetry resumed on the cool face. This is the firmware boot-clock time to the
first completed dashboard refresh; the electrical power edge and optical emission
were not independently instrumented.
