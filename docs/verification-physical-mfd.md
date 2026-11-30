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
| Physical navigation, hybrid and degraded layouts | Pending | Verify horizontal swipes, active maneuver shape, distance, roundabout exit, missing/stale labels and edge clearance on the physical screen. |

The adapter renders portable application snapshots from the existing simulator fixture. On the bench, the ECU and phone status messages refer to synthetic links. Source and restore commands are in the target README. No security settings were changed.
