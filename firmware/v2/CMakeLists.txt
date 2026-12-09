cmake_minimum_required(VERSION 3.16)
# v2 (local branch v2/wifi-nav, never merged to main): Wi-Fi navigation firmware. A separate IDF project, so it does
# not touch the v1 variant table in firmware/build.sh. Build: firmware/v2/build.sh. See firmware/v2/README.md.
# The vendor LVGL tree and the LCD-id helper come from the pinned Waveshare checkout in the build container, as in v1.
set(EXTRA_COMPONENT_DIRS "$ENV{WAVESHARE_VENDOR}/examples/esp-idf/07_LVGL_Test/components")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(mfd_v2_nav)
