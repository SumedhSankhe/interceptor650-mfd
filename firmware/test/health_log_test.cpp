// Tests for mfd/health_log.hpp (issue #151): field order, units, "-" for every value that could not be read, RSSI only
// while a link is up, truncation safety, and the reset-reason names.
#include "mfd/health_log.hpp"
#include <cassert>
#include <cstring>
#include <iostream>
#include <string>

using namespace mfd::health;

namespace {
std::string line(const Sample &s) {
    char buf[kMaxLine + 1];
    const std::size_t n = format_line(buf, sizeof(buf), s);
    assert(n == std::strlen(buf));
    return std::string(buf, n);
}

Sample full() {
    Sample s;
    s.uptime_ms = 123456;
    s.internal = {55400, 52000, 30000};
    s.psram = {7000000, 6900000, 6500000};
    s.chip_temp_decic = 453;
    s.sd = {CardState::On, 0u, 12u, 15000000u};
    s.obd = {LinkState::Up, 2u, -61};
    s.phone = {LinkState::Down, 1u, -70};
    return s;
}

void full_line_has_fixed_order_and_units() {
    assert(line(full()) ==
           "health uptime_ms=123456 int_free=55400 int_min=52000 int_big=30000 psram_free=7000000 psram_min=6900000 "
           "psram_big=6500000 chip_temp_c=45.3 sd=on sd_werr=0 sd_wslow_ms=12 sd_free_kb=15000000 obd=up obd_disc=2 "
           "obd_rssi=-61 phone=down phone_disc=1 phone_rssi=-");
}

void nothing_readable_prints_dashes_never_zero() {
    assert(line(Sample{}) ==
           "health uptime_ms=- int_free=- int_min=- int_big=- psram_free=- psram_min=- psram_big=- chip_temp_c=- sd=- "
           "sd_werr=- sd_wslow_ms=- sd_free_kb=- obd=- obd_disc=- obd_rssi=- phone=- phone_disc=- phone_rssi=-");
}

void a_real_zero_is_printed_as_zero() {
    Sample s;
    s.sd = {CardState::On, 0u, 0u, 0u};
    s.chip_temp_decic = 0;
    const std::string l = line(s);
    assert(l.find(" sd_werr=0 sd_wslow_ms=0 sd_free_kb=0") != std::string::npos);
    assert(l.find(" chip_temp_c=0.0 ") != std::string::npos);
}

void temperature_sign_and_decimals() {
    Sample s;
    s.chip_temp_decic = -5;
    assert(line(s).find(" chip_temp_c=-0.5 ") != std::string::npos);
    s.chip_temp_decic = -123;
    assert(line(s).find(" chip_temp_c=-12.3 ") != std::string::npos);
    s.chip_temp_decic = 1005;
    assert(line(s).find(" chip_temp_c=100.5 ") != std::string::npos);
}

void rssi_only_while_up() {
    Sample s = full();
    s.obd = {LinkState::Down, 3u, -50};      // a stale value must not be printed for a link that is down
    s.phone = {LinkState::Unknown, 0u, -50}; // nor for one of unknown state
    const std::string l = line(s);
    assert(l.find(" obd=down obd_disc=3 obd_rssi=- ") != std::string::npos);
    assert(l.find(" phone=- phone_disc=0 phone_rssi=-") != std::string::npos);
    s.phone = {LinkState::Up, 0u, std::nullopt}; // up, but the RSSI query failed
    assert(line(s).find(" phone=up phone_disc=0 phone_rssi=-") != std::string::npos);
    s.phone = {LinkState::Up, 0u, 0}; // a real 0 dBm is a value
    assert(line(s).find(" phone_rssi=0") != std::string::npos);
}

void uptime_beyond_32_bits() {
    Sample s;
    s.uptime_ms = 5000000000ull;
    assert(line(s).find("uptime_ms=5000000000 ") != std::string::npos);
}

void widest_line_fits_and_typical_size_is_recorded() {
    Sample s;
    s.uptime_ms = 18446744073709551615ull;
    s.internal = {4294967295u, 4294967295u, 4294967295u};
    s.psram = s.internal;
    s.chip_temp_decic = -2147483647;
    s.sd = {CardState::On, 4294967295u, 4294967295u, 4294967295u};
    s.obd = {LinkState::Up, 4294967295u, -128};
    s.phone = s.obd;
    const std::size_t widest = line(s).size();
    assert(widest < kMaxLine); // strictly less: a line cut at the buffer would be exactly kMaxLine long
    const std::size_t typical = line(full()).size();
    // Per ride hour at the fixed interval, with the SD logger's "+SSSS.mmm " stamp (10 B) and the ESP-IDF prefix
    // "I (3600000) health: " (20 B) and the newline: the figure recorded in docs/verification/board/health-log.md.
    const std::size_t per_line = typical + 10 + 20 + 1;
    const std::size_t per_hour = per_line * (3600000u / kIntervalMs);
    std::cout << "health line: typical " << typical << " B, widest " << widest << " B, " << per_line
              << " B with prefixes, " << per_hour << " B per hour at " << kIntervalMs << " ms\n";
    assert(per_hour < 128 * 1024);
}

void truncation_never_overruns() {
    const Sample s = full();
    for (std::size_t cap : {1u, 2u, 7u, 40u, 100u}) {
        char buf[kMaxLine + 8];
        std::memset(buf, 'X', sizeof(buf));
        const std::size_t n = format_line(buf, cap, s);
        assert(n < cap);
        assert(buf[n] == '\0');
        assert(buf[cap] == 'X'); // nothing written past the stated capacity
    }
    char one;
    assert(format_line(&one, 0, s) == 0);
}

void reset_names() {
    assert(std::string(reset_reason_name(1)) == "POWERON");
    assert(std::string(reset_reason_name(4)) == "PANIC");
    assert(std::string(reset_reason_name(5)) == "INT_WDT");
    assert(std::string(reset_reason_name(6)) == "TASK_WDT");
    assert(std::string(reset_reason_name(7)) == "WDT");
    assert(std::string(reset_reason_name(9)) == "BROWNOUT");
    assert(std::string(reset_reason_name(15)) == "CPU_LOCKUP");
    assert(std::string(reset_reason_name(16)) == "UNRECOGNISED");
    assert(std::string(reset_reason_name(-1)) == "UNRECOGNISED");
    char buf[96];
    format_reset_line(buf, sizeof(buf), 9, 0x1a2b3c4du);
    assert(std::string(buf) == "health reset_reason=9 reset_name=BROWNOUT boot_id=1a2b3c4d");
    format_reset_line(buf, sizeof(buf), 99, 0xdeadbeefu);
    assert(std::string(buf) == "health reset_reason=99 reset_name=UNRECOGNISED boot_id=deadbeef");
}

// ADR-019: the boot id is always 8 lower-case hex digits (leading zeros kept, a zero word printed), is the last field,
// and the rest of the line is the #151 line unchanged.
void boot_id_field() {
    char buf[96];
    format_reset_line(buf, sizeof(buf), 1, 0u);
    assert(std::string(buf) == "health reset_reason=1 reset_name=POWERON boot_id=00000000");
    format_reset_line(buf, sizeof(buf), 11, 0x0000abcdu);
    assert(std::string(buf) == "health reset_reason=11 reset_name=USB boot_id=0000abcd");
    format_reset_line(buf, sizeof(buf), 11, 0xffffffffu);
    assert(std::string(buf) == "health reset_reason=11 reset_name=USB boot_id=ffffffff");
    // The longest reset line (unrecognised, negative reason) stays far below the health line's buffer.
    format_reset_line(buf, sizeof(buf), -2147483647 - 1, 0xffffffffu);
    assert(std::strlen(buf) < 80);
    // A short buffer truncates safely.
    char small[20];
    std::memset(small, 'X', sizeof(small));
    const std::size_t n = format_reset_line(small, 12, 9, 1u);
    assert(n < 12 && small[n] == '\0' && small[12] == 'X');
}

void interval_is_pinned() { assert(kIntervalMs == 10000); }
} // namespace

int main() {
    full_line_has_fixed_order_and_units();
    nothing_readable_prints_dashes_never_zero();
    a_real_zero_is_printed_as_zero();
    temperature_sign_and_decimals();
    rssi_only_while_up();
    uptime_beyond_32_bits();
    widest_line_fits_and_typical_size_is_recorded();
    truncation_never_overruns();
    reset_names();
    boot_id_field();
    interval_is_pinned();
    std::cout << "health_log_test: all passed\n";
    return 0;
}
