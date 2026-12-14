// QMI8658 sampling task and its hand-off to the raw writer (MFD_IMU, #150). The portable parts are
// include/mfd/imu.hpp (driver, monitor, mock) and include/mfd/imu_log.hpp (record format, sample ring).
#pragma once
#include <cstdint>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mfd/imu_log.hpp"
#include "mfd/radar_state.hpp"

extern "C" void imu_start(void); // after the shared I2C bus is configured (panel.c); starts the sampler

enum ImuProbeState { ImuProbePending = 0, ImuProbeOk = 1, ImuProbeMissing = 2 };
ImuProbeState imu_probe_state();
const mfd::imu::Probe &imu_probe_result(); // valid once imu_probe_state() is not pending
// Raw samples, newest last, for the writer (imu_log_task.cpp). One producer (the sampler), one consumer.
#ifdef MFD_IMU_LOG
using ImuRing = mfd::imu::SampleRing<256>;
ImuRing *imu_ring(); // built only with MFD_IMU_LOG; PSRAM, null if it could not be allocated (the writer is then not started)
#endif

// The IMU radar (mfd/radar_state.hpp): the sampler feeds every sample it already reads (no extra I2C traffic) to a mfd::radar::Radar
// that lives in PSRAM, and publishes a RadarView about every 50 ms through a seqlock. Any task may call these.
// False when the radar is not running (no sensor, no PSRAM): `out` is then a view in state Missing.
bool imu_radar_view(std::uint64_t now_ms, mfd::radar::RadarView &out);
// The engine is running now (OBD RPM above 0 and fresh); the face's render calls it. Never called: peaks reset per boot.
void imu_radar_set_engine(bool running);
// Console command `tilt` (cts_bench.c): `tilt` prints the state, `tilt cal` calibrates from one still second (the bike upright and
// still, the engine on or off), `tilt clear` forgets the stored value. Returns an esp_err_t.
extern "C" int imu_tilt_command(const char *argument);
// The maintenance boot starts the sampler and the radar without the raw writer (panel.c), and the maintenance page calibrates through
// these (maint_server.c): each fills `json` and returns 0 or an esp_err_t. imu_tilt_page_calibrate blocks about 1.5 s. Every
// calibration, good or not, is also appended as one TILTCAL line to LOGTILT.TXT on the card (and printed on the console).
extern "C" void imu_start_maintenance(void);
extern "C" int imu_tilt_page_state(char *json, size_t n);
extern "C" int imu_tilt_page_calibrate(char *json, size_t n);
extern "C" int imu_tilt_page_clear(char *json, size_t n);
