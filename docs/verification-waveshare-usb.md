# Waveshare USB bench session, 2026-11-29 (Pacific)

Board powered by Windows USB-C. The operator observed the factory clock. Esptool 5.7.0 and pyserial 3.5 ran in an isolated CPython 3.12 environment. Only normal resets, ROM queries, and a full flash read using a temporary RAM stub were issued.

## Later qualification

Cross-references added 2026-11-30. The table below is the unchanged 2026-11-29 factory baseline; its UNTESTED entries describe that session only. For the current status of each peripheral, use the [capability matrix](verification.md#current-waveshare-capability-matrix).

- Wi-Fi association, DHCP, reconnection and data transfer were later qualified on this board with BLE disabled. See the [Wi-Fi report](verification-wifi.md) and PR #22.
- Bluetooth LE connection and data transfer were later qualified in separate central and peripheral bench images with Wi-Fi disabled. See the [BLE report](verification-ble.md) and PR #26.
- The factory application writes 2024-09-01 09:58:50 to the RTC each time it boots, so the photographed RTC date reflects that write rather than lost or drifted time. The RTC part, bus and backup circuit, and the later retention and drift measurements, are in the [RTC record](verification-rtc.md).

## Measurements

| Check | Result | Evidence |
| --- | --- | --- |
| Discovery and communication | PASS | COM3, VID 303A / PID 1001. MI_00 Microsoft usbser.inf 10.0.26100.9974, MI_02 Microsoft winusb.inf 10.0.26100.9818, composite usb.inf 10.0.26100.9818. ROM commands answered and factory serial output was readable. COM5/6 were Windows Bluetooth serial links. |
| CPU | PASS | ESP32-S3 QFN56 v0.2, dual core plus low-power core, 40 MHz crystal, 240 MHz app clock. Wi-Fi and BT 5 LE capabilities reported. |
| Flash | PASS | JEDEC 20 40 18 matches XMC XM25QH128C. ROM detected 16 MiB, quad, 3.3 V. Full 16,777,216-byte read succeeded. |
| PSRAM | PASS | AP embedded octal 8 MiB, AP_3v3, 80 MHz. Factory boot memory test OK. |
| Security query | PASS | ROM reported secure boot disabled and flash encryption disabled. |
| Firmware and backup | PASS | App descriptor and boot agree on example_qspi_with_ram version 1, ESP-IDF v5.5.4, build July 23 2026 17:15:29. Partition table MD5 verified. Offline esptool image-info also verified the factory app checksum and image validation hash. Backup and SHA-256 retained privately. |
| AMOLED | PASS | Factory registered SH8601 driver 2.0.1 with LVGL. Operator saw the clock. Optical quality, frame rate and exact PCB variant remain open. |
| Touch | PASS | Operator swiped left from the clock to the status screen, which lists flash, PSRAM, SD size, voltage, RTC, ACC, GYR, GPIO and key tests. Edge coverage remains open. |
| I²C / IMU identification | PASS | QMI8658 at 0x6a returned WHO_AM_I 0x05, revision 0x7c. Driver completed calibration and read registers. External header I²C remains untested. |
| Accelerometer and gyro data | PASS | Operator observed ACC and GYR respond to tilt and rotation. Photo shows three axes for each. Scale, bias and calibration accuracy remain unmeasured. |
| Powered RTC readout | PASS | Operator observed the RTC field advance over 10 seconds. Photo shows 2024/09/01 10:01:10, so wall time is incorrect. Retention, drift and exact RTC part remain unverified. |
| Wi-Fi | PASS for discovery. Association and data transfer UNTESTED. | The factory scan displayed multiple nearby network names with Wi-Fi icons. |
| Bluetooth LE | PASS for initialization and discovery. Connection and data transfer UNTESTED. | Operator ran the factory BLE scan. The display photo shows multiple address entries with Bluetooth icons. |
| microSD mount | FAIL | Factory SDMMC initialization timed out (0x107) and mount failed without aborting. Operator confirmed the slot was empty. This is expected with no card. Card and slot function remain UNTESTED. Power down, insert an expendable supported FAT card and reboot. Verify reading a known file if offered. Factory demos may format media. |
| Factory GPIO test | FAIL | Photo shows “GPIO test failed.” Fixture, pins and pass criteria are unknown. Key test shows “No state”; key actuation remains UNTESTED. Voltage field reads 4.16 V; measurement node and accuracy are unverified. |
| External GPIO/UART/I²C headers | BLOCKED | USB Serial/JTAG is a separate path. Match PCB markings and schematic first. External UART needs a 3.3 V receiver or loopback test; GPIO needs a known stimulus or meter; header I²C needs an identified device and observed transaction. |

## Boot and flash layout

Five seconds of passive capture yielded zero bytes. Across a deliberate USB reset, the 15-second capture returned 6,644 bytes including SPI fast flash boot, successful PSRAM and display initialization, BLE registration and the SD failure. No watchdog or panic appeared in that window. Firmware warns about the legacy I²C driver. It uses QIO at 80 MHz and caps addressable flash at the 8 MiB image header value. The table at 0x8000 agrees with the boot log.

| Partition | Offset | Length |
| --- | ---: | ---: |
| nvs | 0x9000 | 0x6000 |
| phy_init | 0xf000 | 0x1000 |
| factory | 0x10000 | 0x600000 |

## Repeat the read-only checks

Install esptool==5.7.0 into a Python virtual environment. Close other serial monitors. Substitute the enumerated port and keep logs, flash images and hashes outside the checkout. Use a fresh destination for each flash read. With the virtual environment active:

~~~text
python -m esptool --chip esp32s3 -p COM3 --no-stub get-security-info
python -m esptool --chip esp32s3 -p COM3 --no-stub flash-id
python -m esptool --chip esp32s3 -p COM3 -b 921600 read-flash 0 0x1000000 PRIVATE/factory-flash.bin
python tools/inspect_factory.py PRIVATE/factory-flash.bin
python tools/capture_boot.py COM3 PRIVATE/boot.log
~~~

The read length above applies to this measured unit. Use the detected density for another board. Confirm the file length and retain its SHA-256 separately.

## Integration

Match the physical revision to the vendor schematic before selecting pins or panel settings. Start #4 with the existing portable C++17 application snapshot and mock provider feeding a board-specific LVGL renderer. Compare the physical output to the 466 × 466 simulator, including stale/missing states and circular-edge clipping. Keep display buffers and DMA allocations within measured internal/PSRAM budgets. Select the 16 MiB flash setting deliberately for a future build, qualify SD independently and keep recording optional when mounting fails. No change to the portable runtime is indicated by these measurements.

[Waveshare board guide](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.43) · [Espressif esptool](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/) · [XMC flash identification](https://www.xmcwh.com/uploads/202/XM25QH128C_Ver2.0.pdf)
