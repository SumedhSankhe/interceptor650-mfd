idf_component_register(SRCS "main.cpp" "display.cpp" "video.cpp" "ble_scan.cpp"
                       INCLUDE_DIRS "." "../../include"
                       PRIV_REQUIRES esp_wifi esp_netif esp_event mbedtls lwip esp_timer esp_lcd driver lvgl bt
                                     read_lcd_id_bsp touch_bsp)
# The vendor LVGL header ORs two enumerations, which C++20 deprecates; the vendor tree is pinned and not edited.
target_compile_options(${COMPONENT_LIB} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wno-deprecated-enum-enum-conversion>)
