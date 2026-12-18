# Physical MFD dashboard, November 29, 2026

USB-powered Waveshare ESP32-S3-Touch-AMOLED-1.43, standard-model layout matched against the vendor example and the published V1.2 schematic. The printed PCB revision is obscured. The owner authorized proceeding on the model and layout match. The factory backup was checked against the original SHA-256 and full 16 MiB length immediately before the first flash. ROM communication on COM3 succeeded. See [target and recovery instructions](../../../firmware/waveshare/README.md).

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

## Review endurance run on the physical AMOLED

The USB-powered board completed 620 consecutive 466 × 466 refreshes in
619.008 seconds of device uptime (ticks 0–619). Adjacent samples were
0.977–1.011 s apart. Each refresh covered 217,156 pixels. There was one
intentional USB reset at the start (ROM USB_UART_CHIP_RESET, application
reset reason 11), one first-dashboard marker at 1.257 s on the boot log clock,
and no further boot, panic, watchdog or missing tick. First refresh took 50 ms.
The verifier passed on the original capture. The [per-refresh CSV](../../evidence/2026-11-29/physical-endurance.csv)
contains the measured fields and synthetic labels. The [bench procedure](../../../firmware/waveshare/README.md#physical-endurance-build)
reproduces the capture and checks.

| Face | Full refreshes | Minimum | Median | 95th percentile | Maximum |
| --- | ---: | ---: | ---: | ---: | ---: |
| Cool minimalist | 220 | 42 ms | 50 ms | 56 ms | 58 ms |
| Warm minimalist | 202 | 44 ms | 50 ms | 56 ms | 58 ms |
| Instrument-inspired | 198 | 68 ms | 76 ms | 80 ms | 82 ms |

Times come from the LVGL display-driver monitor. They measure refresh work,
excluding mock generation and widget construction before LVGL starts drawing.
They do not measure touch latency or optical response time.

Internal byte-addressable free heap ranged from 73,939 to 88,635 B, with
a 48,384 B lifetime low-water mark. The largest available internal block was
31,744 B in every sample. PSRAM free and low-water values were both
7,377,532 B throughout, with a largest block of 7,208,960 B. The readings
include the diagnostic label buffer. Internal free memory spans multiple
heap regions, so total free minus largest block is not a measure of wasted bytes.

The renderer destroys and recreates its children every second. Instrument
adds an LVGL line object for each dial stroke and has the highest refresh cost.
For 202 pairs of equivalent face, mode, units and scene (ticks 22–223 versus
418–619), total free internal heap, largest internal block and free PSRAM
each matched exactly. The record shows no progressive fragmentation or leak
over this workload. Retain the current tree lifecycle for the 1 Hz mock build.
Revisit persistent widgets if live acquisition or logging reduces contiguous
headroom, or if a higher update rate makes the measured cost unacceptable.
Repeat the measurements under the integrated bike workload before making that decision.

### Faults, units and photographs

The board exercised 28 instances each of stale telemetry, unsupported oil,
ECU disconnect and navigation expiry. All nine face/mode combinations were
covered. The verifier checked the text of the actual LVGL labels and the
subsequent full refresh. Stale fields showed a dash and “stale”. Unsupported
oil showed a dash while intake and voltage stayed numeric. ECU-sourced fields
cleared on disconnect. Expiry replaced the turn, exit number and distance
with “No guidance” and “Guidance expired” in Navigation and Hybrid.
The independent battery source remained available when supplied by the timeline.

Bench photos showed the Instrument unsupported dash alongside 32 °C and
14.2 V. On Warm, missing oil and intake appeared alongside 12.6 V labeled
“battery”. Earlier active-turn photos revealed a missing separator glyph and
a maneuver arrow that could not be distinguished. The revised renderer uses
a supported slash and sizes the packed mask before handing it to LVGL.
Subsequent panel photos showed a visible roundabout arrow and exit 2 at
1.5 mi on Cool and 400 m on Warm, plus the slash in the footer. The photographed
offline state showed “Phone offline” with the turn cleared. The separate
expiry result is supported by the board capture. Visual inspection covers
only the photographed layouts and bench lighting.

Endurance image size was 1,113,536 B (SHA-256
`253c74c910f512f98680affd07bced5b3decc4bafe18de3267a714b0c69f0be0`).
The interactive build is 1,111,968 B. ESP-IDF 5.5.6 builds both configurations
in GitHub Actions against the pinned Waveshare checkout and component lock.
The desktop and board share value/distance formatting. All three faces remain
available, with production selection and size reduction deferred.
After the run, the interactive application was reflashed and its flash hash verified. A separate USB capture showed steps 0–17 and wraparound to 0.
