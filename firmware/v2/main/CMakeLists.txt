idf_component_register(SRCS "main.cpp" "display.cpp" "video.cpp" "ble_scan.cpp" "lvgl_psram.c" "maint_v2.c" "maint_screen_v2.c" "console_v2.c" "board_log_v2.cpp" "../../waveshare/main/sd_card.c" "../../waveshare/main/sd_log.c" "../../waveshare/main/maint_server.c" "../../waveshare/main/gen3_l23.c" "../../waveshare/main/gen3_l56.c" "../../waveshare/main/gen3_icons.c"
                       INCLUDE_DIRS "." "../../include"
                       PRIV_REQUIRES esp_wifi esp_netif esp_event mbedtls lwip esp_timer esp_lcd driver lvgl bt
                                     read_lcd_id_bsp touch_bsp esp_http_server app_update bootloader_support esp_app_format esp_driver_usb_serial_jtag esp_partition spi_flash nvs_flash esp_driver_tsens fatfs sdmmc esp_driver_sdspi esp_driver_spi esp_driver_gpio vfs esp_driver_usb_serial_jtag)
# v1's SD card driver and ride logger, compiled unchanged: the console is teed to /sdcard/LOGS/LOGnnnnn.TXT (one file per boot).
target_compile_definitions(${COMPONENT_LIB} PRIVATE MFD_SD_CARD=1 MFD_SD_LOG=1 MFD_HEALTH_LOG=1 MFD_TASK_STACK_PSRAM=1)
# The vendor LVGL header ORs two enumerations, which C++20 deprecates; the vendor tree is pinned and not edited.
target_compile_options(${COMPONENT_LIB} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wno-deprecated-enum-enum-conversion>)
# The allocator object would not be pulled out of libmain.a without this (undefined reference to mfd_lvgl_malloc), as in v1.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u mfd_lvgl_malloc")
# v1's maintenance page, embedded exactly as v1 does (maint_server.c reads _binary_maint_page_html_start).
target_add_binary_data(${COMPONENT_LIB} "${CMAKE_CURRENT_LIST_DIR}/../../waveshare/main/maint_page.html" TEXT)
