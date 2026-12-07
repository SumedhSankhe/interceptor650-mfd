// Where the IMU sampler and writer keep their memory, and when they start (MFD_IMU, #150). Each switch is one step
// of the memory work in docs/verification-imu.md and can be set to 0 to rebuild an earlier step for comparison; the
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
// 1: the stacks of the imu and imu_log tasks are in PSRAM (xTaskCreateStatic; needs CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM, which is y by default on the ESP32-S3 and is y in `live`,
// too). The task control blocks stay in internal RAM.
#ifndef MFD_IMU_PSRAM_STACKS
#define MFD_IMU_PSRAM_STACKS 0
#endif
