# Emulator stand-in for the Wi-Fi maintenance boot flow (issue #116). Not a board image; never flash it.
# It links the real firmware/waveshare/main/maint_boot.c and mfd/maintenance.h, with the real bootloader rollback
# and the real otadata handling, but no Wi-Fi, display or card (QEMU models none of them). A stub app_main plays the
# parts of the maintenance server that matter for the boot flow: it installs an image from the `stage` partition into
# the slot mfd_update_target() picks (the same esp_ota_* sequence as maint_server.c's /update handler), "confirms"
# once its pretend maintenance mode is available, and exits to a normal boot.
#   -DMFD_MAINT_TEST_FAULT=1|2|3 builds the installed image with the fault of the board's maint-fault-* variants.
cmake_minimum_required(VERSION 3.16)
set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.maint.defaults")
if(STUB_NO_ROLLBACK) # an app built as the scanner is: without the rollback option (the bootloader of the flash image keeps it)
    list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.norollback.defaults")
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
#   -DSTUB_SCANNER=1|2 builds the staged image as the #130 scanner without or with the fix; -DSTUB_TARGET_OTA0=1 makes the
#   factory stand-in install into ota_0 the way boot_switch.c switches to the scanner.
if(DEFINED STUB_SCANNER)
    idf_build_set_property(COMPILE_DEFINITIONS "STUB_SCANNER=${STUB_SCANNER}" APPEND)
endif()
if(STUB_SWITCHER)
    idf_build_set_property(COMPILE_DEFINITIONS "STUB_SWITCHER=1" APPEND)
endif()
if(STUB_TARGET_OTA0)
    idf_build_set_property(COMPILE_DEFINITIONS "STUB_TARGET_OTA0=1" APPEND)
endif()
if(DEFINED MFD_MAINT_TEST_FAULT)
    idf_build_set_property(COMPILE_DEFINITIONS "MFD_MAINT_TEST_FAULT=${MFD_MAINT_TEST_FAULT}" APPEND)
endif()
project(mfd_qemu_maint)
