# Kconfig values are not available while requirements are expanded, so the radio components are
# always listed; with sdkconfig.radio.defaults absent, probe.c does not reference them.
idf_component_register(SRCS "probe.c" "../../../waveshare/main/ble_frames.c"
                       INCLUDE_DIRS "." "../../../waveshare/main"
                       REQUIRES spi_flash esp_driver_spi esp_driver_i2c esp_driver_uart esp_lcd esp_psram
                                esp_timer heap esp_mm esp_hw_support bt esp_wifi esp_netif esp_event nvs_flash)
