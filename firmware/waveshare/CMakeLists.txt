cmake_minimum_required(VERSION 3.16)
set(EXTRA_COMPONENT_DIRS "$ENV{WAVESHARE_VENDOR}/examples/esp-idf/07_LVGL_Test/components")
if(MFD_VIRTUAL_PANEL)
    # Emulator-only image (docs/verification-virtual.md): mark it in the app descriptor.
    set(PROJECT_VER "emulator-only-do-not-flash")
endif()
if(MFD_LVGL_PSRAM)
    # LVGL's custom allocator (CONFIG_LV_MEM_CUSTOM=y) becomes mfd_lvgl_malloc/realloc/free (main/lvgl_psram.c), which
    # take PSRAM first. Only these macros are set; no sdkconfig value changes. Needs an LVGL that lets the macros
    # override the stdlib defaults (checked by the build: lvgl_psram.c's functions must be linked).
    add_compile_definitions("LV_MEM_CUSTOM_INCLUDE=\"${CMAKE_CURRENT_LIST_DIR}/main/lvgl_psram.h\""
        LV_MEM_CUSTOM_ALLOC=mfd_lvgl_malloc LV_MEM_CUSTOM_FREE=mfd_lvgl_free LV_MEM_CUSTOM_REALLOC=mfd_lvgl_realloc)
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(interceptor650_mfd)
