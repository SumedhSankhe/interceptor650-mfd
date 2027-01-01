#!/usr/bin/env bash
# Build one or more firmware/waveshare image variants in the pinned build container and write a
# manifest for each (#48). See firmware/docker/README.md.
#
#   firmware/build.sh --list                 list the variants (retired and local-only ones marked)
#   firmware/build.sh <variant>...           build the named variants, in order (any variant in the table)
#   firmware/build.sh all                    build the images that run on the bike (what CI runs)
#   firmware/build.sh --version              print the app version this checkout would get
#
# Each variant builds from a clean directory, firmware/waveshare/builds/<variant>/, with its own
# sdkconfig there, and writes builds/<variant>/mfd-build-manifest.json. Ordinary images (live,
# dashboard) also get builds/<variant>/THIRD_PARTY_NOTICES.txt.
#
# The app version (PROJECT_VER, in the app descriptor and the boot log) comes from the release tags
# (#57): a clean checkout at tag vX.Y.Z is "vX.Y.Z"; otherwise `git describe` against the nearest vX.Y.Z
# tag, such as "v0.1.0-3-g0123456789ab"; with no such tag, "v0.0.0-g<commit>". "-dirty" is appended
# when `git status --porcelain` is non-empty. The emulator image keeps its own marker.
#
# Environment:
#   MFD_IMAGE        use this local image instead of building firmware/docker (no manifest digest check)
#   MFD_BUILD_CPUS   container CPU limit (default 4), as in firmware/virtual/idf.sh
#   MFD_CCACHE_DIR   optional host directory for a persistent compiler cache
#   MFD_SOURCE_HEAD  optional pull-request head commit, recorded when HEAD is a CI merge commit
#
# Flashing, serial ports and USB devices are never touched: no device is passed into the container.
set -euo pipefail

# ---------------------------------------------------------------------------------------------------
# The variant table: the one place that holds every supported image's options and sdkconfig layers.
# Columns, separated by '|':
#   name | kind | CMake options | SDKCONFIG_DEFAULTS layers, in order | description
# kind: ordinary (the everyday image), bench (bench-only, flash the app only), diagnostic, emulator
# (never flash). Sources: firmware/waveshare/README.md, firmware/virtual/README.md and the guards in
# firmware/waveshare/main/CMakeLists.txt.
# ---------------------------------------------------------------------------------------------------
VARIANTS='
dashboard|ordinary||sdkconfig.defaults|Interactive dashboard on mock data (no radios)
endurance|bench|-DMFD_ENDURANCE=ON|sdkconfig.defaults|Deterministic endurance dashboard
endurance-58|bench|-DMFD_ENDURANCE=ON -DMFD_REDUCED_DRAW_BUFFERS=ON|sdkconfig.defaults|Radio-free endurance baseline with one 58-row draw buffer
rtc|bench|-DMFD_RTC_BENCH=ON|sdkconfig.defaults|Rider clock and RTC bench (#23)
wifi|bench|-DMFD_ENDURANCE=ON -DMFD_WIFI_BENCH=ON|sdkconfig.defaults;sdkconfig.wifi.defaults|Wi-Fi qualification diagnostic
ble-central|bench|-DMFD_ENDURANCE=ON -DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_BLE_BENCH=central|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-central.defaults|BLE qualification, central role
ble-peripheral|bench|-DMFD_ENDURANCE=ON -DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_BLE_BENCH=peripheral|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-peripheral.defaults|BLE qualification, peripheral role
ble-dual|bench|-DMFD_ENDURANCE=ON -DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_BLE_BENCH=dual|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-dual.defaults|Concurrent BLE central and peripheral (#32)
cts|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_CTS_BENCH=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults|Phone time over CTS, RAM bonds (#28)
cts-persist|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_CTS_BENCH=ON -DMFD_CTS_PERSIST=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults|Phone time over CTS, persistent bonds (#28)
vgate|bench|-DMFD_ENDURANCE=ON -DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_VGATE_BENCH=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-central.defaults|Vgate adapter client, ATI/AT@1/ATRV only (#15)
vgate-cts|bench|-DMFD_ENDURANCE=ON -DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_VGATE_CTS_BENCH=ON -DMFD_CTS_PERSIST=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults|Vgate adapter and phone time on one host (#15, #28, #32)
live|ordinary|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_STARTUP_PARALLEL_LINKS=ON -DMFD_STARTUP_LINKS_CORE=1 -DMFD_HEALTH_LOG=ON -DMFD_MAINTENANCE=ON -DMFD_OBD_FAST_PROFILE=ON -DMFD_IMU=ON -DMFD_IMU_LOG=ON -DMFD_PHONE_ALERTS=ON -DMFD_DISPLAY_ROTATION=ON -DMFD_DISPLAY_ROTATION_DEG=60 -DMFD_DISPLAY_ROTATION_DIRECT=ON -DMFD_DISPLAY_ROTATION_PARALLEL=ON -DMFD_PHONE_BATTERY=ON -DMFD_LINK_SPEED=ON -DMFD_THERMAL_DERATE=ON -DMFD_PAIR_GESTURE=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults;sdkconfig.maintenance.defaults;sdkconfig.coredump.defaults|The base image (owner, 2026-12-02; Tripper pod navigation and clock folded in 2026-12-03): OBD on the Vgate, RE app navigation and time as a Tripper pod, gen3 face with touch, startup animation with the ribbon-away hand-off (owner, 2026-12-04), LVGL object memory in PSRAM (owner, 2026-12-04), radios started during the startup animation on core 1 (owner, 2026-12-05), Wi-Fi maintenance mode as a flag-gated boot with rollback (#116, docs/verification/radio/wifi-maintenance.md), board health lines in the ride log (#151, logging only), OBD fast profile with the medium group every 1 s (#127, owner, 2026-12-07), raw IMU record on the SD card (#150, owner, 2026-12-07), core dump to flash for crash analysis (docs/log-download.md), message alerts from the iPhone ANCS (WhatsApp, iMessage, Teams) drawn by the gen3 face (V1 phone alerts stage 1, docs/research/phone-alerts.md), display rotation 60 degrees clockwise for the housing (ADR-021), phone battery logging, PHONEBATT lines (docs/verification/phone/phone-battery.md), and phone link speed in three states (ADR-022, docs/verification/phone/link-speed.md); the four enabled by the owner, 2026-12-13, and the thermal brightness derate from the averaged die temperature (docs/verification/board/thermal-derate.md; owner, 2026-12-16), and phone pairing started by a 5 s hold on the Radar screen with the board name and passkey on the panel (#123; owner, 2026-12-18)
live-pictures|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_STARTUP_PARALLEL_LINKS=ON -DMFD_STARTUP_LINKS_CORE=1 -DMFD_HEALTH_LOG=ON -DMFD_MAINTENANCE=ON -DMFD_OBD_FAST_PROFILE=ON -DMFD_IMU=ON -DMFD_IMU_LOG=ON -DMFD_PHONE_ALERTS=ON -DMFD_DISPLAY_ROTATION=ON -DMFD_DISPLAY_ROTATION_DEG=60 -DMFD_DISPLAY_ROTATION_DIRECT=ON -DMFD_DISPLAY_ROTATION_PARALLEL=ON -DMFD_PHONE_BATTERY=ON -DMFD_LINK_SPEED=ON -DMFD_THERMAL_DERATE=ON -DMFD_PAIR_GESTURE=ON -DMFD_PICTURES=ON -DMFD_REFRESH_TIMING=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults;sdkconfig.maintenance.defaults;sdkconfig.coredump.defaults|The live image plus the Pictures screen (a slideshow from the SD card with the Dust transition, docs/research/pictures-screen.md), the refresh timing log and the swipe console command (bench, local only; not in all or CI; flash app-only to ota_2)
live-startup|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_STARTUP_PARALLEL_LINKS=ON -DMFD_STARTUP_LINKS_CORE=1 -DMFD_HEALTH_LOG=ON -DMFD_MAINTENANCE=ON -DMFD_OBD_FAST_PROFILE=ON -DMFD_IMU=ON -DMFD_IMU_LOG=ON -DMFD_PHONE_ALERTS=ON -DMFD_DISPLAY_ROTATION=ON -DMFD_DISPLAY_ROTATION_DEG=60 -DMFD_DISPLAY_ROTATION_DIRECT=ON -DMFD_DISPLAY_ROTATION_PARALLEL=ON -DMFD_PHONE_BATTERY=ON -DMFD_LINK_SPEED=ON -DMFD_THERMAL_DERATE=ON -DMFD_PAIR_GESTURE=ON -DMFD_PICTURES=ON -DMFD_REFRESH_TIMING=ON -DMFD_STARTUP_TURNED=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults;sdkconfig.maintenance.defaults;sdkconfig.coredump.defaults|live-pictures with the pre-turned startup animation sent straight to the panel (bench, local only; not in all or CI; flash app-only to ota_2)
live-advname|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_STARTUP_PARALLEL_LINKS=ON -DMFD_STARTUP_LINKS_CORE=1 -DMFD_HEALTH_LOG=ON -DMFD_MAINTENANCE=ON -DMFD_OBD_FAST_PROFILE=ON -DMFD_IMU=ON -DMFD_IMU_LOG=ON -DMFD_PHONE_ALERTS=ON -DMFD_DISPLAY_ROTATION=ON -DMFD_DISPLAY_ROTATION_DEG=60 -DMFD_DISPLAY_ROTATION_DIRECT=ON -DMFD_DISPLAY_ROTATION_PARALLEL=ON -DMFD_PHONE_BATTERY=ON -DMFD_LINK_SPEED=ON -DMFD_THERMAL_DERATE=ON -DMFD_PAIR_GESTURE=ON -DMFD_ADV_BOARD_NAME=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults;sdkconfig.maintenance.defaults;sdkconfig.coredump.defaults|The live image advertising the stored board name (console name) in place of the Tripper pod name RE_DISP, to test whether the RE app still finds the board (owner, 2026-12-18; docs/verification/phone/phone-pair.md; local only, never distribute; not in all or CI; flash app-only to ota_1)
live-nav|ordinary|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_STARTUP_PARALLEL_LINKS=ON -DMFD_STARTUP_LINKS_CORE=1 -DMFD_HEALTH_LOG=ON -DMFD_MAINTENANCE=ON -DMFD_OBD_FAST_PROFILE=ON -DMFD_IMU=ON -DMFD_IMU_LOG=ON -DMFD_PHONE_ALERTS=ON -DMFD_DISPLAY_ROTATION=ON -DMFD_DISPLAY_ROTATION_DEG=60 -DMFD_DISPLAY_ROTATION_DIRECT=ON -DMFD_DISPLAY_ROTATION_PARALLEL=ON -DMFD_PHONE_BATTERY=ON -DMFD_LINK_SPEED=ON -DMFD_MAPNAV=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults;sdkconfig.maintenance.defaults;sdkconfig.coredump.defaults;sdkconfig.mapnav.defaults|The live image plus the build plumbing for the TripperDash++ map navigation (#210): MFD_MAPNAV, sdkconfig.mapnav.defaults (Wi-Fi in the normal boot: coexistence, UDP receive queue) and the espressif/esp_h264 decoder dependency; no navigation code yet. The Tripper-pod stand-in is off (no MFD_POD_LISTEN); the phone link (ANCS, CTS, battery, link speed) is hosted by phone_link.c (local only, never distribute; not in all or CI; flash to the ota_1 slot)
live-thermal-test|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_STARTUP_PARALLEL_LINKS=ON -DMFD_STARTUP_LINKS_CORE=1 -DMFD_HEALTH_LOG=ON -DMFD_MAINTENANCE=ON -DMFD_OBD_FAST_PROFILE=ON -DMFD_IMU=ON -DMFD_IMU_LOG=ON -DMFD_PHONE_ALERTS=ON -DMFD_DISPLAY_ROTATION=ON -DMFD_DISPLAY_ROTATION_DEG=60 -DMFD_DISPLAY_ROTATION_DIRECT=ON -DMFD_DISPLAY_ROTATION_PARALLEL=ON -DMFD_PHONE_BATTERY=ON -DMFD_LINK_SPEED=ON -DMFD_THERMAL_DERATE=ON -DMFD_THERMAL_TEST=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults;sdkconfig.maintenance.defaults;sdkconfig.coredump.defaults|The live image plus USB console commands to drive the thermal brightness derate from a simulated die temperature (thermal sim <C>, thermal sim off, thermal status; the simulation expires after 10 minutes), docs/verification/board/thermal-derate.md (local only, never distribute; not in all or CI; flash app-only to ota_1, never ota_2)
live-thermal-stage2|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_STARTUP_PARALLEL_LINKS=ON -DMFD_STARTUP_LINKS_CORE=1 -DMFD_HEALTH_LOG=ON -DMFD_MAINTENANCE=ON -DMFD_OBD_FAST_PROFILE=ON -DMFD_IMU=ON -DMFD_IMU_LOG=ON -DMFD_PHONE_ALERTS=ON -DMFD_DISPLAY_ROTATION=ON -DMFD_DISPLAY_ROTATION_DEG=60 -DMFD_DISPLAY_ROTATION_DIRECT=ON -DMFD_DISPLAY_ROTATION_PARALLEL=ON -DMFD_PHONE_BATTERY=ON -DMFD_LINK_SPEED=ON -DMFD_THERMAL_DERATE=ON -DMFD_THERMAL_TEST=ON -DMFD_THERMAL_TEST_STAGE2=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults;sdkconfig.maintenance.defaults;sdkconfig.coredump.defaults|live-thermal-test plus the compressed stage 2 table (trip 48.0 C, steps every 1 C, hold 80% to 38.0 C) and thermal stress on|off, a CPU load on both cores that stops itself at 58.0 C or its time limit, for the real-sensor warm-up test (docs/verification/board/thermal-derate.md; local only, never distribute; not in all or CI; flash app-only to ota_1, never ota_2)
maint-fault-crash|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_STARTUP_PARALLEL_LINKS=ON -DMFD_STARTUP_LINKS_CORE=1 -DMFD_HEALTH_LOG=ON -DMFD_MAINTENANCE=ON -DMFD_MAINT_TEST_FAULT=1|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults;sdkconfig.maintenance.defaults|live with an installed update that crashes before it can confirm itself (test only, never distribute; docs/verification/radio/wifi-maintenance.md)
maint-fault-hang|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_STARTUP_PARALLEL_LINKS=ON -DMFD_STARTUP_LINKS_CORE=1 -DMFD_HEALTH_LOG=ON -DMFD_MAINTENANCE=ON -DMFD_MAINT_TEST_FAULT=2|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults;sdkconfig.maintenance.defaults|live with an installed update that hangs before it can confirm itself (test only, never distribute; docs/verification/radio/wifi-maintenance.md)
maint-fault-normal|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_STARTUP_PARALLEL_LINKS=ON -DMFD_STARTUP_LINKS_CORE=1 -DMFD_HEALTH_LOG=ON -DMFD_MAINTENANCE=ON -DMFD_MAINT_TEST_FAULT=3|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults;sdkconfig.maintenance.defaults|live with an installed update whose maintenance mode works but whose normal boot crashes at once (test only, never distribute; docs/verification/radio/wifi-maintenance.md)
maint-bench|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_STARTUP_PARALLEL_LINKS=ON -DMFD_STARTUP_LINKS_CORE=1 -DMFD_HEALTH_LOG=ON -DMFD_MAINTENANCE=ON -DMFD_MAINT_BENCH=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults;sdkconfig.maintenance.defaults|live plus the mkbench test-file generator for the maintenance speed record (local only, never distribute; docs/verification/radio/wifi-maintenance.md)
live-coredump-test|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_STARTUP_PARALLEL_LINKS=ON -DMFD_STARTUP_LINKS_CORE=1 -DMFD_HEALTH_LOG=ON -DMFD_MAINTENANCE=ON -DMFD_OBD_FAST_PROFILE=ON -DMFD_IMU=ON -DMFD_IMU_LOG=ON -DMFD_LIVE_COREDUMP_TEST=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults;sdkconfig.maintenance.defaults;sdkconfig.coredump.defaults|live plus USB console crash and core-dump commands (crash wdt, wdt1, abort; dump info, erase) to prove the core dump on the real image (test only, never distribute; local only; docs/log-download.md)
scanner|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_STARTUP_PARALLEL_LINKS=ON -DMFD_STARTUP_LINKS_CORE=1 -DMFD_SCANNER=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults;sdkconfig.scanner.defaults|The #130 identifier scanner: the live image with the adapter link owned by a read-only UDS service 0x22 scan, resumable across short sessions (local only; flash to the ota_0 slot, docs/research/did-scanner.md; not for the board unless the owner wants to scan all the codes)
coredump-test|bench|-DMFD_COREDUMP_TEST=ON|sdkconfig.defaults;sdkconfig.coredump.defaults|Core dump bench test: a console-only image that panics on command (INT_WDT, abort, null, stack) to prove the dump to flash (local only, never distribute; flash to the ota_0 slot, docs/log-download.md)
live-alerts|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_STARTUP_PARALLEL_LINKS=ON -DMFD_STARTUP_LINKS_CORE=1 -DMFD_HEALTH_LOG=ON -DMFD_MAINTENANCE=ON -DMFD_OBD_FAST_PROFILE=ON -DMFD_IMU=ON -DMFD_IMU_LOG=ON -DMFD_PHONE_ALERTS=ON -DMFD_DISPLAY_ROTATION=ON -DMFD_DISPLAY_ROTATION_DEG=60 -DMFD_DISPLAY_ROTATION_DIRECT=ON -DMFD_DISPLAY_ROTATION_PARALLEL=ON -DMFD_PHONE_BATTERY=ON -DMFD_LINK_SPEED=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults;sdkconfig.maintenance.defaults;sdkconfig.coredump.defaults|The live image plus message alerts from the iPhone ANCS (WhatsApp, iMessage, Teams) drawn by the gen3 face (V1 phone alerts stage 1, docs/research/phone-alerts.md; bench, local only, not enabled in live until the owner decides) + display rotation 60 degrees clockwise, rider view (ADR-021; off in live until the owner checks it on the panel) + phone battery logging, PHONEBATT lines (docs/verification/phone/phone-battery.md) + phone link speed, three states (docs/verification/phone/link-speed.md)
live-alerts-timing|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_STARTUP_PARALLEL_LINKS=ON -DMFD_STARTUP_LINKS_CORE=1 -DMFD_HEALTH_LOG=ON -DMFD_MAINTENANCE=ON -DMFD_OBD_FAST_PROFILE=ON -DMFD_IMU=ON -DMFD_IMU_LOG=ON -DMFD_PHONE_ALERTS=ON -DMFD_DISPLAY_ROTATION=ON -DMFD_DISPLAY_ROTATION_DEG=60 -DMFD_REFRESH_TIMING=ON -DMFD_DISPLAY_ROTATION_DIRECT=ON -DMFD_DISPLAY_ROTATION_PARALLEL=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults;sdkconfig.maintenance.defaults;sdkconfig.coredump.defaults|Measurement: live-alerts plus the refresh timing log and the swipe console command (MFD_REFRESH_TIMING); the same code otherwise (ADR-021)
live-alerts-rotx|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_STARTUP_PARALLEL_LINKS=ON -DMFD_STARTUP_LINKS_CORE=1 -DMFD_HEALTH_LOG=ON -DMFD_MAINTENANCE=ON -DMFD_OBD_FAST_PROFILE=ON -DMFD_IMU=ON -DMFD_IMU_LOG=ON -DMFD_PHONE_ALERTS=ON -DMFD_DISPLAY_ROTATION=ON -DMFD_DISPLAY_ROTATION_DEG=60 -DMFD_REFRESH_TIMING=ON -DMFD_DISPLAY_ROTATION_EXPERIMENT=ON -DMFD_DISPLAY_ROTATION_DIRECT=ON -DMFD_DISPLAY_ROTATION_PARALLEL=ON -DMFD_DISPLAY_ROTATION_VERIFY=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults;sdkconfig.maintenance.defaults;sdkconfig.coredump.defaults|Measurement only: live-alerts with the console command rotx N, which selects the rotation loop at run time (ADR-021); never a release or an everyday image
live-alerts-norot|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_STARTUP_PARALLEL_LINKS=ON -DMFD_STARTUP_LINKS_CORE=1 -DMFD_HEALTH_LOG=ON -DMFD_MAINTENANCE=ON -DMFD_OBD_FAST_PROFILE=ON -DMFD_IMU=ON -DMFD_IMU_LOG=ON -DMFD_PHONE_ALERTS=ON -DMFD_REFRESH_TIMING=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults;sdkconfig.maintenance.defaults;sdkconfig.coredump.defaults|Measurement baseline: live-alerts without the display rotation (LVGL sw_rotate as before), with the refresh timing log and the swipe console command (ADR-021)
live-alerts-rot-nn|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_STARTUP_PARALLEL_LINKS=ON -DMFD_STARTUP_LINKS_CORE=1 -DMFD_HEALTH_LOG=ON -DMFD_MAINTENANCE=ON -DMFD_OBD_FAST_PROFILE=ON -DMFD_IMU=ON -DMFD_IMU_LOG=ON -DMFD_PHONE_ALERTS=ON -DMFD_DISPLAY_ROTATION=ON -DMFD_DISPLAY_ROTATION_DEG=60 -DMFD_DISPLAY_ROTATION_NEAREST=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults;sdkconfig.maintenance.defaults;sdkconfig.coredump.defaults|Timing comparison only: live-alerts with the nearest-pixel rotation filter instead of bilinear (ADR-021)
live-imu|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_STARTUP_PARALLEL_LINKS=ON -DMFD_STARTUP_LINKS_CORE=1 -DMFD_HEALTH_LOG=ON -DMFD_MAINTENANCE=ON -DMFD_IMU=ON -DMFD_IMU_LOG=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults;sdkconfig.maintenance.defaults|The live image plus the QMI8658 sampler and the raw IMU record on the SD card (#150, local only; docs/verification/board/imu.md). Same options as live without the OBD fast profile: a bench A/B variant since live carries the IMU (2026-12-07)
live-imu-cpu|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_STARTUP_PARALLEL_LINKS=ON -DMFD_STARTUP_LINKS_CORE=1 -DMFD_HEALTH_LOG=ON -DMFD_MAINTENANCE=ON -DMFD_IMU=ON -DMFD_IMU_LOG=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults;sdkconfig.maintenance.defaults;sdkconfig.resource-monitor.defaults|live-imu plus FreeRTOS run-time statistics (sdkconfig.resource-monitor.defaults only; MFD_RESOURCE_MONITOR is refused beside MFD_OBD_PHONE) for per-task CPU lines of the imu tasks (#150, local only; docs/verification/board/imu.md)
live-lvpsram-base|ordinary|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_HEAP_REFRESH_LOG=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults|The live image with heap and refresh-time log lines only: the baseline for live-lvpsram (local only; docs/verification/display/lvgl-psram.md)
live-lvpsram|ordinary|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_HEAP_REFRESH_LOG=ON -DMFD_LVGL_PSRAM=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults|The live image with heap and refresh-time log lines and LVGL object memory in PSRAM (local only; docs/verification/display/lvgl-psram.md)
live-lvpsram-retained|ordinary|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_HEAP_REFRESH_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults|live-lvpsram with the retained Speed and RPM scene (default-off prototype, docs/verification/display/speedrpm-redraw.md); local only
live-lvpsram-scenes|ordinary|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_HEAP_REFRESH_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_GEN3_RETAINED_SCENES=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults|live-lvpsram-retained plus the retained Telemetry, Navigation and Hybrid scenes (default-off prototype); local only
ribbon-live-base|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_STARTUP_HANDOFF_LOG=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults|live with hand-off timing lines only: the baseline for ribbon-live (local only; docs/verification/display/ribbon-transition.md)
ribbon-live|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_STARTUP_HANDOFF_LOG=ON -DMFD_RIBBON_TRANSITION=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults|live with the ribbon-away transition after the startup animation and hand-off timing lines (local only; docs/verification/display/ribbon-transition.md)
links-base|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_HEAP_REFRESH_LOG=ON -DMFD_STARTUP_HANDOFF_LOG=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults|live with heap and hand-off log lines only: the baseline for links-parallel (local only; docs/verification/radio/parallel-links.md)
links-parallel|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_HEAP_REFRESH_LOG=ON -DMFD_STARTUP_HANDOFF_LOG=ON -DMFD_STARTUP_PARALLEL_LINKS=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults|live with the radios started during the startup animation (default-off option, #75) and heap and hand-off log lines (local only; docs/verification/radio/parallel-links.md)
links-fault|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_HEAP_REFRESH_LOG=ON -DMFD_STARTUP_HANDOFF_LOG=ON -DMFD_STARTUP_PARALLEL_LINKS=ON -DMFD_STARTUP_FAULT_FLASH=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults|links-parallel plus a flash-word fault injector for the startup fallbacks (test only, never distribute; docs/verification/radio/parallel-links.md)
links-core0|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_STARTUP_PARALLEL_LINKS=ON -DMFD_HEAP_REFRESH_LOG=ON -DMFD_STARTUP_HANDOFF_LOG=ON -DMFD_STARTUP_LINKS_CORE=0|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults|live with the links task pinned to core 0, heap and hand-off log lines (local only, test of the slow link start; docs/verification/radio/parallel-links.md)
links-core1|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON -DMFD_LVGL_PSRAM=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_GEN3_RETAINED_SCENES=ON -DMFD_STARTUP_PARALLEL_LINKS=ON -DMFD_HEAP_REFRESH_LOG=ON -DMFD_STARTUP_HANDOFF_LOG=ON -DMFD_STARTUP_LINKS_CORE=1|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults|live with the links task pinned to core 1, heap and hand-off log lines (local only, test of the slow link start; docs/verification/radio/parallel-links.md)
ancs|bench|-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_ANCS_CAPTURE=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults|ANCS capture on the live image, off at every boot (bench, local only; validation plan stages B-D)
obd|bench|-DMFD_ENDURANCE=ON -DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_BENCH=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-central.defaults|Read-only OBD acquisition state machine on the Vgate (#15)
coex|diagnostic|-DMFD_ENDURANCE=ON -DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_COEX_BENCH=ON|sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.coex.defaults|Combined BLE and Wi-Fi diagnostic
qemu-endurance|emulator|-DMFD_ENDURANCE=ON -DMFD_VIRTUAL_PANEL=ON|sdkconfig.defaults;../virtual/sdkconfig.qemu.defaults|Espressif QEMU endurance image; never flash
qemu-imu|emulator|-DMFD_ENDURANCE=ON -DMFD_VIRTUAL_PANEL=ON -DMFD_IMU=ON|sdkconfig.defaults;../virtual/sdkconfig.qemu.defaults|Emulator endurance image with the QMI8658 sampler (#150, docs/verification/board/imu.md); never flash
qemu-refresh-log|emulator|-DMFD_ENDURANCE=ON -DMFD_VIRTUAL_PANEL=ON -DMFD_REFRESH_LOG=ON|sdkconfig.defaults;../virtual/sdkconfig.qemu.defaults|QEMU endurance image with the per-refresh log (Speed and RPM redraw study); never flash
qemu-refresh-log-retained|emulator|-DMFD_ENDURANCE=ON -DMFD_VIRTUAL_PANEL=ON -DMFD_REFRESH_LOG=ON -DMFD_GEN3_RETAINED_SPEED=ON|sdkconfig.defaults;../virtual/sdkconfig.qemu.defaults|As qemu-refresh-log, with the retained Speed and RPM scene (default-off prototype); never flash
qemu-refresh-log-scenes|emulator|-DMFD_ENDURANCE=ON -DMFD_VIRTUAL_PANEL=ON -DMFD_REFRESH_LOG=ON -DMFD_GEN3_RETAINED_SPEED=ON -DMFD_GEN3_RETAINED_SCENES=ON|sdkconfig.defaults;../virtual/sdkconfig.qemu.defaults|As qemu-refresh-log-retained, plus the retained Telemetry, Navigation and Hybrid scenes (default-off prototype); never flash
ribbon-emu-base|emulator|-DMFD_ENDURANCE=ON -DMFD_VIRTUAL_PANEL=ON -DMFD_LVGL_PSRAM=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_STARTUP_HANDOFF_LOG=ON|sdkconfig.defaults;../virtual/sdkconfig.qemu.defaults|Emulator image: startup animation then the abrupt cut, hand-off timing lines (docs/verification/display/ribbon-transition.md); never flash
ribbon-emu|emulator|-DMFD_ENDURANCE=ON -DMFD_VIRTUAL_PANEL=ON -DMFD_LVGL_PSRAM=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_STARTUP_HANDOFF_LOG=ON -DMFD_RIBBON_TRANSITION=ON|sdkconfig.defaults;../virtual/sdkconfig.qemu.defaults|Emulator image: startup animation then the ribbon-away transition; never flash
ribbon-emu-dump|emulator|-DMFD_ENDURANCE=ON -DMFD_VIRTUAL_PANEL=ON -DMFD_LVGL_PSRAM=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_STARTUP_HANDOFF_LOG=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_FRAME_DUMP=ON -DMFD_RIBBON_STEP_US=66667|sdkconfig.defaults;../virtual/sdkconfig.qemu.defaults;sdkconfig.frame-dump.defaults|Emulator image as ribbon-emu plus a console dump of the flushed areas, on a virtual clock of 66.667 ms per refresh (15 fps, frame capture); never flash
ribbon-emu-dump30|emulator|-DMFD_ENDURANCE=ON -DMFD_VIRTUAL_PANEL=ON -DMFD_LVGL_PSRAM=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_STARTUP_HANDOFF_LOG=ON -DMFD_RIBBON_TRANSITION=ON -DMFD_FRAME_DUMP=ON -DMFD_RIBBON_STEP_US=33333|sdkconfig.defaults;../virtual/sdkconfig.qemu.defaults;sdkconfig.frame-dump.defaults|As ribbon-emu-dump at 33.333 ms per refresh (30 fps); never flash
'

# Retired variants (owner decision, 2026-12-02): finished qualification benches whose results are recorded in
# the verification documents. They stay in the table so a record's image can still be rebuilt by name, but
# `all`, and therefore CI, skips them, so nothing checks that they still compile. Their source is unchanged.
RETIRED='rtc wifi ble-central ble-peripheral ble-dual cts cts-persist vgate vgate-cts coex'

# CI images (owner decision, 2026-12-02): `all`, and therefore CI, builds only the images that run on the
# bike. This is an allowlist: every other variant that is not retired is local only (the mock dashboard, the
# endurance, OBD and link-timing benches, the emulator images). Build those by name; nothing checks that they
# still compile. A new variant is local only until it is added here.
CI_IMAGES='live'

BASE_IMAGE='espressif/idf@sha256:bf72fe7a15c22849a9a94147301165a545fb8905d97c176cf748e3e4614cac84'
PROJECT_DIR=firmware/waveshare

variant_row() {
  local row
  row=$(printf '%s\n' "$VARIANTS" | awk -F'|' -v n="$1" 'NF && $1 == n')
  [[ -n "$row" ]] || { echo "build.sh: unknown variant '$1' (see --list)" >&2; return 1; }
  printf '%s\n' "$row"
}

variant_names() { printf '%s\n' "$VARIANTS" | awk -F'|' 'NF {print $1}'; }
is_retired() { [[ " $RETIRED " == *" $1 "* ]]; }
is_ci_image() { [[ " $CI_IMAGES " == *" $1 "* ]]; }
is_local_only() { ! is_retired "$1" && ! is_ci_image "$1"; }
active_names() {
  local n
  for n in $(variant_names); do
    if is_ci_image "$n"; then printf '%s\n' "$n"; fi
  done
}

# ---------------------------------------------------------------------------------------------------
# Inside the container: build one variant and write its manifest.
# ---------------------------------------------------------------------------------------------------
if [[ "${1:-}" == "--in-container" ]]; then
  name=$2
  IFS='|' read -r _ kind options layers description < <(variant_row "$name")
  cd "/repo/$PROJECT_DIR"
  build_dir="builds/$name"
  rm -rf "$build_dir"
  mkdir -p "$build_dir"
  lock_before=$(sha256sum dependencies.lock | cut -d' ' -f1)
  [[ -n "${MFD_PROJECT_VER:-}" ]] || { echo "build.sh: no MFD_PROJECT_VER from the host" >&2; exit 1; }
  # PROJECT_VER given here wins over ESP-IDF's own `git describe`; the emulator image's marker, set in
  # CMakeLists.txt, still wins over this.
  # shellcheck disable=SC2086  # options is a space-separated list of -D arguments without spaces
  nice -n 10 idf.py -B "$build_dir" -DSDKCONFIG="$build_dir/sdkconfig" "-DPROJECT_VER=$MFD_PROJECT_VER" \
    $options "-DSDKCONFIG_DEFAULTS=$layers" build
  lock_after=$(sha256sum dependencies.lock | cut -d' ' -f1)
  if [[ "$lock_before" != "$lock_after" ]]; then
    echo "build.sh: $name changed dependencies.lock; the component set is not the pinned one" >&2
    exit 1
  fi
  # Images that may be distributed (ordinary) get the third-party notices for what was linked (#57). Linked
  # code that no reviewed package covers fails the build. Bench, diagnostic and emulator images are never
  # distributed and get none.
  if [[ "$kind" == ordinary ]]; then
    python /repo/firmware/third_party_notices.py --variant="$name" --build-dir="$build_dir"
  fi
  # '=' keeps argparse from reading an option list that starts with -D as a flag.
  python /repo/firmware/build_manifest.py --variant="$name" --kind="$kind" --description="$description" \
    --options="$options" --layers="$layers" --build-dir="$build_dir" \
    --output "$build_dir/mfd-build-manifest.json"
  exit 0
fi

# ---------------------------------------------------------------------------------------------------
# On the host.
# ---------------------------------------------------------------------------------------------------
usage() { sed -n '2,/^set -euo/p' "$0" | grep '^#' | sed 's/^# \{0,1\}//'; }

repo_unix=$(cd "$(dirname "$0")/.." && pwd)
checkout_dirty() { if [[ -n "$(git -C "$repo_unix" status --porcelain)" ]]; then echo true; else echo false; fi; }

# The version described in the header. Computed on the host, where Git can always read the checkout
# (inside the container a worktree's .git file points at a host path).
project_version() {
  local dirty=$1 version
  version=$(git -C "$repo_unix" describe --tags --match 'v[0-9]*.[0-9]*.[0-9]*' --exclude 'v*-*' \
    --abbrev=12 2>/dev/null) ||
    version="v0.0.0-g$(git -C "$repo_unix" rev-parse --short=12 HEAD)"
  if [[ "$dirty" == true ]]; then version+="-dirty"; fi
  if [[ ${#version} -gt 31 ]]; then
    echo "build.sh: version '$version' is longer than the app descriptor's 31 characters" >&2
    return 1
  fi
  printf '%s\n' "$version"
}

case "${1:-}" in
  "") usage; exit 2 ;;
  -h|--help) usage; exit 0 ;;
  --version) project_version "$(checkout_dirty)"; exit ;;
  --list)
    printf '%s\n' "$VARIANTS" | awk -F'|' -v retired=" $RETIRED " -v ci=" $CI_IMAGES " \
      'NF {printf "%-15s %-10s %s%s\n", $1, $2, $5, (index(retired, " " $1 " ") ? "  [retired: not in all or CI]" : index(ci, " " $1 " ") ? "" : "  [local only: not in all or CI]")}'
    exit 0 ;;
esac

if [[ "$1" == "all" ]]; then
  [[ $# -eq 1 ]] || { echo "build.sh: 'all' takes no other variants" >&2; exit 2; }
  mapfile -t selected < <(active_names)
else
  selected=("$@")
fi
for name in "${selected[@]}"; do
  variant_row "$name" > /dev/null
  if is_retired "$name"; then echo "build.sh: note: '$name' is retired; CI no longer builds it, so it may not compile" >&2; fi
  if is_local_only "$name"; then echo "build.sh: note: '$name' is local only; CI does not build it, so it may not compile" >&2; fi
done

# Git Bash: give Docker a Windows path; a POSIX path such as /tmp/... would resolve inside the VM.
repo_mount=$(cd "$repo_unix" && { pwd -W 2>/dev/null || pwd; })

commit=$(git -C "$repo_unix" rev-parse HEAD)
dirty=$(checkout_dirty)
version=$(project_version "$dirty")
echo "build.sh: app version $version" >&2

# The image tag follows the build context's content, so editing firmware/docker builds a new image.
# Hash "name content-hash" lines, not sha256sum's own output, whose format differs on Git Bash ('*name').
context_sha=$(cd "$repo_unix/firmware/docker" && for f in Dockerfile .dockerignore bench-build-requirements.txt \
  bench-requirements.txt; do printf '%s %s\n' "$f" "$(sha256sum < "$f" | cut -d' ' -f1)"; done \
  | sha256sum | cut -d' ' -f1)
if [[ -n "${MFD_IMAGE:-}" ]]; then
  image=$MFD_IMAGE
  image_source=override
else
  image="interceptor650-mfd-idf:ctx-${context_sha:0:16}"
  image_source=firmware/docker
  if ! docker image inspect "$image" > /dev/null 2>&1; then
    echo "build.sh: building $image from firmware/docker" >&2
    docker build -t "$image" "$repo_mount/firmware/docker"
  fi
fi
image_id=$(docker image inspect --format '{{.Id}}' "$image")
image_base=$(docker image inspect --format '{{index .Config.Labels "org.opencontainers.image.base.name"}}' "$image" 2>/dev/null || true)
if [[ "$image_source" == override ]]; then
  echo "build.sh: MFD_IMAGE override; the manifest records its declared base (${image_base:-none})" >&2
elif [[ "$image_base" != "docker.io/$BASE_IMAGE" ]]; then
  echo "build.sh: $image does not declare base $BASE_IMAGE" >&2
  exit 1
fi

cache_args=()
if [[ -n "${MFD_CCACHE_DIR:-}" ]]; then
  cache_args=(-v "${MFD_CCACHE_DIR}:/ccache" -e CCACHE_DIR=/ccache -e CCACHE_BASEDIR=/repo -e CCACHE_NOHASHDIR=1)
fi

# Every selected variant is attempted; a failed one leaves no manifest (its directory is cleared first).
failed=()
for name in "${selected[@]}"; do
  echo "build.sh: building $name" >&2
  # --init: Ctrl-C and SIGTERM reach the build (bash as PID 1 would ignore them).
  if ! MSYS_NO_PATHCONV=1 docker run --rm --init --cpus="${MFD_BUILD_CPUS:-4}" --memory=6g \
      -v "$repo_mount:/repo" ${cache_args[@]+"${cache_args[@]}"} -w /repo \
      -e MFD_SOURCE_COMMIT="$commit" -e MFD_SOURCE_DIRTY="$dirty" -e MFD_SOURCE_HEAD="${MFD_SOURCE_HEAD:-}" \
      -e MFD_PROJECT_VER="$version" \
      -e MFD_IMAGE_REF="$image" -e MFD_IMAGE_ID="$image_id" -e MFD_IMAGE_SOURCE="$image_source" \
      -e MFD_IMAGE_CONTEXT_SHA256="$context_sha" -e MFD_BASE_IMAGE="${image_base#docker.io/}" \
      -e MFD_CCACHE="${MFD_CCACHE_DIR:+persistent}" \
      "$image" bash /repo/firmware/build.sh --in-container "$name"; then
    echo "build.sh: $name FAILED" >&2
    failed+=("$name")
    continue
  fi
  echo "build.sh: $name -> $PROJECT_DIR/builds/$name/mfd-build-manifest.json" >&2
done
if [[ ${#failed[@]} -gt 0 ]]; then
  echo "build.sh: FAILED: ${failed[*]}" >&2
  exit 1
fi
echo "build.sh: built ${#selected[@]} variant(s): ${selected[*]}" >&2
