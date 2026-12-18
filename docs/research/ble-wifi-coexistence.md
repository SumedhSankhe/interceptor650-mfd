# Wi-Fi and BLE coexistence in ESP-IDF 5.5.6 on the ESP32-S3: source research

Recorded 2026-11-30 (Pacific time) for the combined-radio study ([virtual record](../verification/radio/virtual-coex.md)). This is a reading of the pinned ESP-IDF v5.5.6 tree in `espressif/idf:v5.5.6` (`/opt/esp/idf`). It is not a measurement. Paths are relative to `/opt/esp/idf`, and `NIM` stands for `components/bt/host/nimble/nimble/nimble/host`.

**Verified** means a cited source or documentation line, or a reproduced `idf.py reconfigure` result in a network-less container. **Inference** means reasoning that the source does not show. The coexistence arbiter is a closed library (`components/esp_coex/lib/esp32s3/libcoexist.a`), so its priorities can be read only from documentation and glue code.

## Configuration

Verified:

- `CONFIG_ESP_COEX_SW_COEXIST_ENABLE` defaults to `y` when Wi-Fi and Bluetooth are both enabled (`components/esp_coex/Kconfig:9-21`) and selects `ESP_WIFI_STA_DISCONNECTED_PM_ENABLE`.
- Wi-Fi is enabled in Kconfig by default. The existing BLE-only bench layering (`sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-dual.defaults`) therefore already resolves to software coexistence enabled. Adding Wi-Fi changes no coexistence symbol.
  - Inference: the BLE bench measurements already ran the controller through the coexistence module, with an idle Wi-Fi side.
- S3 has no user setting to prefer BLE or Wi-Fi.
  - `esp_coex_preference_set()` is deprecated (`components/esp_coex/include/esp_coexist.h:115-126`) and forwards into the closed library.
  - Plain GATT central and peripheral roles need no coexistence API call (`docs/en/api-guides/coexist.rst:234`).
- External coexistence is not selectable with the on-chip controller. `ESP_COEX_POWER_MANAGEMENT` (default `n`) only affects power.
- `CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP=y` makes the Wi-Fi TX buffers static: 16 buffers, plus a cache of 32 (`components/esp_wifi/Kconfig:61-83`). The Wi-Fi bench's `CONFIG_ESP_WIFI_DYNAMIC_TX_BUFFER_NUM=12` is dropped by Kconfig and has no effect.
- `sdkconfig.wifi.defaults` sets `CONFIG_BT_ENABLED=n`. A combined image must not layer it after the BLE files.

## Arbitration and supported combinations

Verified (`docs/en/api-guides/coexist.rst`):

- One 2.4 GHz RF is time-division multiplexed by a priority arbiter (lines 9 and 136).
- In the S3 table, Wi-Fi station in the scanning, connecting or connected state is marked supported and stable (`Y`, lines 19-41 and 116) with BLE scanning, advertising or connected. Every SoftAP row is `C1`, which the legend defines as unstable.
  - So station plus BLE central and peripheral is the supported combination.
  - The Wi-Fi bench's access-point mode ([Wi-Fi record](../verification/radio/wifi.md)) is not a supported coexistence configuration. The combined image is built with `CONFIG_ESP_WIFI_SOFTAP_SUPPORT=n`.
- With Wi-Fi connected and BLE connected, each gets half of a coexistence period. The period starts at the access point's beacon (TBTT) and is longer than 100 ms. One in N BLE advertising events is always high priority (lines 175-214).
- The documentation recommends no BLE scan, advertising or connection intervals for coexistence.
- It does recommend putting the Wi-Fi task on one core and the BT controller and NimBLE host on the other (line 263). The defaults place all three on core 0 (confirmed by reconfigure).
- Wi-Fi power save:
  - The default `WIFI_PS_MIN_MODEM` (`components/esp_wifi/include/esp_wifi.h:707`) applies.
  - `docs/en/api-guides/wifi.rst:2151-2153` says Wi-Fi sleeps outside its slice in coexistence mode even with `WIFI_PS_NONE`.
  - No source check rejecting `WIFI_PS_NONE` with Bluetooth was found. Any such restriction would be in closed libraries.
  - The combined image logged power-save type 1 (`WIFI_PS_MIN_MODEM`) at start.

Inference: with the phone's hotspot connected, BLE connection events that land in the Wi-Fi slice are delayed or skipped. The supervision timeout must exceed the longest run of skipped events. The access point's channel and beacon timing belong to the phone, not to the board.

## Memory

Verified:

- **NimBLE host.** With `CONFIG_BT_NIMBLE_MEM_ALLOC_MODE_EXTERNAL`, the msys pools, the HCI ACL and event pools and the transport context are allocated in PSRAM (`components/bt/host/nimble/port/src/esp_nimble_mem.c:202-270`, `os_msys_init.c:196-255`, `transport.c:182, 507-518`).
- **Controller.** It allocates with `MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA` (`components/bt/controller/esp32c3/bt.c:139, 1069-1091`). Its OS queues and semaphores are internal (`bt.c:932, 1005`).
- **Wi-Fi.** With `SPIRAM_TRY_ALLOCATE_WIFI_LWIP`, Wi-Fi heap allocations prefer PSRAM (`components/esp_wifi/esp32s3/esp_adapter.c:71-100`).
  - Its static queues stay internal (`esp_adapter.c:112-128`).
  - Its internal wrappers are DMA-capable internal (`esp_adapter.c:412-426`).
- **What stays internal or DMA-capable:** Wi-Fi static queues, Wi-Fi and PHY IRAM code, controller allocations, and the display draw or bounce buffers in internal memory.

These lines matter for the virtual results. esp-emu intercepts `esp_bt_controller_init` and `esp_bt_controller_enable`, so the controller allocations above never happen in the emulator. See [Fidelity](../verification/radio/virtual-coex.md#fidelity-and-limits).

## Shared NimBLE resources

This explains the failures in the [concurrent BLE record](../verification/radio/ble-concurrent.md) and [ADR-015](../adr/README.md).

Verified, shared by every connection:

1. **The msys mbuf pools.** Every host-built ATT or L2CAP PDU is an msys mbuf (`NIM/src/ble_hs_mbuf.c:28-52`).
2. **The controller ACL credit counter** `ble_hs_hci_avail_pkts` (`NIM/src/ble_hs_hci.c:267-290, 402-455, 951-976`).
3. **The ACL-from-controller and event pools** (`transport.c:49-78, 299-316`).
4. **One host task and lock.** `CONFIG_BT_NIMBLE_GATT_MAX_PROCS` is a global cap on concurrent GATT client procedures.

When the controller has no credit, `ble_l2cap_tx` queues the whole packet on that connection's `bhc_tx_q` and returns success (`NIM/src/ble_l2cap.c:489-516`, `ble_hs_hci.c:1025-1035`). A flooded link therefore holds msys mbufs until the pool is empty. The next allocation on either link then fails with `BLE_HS_ENOMEM`.

`ble_hs_wakeup_tx` serves connections in list order and stops when credit runs out (`NIM/src/ble_hs.c:442-450`). That is head-of-line coupling between the links; the loop is verified, the coupling is inference.

On receive, `esp_nimble_hci.c:181-219` retries an ACL buffer for 30 ticks (30 ms at the project's 1 kHz tick) and then drops the packet. NimBLE's own ATT transaction timeout is 30 s (`NIM/src/ble_gattc.c:85-90`). The 3 s timeout in the concurrent bench is application policy.

Inference: under Wi-Fi coexistence, fewer BLE radio slots return controller credit more slowly. The offered load at which `BLE_HS_ENOMEM` appears should therefore fall. At 1 Hz representative loads the expected effect is latency, not exhaustion. Bursts remain the risk.

`CONFIG_BT_NIMBLE_HS_FLOW_CTRL` defaults off on the S3 and is untested there. `CONFIG_BT_NIMBLE_HOST_QUEUE_CONG_CHECK` affects only advertising reports. Neither replaces the ADR-015 pacing rule.

## Open items

Not answerable from source:

- The controller's LE ACL buffer count. It is readable at run time from LE Read Buffer Size (`NIM/src/ble_hs_hci.c:402-413`).
- The exact coexistence priorities.
- Whether `esp_coex_preference_set()` still has any effect on the S3.

The combined image's diagnostic overlay is `firmware/waveshare/sdkconfig.coex.defaults`. Later single-variable variants worth one image each: `CONFIG_BT_NIMBLE_MSYS_1_BLOCK_COUNT=24`, `CONFIG_BT_NIMBLE_MSYS_2_BLOCK_COUNT=48`, and `CONFIG_ESP_WIFI_TASK_PINNED_TO_CORE_1=y`.
