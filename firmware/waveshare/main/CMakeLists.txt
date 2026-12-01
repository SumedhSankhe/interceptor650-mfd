idf_component_register(SRCS "panel.c" "dashboard.cpp" "mock_dashboard.cpp" "rtc.cpp" "mfd_132.c" "mfd_76.c" "mfd_67.c" "mfd_43.c" "dial_101.c" "dial_66.c" "dial_59.c" "dial_40.c" INCLUDE_DIRS "." "../../include" "../../../simulator")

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
    # Emulator-only image for Espressif QEMU (docs/verification-virtual.md): no panel commands and
    # no touch polling (Touch_Init's single boot write still runs and times out). The app version
    # reads emulator-only-do-not-flash. Never flash it; the radio, RTC and CTS benches need hardware.
    if(MFD_WIFI_BENCH OR MFD_BLE_BENCH OR MFD_RTC_BENCH OR MFD_CTS_BENCH OR NOT CONFIG_ESP_CONSOLE_UART_DEFAULT)
        message(FATAL_ERROR "MFD_VIRTUAL_PANEL requires ../virtual/sdkconfig.qemu.defaults and no bench option")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_VIRTUAL_PANEL=1)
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
if(MFD_CTS_PERSIST AND NOT MFD_CTS_BENCH)
    message(FATAL_ERROR "MFD_CTS_PERSIST is an option of the CTS bench (MFD_CTS_BENCH)")
endif()
