// Shared I2C bus counters and the I2CSTAT line (i2c_bus.h, include/mfd/i2c_stats.hpp). Compiled with MFD_IMU only.
// Logging only: no transfer, lock or timeout is changed, no I2C transaction is added, and nothing here runs in an ISR.
#include "esp_log.h"
#include "i2c_bus.h"
#include "mfd/i2c_stats.hpp"
#include "soc/i2c_struct.h"

namespace {
constexpr const char *TAG = "i2c";
mfd::i2c::Stats stats;  // static: 3 devices x 6 words = 72 bytes, no heap

// The interrupt status register of I2C port 0 (the shared bus), as one 32-bit read. Why this is safe: it is the masked
// status, documented as read-only ("RO") in the ESP-IDF register header (soc/i2c_struct.h, the int_status register of I2C0); the
// driver's own interrupt handler reads the same register, and clearing a bit needs a write to the separate INT_CLR
// register, which this code never touches. A plain peripheral read changes no I2C state. It is taken without the bus
// lock on purpose, so it can still be read while a transfer is stuck; the value is a snapshot, not synchronised with
// the driver, so a bit set for a moment mid-transfer (END_DETECT, 0x8, is normal then) is not a fault by itself.
// A bit that is set in several lines in a row is the interesting case.
long long read_int_st() { return static_cast<long long>(I2C0.int_status.val); }  // one volatile 32-bit read
}  // namespace

extern "C" {

void mfd_i2c_stat_transfer(mfd_i2c_dev_t dev, int outcome, std::uint32_t transfer_us, std::uint32_t wait_us) {
    using mfd::i2c::Outcome;
    const Outcome o = outcome == MFD_I2C_OK ? Outcome::Ok : outcome == MFD_I2C_TIMEOUT ? Outcome::Timeout
                      : outcome == MFD_I2C_ERROR ? Outcome::Error : Outcome::Unknown;
    stats.transfer(static_cast<mfd::i2c::Device>(dev), o, transfer_us, wait_us);
}

void mfd_i2c_stat_lock_fail(mfd_i2c_dev_t dev, std::uint32_t wait_us) {
    stats.lock_fail(static_cast<mfd::i2c::Device>(dev), wait_us);
}

void mfd_i2c_stat_log(void) {
    char line[mfd::i2c::kMaxLine + 8];  // on the caller's stack (the OBD supervisor has 8 KB)
    mfd::i2c::format_i2cstat(line, sizeof line, stats, read_int_st());
    ESP_LOGI(TAG, "%s", line);
}

}  // extern "C"
