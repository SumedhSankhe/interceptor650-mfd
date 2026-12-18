// Host tests for the portable phone battery parts (mfd/phone_battery.h): the Battery Level decoding and the log line.
// The single byte 0x1c (28 %) is the value read from the iPhone on 2026-12-12 (docs/verification/phone/phone-battery.md);
// the other values are synthetic.
#include "mfd/phone_battery.h"
#include <cassert>
#include <cstring>
#include <iostream>
#include <string>

namespace {
std::string line(const std::string &bytes, mfd_phone_battery_src src, long long t_us = 123456) {
    char out[96];
    const int n = mfd_phone_battery_line(out, sizeof(out), t_us, reinterpret_cast<const uint8_t *>(bytes.data()),
                                         bytes.size(), src);
    assert(n > 0 && static_cast<size_t>(n) < sizeof(out));
    return out;
}

void test_pct() {
    const uint8_t measured[] = {0x1c};
    assert(mfd_phone_battery_pct(measured, 1) == 28);
    const uint8_t zero[] = {0}, full[] = {100}, over[] = {101}, two[] = {50, 0};
    assert(mfd_phone_battery_pct(zero, 1) == 0);
    assert(mfd_phone_battery_pct(full, 1) == 100);
    assert(mfd_phone_battery_pct(over, 1) == -1);
    assert(mfd_phone_battery_pct(two, 2) == -1);
    assert(mfd_phone_battery_pct(two, 0) == -1);
    assert(mfd_phone_battery_pct(nullptr, 1) == -1);
}

void test_line() {
    assert(line(std::string("\x1c", 1), MFD_PHONE_BATTERY_READ) ==
           "PHONEBATT level t_us=123456 pct=28 src=read raw=1c");
    assert(line(std::string("\x64", 1), MFD_PHONE_BATTERY_NOTIFY, 0) ==
           "PHONEBATT level t_us=0 pct=100 src=notify raw=64");
    assert(line(std::string("\x00", 1), MFD_PHONE_BATTERY_NOTIFY) ==
           "PHONEBATT level t_us=123456 pct=0 src=notify raw=00");
    // Refused values keep what the phone sent.
    assert(line(std::string("\x65", 1), MFD_PHONE_BATTERY_READ) ==
           "PHONEBATT level t_us=123456 pct=- src=read raw=65");
    assert(line(std::string(), MFD_PHONE_BATTERY_READ) == "PHONEBATT level t_us=123456 pct=- src=read raw=-");
    assert(line(std::string("\x01\x02\x03\x04\x05", 5), MFD_PHONE_BATTERY_NOTIFY) ==
           "PHONEBATT level t_us=123456 pct=- src=notify raw=01020304+");
    // A short buffer is still terminated.
    char small[8];
    const uint8_t v[] = {28};
    mfd_phone_battery_line(small, sizeof(small), 1, v, 1, MFD_PHONE_BATTERY_READ);
    assert(std::strlen(small) == sizeof(small) - 1);
}
}  // namespace

int main() {
    test_pct();
    test_line();
    std::cout << "phone_battery_test: all passed\n";
    return 0;
}
