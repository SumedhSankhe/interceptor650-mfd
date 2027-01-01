# Bench image for the I2C watchdog reset (docs/verification/board/i2c-watchdog.md). -DFIXED=1 builds with the correction.
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(i2crace)
if(FIXED)
    include(${CMAKE_CURRENT_LIST_DIR}/../../../firmware/waveshare/i2c_idle_fix.cmake)
endif()
