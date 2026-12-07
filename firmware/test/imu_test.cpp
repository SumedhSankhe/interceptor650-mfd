// QMI8658 provider tests (#150): register constants against the vendor driver's values, raw decoding, unit
// conversion, the missing/stale monitor, the driver's probe and read sequence over a fake bus, and the mock provider.
// No sensor is involved: the fake bus is a register file, not a model of the part.
#include "mfd/imu.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <map>
#include <vector>
using namespace mfd::imu;

namespace {
bool near(double a, double b, double eps = 1e-9) { return std::fabs(a - b) < eps; }

struct FakeBus : Bus {
    std::map<std::uint8_t, std::array<std::uint8_t, 256>> devices; // address -> registers
    bool fail_reads = false;
    std::vector<std::pair<std::uint8_t, std::uint8_t>> writes; // reg, value (any address)
    std::vector<std::uint8_t> write_addresses;
    std::vector<unsigned> delays;
    unsigned reads = 0;
    void add(std::uint8_t address, std::uint8_t who = who_am_i_value, std::uint8_t revision = 0x7c) {
        auto &r = devices[address];
        r.fill(0);
        r[reg::who_am_i] = who;
        r[reg::revision] = revision;
    }
    bool read(std::uint8_t address, std::uint8_t reg_, std::uint8_t *out, std::size_t length) override {
        ++reads;
        auto it = devices.find(address);
        if (fail_reads || it == devices.end()) return false;
        for (std::size_t i = 0; i < length; ++i) out[i] = it->second[reg_ + i];
        return true;
    }
    bool write(std::uint8_t address, std::uint8_t reg_, std::uint8_t value) override {
        auto it = devices.find(address);
        if (it == devices.end()) return false;
        it->second[reg_] = value;
        writes.emplace_back(reg_, value);
        write_addresses.push_back(address);
        return true;
    }
    void delay_ms(unsigned ms) override { delays.push_back(ms); }
};

void test_constants_match_vendor_driver() {
    // qmi8658c.h enum Qmi8658Register, decimal: Ctrl1=2.. Ctrl7=8, Status0=46, Timestamp_L=48, Temp_L=51, Ax_L=53, Gx_L=59.
    assert(reg::who_am_i == 0 && reg::revision == 1 && reg::ctrl1 == 2 && reg::ctrl2 == 3 && reg::ctrl3 == 4);
    assert(reg::ctrl5 == 6 && reg::ctrl7 == 8 && reg::status0 == 46 && reg::timestamp_l == 48);
    assert(reg::temperature_l == 51 && reg::ax_l == 53 && reg::ax_l + 6 == 59);
    assert(who_am_i_value == 0x05 && address_low == 0x6a && address_high == 0x6b);
    // The 17-byte burst ends at Gz_H = 64 = 0x40.
    assert(reg::timestamp_l + burst_length - 1 == 64);
    // Range codes are shifted left by 4, as in the vendor enums; the ODR codes are the low nibble.
    assert((Config{AccRange::G8, GyrRange::Dps1024, Odr::Hz125}.ctrl2() == 0x26));
    assert((Config{AccRange::G8, GyrRange::Dps1024, Odr::Hz125}.ctrl3() == 0x66));
    assert((Config{AccRange::G2, GyrRange::Dps16, Odr::Hz8000}.ctrl2() == 0x00));
    assert((Config{AccRange::G16, GyrRange::Dps2048, Odr::Hz31_25}.ctrl2() == 0x38));
    assert((Config{AccRange::G16, GyrRange::Dps2048, Odr::Hz31_25}.ctrl3() == 0x78));
    assert((Config{AccRange::G4, GyrRange::Dps32, Odr::Hz500}.ctrl2() == 0x14));
    assert((Config{AccRange::G4, GyrRange::Dps32, Odr::Hz500}.ctrl3() == 0x14));
}

void test_scale_factors() {
    // Vendor ssvt_a: 1<<14, 1<<13, 1<<12, 1<<11; ssvt_g: 2048, 1024, 512, 256, 128, 64, 32, 16.
    assert(acc_lsb_per_g(AccRange::G2) == 16384 && acc_lsb_per_g(AccRange::G4) == 8192);
    assert(acc_lsb_per_g(AccRange::G8) == 4096 && acc_lsb_per_g(AccRange::G16) == 2048);
    assert(acc_full_scale_g(AccRange::G2) == 2 && acc_full_scale_g(AccRange::G16) == 16);
    const unsigned gyr[] = {2048, 1024, 512, 256, 128, 64, 32, 16};
    for (unsigned i = 0; i < 8; ++i) {
        assert(gyr_lsb_per_dps(static_cast<GyrRange>(i)) == gyr[i]);
        assert(gyr_full_scale_dps(static_cast<GyrRange>(i)) == 16u << i);
        // Full scale times scale factor is the 16-bit range: 32768 counts.
        assert(gyr_full_scale_dps(static_cast<GyrRange>(i)) * gyr_lsb_per_dps(static_cast<GyrRange>(i)) == 32768);
    }
    for (unsigned i = 0; i < 4; ++i)
        assert(acc_full_scale_g(static_cast<AccRange>(i)) * acc_lsb_per_g(static_cast<AccRange>(i)) == 32768);
    assert(near(odr_hz(Odr::Hz8000), 8000) && near(odr_hz(Odr::Hz125), 125) && near(odr_hz(Odr::Hz62_5), 62.5) &&
           near(odr_hz(Odr::Hz31_25), 31.25));
    assert(near(default_config.period_us(), 8000));
}

void test_decode_burst() {
    // timestamp 0x030201, temperature 0x1900 (25 degC), accel 1,-1,4096, gyro 32,-32,-32768.
    const std::array<std::uint8_t, burst_length> b{0x01, 0x02, 0x03, 0x00, 0x19, 0x01, 0x00, 0xFF, 0xFF, 0x00, 0x10,
                                                   0x20, 0x00, 0xE0, 0xFF, 0x00, 0x80};
    const auto s = decode_burst(b);
    assert(s.sensor_ts == 0x030201);
    assert(s.temperature == 0x1900);
    assert(s.acc[0] == 1 && s.acc[1] == -1 && s.acc[2] == 4096);
    assert(s.gyr[0] == 32 && s.gyr[1] == -32 && s.gyr[2] == -32768);
    constexpr auto compile_time = decode_burst(std::array<std::uint8_t, burst_length>{});
    static_assert(compile_time.acc[0] == 0, "decode is constexpr");
}

void test_conversion() {
    assert(near(to_g(4096, AccRange::G8), 1.0));
    assert(near(to_g(-4096, AccRange::G8), -1.0));
    assert(near(to_g(16384, AccRange::G2), 1.0));
    assert(near(to_g(2048, AccRange::G16), 1.0));
    assert(near(to_g(32767, AccRange::G8), 32767.0 / 4096.0));
    assert(near(to_g(-32768, AccRange::G8), -8.0)); // full scale is exactly the range
    assert(near(to_dps(32, GyrRange::Dps1024), 1.0));
    assert(near(to_dps(-32768, GyrRange::Dps1024), -1024.0));
    assert(near(to_dps(2048, GyrRange::Dps16), 1.0));
    assert(near(to_dps(16, GyrRange::Dps2048), 1.0));
    assert(near(to_celsius(25 * 256), 25.0));
    assert(near(to_celsius(-256), -1.0));
    // The same count means different things at different ranges: conversion needs the range.
    assert(!near(to_g(1000, AccRange::G2), to_g(1000, AccRange::G16)));
}

Sample sample_at(std::int64_t t, std::uint32_t seq) {
    Sample s;
    s.acquired_us = t;
    s.sequence = seq;
    s.raw.acc[2] = 4096;
    return s;
}

void test_monitor_missing_ok_stale() {
    Monitor m;
    auto r = m.reading(0);
    assert(r.state == State::Missing && r.source == Source::None && !r.probe_ok);
    Probe failed;
    m.on_probe(failed);
    assert(m.reading(1000).state == State::Missing && !m.reading(1000).probe_ok);
    Probe ok;
    ok.ok = true;
    ok.config = default_config;
    m.set_source(Source::Sensor);
    m.on_probe(ok);
    r = m.reading(2000);
    assert(r.state == State::Missing && r.probe_ok); // probed but nothing read yet
    m.on_sample(sample_at(10000, 1));
    r = m.reading(10000);
    assert(r.state == State::Ok && r.sample.sequence == 1 && r.source == Source::Sensor);
    // Stale after 10 periods of 8 ms = 80 ms, strictly later than that.
    assert(m.reading(10000 + 80000).state == State::Ok);
    r = m.reading(10000 + 80001);
    assert(r.state == State::Stale);
    assert(r.sample.sequence == 1 && r.sample.raw.acc[2] == 4096); // the last real sample, flagged Stale
    m.on_sample(sample_at(200000, 2));
    assert(m.reading(200001).state == State::Ok && m.reading(200001).sample.sequence == 2);
    m.on_error();
    m.on_error();
    assert(m.reading(200002).consecutive_errors == 2 && m.total_errors() == 2);
    m.on_sample(sample_at(200010, 3));
    assert(m.reading(200010).consecutive_errors == 0 && m.total_errors() == 2);
}

void test_monitor_stale_follows_rate() {
    Monitor m;
    Probe p;
    p.ok = true;
    p.config.odr = Odr::Hz31_25; // 32 ms period -> 320 ms
    m.on_probe(p);
    m.on_sample(sample_at(0, 1));
    assert(m.reading(320000).state == State::Ok);
    assert(m.reading(320001).state == State::Stale);
}

void test_probe_and_configure_sequence() {
    FakeBus bus;
    bus.add(0x6a);
    Qmi8658 driver(bus);
    const auto p = driver.probe_and_configure(default_config);
    assert(p.ok && p.address == 0x6a && p.who_am_i == 0x05 && p.revision == 0x7c);
    // Writes in order: sensors off, CTRL1, CTRL2, CTRL3, CTRL5, sensors on.
    const std::vector<std::pair<std::uint8_t, std::uint8_t>> expected{
        {reg::ctrl7, 0x00}, {reg::ctrl1, 0x60}, {reg::ctrl2, 0x26}, {reg::ctrl3, 0x66}, {reg::ctrl5, 0x00},
        {reg::ctrl7, 0x03}};
    assert(bus.writes == expected);
    for (auto a : bus.write_addresses) assert(a == 0x6a);
    assert(bus.delays.size() == 1 && bus.delays[0] == 1);
    assert(p.config_verified);
    assert(p.readback[0] == 0x60 && p.readback[1] == 0x26 && p.readback[2] == 0x66 && p.readback[3] == 0 &&
           p.readback[4] == 0x03);
    // No write to the soft-reset register 0x60, CTRL8 (0x09) or CTRL9 (0x0A).
    for (const auto &w : bus.writes) assert(w.first != 0x60 && w.first != 0x09 && w.first != 0x0A);
}

void test_probe_readback_mismatch_is_recorded_not_fatal() {
    struct StickyBus : FakeBus {
        bool write(std::uint8_t a, std::uint8_t r, std::uint8_t v) override {
            const bool ok = FakeBus::write(a, r, v);
            if (r == reg::ctrl1) devices[a][r] = 0x40; // a register that reads back differently
            return ok;
        }
    } bus;
    bus.add(0x6a);
    Qmi8658 driver(bus);
    const auto p = driver.probe_and_configure(default_config);
    assert(p.ok && !p.config_verified && p.readback[0] == 0x40);
}

void test_probe_missing_and_wrong_id() {
    FakeBus none;
    Qmi8658 d1(none);
    auto p = d1.probe_and_configure(default_config);
    assert(!p.ok && none.writes.empty()); // nothing answered: nothing written
    assert(none.reads == 2 * Qmi8658::who_am_i_attempts); // both addresses tried, bounded
    Sample s;
    assert(d1.poll(0, s) == PollStatus::Error); // never configured

    FakeBus wrong;
    wrong.add(0x6a, 0x38); // some other part at the address
    Qmi8658 d2(wrong);
    p = d2.probe_and_configure(default_config);
    assert(!p.ok && p.who_am_i == 0x38 && wrong.writes.empty()); // never configures an unknown part
}

void test_probe_falls_back_to_high_address() {
    FakeBus bus;
    bus.add(0x6b);
    Qmi8658 driver(bus);
    const auto p = driver.probe_and_configure(default_config);
    assert(p.ok && p.address == 0x6b);
    for (auto a : bus.write_addresses) assert(a == 0x6b);
}

void test_poll() {
    FakeBus bus;
    bus.add(0x6a);
    Qmi8658 driver(bus);
    assert(driver.probe_and_configure(default_config).ok);
    Sample s;
    assert(driver.poll(1000, s) == PollStatus::NoData); // status0 clear
    auto &r = bus.devices[0x6a];
    r[reg::status0] = 0x01;
    r[0x30] = 0x10; r[0x31] = 0x00; r[0x32] = 0x00; // timestamp 16
    r[0x35] = 0x00; r[0x36] = 0x10; // ax = 4096
    r[0x3B] = 0x20; r[0x3C] = 0x00; // gx = 32
    assert(driver.poll(2000, s) == PollStatus::Sample);
    assert(s.sequence == 1 && s.acquired_us == 2000 && s.raw.sensor_ts == 16);
    assert(s.raw.acc[0] == 4096 && s.raw.gyr[0] == 32);
    r[reg::status0] = 0x02; // either bit counts, as in the vendor driver
    assert(driver.poll(10000, s) == PollStatus::Sample && s.sequence == 2);
    r[reg::status0] = 0x04; // other bits alone are not data
    assert(driver.poll(18000, s) == PollStatus::NoData);
    bus.fail_reads = true;
    assert(driver.poll(26000, s) == PollStatus::Error);
}

void test_mock_provider() {
    MockProvider mock;
    assert(mock.source() == Source::Mock);
    Sample s;
    assert(mock.poll(0, s) == PollStatus::Sample && s.sequence == 1);
    assert(s.raw.acc[2] == 4096 && near(to_g(s.raw.acc[2], default_config.acc_range), 1.0));
    assert(near(to_dps(s.raw.gyr[2], default_config.gyr_range), 5.0));
    assert(near(to_celsius(s.raw.temperature), 25.0));
    assert(mock.poll(4000, s) == PollStatus::NoData); // half a period later
    assert(mock.poll(8000, s) == PollStatus::Sample && s.sequence == 2 && s.acquired_us == 8000);
    // Deterministic: two instances give the same samples.
    MockProvider again;
    Sample a, b;
    MockProvider first;
    for (int i = 0; i < 30; ++i) {
        assert(first.poll(i * 8000, a) == PollStatus::Sample);
        assert(again.poll(i * 8000, b) == PollStatus::Sample);
        assert(a.raw.acc == b.raw.acc && a.raw.gyr == b.raw.gyr && a.raw.sensor_ts == b.raw.sensor_ts);
    }
    mock.fail_next(2);
    assert(mock.poll(16000, s) == PollStatus::Error && mock.poll(16000, s) == PollStatus::Error);
    assert(mock.poll(16000, s) == PollStatus::Sample);
    mock.set_available(false);
    assert(mock.poll(100000, s) == PollStatus::Error);
}

void test_monitor_with_mock_dropout() {
    MockProvider mock;
    Monitor m;
    m.set_source(mock.source());
    Probe p;
    p.ok = true;
    p.config = default_config;
    m.on_probe(p);
    Sample s;
    std::int64_t t = 0;
    for (int i = 0; i < 5; ++i, t += 8000)
        if (mock.poll(t, s) == PollStatus::Sample) m.on_sample(s);
    assert(m.reading(t).state == State::Ok && m.reading(t).source == Source::Mock);
    mock.set_available(false);
    for (int i = 0; i < 20; ++i, t += 8000)
        if (mock.poll(t, s) == PollStatus::Error) m.on_error();
    assert(m.reading(t).state == State::Stale && m.reading(t).consecutive_errors == 20);
    mock.set_available(true);
    if (mock.poll(t, s) == PollStatus::Sample) m.on_sample(s);
    assert(m.reading(t).state == State::Ok && m.reading(t).consecutive_errors == 0);
}
} // namespace

int main() {
    test_constants_match_vendor_driver();
    test_scale_factors();
    test_decode_burst();
    test_conversion();
    test_monitor_missing_ok_stale();
    test_monitor_stale_follows_rate();
    test_probe_and_configure_sequence();
    test_probe_readback_mismatch_is_recorded_not_fatal();
    test_probe_missing_and_wrong_id();
    test_probe_falls_back_to_high_address();
    test_poll();
    test_mock_provider();
    test_monitor_with_mock_dropout();
    std::puts("imu_test: ok");
    return 0;
}
