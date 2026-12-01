# Image sizes (esp_idf_size on each build's map file; `.bin` from the build directory)

All images come from the same tree. The `build-coex-*` images are at commit b4b1acd; the others do not compile `coex_bench.c`. The factory app partition is 3 MiB (3,145,728 B, `partitions.csv`).

| Image | Options | `.bin` bytes | Share of 3 MiB | Static D/IRAM used | Flash code | Flash rodata |
|---|---|---|---|---|---|---|
| ordinary dashboard | `sdkconfig.defaults` | 1,119,872 | 35.6 % | 111,263 | 522,192 | 483,548 |
| Wi-Fi bench (PR #22) | `sdkconfig.wifi.defaults`, `MFD_WIFI_BENCH` | 1,671,520 | 53.1 % | 130,523 | 994,432 | 544,316 |
| dual-role BLE bench (#32) | `sdkconfig.ble(-dual).defaults`, `MFD_BLE_BENCH=dual` | 1,458,608 | 46.4 % | 158,999 | 781,708 | 524,564 |
| combined, A, production layout | `sdkconfig.coex.defaults`, `MFD_COEX_BENCH` | 1,867,424 | 59.4 % | 160,627 | 1,131,072 | 575,128 |
| combined, F, production layout | + `MFD_SINGLE_DRAW_BUFFER` | 1,867,376 | 59.4 % | 160,627 | 1,131,032 | 575,112 |
| combined, C, production layout | + `MFD_DRAW_BUFFERS=psram`, `MFD_PSRAM_TX=direct` | 1,867,424 | 59.4 % | 160,627 | 1,131,084 | 575,112 |
| combined, A, emulator BLE overlay | + `sdkconfig.virtual-ble.defaults` | 1,866,752 | 59.3 % | 160,095 | 1,130,964 | 575,080 |
| combined, F, emulator BLE overlay | | 1,866,704 | 59.3 % | 160,095 | 1,130,924 | 575,064 |
| combined, C, emulator BLE overlay | | 1,866,752 | 59.3 % | 160,095 | 1,130,976 | 575,064 |

Static IRAM is full (16,384 of 16,384 B) in every image, as it was before this study. The draw-buffer choice changes code size by under 100 B; its memory effect is on the heap, not in the static figures.
