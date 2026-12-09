idf_component_register(SRCS "main.cpp" "display.cpp" "video.cpp" "ble_scan.cpp" "lvgl_psram.c" "../../waveshare/main/gen3_l23.c" "../../waveshare/main/gen3_l56.c" "../../waveshare/main/gen3_icons.c"
                       INCLUDE_DIRS "." "../../include"
                       PRIV_REQUIRES esp_wifi esp_netif esp_event mbedtls lwip esp_timer esp_lcd driver lvgl bt
                                     read_lcd_id_bsp touch_bsp)
# The vendor LVGL header ORs two enumerations, which C++20 deprecates; the vendor tree is pinned and not edited.
target_compile_options(${COMPONENT_LIB} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wno-deprecated-enum-enum-conversion>)
# The allocator object would not be pulled out of libmain.a without this (undefined reference to mfd_lvgl_malloc), as in v1.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u mfd_lvgl_malloc")
