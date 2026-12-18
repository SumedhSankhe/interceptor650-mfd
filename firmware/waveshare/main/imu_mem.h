// Where the IMU sampler and writer keep their memory, and when they start (MFD_IMU, #150). Each switch is one step
// of the memory work in docs/verification/board/imu.md and can be set to 0 to rebuild an earlier step for comparison; the
// values in effect are printed at start-up (`imu: config ...`). The defaults are the shipped configuration.
#pragma once

// 1: imu_start() is called after the startup animation and the parallel radio start (panel.c), not before LVGL.
#ifndef MFD_IMU_DELAY_START
#define MFD_IMU_DELAY_START 1
#endif
// 1: the sample ring, the block encoder and the header text are allocated in PSRAM (heap_caps_malloc) at start.
#ifndef MFD_IMU_PSRAM_DATA
#define MFD_IMU_PSRAM_DATA 1
#endif
// 1: the 4 KB stdio buffer of the raw log file is in PSRAM.
#ifndef MFD_IMU_PSRAM_IOBUF
#define MFD_IMU_PSRAM_IOBUF 1
#endif
// The stacks of the imu and imu_log tasks stay in internal RAM. PSRAM stacks (xTaskCreateStatic, which the IDF allows on the
// ESP32-S3 by default) were tried on 2026-12-07 and one of two runs took an interrupt watchdog panic about 11 s after boot
// (docs/verification/board/imu.md); IDF's "Support for External RAM" guide restricts them to tasks that never run while the
// flash cache is disabled, and that could not be shown for this image.
