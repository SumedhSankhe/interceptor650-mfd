// Mutex for the shared I2C bus (port 0, GPIO47 SDA / GPIO48 SCL, 400 kHz): the FT3168 touch controller, the
// PCF85063A RTC and, with MFD_IMU, the QMI8658.
//
// Without MFD_IMU these are inline no-ops, so every image that does not set it (including `live`) compiles to
// exactly the code it had before: the touch callback and the RTC functions keep their single serialization, the
// LVGL lock that their callers hold (rtc.hpp). With MFD_IMU the IMU task transfers on the bus without that lock,
// so touch, RTC and IMU take this mutex around each transaction instead.
//
// Order: a caller that holds the LVGL lock may then take the bus lock; the IMU task takes only the bus lock and
// never the LVGL lock. The bus lock is held for one device access (the longest is the RTC set, a few
// milliseconds) and is not recursive. Waiting is always bounded; a timeout reports an error instead of waiting.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Bus counters (include/mfd/i2c_stats.hpp, i2c_stat.cpp), also MFD_IMU only. Each caller reports what it did around one
// transfer; nothing here changes a transfer, a lock or a timeout. The report is the I2CSTAT log line, mfd_i2c_stat_log().
// A caller times itself with mfd_i2c_now_us() (the low 32 bits of esp_timer, so differences are valid across a wrap):
//   t_wait = now; if (!lock) { mfd_i2c_stat_lock_fail(dev, now - t_wait); return; }
//   t0 = now; err = transfer(); t1 = now; unlock; mfd_i2c_stat_transfer(dev, mfd_i2c_outcome(err), t1 - t0, t0 - t_wait);
typedef enum { MFD_I2C_IMU = 0, MFD_I2C_TOUCH = 1, MFD_I2C_RTC = 2 } mfd_i2c_dev_t;
enum { MFD_I2C_OK = 0, MFD_I2C_TIMEOUT = 1, MFD_I2C_ERROR = 2, MFD_I2C_UNKNOWN = 3 }; // UNKNOWN: the caller cannot tell

#ifdef MFD_IMU
#include <stdint.h>
#include "esp_err.h"
#include "esp_timer.h"
void mfd_i2c_bus_init(void);               // once, in app_main, before the first bus user task exists
bool mfd_i2c_lock(int timeout_ms);
void mfd_i2c_unlock(void);
static inline uint32_t mfd_i2c_now_us(void) { return (uint32_t)esp_timer_get_time(); }
// ESP_ERR_TIMEOUT is the legacy driver's timeout (the command did not finish in the caller's ticks, or the driver's own
// bus lock was not obtained); every other error (ESP_FAIL for a NACK, invalid state, ...) is MFD_I2C_ERROR.
static inline int mfd_i2c_outcome(esp_err_t e) { return e == ESP_OK ? MFD_I2C_OK : e == ESP_ERR_TIMEOUT ? MFD_I2C_TIMEOUT : MFD_I2C_ERROR; }
void mfd_i2c_stat_transfer(mfd_i2c_dev_t dev, int outcome, uint32_t transfer_us, uint32_t wait_us);
void mfd_i2c_stat_lock_fail(mfd_i2c_dev_t dev, uint32_t wait_us);
void mfd_i2c_stat_log(void);               // one I2CSTAT line (any task, one at a time); starts a new max window
#else
static inline void mfd_i2c_bus_init(void) {}
static inline bool mfd_i2c_lock(int timeout_ms) { (void)timeout_ms; return true; }
static inline void mfd_i2c_unlock(void) {}
static inline uint32_t mfd_i2c_now_us(void) { return 0; }
static inline int mfd_i2c_outcome(int e) { (void)e; return MFD_I2C_OK; }
static inline void mfd_i2c_stat_transfer(mfd_i2c_dev_t dev, int outcome, uint32_t transfer_us, uint32_t wait_us) { (void)dev; (void)outcome; (void)transfer_us; (void)wait_us; }
static inline void mfd_i2c_stat_lock_fail(mfd_i2c_dev_t dev, uint32_t wait_us) { (void)dev; (void)wait_us; }
static inline void mfd_i2c_stat_log(void) {}
#endif

#ifdef __cplusplus
}
#endif
