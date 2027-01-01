# The face is the gen3 design (docs/research/mfd-hmi-gen3.md): gen3_face.cpp, its fonts gen3_<family><size>.c
# (tools/fonts/gen3_fonts.py) and icons gen3_icons.c (tools/icons/gen3_icons.py). The gen2 face and its fonts were dropped
# (owner, 2026-12-13); every screen, the maintenance screen included, draws these fonts. The three earlier faces (Cool
# minimalist, Warm minimalist, Instrument-inspired) stay in the tree as source only: dashboard.cpp and their fonts
# (mfd_*.c, dial_*.c) are compiled only with -DMFD_LEGACY_FACES=ON, which is OFF by default and which no
# firmware/build.sh variant and no CI job sets. They draw stock Montserrat fonts, which the image no longer carries, so
# that option does not build.
# MFD_COREDUMP_TEST: the bench-only core dump test image (variant `coredump-test`, local only, never distributed; see
# coredump_test.c and docs/log-download.md). A component of one source file: no panel, LVGL, radios or SD card.
if(MFD_COREDUMP_TEST)
    idf_component_register(SRCS "coredump_test.c" INCLUDE_DIRS "."
        PRIV_REQUIRES driver esp_driver_usb_serial_jtag espcoredump app_update esp_app_format nvs_flash esp_partition esp_system esp_timer)
    return()
endif()
set(MFD_FACE_SOURCES "gen3_face.cpp" "gen3_clock.cpp" "gen3_icons.c" "gen3_l14.c" "gen3_l16.c" "gen3_l19.c" "gen3_l22.c"
    "gen3_l23.c" "gen3_l28.c" "gen3_l30.c" "gen3_l32.c" "gen3_l42.c" "gen3_l44.c" "gen3_l56.c" "gen3_l64.c" "gen3_l76.c"
    "gen3_o23.c" "gen3_o40.c" "gen3_o121.c")
if(MFD_LEGACY_FACES)
    list(APPEND MFD_FACE_SOURCES "dashboard.cpp" "mfd_132.c" "mfd_76.c" "mfd_67.c" "mfd_43.c" "dial_101.c" "dial_66.c"
         "dial_59.c" "dial_40.c")
endif()
idf_component_register(SRCS "panel.c" "mock_dashboard.cpp" "rtc.cpp" ${MFD_FACE_SOURCES} INCLUDE_DIRS "." "../../include" "../../../simulator")

if(MFD_LEGACY_FACES)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_LEGACY_FACES=1)
endif()
# The vendor LVGL header's lv_obj_remove_style_all() ORs two enumerations, which C++20 deprecates. It warned in every C++
# file here that includes lvgl.h; the vendor tree is pinned and not edited, so the diagnostic is turned off for them.
target_compile_options(${COMPONENT_LIB} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wno-deprecated-enum-enum-conversion>)

if(MFD_ENDURANCE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_ENDURANCE=1)
endif()
if(MFD_WIFI_BENCH)
    if(NOT MFD_ENDURANCE OR CONFIG_BT_ENABLED OR CONFIG_ESP_WIFI_NVS_ENABLED)
        message(FATAL_ERROR "Wi-Fi qualification requires endurance mode, Bluetooth disabled and Wi-Fi NVS disabled")
    endif()
    target_sources(${COMPONENT_LIB} PRIVATE wifi_bench.c wifi_transport.c)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_WIFI_BENCH=1)
endif()
if(MFD_RTC_BENCH)
    if(MFD_WIFI_BENCH OR MFD_BLE_BENCH OR MFD_CTS_BENCH)
        message(FATAL_ERROR "RTC qualification, Wi-Fi qualification, BLE qualification and the CTS bench are separate builds")
    endif()
    target_sources(${COMPONENT_LIB} PRIVATE rtc_bench.cpp)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_RTC_BENCH=1)
endif()
if(MFD_VIRTUAL_PANEL)
    # Emulator-only image for Espressif QEMU (docs/verification/build/virtual.md): no panel commands and
    # no touch polling (Touch_Init's single boot write still runs and times out). The app version
    # reads emulator-only-do-not-flash. Never flash it; the radio, RTC and CTS benches need hardware.
    if(MFD_WIFI_BENCH OR MFD_BLE_BENCH OR MFD_RTC_BENCH OR MFD_CTS_BENCH OR NOT CONFIG_ESP_CONSOLE_UART_DEFAULT)
        message(FATAL_ERROR "MFD_VIRTUAL_PANEL requires ../virtual/sdkconfig.qemu.defaults and no bench option")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_VIRTUAL_PANEL=1)
endif()
# Draw-buffer study (#34, docs/research/psram-display-buffers.md). Defaults keep the reviewed
# layout: two internal DMA-capable draw buffers.
#   MFD_DRAW_BUFFERS=internal|psram   MFD_SINGLE_DRAW_BUFFER=ON   MFD_DOUBLE_DRAW_BUFFER=ON
#   MFD_PSRAM_TX=staged|direct|bounce (psram only; staged = ESP-IDF driver copy per transfer)
#   MFD_FLUSH_TRACE=ON (needs sdkconfig.flush-trace.defaults; includes the partial-update workload)
#   MFD_PARTIAL_STRESS=ON (the narrow-area workload alone, for plain timing builds)
if(MFD_DRAW_BUFFERS STREQUAL "psram")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_DRAW_BUFFERS_PSRAM=1)
elseif(MFD_DRAW_BUFFERS AND NOT MFD_DRAW_BUFFERS STREQUAL "internal")
    message(FATAL_ERROR "MFD_DRAW_BUFFERS must be internal or psram")
endif()
if(MFD_PSRAM_TX AND NOT MFD_DRAW_BUFFERS STREQUAL "psram")
    message(FATAL_ERROR "MFD_PSRAM_TX applies only with MFD_DRAW_BUFFERS=psram")
endif()
if(MFD_PSRAM_TX STREQUAL "direct")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_PSRAM_TX_DIRECT=1)
elseif(MFD_PSRAM_TX STREQUAL "bounce")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_PSRAM_TX_BOUNCE=1)
elseif(MFD_PSRAM_TX AND NOT MFD_PSRAM_TX STREQUAL "staged")
    message(FATAL_ERROR "MFD_PSRAM_TX must be staged, direct or bounce")
endif()
# The 58-row radio images (MFD_REDUCED_DRAW_BUFFERS) use one draw buffer, owner-approved on 2026-12-01 after
# the physical qualification (docs/verification/display/draw-buffers.md). MFD_DOUBLE_DRAW_BUFFER=ON restores two,
# for baselines and the study matrix.
if(MFD_DOUBLE_DRAW_BUFFER AND MFD_SINGLE_DRAW_BUFFER)
    message(FATAL_ERROR "MFD_DOUBLE_DRAW_BUFFER and MFD_SINGLE_DRAW_BUFFER are exclusive")
endif()
if(MFD_SINGLE_DRAW_BUFFER OR (MFD_REDUCED_DRAW_BUFFERS AND NOT MFD_DOUBLE_DRAW_BUFFER))
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_SINGLE_DRAW_BUFFER=1)
endif()
if(MFD_PARTIAL_STRESS)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_PARTIAL_STRESS=1)
endif()
if(MFD_FLUSH_TRACE)
    if(NOT CONFIG_HEAP_USE_HOOKS)
        message(FATAL_ERROR "MFD_FLUSH_TRACE requires sdkconfig.flush-trace.defaults (CONFIG_HEAP_USE_HOOKS)")
    endif()
    target_sources(${COMPONENT_LIB} PRIVATE flush_trace.c)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_FLUSH_TRACE=1)
endif()
# Speed and RPM redraw investigation (docs/verification/display/speedrpm-redraw.md), both default-off:
#   MFD_REFRESH_LOG=ON: one log line per LVGL refresh with the pixels, flush count and bounding box
#   MFD_GEN3_RETAINED_SPEED=ON: the gen3 Speed and RPM mode keeps its objects and changes only what differs
if(MFD_REFRESH_LOG)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_REFRESH_LOG=1)
endif()
if(MFD_GEN3_RETAINED_SPEED)
    if(MFD_LEGACY_FACES)
        message(FATAL_ERROR "MFD_GEN3_RETAINED_SPEED applies to the gen3 face only")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_GEN3_RETAINED_SPEED=1)
endif()
#   MFD_GEN3_RETAINED_SCENES=ON: the gen3 Telemetry, Navigation and Hybrid faces keep their objects too
if(MFD_GEN3_RETAINED_SCENES)
    if(MFD_LEGACY_FACES)
        message(FATAL_ERROR "MFD_GEN3_RETAINED_SCENES applies to the gen3 face only")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_GEN3_RETAINED_SCENES=1)
endif()
# Physical qualification diagnostics for the draw-buffer study (docs/verification/display/draw-buffers.md).
#   MFD_RESOURCE_MONITOR=ON (needs sdkconfig.resource-monitor.defaults): 1 Hz CPU, heap and stack line
#   MFD_NVS_STRESS=ON: an NVS write and commit about every 500 ms, next to workload flushes
#   MFD_CPU_CALIBRATE=ON (with MFD_RESOURCE_MONITOR): a known 50 % load on core 1
if(MFD_RESOURCE_MONITOR OR MFD_NVS_STRESS)
    if(MFD_RESOURCE_MONITOR AND NOT CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS)
        message(FATAL_ERROR "MFD_RESOURCE_MONITOR requires sdkconfig.resource-monitor.defaults")
    endif()
    if(MFD_BLE_BENCH STREQUAL "dual" OR MFD_CTS_BENCH OR MFD_RTC_BENCH)
        message(FATAL_ERROR "MFD_RESOURCE_MONITOR and MFD_NVS_STRESS are not used with the dual BLE (own monitor), CTS or RTC benches")
    endif()
    target_sources(${COMPONENT_LIB} PRIVATE resource_monitor.c)
    if(MFD_RESOURCE_MONITOR)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_RESOURCE_MONITOR=1)
    endif()
    if(MFD_NVS_STRESS)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_NVS_STRESS=1)
    endif()
    if(MFD_CPU_CALIBRATE)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_CPU_CALIBRATE=1)
    endif()
endif()
if(MFD_REDUCED_DRAW_BUFFERS)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_REDUCED_DRAW_BUFFERS=1)
endif()
if(MFD_BLE_BENCH)
    # MFD_BLE_BENCH selects one image: central, peripheral, or dual (both roles concurrently).
    if(NOT MFD_ENDURANCE OR MFD_WIFI_BENCH OR MFD_CTS_BENCH OR NOT CONFIG_BT_NIMBLE_ENABLED OR CONFIG_BT_NIMBLE_NVS_PERSIST
       OR CONFIG_BT_NIMBLE_SM_LEGACY OR NOT CONFIG_BT_NIMBLE_SM_SC)
        message(FATAL_ERROR "BLE qualification requires endurance mode, no Wi-Fi bench, NimBLE with LE Secure Connections only and no persistent bonds")
    endif()
    if(MFD_BLE_BENCH STREQUAL "dual")
        # Concurrent central and peripheral on one host (Phase 2). Both links, both GATT roles.
        if(NOT MFD_REDUCED_DRAW_BUFFERS OR NOT CONFIG_BT_NIMBLE_ROLE_CENTRAL OR NOT CONFIG_BT_NIMBLE_ROLE_PERIPHERAL
           OR NOT CONFIG_BT_NIMBLE_GATT_CLIENT OR NOT CONFIG_BT_NIMBLE_GATT_SERVER
           OR CONFIG_BT_NIMBLE_MAX_CONNECTIONS LESS 2 OR NOT CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS)
            message(FATAL_ERROR "MFD_BLE_BENCH=dual requires the 58-row draw buffers and sdkconfig.ble-dual.defaults")
        endif()
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_BLE_DUAL=1 MFD_BLE_BENCH=1)
        target_sources(${COMPONENT_LIB} PRIVATE ble_dual.c ble_frames.c)
    elseif(MFD_BLE_BENCH STREQUAL "central" AND CONFIG_BT_NIMBLE_ROLE_CENTRAL AND CONFIG_BT_NIMBLE_GATT_SERVER)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_BLE_CENTRAL=1)
    elseif(MFD_BLE_BENCH STREQUAL "peripheral" AND CONFIG_BT_NIMBLE_ROLE_PERIPHERAL AND NOT CONFIG_BT_NIMBLE_ROLE_CENTRAL)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_BLE_PERIPHERAL=1)
    else()
        message(FATAL_ERROR "MFD_BLE_BENCH must be central, peripheral or dual with the matching role sdkconfig")
    endif()
    if(NOT MFD_BLE_BENCH STREQUAL "dual")
        target_sources(${COMPONENT_LIB} PRIVATE ble_bench.c ble_frames.c ble_${MFD_BLE_BENCH}.c)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_BLE_BENCH=1)
    endif()
endif()
if(MFD_CTS_BENCH)
    # Phone time over the Bluetooth Current Time Service: the board advertises as a peripheral
    # and reads the phone's GATT server. NimBLE's GATT client depends on the central-role option,
    # so that role is compiled in; the firmware never scans or initiates a connection.
    # MFD_CTS_PERSIST (owner-authorized 2026-11-30) keeps bonds and one identity address in NVS;
    # it is the only image allowed persistent bonds, and it requires them.
    if(MFD_CTS_PERSIST AND NOT CONFIG_BT_NIMBLE_NVS_PERSIST)
        message(FATAL_ERROR "MFD_CTS_PERSIST requires sdkconfig.ble-cts-persist.defaults")
    endif()
    if(NOT MFD_CTS_PERSIST AND CONFIG_BT_NIMBLE_NVS_PERSIST)
        message(FATAL_ERROR "Persistent NimBLE bonds are allowed only with MFD_CTS_PERSIST")
    endif()
    if(MFD_WIFI_BENCH OR MFD_BLE_BENCH OR MFD_RTC_BENCH OR NOT MFD_REDUCED_DRAW_BUFFERS
       OR NOT CONFIG_BT_NIMBLE_ENABLED OR CONFIG_BT_NIMBLE_SM_LEGACY
       OR NOT CONFIG_BT_NIMBLE_SM_SC OR NOT CONFIG_BT_NIMBLE_ROLE_PERIPHERAL OR NOT CONFIG_BT_NIMBLE_GATT_CLIENT)
        message(FATAL_ERROR "The CTS bench is a separate build and requires the 58-row draw buffers, NimBLE with LE Secure Connections only, the peripheral role and the GATT client")
    endif()
    target_sources(${COMPONENT_LIB} PRIVATE cts_bench.c cts_clock.cpp)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_CTS_BENCH=1)
    if(MFD_CTS_PERSIST)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_CTS_PERSIST=1)
    endif()
endif()
if(MFD_COEX_BENCH)
    # Combined-radio diagnostic (docs/verification/radio/virtual-coex.md): BLE central and peripheral on one
    # NimBLE host plus a Wi-Fi station, with the endurance dashboard. Runtime settings come from NVS.
    if(NOT MFD_ENDURANCE OR MFD_WIFI_BENCH OR MFD_BLE_BENCH OR MFD_RTC_BENCH OR MFD_CTS_BENCH OR MFD_VIRTUAL_PANEL
       OR NOT MFD_REDUCED_DRAW_BUFFERS OR NOT CONFIG_BT_NIMBLE_ROLE_CENTRAL OR NOT CONFIG_BT_NIMBLE_ROLE_PERIPHERAL
       OR NOT CONFIG_BT_NIMBLE_GATT_CLIENT OR CONFIG_BT_NIMBLE_MAX_CONNECTIONS LESS 2 OR CONFIG_BT_NIMBLE_NVS_PERSIST
       OR CONFIG_BT_NIMBLE_EXT_ADV OR NOT CONFIG_FREERTOS_USE_TRACE_FACILITY)
        message(FATAL_ERROR "MFD_COEX_BENCH requires endurance mode, the 58-row draw buffers, no other bench option and sdkconfig.ble.defaults;sdkconfig.coex.defaults")
    endif()
    target_sources(${COMPONENT_LIB} PRIVATE coex_bench.c ble_frames.c)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_COEX_BENCH=1)
endif()
if(MFD_VGATE_BENCH)
    # The board as BLE central and GATT client of the delivered Vgate adapter (docs/verification/obd/vgate-bench.md).
    # Read-only: only ATI, AT@1 and ATRV are ever sent. The adapter's voltage feeds the real application.
    if(NOT MFD_ENDURANCE OR MFD_WIFI_BENCH OR MFD_BLE_BENCH OR MFD_RTC_BENCH OR MFD_CTS_BENCH OR MFD_COEX_BENCH
       OR MFD_VIRTUAL_PANEL OR NOT MFD_REDUCED_DRAW_BUFFERS OR NOT CONFIG_BT_NIMBLE_ROLE_CENTRAL
       OR NOT CONFIG_BT_NIMBLE_GATT_CLIENT OR CONFIG_BT_NIMBLE_NVS_PERSIST OR CONFIG_BT_NIMBLE_EXT_ADV
       OR MFD_RESOURCE_MONITOR OR MFD_NVS_STRESS)
        message(FATAL_ERROR "MFD_VGATE_BENCH requires endurance mode, the 58-row draw buffers, no other bench option (Wi-Fi is never started) and sdkconfig.ble.defaults;sdkconfig.ble-central.defaults")
    endif()
    target_sources(${COMPONENT_LIB} PRIVATE vgate_bench.c)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_VGATE_BENCH=1)
endif()
if(MFD_VGATE_CTS_BENCH)
    # Two links on one NimBLE host (docs/verification/obd/vgate-cts-bench.md): the Vgate client (central; only ATI,
    # AT@1 and ATRV) and the phone-time client (peripheral; CTS reads only). cts_bench.c owns the host and
    # starts the Vgate client; the dashboard is the Vgate bench's live path with the rider clock.
    if(NOT MFD_ENDURANCE OR MFD_WIFI_BENCH OR MFD_BLE_BENCH OR MFD_RTC_BENCH OR MFD_CTS_BENCH OR MFD_COEX_BENCH
       OR MFD_VGATE_BENCH OR MFD_VIRTUAL_PANEL OR NOT MFD_REDUCED_DRAW_BUFFERS OR MFD_RESOURCE_MONITOR OR MFD_NVS_STRESS
       OR NOT CONFIG_BT_NIMBLE_ENABLED OR NOT CONFIG_BT_NIMBLE_ROLE_CENTRAL OR NOT CONFIG_BT_NIMBLE_ROLE_PERIPHERAL
       OR NOT CONFIG_BT_NIMBLE_GATT_CLIENT OR CONFIG_BT_NIMBLE_MAX_CONNECTIONS LESS 2 OR CONFIG_BT_NIMBLE_SM_LEGACY
       OR NOT CONFIG_BT_NIMBLE_SM_SC OR CONFIG_BT_NIMBLE_EXT_ADV OR CONFIG_BT_CTRL_BLE_MAX_ACT LESS 4)
        message(FATAL_ERROR "MFD_VGATE_CTS_BENCH requires endurance mode, the 58-row draw buffers, no other bench option and sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults[;sdkconfig.ble-cts-persist.defaults];sdkconfig.vgate-cts.defaults")
    endif()
    if(MFD_CTS_PERSIST AND NOT CONFIG_BT_NIMBLE_NVS_PERSIST)
        message(FATAL_ERROR "MFD_CTS_PERSIST requires sdkconfig.ble-cts-persist.defaults")
    endif()
    if(NOT MFD_CTS_PERSIST AND CONFIG_BT_NIMBLE_NVS_PERSIST)
        message(FATAL_ERROR "Persistent NimBLE bonds are allowed only with MFD_CTS_PERSIST")
    endif()
    target_sources(${COMPONENT_LIB} PRIVATE vgate_bench.c cts_bench.c cts_clock.cpp)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_VGATE_CTS_BENCH=1 MFD_VGATE_BENCH=1 MFD_CTS_BENCH=1)
    if(MFD_CTS_PERSIST)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_CTS_PERSIST=1)
    endif()
endif()
if(MFD_OBD_BENCH)
    # Read-only OBD acquisition (#15): the portable state machine in firmware/include/mfd/obd_acquisition.hpp
    # drives the Vgate over vgate_bench.c's link layer (its fixed command loop is not compiled). Every command
    # comes from the allowlist table in obd.hpp. Adapter link only; Wi-Fi is never started.
    if(NOT MFD_ENDURANCE OR MFD_WIFI_BENCH OR MFD_BLE_BENCH OR MFD_RTC_BENCH OR MFD_CTS_BENCH OR MFD_COEX_BENCH
       OR MFD_VGATE_BENCH OR MFD_VGATE_CTS_BENCH OR MFD_VIRTUAL_PANEL OR NOT MFD_REDUCED_DRAW_BUFFERS
       OR NOT CONFIG_BT_NIMBLE_ROLE_CENTRAL OR NOT CONFIG_BT_NIMBLE_GATT_CLIENT OR CONFIG_BT_NIMBLE_NVS_PERSIST
       OR CONFIG_BT_NIMBLE_EXT_ADV OR MFD_RESOURCE_MONITOR OR MFD_NVS_STRESS)
        message(FATAL_ERROR "MFD_OBD_BENCH requires endurance mode, the 58-row draw buffers, no other bench option (Wi-Fi is never started) and sdkconfig.ble.defaults;sdkconfig.ble-central.defaults")
    endif()
    target_sources(${COMPONENT_LIB} PRIVATE vgate_bench.c obd_bench.cpp)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_OBD_BENCH=1)
endif()
if(MFD_OBD_PHONE)
    # The live image: read-only OBD acquisition on the Vgate (the MFD_OBD_BENCH supervisor) and phone time over the
    # Current Time Service with persistent bonds (the MFD_CTS_PERSIST client) on one NimBLE host, as qualified for
    # MFD_VGATE_CTS_BENCH (docs/verification/obd/vgate-cts-bench.md), with the gen2 face and touch. Wi-Fi is never started.
    if(MFD_ENDURANCE OR MFD_WIFI_BENCH OR MFD_BLE_BENCH OR MFD_RTC_BENCH OR MFD_CTS_BENCH OR MFD_COEX_BENCH
       OR MFD_VGATE_BENCH OR MFD_VGATE_CTS_BENCH OR MFD_OBD_BENCH OR MFD_CTS_PERSIST OR MFD_VIRTUAL_PANEL
       OR NOT MFD_REDUCED_DRAW_BUFFERS OR MFD_RESOURCE_MONITOR OR MFD_NVS_STRESS
       OR NOT CONFIG_BT_NIMBLE_ENABLED OR NOT CONFIG_BT_NIMBLE_ROLE_CENTRAL OR NOT CONFIG_BT_NIMBLE_ROLE_PERIPHERAL
       OR NOT CONFIG_BT_NIMBLE_GATT_CLIENT OR CONFIG_BT_NIMBLE_MAX_CONNECTIONS LESS 2 OR CONFIG_BT_NIMBLE_SM_LEGACY
       OR NOT CONFIG_BT_NIMBLE_SM_SC OR CONFIG_BT_NIMBLE_EXT_ADV OR CONFIG_BT_CTRL_BLE_MAX_ACT LESS 4
       OR NOT CONFIG_BT_NIMBLE_NVS_PERSIST)
        message(FATAL_ERROR "MFD_OBD_PHONE is the only option of its image and requires the 58-row draw buffers and sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults")
    endif()
    # MFD_SCANNER (#130, docs/research/did-scanner.md): the identifier scanner image. The same sources with the adapter
    # link owned by the read-only UDS scan session (scanner.cpp) instead of the OBD acquisition (obd_bench.cpp).
    # Local-only variant `scanner`, flashed to the ota_0 slot; never a release image.
    if(MFD_SCANNER)
        set(mfd_obd_glue scanner.cpp)
        # The status page's 40 px banner font: in this image only (the bike images do not link it).
        target_sources(${COMPONENT_LIB} PRIVATE "gen3_l40.c")
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_SCANNER=1)
    else()
        set(mfd_obd_glue obd_bench.cpp)
    endif()
    target_sources(${COMPONENT_LIB} PRIVATE vgate_bench.c ${mfd_obd_glue} cts_bench.c cts_clock.cpp)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_OBD_PHONE=1 MFD_OBD_BENCH=1 MFD_CTS_BENCH=1 MFD_CTS_PERSIST=1)
    # The slot switch (#130): the console command `scanner` in live, `live` in the scanner image. Needs the OTA
    # partition table (firmware/waveshare/partitions.csv); without the scanner slot the command refuses.
    target_sources(${COMPONENT_LIB} PRIVATE boot_switch.c)
    # The fill-up trip counter (docs/research/fill-up-counter.md): 010D integrated into NVS, and its entry on the panel.
    target_sources(${COMPONENT_LIB} PRIVATE fillup_board.cpp fillup_panel.cpp)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_FILLUP=1)
endif()
# link_log.cpp: the unified LINK / LINKSTAT lines (docs/log-download.md), used by the adapter link layer and the pod listener.
if(MFD_VGATE_BENCH OR MFD_VGATE_CTS_BENCH OR MFD_OBD_BENCH OR MFD_OBD_PHONE)
    target_sources(${COMPONENT_LIB} PRIVATE link_log.cpp)
endif()
if(MFD_SCANNER AND (NOT MFD_OBD_PHONE OR NOT MFD_SD_LOG))
    message(FATAL_ERROR "MFD_SCANNER is a variant of the live image (MFD_OBD_PHONE) and needs MFD_SD_LOG")
endif()
if(MFD_MAINTENANCE)
    # Wi-Fi maintenance mode (issue #116, docs/verification/radio/wifi-maintenance.md): a flag-gated boot of the live image in
    # which NimBLE is never started and Wi-Fi runs as a WPA2 access point with a web page for ride logs and firmware
    # updates. Part of `live`; needs the rollback bootloader and the OTA partition table (sdkconfig.maintenance.defaults,
    # partitions.csv). Wi-Fi is never started outside that boot.
    if(NOT MFD_OBD_PHONE OR MFD_SCANNER OR NOT MFD_SD_CARD OR NOT MFD_REDUCED_DRAW_BUFFERS OR MFD_ENDURANCE
       OR NOT CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE OR CONFIG_ESP_WIFI_NVS_ENABLED OR NOT CONFIG_ESP_WIFI_SOFTAP_SUPPORT)
        message(FATAL_ERROR "MFD_MAINTENANCE is part of the live image (MFD_OBD_PHONE, MFD_SD_CARD, the 58-row draw buffers, no scanner) and needs sdkconfig.maintenance.defaults")
    endif()
    target_sources(${COMPONENT_LIB} PRIVATE maint_boot.c maint_server.c maint_screen.c)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_MAINTENANCE=1)
    target_add_binary_data(${COMPONENT_LIB} "${CMAKE_CURRENT_LIST_DIR}/maint_page.html" TEXT)
    if(MFD_MAINT_BENCH)
        # Test-file generator for the speed record (`mkbench`); local variant only, never distributed.
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_MAINT_BENCH=1)
    endif()
    if(DEFINED MFD_MAINT_TEST_FAULT)
        # Test images only (never distribute): 1 = crash before confirming, 2 = hang before confirming,
        # 3 = crash in the normal boot only (maintenance works).
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_MAINT_TEST_FAULT=${MFD_MAINT_TEST_FAULT})
    endif()
endif()
if(MFD_MAINT_TEST_FAULT AND NOT MFD_MAINTENANCE)
    message(FATAL_ERROR "MFD_MAINT_TEST_FAULT needs MFD_MAINTENANCE")
endif()
if(MFD_POD_LISTEN OR MFD_PHONE_ALERTS OR MFD_PHONE_BATTERY OR MFD_LINK_SPEED)
    # Phone link host (phone_link.c, #210): the live image's iPhone link duties that do not depend on the Royal Enfield
    # app: the LINK connect/disconnect lines and counters, the advertised name, GATT serialisation between the
    # phone clients, and the link policy cts_bench.c applies for them (no security initiation, link kept on an
    # unauthenticated link). The pod handler (MFD_POD_LISTEN) is an optional part on top of it.
    if(NOT MFD_OBD_PHONE)
        message(FATAL_ERROR "The phone link host (MFD_POD_LISTEN, MFD_PHONE_ALERTS, MFD_PHONE_BATTERY, MFD_LINK_SPEED) is an addition to the live image (MFD_OBD_PHONE)")
    endif()
    target_sources(${COMPONENT_LIB} PRIVATE phone_link.c)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_PHONE_LINK=1)
endif()
if(MFD_ANCS_CAPTURE)
    # ANCS capture bench (docs/research/native-google-maps-ios/validation-plan.md, stages B-D): the live image plus
    # ancs_capture.c on the phone link. Local-only variant `ancs`; capture is off at every boot.
    if(NOT MFD_OBD_PHONE)
        message(FATAL_ERROR "MFD_ANCS_CAPTURE is an addition to the live image (MFD_OBD_PHONE)")
    endif()
    target_sources(${COMPONENT_LIB} PRIVATE ancs_capture.c)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_ANCS_CAPTURE=1)
endif()
if(MFD_PAIR_GESTURE)
    # Option, default OFF (issue #123; owner decisions 2026-12-18, mfd/phone_pair.h): a 5 s hold in the centre of the
    # Radar screen, with the adapter linked, speed a fresh zero and the engine running, opens a 60 s pairing window; the
    # panel shows the board's name (NVS, console `name`) and a passkey, and a completed pairing forgets other phones. The
    # Radar screen needs the IMU, the gate needs the adapter link and the bond lives in NVS (MFD_OBD_PHONE).
    if(NOT MFD_OBD_PHONE OR NOT MFD_IMU OR NOT MFD_MAINTENANCE)
        message(FATAL_ERROR "MFD_PAIR_GESTURE is an addition to the live image: it needs MFD_OBD_PHONE, MFD_IMU and MFD_MAINTENANCE")
    endif()
    # pair_bg.c: the panel's background photo, 233 x 233, 8-bit indexed, about 54 KB of flash, expanded 2x into PSRAM at first use
    # (tools/icons/pair_background.py; owner, 2026-12-18: crop A at 60 % brightness, half size).
    target_sources(${COMPONENT_LIB} PRIVATE pair_bg.c)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_PAIR_GESTURE=1)
endif()
if(MFD_ADV_BOARD_NAME)
    # Option, default OFF (variant live-advname, bench, local only): advertise the stored board name (console `name`) in
    # place of the Tripper pod's RE_DISP, to test whether the RE app still finds the board (owner, 2026-12-18).
    if(NOT MFD_PAIR_GESTURE)
        message(FATAL_ERROR "MFD_ADV_BOARD_NAME needs MFD_PAIR_GESTURE (the board name lives there)")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_ADV_BOARD_NAME=1)
endif()
if(MFD_PHONE_ALERTS)
    # Phone alerts (docs/research/phone-alerts.md): message alerts from the iPhone's ANCS, drawn by the gen3 face. The
    # production client ancs_alerts.c takes the bench capture's place on the phone link, so the two never coexist.
    # Local-only variant `live-alerts` until the owner decides to enable it in `live`.
    if(NOT MFD_OBD_PHONE)
        message(FATAL_ERROR "MFD_PHONE_ALERTS is an addition to the live image (MFD_OBD_PHONE)")
    endif()
    if(MFD_ANCS_CAPTURE)
        message(FATAL_ERROR "MFD_PHONE_ALERTS and MFD_ANCS_CAPTURE are both ANCS clients on the phone link: pick one")
    endif()
    target_sources(${COMPONENT_LIB} PRIVATE ancs_alerts.c)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_PHONE_ALERTS=1)
endif()
if(MFD_PHONE_BATTERY)
    # Phone battery logging (owner, 2026-12-12; docs/verification/phone/phone-battery.md): the iPhone's Battery Level over the
    # phone link, read on every connection and then notified, one "PHONEBATT level" line each. Read plus one CCCD write.
    if(NOT MFD_OBD_PHONE OR NOT MFD_SD_LOG)
        message(FATAL_ERROR "MFD_PHONE_BATTERY is an addition to the live image (MFD_OBD_PHONE) and needs MFD_SD_LOG")
    endif()
    if(MFD_ANCS_CAPTURE)
        message(FATAL_ERROR "MFD_PHONE_BATTERY does not wait for the bench ANCS capture; build it with MFD_PHONE_ALERTS")
    endif()
    target_sources(${COMPONENT_LIB} PRIVATE phone_battery.c)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_PHONE_BATTERY=1)
endif()
if(MFD_LINK_SPEED)
    # Phone link speed (owner, 2026-12-12; docs/verification/phone/link-speed.md): connection parameter update requests to the
    # iPhone in three states (engine running and navigating, engine running, engine off), within Apple's rules.
    if(NOT MFD_OBD_PHONE)
        message(FATAL_ERROR "MFD_LINK_SPEED is an addition to the live image (MFD_OBD_PHONE)")
    endif()
    target_sources(${COMPONENT_LIB} PRIVATE link_speed.cpp)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_LINK_SPEED=1)
endif()
if(MFD_POD_LISTEN)
    # Tripper pod stand-in for the official Royal Enfield app (navigation and clock on the phone link): part of
    # the `live` image since 2026-12-03 (owner); see firmware/waveshare/README.md.
    if(NOT MFD_OBD_PHONE)
        message(FATAL_ERROR "MFD_POD_LISTEN is an addition to the live image (MFD_OBD_PHONE)")
    endif()
    target_sources(${COMPONENT_LIB} PRIVATE pod_listen.c pod_nav.cpp)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_POD_LISTEN=1)
endif()
if(MFD_MAPNAV)
    # Build-level plumbing for the TripperDash++ map navigation (#210, docs/research/v1-v2-integration/): the Wi-Fi settings
    # layer sdkconfig.mapnav.defaults and the espressif/esp_h264 dependency (main/idf_component.yml). No navigation code is
    # in the image yet, so this option adds no run-time behaviour; the compile definition is for the code that follows.
    # The phone link is hosted by phone_link.c, so the image runs without the Tripper-pod stand-in (MFD_POD_LISTEN off).
    if(NOT MFD_OBD_PHONE OR NOT MFD_MAINTENANCE)
        message(FATAL_ERROR "MFD_MAPNAV is an addition to the live image (MFD_OBD_PHONE, MFD_MAINTENANCE)")
    endif()
    # The lean Wi-Fi settings come from sdkconfig.maintenance.defaults (IRAM options off); the mapnav layer adds the rest.
    if(CONFIG_ESP_WIFI_IRAM_OPT OR CONFIG_ESP_WIFI_RX_IRAM_OPT OR CONFIG_ESP_PHY_IRAM_OPT
       OR NOT CONFIG_ESP_COEX_SW_COEXIST_ENABLE OR CONFIG_LWIP_UDP_RECVMBOX_SIZE LESS 64)
        message(FATAL_ERROR "MFD_MAPNAV needs sdkconfig.maintenance.defaults and sdkconfig.mapnav.defaults (Wi-Fi IRAM options off, coexistence on, UDP mailbox of 64)")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_MAPNAV=1)
endif()
if(MFD_SD_CARD)
    # microSD card in SPI mode on SPI3 (Waveshare example wiring), development logging; `sd probe` / `sd format`.
    target_sources(${COMPONENT_LIB} PRIVATE sd_card.c)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_SD_CARD=1)
endif()
if(MFD_SD_LOG)
    # Ride log on the card (sd_log.c): the console is teed to /sdcard/LOGS/LOGnnnnn.TXT, one file per boot.
    if(NOT MFD_SD_CARD)
        message(FATAL_ERROR "MFD_SD_LOG needs MFD_SD_CARD")
    endif()
    target_sources(${COMPONENT_LIB} PRIVATE sd_log.c)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_SD_LOG=1)
endif()
if(MFD_HEALTH_LOG)
    # Option, default OFF (issue #151, docs/verification/board/health-log.md): the reset reason once per boot and one health
    # line every 10 s (heap, chip temperature, card, links), logging only. It reads the adapter and phone link state
    # kept by the live image and the ride logger's counters, so it needs both.
    if(NOT MFD_OBD_PHONE OR NOT MFD_SD_LOG)
        message(FATAL_ERROR "MFD_HEALTH_LOG is an addition to the live image (MFD_OBD_PHONE) and needs MFD_SD_LOG")
    endif()
    target_sources(${COMPONENT_LIB} PRIVATE board_health.cpp coredump_save.cpp)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_HEALTH_LOG=1)
endif()
if(MFD_PICTURES)
    # Option, default OFF (docs/research/pictures-screen.md): the Pictures screen, a slideshow from /PICS on the SD card.
    if(NOT MFD_DISPLAY_ROTATION)
        message(FATAL_ERROR "MFD_PICTURES needs MFD_DISPLAY_ROTATION (it sends its frames through the rotation's strips)")
    endif()
    if(NOT MFD_SD_LOG OR NOT MFD_OBD_PHONE)
        message(FATAL_ERROR "MFD_PICTURES is an addition to the live image (MFD_OBD_PHONE) and needs MFD_SD_LOG, which mounts the card")
    endif()
    target_sources(${COMPONENT_LIB} PRIVATE pictures.cpp)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_PICTURES=1)
endif()
if(MFD_THERMAL_DERATE)
    # Option, default OFF (docs/verification/board/thermal-derate.md): lowers the panel brightness from the averaged die
    # temperature that board_health.cpp reads (mfd/thermal_derate.hpp). It lives in board_health.cpp, so it needs MFD_HEALTH_LOG.
    if(NOT MFD_HEALTH_LOG)
        message(FATAL_ERROR "MFD_THERMAL_DERATE needs MFD_HEALTH_LOG (it uses the die temperature sensor of board_health.cpp)")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_THERMAL_DERATE=1)
endif()
if(MFD_THERMAL_TEST)
    # Option, default OFF (variant live-thermal-test, test only, never distribute; docs/verification/board/thermal-derate.md):
    # USB console `thermal sim <C>`, `thermal sim off`, `thermal status` to drive the derate from a simulated temperature.
    if(NOT MFD_THERMAL_DERATE)
        message(FATAL_ERROR "MFD_THERMAL_TEST needs MFD_THERMAL_DERATE")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_THERMAL_TEST=1)
endif()
if(MFD_THERMAL_TEST_STAGE2)
    # Option, default OFF (variant live-thermal-stage2, test only, never distribute): the compressed test table and
    # `thermal stress on|off` (CPU load on both cores) for the real-sensor warm-up test.
    if(NOT MFD_THERMAL_TEST)
        message(FATAL_ERROR "MFD_THERMAL_TEST_STAGE2 needs MFD_THERMAL_TEST")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_THERMAL_TEST_STAGE2=1)
endif()
# QMI8658 motion sensor (#150, docs/verification/board/imu.md), both default OFF and not in `live`:
#   MFD_IMU=ON: probe the sensor at boot (WHO_AM_I, revision), configure it, sample it in its own task. Adds the
#     shared I2C bus mutex (i2c_bus.h) that touch, the RTC and the IMU take around each transaction. Without it
#     those calls are inline no-ops and the image is unchanged.
#   MFD_IMU_LOG=ON: write the raw samples to the SD card as LOGnnnnn.IMU (imu_log_task.cpp); needs MFD_IMU and MFD_SD_LOG.
if(MFD_IMU)
    target_sources(${COMPONENT_LIB} PRIVATE i2c_bus.c i2c_stat.cpp imu_task.cpp)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_IMU=1)
endif()
if(MFD_IMU_LOG)
    if(NOT MFD_IMU OR NOT MFD_SD_LOG)
        message(FATAL_ERROR "MFD_IMU_LOG needs MFD_IMU and MFD_SD_LOG")
    endif()
    target_sources(${COMPONENT_LIB} PRIVATE imu_log_task.cpp)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_IMU_LOG=1)
endif()
# MFD_LIVE_COREDUMP_TEST=ON (default OFF; variant live-coredump-test, test only, never distribute): USB console commands
# crash wdt, wdt1, abort and dump info, erase to prove the core dump (docs/log-download.md). With it OFF nothing is
# compiled in and the image is unchanged.
if(MFD_LIVE_COREDUMP_TEST)
    target_sources(${COMPONENT_LIB} PRIVATE live_coredump_test.c)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_LIVE_COREDUMP_TEST=1)
endif()
# MFD_DISPLAY_ROTATION=ON (default OFF; PROTOTYPE, variants live-alerts-rot and live-alerts-rot-nn): the picture is turned by
# MFD_DISPLAY_ROTATION_DEG (clockwise, rider's view, default 60) on its way to the panel, instead of LVGL's 270-degree
# software rotation. See firmware/include/mfd/display_rotation.hpp. MFD_DISPLAY_ROTATION_NEAREST=ON selects the cheaper
# nearest-pixel filter.
# MFD_REFRESH_TIMING=ON: log every large refresh ("refresh_big pixels= us="), repeat the draw-buffer memory figures at the first
# dashboard refresh, and add the console command `swipe up|down|left|right` (rotation measurements, ADR-021). Nothing else changes.
if(MFD_REFRESH_TIMING)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_REFRESH_TIMING=1)
endif()
if(MFD_DISPLAY_ROTATION)
    if(MFD_VIRTUAL_PANEL)
        message(FATAL_ERROR "MFD_DISPLAY_ROTATION is for the physical panel")
    endif()
    target_sources(${COMPONENT_LIB} PRIVATE display_rotation_flush.cpp)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_DISPLAY_ROTATION=1)
    if(MFD_DISPLAY_ROTATION_DEG)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_DISPLAY_ROTATION_DEG=${MFD_DISPLAY_ROTATION_DEG})
    endif()
    if(MFD_DISPLAY_ROTATION_FAST_ANIMATION)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_DISPLAY_ROTATION_FAST_ANIMATION=1)
    endif()
    if(MFD_DISPLAY_ROTATION_VERIFY)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_DISPLAY_ROTATION_VERIFY=1)
    endif()
    if(MFD_DISPLAY_ROTATION_PARALLEL)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_DISPLAY_ROTATION_PARALLEL=1)
    endif()
    if(MFD_DISPLAY_ROTATION_DIRECT)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_DISPLAY_ROTATION_DIRECT=1)
    endif()
    if(MFD_DISPLAY_ROTATION_EXPERIMENT)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_DISPLAY_ROTATION_EXPERIMENT=1)
    endif()
    if(MFD_DISPLAY_ROTATION_NEAREST)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_DISPLAY_ROTATION_NEAREST=1)
    endif()
endif()
if(MFD_LVGL_PSRAM)
    # LVGL object memory in PSRAM, with an internal fallback
    # (docs/verification/display/lvgl-psram.md). The allocator macros are defined project-wide in ../CMakeLists.txt.
    if(NOT CONFIG_LV_MEM_CUSTOM OR NOT CONFIG_SPIRAM)
        message(FATAL_ERROR "MFD_LVGL_PSRAM requires CONFIG_LV_MEM_CUSTOM=y and CONFIG_SPIRAM=y")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_LVGL_PSRAM=1)
    # Nothing in this component calls the allocator: the LVGL archive does, and it is linked after this one, so the
    # object would not be pulled out of libmain.a without this (undefined reference to mfd_lvgl_malloc in `live`).
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-u mfd_lvgl_malloc")
endif()
if(MFD_HEAP_REFRESH_LOG)
    # Heap and refresh-time log lines ("lvp"), independent of the allocator, so a baseline image can carry them too.
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_HEAP_REFRESH_LOG=1)
endif()
if(MFD_LVGL_PSRAM OR MFD_HEAP_REFRESH_LOG)
    target_sources(${COMPONENT_LIB} PRIVATE lvgl_psram.c)
endif()
if(MFD_STARTUP_ANIMATION)
    # Startup animation (#75, docs/verification/display/startup-animation.md): the owner-approved sequence, played once
    # before the dashboard. The frozen frames in firmware/virtual/startup75/approved.bin are repacked here with
    # XOR deltas; pack.py checks every frame's canvas CRC, so a damaged asset fails the build.
    # Allowed on the emulator's virtual panel for hand-off measurements (docs/verification/display/ribbon-transition.md):
    # the flush there is a stub, so playback timing is not meaningful.
    if(MFD_RIBBON_TRANSITION)
        # Option, default OFF: after the last frame the image is cut into strips that slide away to reveal the dashboard.
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_RIBBON_TRANSITION=1)
    endif()
    if(MFD_STARTUP_HANDOFF_LOG)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_STARTUP_HANDOFF_LOG=1)
    endif()
    if(MFD_STARTUP_FAULT_FLASH)
        # Test builds only: a fault code read from a raw flash word at 0x700000 makes playback fail in a chosen way
        # (docs/verification/radio/parallel-links.md). Never in `live`.
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_STARTUP_FAULT_FLASH=1)
    endif()
    if(MFD_RIBBON_STEP_US)
        if(NOT MFD_VIRTUAL_PANEL)
            message(FATAL_ERROR "MFD_RIBBON_STEP_US (a virtual clock for frame capture) needs MFD_VIRTUAL_PANEL")
        endif()
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_RIBBON_STEP_US=${MFD_RIBBON_STEP_US})
    endif()
    if(MFD_FRAME_DUMP)
        if(NOT MFD_VIRTUAL_PANEL)
            message(FATAL_ERROR "MFD_FRAME_DUMP is an emulator option and needs MFD_VIRTUAL_PANEL")
        endif()
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_FRAME_DUMP=1)
    endif()
    idf_build_get_property(python PYTHON)
    set(startup_source_dir "${CMAKE_CURRENT_LIST_DIR}/../../virtual/startup75")
    set(startup_asset "${CMAKE_CURRENT_BINARY_DIR}/startup_animation.bin")
    # Trial T-A (2026-12-13): the asset is the Zopfli recompression of the same frames (startup_animation.zopfli.bin, made by
    # `pack.py approved.bin --level 9 --xor --zopfli 60`; the container has no Zopfli, so the result is committed). Each
    # frame is an ordinary zlib stream, so the decoder is unchanged. Every build first checks, frame by frame, that the
    # committed asset inflates to exactly what pack.py's own zlib-9 asset does (verify_zopfli.py), so a changed approved.bin
    # fails the build until the Zopfli asset is regenerated.
    set(startup_zopfli "${startup_source_dir}/startup_animation.zopfli.bin")
    add_custom_command(OUTPUT "${startup_asset}"
        COMMAND ${python} "${startup_source_dir}/verify_zopfli.py"
        COMMAND ${CMAKE_COMMAND} -E copy "${startup_zopfli}" "${startup_asset}"
        DEPENDS "${startup_source_dir}/pack.py" "${startup_source_dir}/verify_zopfli.py" "${startup_source_dir}/approved.bin"
                "${startup_zopfli}"
        VERBATIM)
    if(MFD_STARTUP_TURNED)
        # Option, default OFF (docs/verification/display/startup-turned.md): the frames already turned for the housing, sent straight to the
        # panel. The committed asset is turn.py's and is only right for 60 degrees; verify_turned.py checks it against the C++ rotation.
        if(NOT MFD_DISPLAY_ROTATION_DIRECT OR NOT MFD_DISPLAY_ROTATION_DEG EQUAL 60 OR MFD_VIRTUAL_PANEL OR MFD_STARTUP_FAULT_FLASH OR MFD_STARTUP_HANDOFF_LOG)
            message(FATAL_ERROR "MFD_STARTUP_TURNED needs MFD_DISPLAY_ROTATION_DIRECT at 60 degrees on the real panel, without the fault and hand-off test options")
        endif()
        set(startup_asset "${CMAKE_CURRENT_BINARY_DIR}/turned/startup_animation.bin")
        add_custom_command(OUTPUT "${startup_asset}"
            COMMAND ${CMAKE_COMMAND} -E copy "${startup_source_dir}/startup_animation.turned.bin" "${startup_asset}"
            DEPENDS "${startup_source_dir}/startup_animation.turned.bin" VERBATIM)
        target_sources(${COMPONENT_LIB} PRIVATE startup_turned.cpp)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_STARTUP_TURNED=1)
    endif()
    add_custom_target(startup_animation_asset DEPENDS "${startup_asset}")
    target_add_binary_data(${COMPONENT_LIB} "${startup_asset}" BINARY DEPENDS startup_animation_asset)
    target_sources(${COMPONENT_LIB} PRIVATE startup_animation.c)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_STARTUP_ANIMATION=1)
endif()
if((MFD_RIBBON_TRANSITION OR MFD_STARTUP_HANDOFF_LOG OR MFD_FRAME_DUMP OR MFD_STARTUP_FAULT_FLASH) AND NOT MFD_STARTUP_ANIMATION)
    message(FATAL_ERROR "MFD_RIBBON_TRANSITION, MFD_STARTUP_HANDOFF_LOG, MFD_FRAME_DUMP and MFD_STARTUP_FAULT_FLASH need MFD_STARTUP_ANIMATION")
endif()
if(MFD_OBD_FAST_PROFILE)
    # Option, default OFF (#127, docs/verification/obd/fast-profile.md): the medium OBD group (MAP, throttle, load, timing,
    # speed, short-term trims, loop status) is polled every second instead of every three (obd::fast_profile).
    if(NOT MFD_OBD_PHONE)
        message(FATAL_ERROR "MFD_OBD_FAST_PROFILE is an addition to the live image (MFD_OBD_PHONE)")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_OBD_FAST_PROFILE=1)
endif()
if(MFD_STARTUP_PARALLEL_LINKS)
    # Option, default OFF (#75, docs/verification/radio/parallel-links.md): NimBLE and both links start during the startup
    # animation (a core 0 task started from app_main), not after it.
    if(NOT MFD_STARTUP_ANIMATION OR NOT MFD_OBD_PHONE)
        message(FATAL_ERROR "MFD_STARTUP_PARALLEL_LINKS moves the radio start of the live image (MFD_OBD_PHONE) and needs MFD_STARTUP_ANIMATION")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_STARTUP_PARALLEL_LINKS=1)
    if(DEFINED MFD_STARTUP_LINKS_CORE)
        # Test only: the core (0 or 1) the links task is pinned to; default 0 (docs/verification/radio/parallel-links.md).
        target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_STARTUP_LINKS_CORE=${MFD_STARTUP_LINKS_CORE})
    endif()
endif()
if(MFD_CTS_PERSIST AND NOT MFD_CTS_BENCH AND NOT MFD_VGATE_CTS_BENCH)
    message(FATAL_ERROR "MFD_CTS_PERSIST is an option of the CTS bench (MFD_CTS_BENCH) or MFD_VGATE_CTS_BENCH")
endif()
