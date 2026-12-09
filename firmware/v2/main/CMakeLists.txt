idf_component_register(SRCS "main.cpp" "display.cpp" "video.cpp" "ble_scan.cpp" "lvgl_psram.c" "maint_v2.c" "maint_screen_v2.c" "console_v2.c" "../../waveshare/main/startup_animation.c" "board_log_v2.cpp" "../../waveshare/main/sd_card.c" "../../waveshare/main/sd_log.c" "../../waveshare/main/imu_task.cpp" "../../waveshare/main/imu_log_task.cpp" "../../waveshare/main/i2c_bus.c" "../../waveshare/main/maint_server.c" "../../waveshare/main/gen3_l23.c" "../../waveshare/main/gen3_l56.c" "../../waveshare/main/gen3_icons.c"
                       INCLUDE_DIRS "." "../../include"
                       PRIV_REQUIRES esp_wifi esp_netif esp_event mbedtls lwip esp_timer esp_lcd driver lvgl bt
                                     read_lcd_id_bsp touch_bsp esp_http_server app_update bootloader_support esp_app_format esp_driver_usb_serial_jtag esp_partition spi_flash nvs_flash esp_driver_tsens fatfs sdmmc esp_driver_sdspi esp_driver_spi esp_driver_gpio vfs esp_driver_usb_serial_jtag)
# v1's SD card driver and ride logger, compiled unchanged: the console is teed to /sdcard/LOGS/LOGnnnnn.TXT (one file per boot).
target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_SD_CARD=1 MFD_SD_LOG=1 MFD_HEALTH_LOG=1 MFD_TASK_STACK_PSRAM=1 MFD_STARTUP_ANIMATION=1 MFD_RIBBON_TRANSITION=1 MFD_STARTUP_HANDOFF_LOG=1 MFD_IMU=1 MFD_IMU_LOG=1 MFD_IMU_CORE=1 MFD_IMU_PRIORITY=6 MFD_IMU_I2C_TIMEOUT_MS=100)
# The vendor LVGL header ORs two enumerations, which C++20 deprecates; the vendor tree is pinned and not edited.
target_compile_options(${COMPONENT_LIB} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wno-deprecated-enum-enum-conversion>)
# The allocator object would not be pulled out of libmain.a without this (undefined reference to mfd_lvgl_malloc), as in v1.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u mfd_lvgl_malloc")
# v1's maintenance page, embedded exactly as v1 does (maint_server.c reads _binary_maint_page_html_start).
target_add_binary_data(${COMPONENT_LIB} "${CMAKE_CURRENT_LIST_DIR}/../../waveshare/main/maint_page.html" TEXT)
# v1's startup animation (#75) and the ribbon hand-off, the same source and the same approved asset, packed at build time by v1's pack.py.
idf_build_get_property(python PYTHON)
set(startup_source_dir "${CMAKE_CURRENT_LIST_DIR}/../../virtual/startup75")
set(startup_asset "${CMAKE_CURRENT_BINARY_DIR}/startup_animation.bin")
add_custom_command(OUTPUT "${startup_asset}"
    COMMAND ${python} "${startup_source_dir}/pack.py" "${startup_source_dir}/approved.bin" --level 9 --xor --output "${startup_asset}"
    DEPENDS "${startup_source_dir}/pack.py" "${startup_source_dir}/approved.bin"
    VERBATIM)
add_custom_target(startup_animation_asset DEPENDS "${startup_asset}")
target_add_binary_data(${COMPONENT_LIB} "${startup_asset}" BINARY DEPENDS startup_animation_asset)
