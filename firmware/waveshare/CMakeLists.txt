cmake_minimum_required(VERSION 3.16)
set(EXTRA_COMPONENT_DIRS "$ENV{WAVESHARE_VENDOR}/examples/esp-idf/07_LVGL_Test/components")
if(MFD_VIRTUAL_PANEL)
    # Emulator-only image (docs/verification/build/virtual.md): mark it in the app descriptor.
    set(PROJECT_VER "emulator-only-do-not-flash")
endif()
if(MFD_LVGL_PSRAM)
    # LVGL's custom allocator (CONFIG_LV_MEM_CUSTOM=y) becomes mfd_lvgl_malloc/realloc/free (main/lvgl_psram.c), which
    # take PSRAM first. Only these macros are set; no sdkconfig value changes. Needs an LVGL that lets the macros
    # override the stdlib defaults (checked by the build: lvgl_psram.c's functions must be linked).
    add_compile_definitions("LV_MEM_CUSTOM_INCLUDE=\"${CMAKE_CURRENT_LIST_DIR}/main/lvgl_psram.h\""
        LV_MEM_CUSTOM_ALLOC=mfd_lvgl_malloc LV_MEM_CUSTOM_FREE=mfd_lvgl_free LV_MEM_CUSTOM_REALLOC=mfd_lvgl_realloc)
endif()
# No stock LVGL font and no LVGL theme are in the image (owner, 2026-12-13): the default font is the printable-ASCII
# Liberation font gen3_l16 (tools/fonts/gen3_fonts.py). LVGL's Kconfig choice for the default font always selects a
# Montserrat font (14 here), so the default and that selection are overridden for every component; the font that
# `LV_FONT_DEFAULT` names is declared through LV_FONT_CUSTOM_DECLARE (lv_font.h expands it). The Kconfig string option
# for that declaration cannot carry a macro call, hence the definitions here.
add_compile_definitions(LV_FONT_DEFAULT=&gen3_l16 "LV_FONT_CUSTOM_DECLARE=LV_FONT_DECLARE(gen3_l16)" LV_FONT_MONTSERRAT_14=0)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(interceptor650_mfd)
include(${CMAKE_CURRENT_LIST_DIR}/i2c_idle_fix.cmake)
# Platform components compile with -Os (owner, 2026-12-13): measured about 44 KB smaller than -O2 on live-alerts
# (docs/verification/display/image-cleanup.md). The application component (main) and LVGL stay at the project's -O2
# (CONFIG_COMPILER_OPTIMIZATION_PERF), and so does the RTOS, HAL and drivers. A target option comes after the
# project-wide one on the command line, so it wins. Components a variant does not build are skipped.
set(MFD_PLATFORM_OS_COMPONENTS bt esp_wifi lwip wpa_supplicant esp_http_server http_parser fatfs sdmmc nvs_flash esp_netif
    vfs esp_event espcoredump app_update log mbedtls esp_driver_sdspi)
idf_build_get_property(mfd_build_components BUILD_COMPONENTS)
foreach(mfd_component IN LISTS MFD_PLATFORM_OS_COMPONENTS)
    if(mfd_component IN_LIST mfd_build_components)
        idf_component_get_property(mfd_lib ${mfd_component} COMPONENT_LIB)
        get_target_property(mfd_lib_type ${mfd_lib} TYPE)
        if(mfd_lib_type STREQUAL "STATIC_LIBRARY")
            target_compile_options(${mfd_lib} PRIVATE -Os)
        endif()
    endif()
endforeach()
