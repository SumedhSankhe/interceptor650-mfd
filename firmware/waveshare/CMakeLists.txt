cmake_minimum_required(VERSION 3.16)
set(EXTRA_COMPONENT_DIRS "$ENV{WAVESHARE_VENDOR}/examples/esp-idf/07_LVGL_Test/components")
if(MFD_VIRTUAL_PANEL)
    # Emulator-only image (docs/verification-virtual.md): mark it in the app descriptor.
    set(PROJECT_VER "emulator-only-do-not-flash")
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(interceptor650_mfd)
