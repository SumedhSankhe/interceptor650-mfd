// QMI8658 sampling task and its hand-off to the raw writer (MFD_IMU, #150). The portable parts are
// include/mfd/imu.hpp (driver, monitor, mock) and include/mfd/imu_log.hpp (record format, sample ring).
#pragma once
#include <cstdint>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mfd/imu_log.hpp"

extern "C" void imu_start(void); // after the shared I2C bus is configured (panel.c); starts the sampler

enum ImuProbeState { ImuProbePending = 0, ImuProbeOk = 1, ImuProbeMissing = 2 };
ImuProbeState imu_probe_state();
const mfd::imu::Probe &imu_probe_result(); // valid once imu_probe_state() is not pending
// Raw samples, newest last, for the writer (imu_log_task.cpp). One producer (the sampler), one consumer.
#ifdef MFD_IMU_LOG
using ImuRing = mfd::imu::SampleRing<256>;
ImuRing *imu_ring(); // built only with MFD_IMU_LOG; PSRAM, null if it could not be allocated (the writer is then not started)
#endif

// Creates one of the IMU tasks; where its stack lives is set in imu_mem.h. `tcb` must have static storage.
bool imu_create_task(void (*fn)(void *), const char *name, std::uint32_t stack_bytes, unsigned priority, StaticTask_t *tcb);
