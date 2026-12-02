#pragma once
// FIXTURE DATA for the gen2 display's second and third telemetry pages and the Codes mode. These are NOT readings
// from the motorcycle and prove nothing about it. They exist so the mock dashboard images can draw every screen of
// docs/research/mfd-hmi-gen2.md while the oil, intake, battery and navigation values keep coming from the
// RuntimeFixture timeline.
//
// The values reproduce the record's "Data in the drawings": the six OBD parameters the Engine and Fuel and ignition
// pages show, as the on-bike idle reading of 2026-12-02 UTC 17:57:11Z (RECORDED there), stored as the raw payload
// bytes the acquisition would have received and decoded by the real parameter store. Trouble codes are ILLUSTRATIVE
// generic codes. Reading codes has not been attempted on this motorcycle. By default there are none: every mode
// reads "no codes". Two windows of the timeline carry codes so the Codes mode and the count pill can be seen.
//
// Everything goes through Application::ingest on the fixture's own ECU link, so a lost link or a stale ECU leaves the
// slots missing and the codes unknown exactly as the application would.
#include "runtime_fixture.hpp"
#include <iterator>

namespace simulator::gen2_fixture {
using namespace mfd;

// One raw Mode 01 reply payload (the bytes after the service and PID).
struct RawParameter {
    std::uint8_t pid;
    std::uint8_t length;
    std::array<std::uint8_t, 2> raw;
};

// RECORDED idle, 2026-12-02 17:57:11Z: load 22.4 %, throttle 15.7 %, MAP 63 kPa, advance 20.0 deg, short-term trim
// -4.7 %, long-term trim +0.8 %. The raw bytes are the J1979 inverses of those displayed values.
inline constexpr RawParameter recorded_idle[] = {
    {0x04, 1, {57, 0}},   // load: 57 * 100 / 255 = 22.35 %
    {0x11, 1, {40, 0}},   // throttle: 40 * 100 / 255 = 15.69 %
    {0x0B, 1, {63, 0}},   // manifold pressure: 63 kPa
    {0x0E, 1, {168, 0}},  // timing advance: 168 / 2 - 64 = 20.0 deg
    {0x06, 1, {122, 0}},  // short-term trim: (122 - 128) * 100 / 128 = -4.69 %
    {0x07, 1, {129, 0}},  // long-term trim: (129 - 128) * 100 / 128 = +0.78 %
};

enum class CodeSet : std::uint8_t { None, Two, Five };

// ILLUSTRATIVE generic codes (the record's drawings use P0113 and P0135).
struct RawCode {
    obd::DtcMode mode;
    std::uint8_t a, b;
};
inline constexpr RawCode illustrative_two[] = {
    {obd::DtcMode::Stored, 0x01, 0x13},   // P0113
    {obd::DtcMode::Pending, 0x01, 0x35},  // P0135
};
inline constexpr RawCode illustrative_five[] = {
    {obd::DtcMode::Stored, 0x01, 0x13},   // P0113
    {obd::DtcMode::Stored, 0x01, 0x35},   // P0135
    {obd::DtcMode::Stored, 0x01, 0x71},   // P0171
    {obd::DtcMode::Pending, 0x01, 0x72},  // P0172
    {obd::DtcMode::Pending, 0x03, 0x00},  // P0300
};

// The mock timeline (RuntimeFixture::timeline, steps 0..17): two codes during steps 8 to 10, five during 11 and 12
// (the "and N more" screen), none otherwise. The ECU link is up throughout 8..13.
inline CodeSet codes_for_timeline_step(unsigned step) {
    return step >= 8 && step <= 10 ? CodeSet::Two : step == 11 || step == 12 ? CodeSet::Five : CodeSet::None;
}

// Feed the recorded idle parameters (when `params`) and the code reads of `codes` on the fixture's ECU link at its
// current time. Returns false when the application accepted nothing (no ECU link).
inline bool apply(RuntimeFixture &fixture, bool params, CodeSet codes) {
    const auto link = fixture.ecu_link();
    const auto now = fixture.now_ms();
    bool accepted = false;
    if (params) {
        for (const auto &parameter : recorded_idle) {
            obd::ParameterEvent event;
            event.pid = parameter.pid;
            event.quality = Quality::Valid;
            event.link = link;
            event.acquired_ms = now;
            event.raw_len = parameter.length;
            event.raw[0] = parameter.raw[0];
            event.raw[1] = parameter.raw[1];
            accepted = fixture.ingest(event) || accepted;
        }
    }
    // The read is about 1 KB: one static, not a stack object (the LVGL task's stack is 16 KB).
    static obd::DtcRead read;
    for (unsigned m = 0; m < obd::dtc_mode_count; ++m) {
        const auto mode = static_cast<obd::DtcMode>(m);
        read.reset(mode, link, now);
        const RawCode *first = codes == CodeSet::Two ? illustrative_two : illustrative_five;
        const std::size_t count = codes == CodeSet::Two ? std::size(illustrative_two) :
                                  codes == CodeSet::Five ? std::size(illustrative_five) : 0;
        for (std::size_t i = 0; i < count; ++i)
            if (first[i].mode == mode) read.add(first[i].a, first[i].b, obd::Header{});
        read.status = read.count ? obd::DtcStatus::Ok : obd::DtcStatus::None;
        accepted = fixture.ingest(read) || accepted;
    }
    return accepted;
}
} // namespace simulator::gen2_fixture
