cmake_minimum_required(VERSION 3.16)
# v2 (local branch v2/wifi-nav, never merged to main): Wi-Fi navigation firmware. A separate IDF project, so it does
# not touch the v1 variant table in firmware/build.sh. Build: firmware/v2/build.sh. See firmware/v2/README.md.
# The vendor LVGL tree and the LCD-id helper come from the pinned Waveshare checkout in the build container, as in v1.
set(EXTRA_COMPONENT_DIRS "$ENV{WAVESHARE_VENDOR}/examples/esp-idf/07_LVGL_Test/components")
add_compile_definitions("LV_MEM_CUSTOM_INCLUDE=\"${CMAKE_CURRENT_LIST_DIR}/main/lvgl_psram.h\""
    LV_MEM_CUSTOM_ALLOC=mfd_lvgl_malloc LV_MEM_CUSTOM_FREE=mfd_lvgl_free LV_MEM_CUSTOM_REALLOC=mfd_lvgl_realloc)
# v1's maintenance page only accepts an upload whose project name matches the running image's, so v1 and v2 share one name and
# are told apart by their version strings (the page shows both).
set(PROJECT_VER "v2-nav")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(interceptor650_mfd)
