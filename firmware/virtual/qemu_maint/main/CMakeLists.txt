idf_component_register(SRCS "stub.c" "../../../waveshare/main/maint_boot.c" "../../../waveshare/main/boot_switch.c"
                       INCLUDE_DIRS "." "../../../waveshare/main" "../../../include"
                       REQUIRES app_update nvs_flash esp_timer esp_system spi_flash)
