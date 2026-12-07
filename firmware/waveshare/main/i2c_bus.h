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

#ifdef __cplusplus
extern "C" {
#endif

#ifdef MFD_IMU
void mfd_i2c_bus_init(void);               // once, in app_main, before the first bus user task exists
bool mfd_i2c_lock(int timeout_ms);
void mfd_i2c_unlock(void);
#else
static inline void mfd_i2c_bus_init(void) {}
static inline bool mfd_i2c_lock(int timeout_ms) { (void)timeout_ms; return true; }
static inline void mfd_i2c_unlock(void) {}
#endif

#ifdef __cplusplus
}
#endif
