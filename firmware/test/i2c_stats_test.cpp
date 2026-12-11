#include "mfd/i2c_stats.hpp"
#include <cassert>
#include <cstring>
#include <iostream>
#include <string>

using namespace mfd::i2c;

namespace {
std::string line(Stats &s, long long int_st) {
    char buf[kMaxLine + 64];
    const std::size_t n = format_i2cstat(buf, sizeof buf, s, int_st);
    assert(n == std::strlen(buf));
    assert(n <= kMaxLine);
    return buf;
}

void fresh_counters() {
    Stats s;
    assert(line(s, 0) ==
           "I2CSTAT imu_n=0 imu_err=0 imu_tmo=0 imu_lockfail=0 imu_max_us=0 imu_wait_max_us=0 "
           "touch_n=0 touch_err=- touch_tmo=- touch_lockfail=0 touch_max_us=0 touch_wait_max_us=0 "
           "rtc_n=0 rtc_err=0 rtc_tmo=0 rtc_lockfail=0 rtc_max_us=0 rtc_wait_max_us=0 int_st=0x0");
}

void outcomes_are_counted_per_device() {
    Stats s;
    s.transfer(Device::Imu, Outcome::Ok, 310, 2);
    s.transfer(Device::Imu, Outcome::Ok, 290, 5);
    s.transfer(Device::Imu, Outcome::Timeout, 20000, 1);
    s.transfer(Device::Imu, Outcome::Error, 150, 0);
    s.lock_fail(Device::Imu, 20000);
    s.transfer(Device::Touch, Outcome::Unknown, 900, 40);
    s.transfer(Device::Rtc, Outcome::Ok, 700, 120);
    const std::string l = line(s, 0x8);
    assert(l.find("imu_n=4 imu_err=1 imu_tmo=1 imu_lockfail=1 imu_max_us=20000 imu_wait_max_us=20000 ") != std::string::npos);
    assert(l.find("touch_n=1 touch_err=- touch_tmo=- touch_lockfail=0 touch_max_us=900 touch_wait_max_us=40 ") != std::string::npos);
    assert(l.find("rtc_n=1 rtc_err=0 rtc_tmo=0 rtc_lockfail=0 rtc_max_us=700 rtc_wait_max_us=120 ") != std::string::npos);
    assert(l.size() >= 11 && l.compare(l.size() - 11, 11, " int_st=0x8") == 0);
    assert(s.of(Device::Touch).errors == 0 && s.of(Device::Touch).timeouts == 0);  // Unknown is not an error
}

void max_covers_one_window_and_counters_are_cumulative() {
    Stats s;
    s.transfer(Device::Imu, Outcome::Ok, 500, 10);
    line(s, 0);
    s.transfer(Device::Imu, Outcome::Ok, 200, 3);
    const std::string second = line(s, 0);
    assert(second.find("imu_n=2 ") != std::string::npos);                              // cumulative
    assert(second.find("imu_max_us=200 imu_wait_max_us=3 ") != std::string::npos);    // this window only
    assert(line(s, 0).find("imu_max_us=0 imu_wait_max_us=0 ") != std::string::npos);  // nothing since
}

void a_register_that_was_not_read_prints_a_dash() {
    Stats s;
    const std::string l = line(s, -1);
    assert(l.size() >= 9 && l.compare(l.size() - 9, 9, " int_st=-") == 0);
}

void the_widest_line_fits() {
    Stats s;
    for (auto &d : s.dev) {
        d.n = d.timeouts = d.errors = d.lock_fails = d.max_us = d.wait_max_us = 0xFFFFFFFFu;
    }
    char buf[kMaxLine + 64];
    const std::size_t n = format_i2cstat(buf, sizeof buf, s, 0xFFFFFFFFll);
    assert(n <= kMaxLine);
    std::cout << "widest I2CSTAT line: " << n << " of " << kMaxLine << " characters\n";
}

void a_short_buffer_is_cut_and_terminated() {
    Stats s;
    char buf[20];
    const std::size_t n = format_i2cstat(buf, sizeof buf, s, 0);
    assert(n == std::strlen(buf) && n < sizeof buf);
    assert(std::strncmp(buf, "I2CSTAT imu_n=0", 15) == 0);
    assert(format_i2cstat(buf, 0, s, 0) == 0);
}
}  // namespace

int main() {
    fresh_counters();
    outcomes_are_counted_per_device();
    max_covers_one_window_and_counters_are_cumulative();
    a_register_that_was_not_read_prints_a_dash();
    the_widest_line_fits();
    a_short_buffer_is_cut_and_terminated();
    std::cout << "i2c_stats_test: ok\n";
}
