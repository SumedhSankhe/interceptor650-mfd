// Host tests for the bike status shown on the gen3 face (mfd/bike_status.hpp): the warning lamp from 0101, the fuel
// system loop from 0103, the Codes page and the ride-log line, plus the Codes page in the Telemetry rotation
// (gen3_navigator.hpp). Values marked SYNTHETIC exercise the logic only; 00446C00 and 2100 are the bike's own replies
// read at the start of the 2026-12-10 ride.
#include "mfd/bike_status.hpp"
#include "mfd/gen3_navigator.hpp"
#include "mfd/obd_acquisition.hpp"
#include <cassert>
#include <cstring>
#include <iostream>
#include <string>

using namespace mfd;
using namespace mfd::status;

namespace {
const Link linked{true, false};

obd::ParameterEvent event(unsigned pid, std::initializer_list<std::uint8_t> raw, std::uint64_t at,
                          Quality q = Quality::Valid, std::uint64_t link = 1) {
    obd::ParameterEvent e;
    e.pid = static_cast<std::uint8_t>(pid);
    e.quality = q;
    e.link = link;
    e.acquired_ms = at;
    for (auto b : raw) e.raw[e.raw_len++] = b;
    return e;
}

struct Stores {
    obd::ParameterStore params{obd::parameter_config(obd::AcquisitionConfig{})};
    obd::DtcStore dtcs;
    Stores() { params.begin_link(1); dtcs.begin_link(1); }
    ObdView view(std::uint64_t now) const { return make_obd_view(&params, &dtcs, now); }
};

void test_lamp_states() {
    Stores s;
    // Not read yet on this link: unknown, never off.
    auto v = lamp_view(s.view(1000).monitor, linked);
    assert(v.lamp == Lamp::Unknown && v.why == Why::NotRead && !v.count && lamp_text(v) == "—");
    // The bike's own reply: light off, no stored codes.
    assert(s.params.apply(event(0x01, {0x00, 0x44, 0x6C, 0x00}, 1000), 1000));
    v = lamp_view(s.view(1000).monitor, linked);
    assert(v.lamp == Lamp::Off && v.why == Why::None && v.count && *v.count == 0 && lamp_text(v).empty());
    // SYNTHETIC: light on with two stored codes.
    assert(s.params.apply(event(0x01, {0x82, 0x44, 0x6C, 0x00}, 6000), 6000));
    v = lamp_view(s.view(6000).monitor, linked);
    assert(v.lamp == Lamp::On && *v.count == 2 && lamp_text(v) == "2");
    // SYNTHETIC: light on with a count of zero: the lamp alone, no "0".
    assert(s.params.apply(event(0x01, {0x80, 0x44, 0x6C, 0x00}, 7000), 7000));
    assert(lamp_text(lamp_view(s.view(7000).monitor, linked)).empty());
    // 0101 is the status tier: 5 s polls, stale after 15 s. A stale lamp is unknown, never the last value.
    assert(lamp_view(s.view(7000 + 14999).monitor, linked).lamp == Lamp::On);
    v = lamp_view(s.view(7000 + 15000).monitor, linked);
    assert(v.lamp == Lamp::Unknown && v.why == Why::Stale && !v.count);
    // A failed poll keeps a fresh value; once that has aged out it is an error.
    assert(s.params.apply(event(0x01, {}, 30000, Quality::Error), 30000));
    v = lamp_view(s.view(30000).monitor, linked);
    assert(v.lamp == Lamp::Unknown && v.why == Why::Error);
    // No engine data (adapter down or ECU silent): unknown whatever the store holds.
    assert(s.params.apply(event(0x01, {0x00, 0x44, 0x6C, 0x00}, 31000), 31000));
    assert(lamp_view(s.view(31000).monitor, Link{false, false}).why == Why::NoEngineData);
    assert(lamp_view(s.view(31000).monitor, Link{true, true}).lamp == Lamp::Unknown);
    // Unsupported.
    Stores u;
    assert(u.params.apply(event(0x01, {}, 500, Quality::Unsupported), 500));
    assert(lamp_view(u.view(500).monitor, linked).why == Why::Unsupported);
}

void test_loop_values() {
    assert(classify_fuel_system(0x00) == Loop::MotorOff);
    assert(classify_fuel_system(0x01) == Loop::OpenCold);
    assert(classify_fuel_system(0x02) == Loop::Closed);
    assert(classify_fuel_system(0x04) == Loop::OpenLoad);
    assert(classify_fuel_system(0x08) == Loop::OpenFault);
    assert(classify_fuel_system(0x10) == Loop::ClosedFault);
    // Every value with more than one bit, or a bit above 10, is undefined: never the nearest meaning.
    // The three bike values seen on the rides (44, 21, 65) are inferred meanings with their own text.
    for (unsigned raw = 0; raw < 256; ++raw) {
        const bool defined = raw == 0 || raw == 1 || raw == 2 || raw == 4 || raw == 8 || raw == 16;
        const bool inferred = raw == 0x44 || raw == 0x21 || raw == 0x65;
        assert((classify_fuel_system(std::uint8_t(raw)) == Loop::Undefined) == !(defined || inferred));
    }
    assert(classify_fuel_system(0x44) == Loop::Decel && classify_fuel_system(0x21) == Loop::Start &&
           classify_fuel_system(0x65) == Loop::KeyOn);
    Stores s;
    assert(loop_text(loop_view(s.view(100).fuel, linked)) == "LOOP —");  // not read
    // The bike's reply at the start of the 2026-12-10 ride: 21 00. Inferred "start" (2026-12-12 ride), raw byte kept.
    assert(s.params.apply(event(0x03, {0x21, 0x00}, 1000), 1000));
    auto v = loop_view(s.view(1000).fuel, linked);
    assert(v.loop == Loop::Start && v.raw == 0x21 && loop_text(v) == "LOOP START" && !loop_fault(v.loop));
    // 44 (engine braking) and 65 (key on, engine off), inferred; 20 and 40 stay undefined with the raw byte.
    assert(s.params.apply(event(0x03, {0x44, 0x00}, 1500), 1500));
    v = loop_view(s.view(1500).fuel, linked);
    assert(v.loop == Loop::Decel && loop_text(v) == "LOOP DECEL" && !loop_fault(v.loop));
    assert(s.params.apply(event(0x03, {0x65, 0x00}, 1600), 1600));
    v = loop_view(s.view(1600).fuel, linked);
    assert(v.loop == Loop::KeyOn && loop_text(v) == "LOOP STOPPED" && !loop_fault(v.loop));
    assert(s.params.apply(event(0x03, {0x20, 0x00}, 1700), 1700));
    assert(loop_text(loop_view(s.view(1700).fuel, linked)) == "LOOP ? 20");
    assert(s.params.apply(event(0x03, {0x40, 0x00}, 1800), 1800));
    assert(loop_text(loop_view(s.view(1800).fuel, linked)) == "LOOP ? 40");
    assert(s.params.apply(event(0x03, {0x02, 0x00}, 2000), 2000));
    assert(loop_text(loop_view(s.view(2000).fuel, linked)) == "CLOSED LOOP");
    assert(s.params.apply(event(0x03, {0x08, 0x00}, 3000), 3000));
    assert(loop_fault(loop_view(s.view(3000).fuel, linked).loop));
    // 0103 is a medium item (3 s in the default profile): stale after 9 s, then unavailable.
    v = loop_view(s.view(3000 + 9000).fuel, linked);
    assert(v.loop == Loop::Unavailable && v.why == Why::Stale && loop_text(v) == "LOOP —");
    assert(loop_view(s.view(3000).fuel, Link{false, false}).why == Why::NoEngineData);
}

obd::DtcRead read(obd::DtcMode mode, obd::DtcStatus status, std::uint64_t at, std::initializer_list<const char *> codes = {}) {
    obd::DtcRead r;
    r.reset(mode, 1, at);
    r.status = status;
    for (const char *c : codes) {
        // SYNTHETIC codes, encoded back to the two J2012 bytes.
        const char *letters = "PCBU";
        const unsigned a = unsigned(std::strchr(letters, c[0]) - letters) << 6 | unsigned(c[1] - '0') << 4 |
                           unsigned(std::stoul(std::string(1, c[2]), nullptr, 16));
        const unsigned b = unsigned(std::stoul(std::string(c + 3, 2), nullptr, 16));
        r.add(std::uint8_t(a), std::uint8_t(b), obd::Header{});
    }
    return r;
}

void test_codes_page() {
    Stores s;
    // Nothing read: nothing to show, and the summary is unknown, not "no codes".
    auto view = s.view(1000);
    assert(view.codes.status == CodesStatus::Unknown && !codes_page(view.codes, true).show);
    // No codes from all three: None, and still nothing to show.
    for (auto m : {obd::DtcMode::Stored, obd::DtcMode::Pending, obd::DtcMode::Permanent})
        assert(s.dtcs.apply(read(m, obd::DtcStatus::None, 1000), 1000));
    view = s.view(1000);
    assert(view.codes.status == CodesStatus::None && !codes_page(view.codes, true).show);
    // The bike's 2026-12-03 ride: stored and pending none, permanent NO DATA. Unknown, never "no codes".
    assert(s.dtcs.apply(read(obd::DtcMode::Permanent, obd::DtcStatus::NoData, 2000), 2000));
    assert(s.view(2000).codes.status == CodesStatus::Unknown);
    // SYNTHETIC codes in two services; four codes, three rows and "+1 MORE".
    assert(s.dtcs.apply(read(obd::DtcMode::Stored, obd::DtcStatus::Ok, 3000, {"P0133", "P0171", "C0123"}), 3000));
    assert(s.dtcs.apply(read(obd::DtcMode::Pending, obd::DtcStatus::Ok, 3000, {"U0100"}), 3000));
    view = s.view(3000);
    auto page = codes_page(view.codes, true);
    assert(page.show && page.rows == 3 && page.more == 1 && more_text(page.more) == "+1 MORE");
    assert(page.code[0] == "P0133" && std::string(page.service[0]) == "STORED" && page.code[2] == "C0123");
    // Codes that cannot be trusted (ECU stale) are not shown.
    assert(!codes_page(view.codes, false).show);
    // A timeout is told apart from no codes in the log line.
    Stores t;
    assert(t.dtcs.apply(read(obd::DtcMode::Stored, obd::DtcStatus::Timeout, 1000), 1000));
    char line[400];
    format_status(t.view(1000), linked, line, sizeof line);
    assert(std::strstr(line, "codes=unknown") && std::strstr(line, "list=-"));
}

void test_log_line() {
    Stores s;
    char line[400];
    format_status(s.view(10), linked, line, sizeof line);
    assert(std::string(line) == "mil=unknown why=not_read count=- mil_q=missing loop=unavailable loop_why=not_read "
                                "loop_raw=0000 loop_q=missing codes=unknown total=0 list=-");
    assert(s.params.apply(event(0x01, {0x82, 0x44, 0x6C, 0x00}, 1000), 1000));
    assert(s.params.apply(event(0x03, {0x21, 0x00}, 1000), 1000));
    assert(s.dtcs.apply(read(obd::DtcMode::Stored, obd::DtcStatus::Ok, 1000, {"P0133", "P0171"}), 1000));
    format_status(s.view(1000), linked, line, sizeof line);
    assert(std::string(line) == "mil=on why=none count=2 mil_q=valid loop=start loop_why=none loop_raw=2100 "
                                "loop_q=valid codes=present total=2 list=P0133/stored,P0171/stored");
    // A short buffer is cut, never overrun.
    char small[24];
    assert(format_status(s.view(1000), linked, small, sizeof small) == sizeof small - 1 && small[sizeof small - 1] == '\0');
}

void test_codes_page_in_rotation() {
    using namespace mfd::gen3;
    const std::uint64_t dwell = Navigator::default_dwell_ms;
    Navigator nav(0);
    Conditions codes;
    codes.codes_present = true;
    nav.set_conditions(codes, 0);
    assert(nav.page() == Page::Health);
    assert(nav.tick(3 * dwell) && nav.page() == Page::Codes);   // Health, Riding, Tuning, Codes
    assert(nav.tick(4 * dwell) && nav.page() == Page::Health);  // and wraps
    // Codes gone while the page shows: back to Health with a fresh dwell.
    assert(nav.tick(7 * dwell) && nav.page() == Page::Codes);
    nav.set_conditions(Conditions{}, 7 * dwell + 100);
    assert(nav.page() == Page::Health);
    assert(!nav.tick(8 * dwell + 99) && nav.tick(8 * dwell + 100) && nav.page() == Page::Riding);
    // Without codes the rotation never reaches the page.
    Navigator plain(0);
    for (unsigned i = 1; i < 20; ++i) { plain.tick(i * dwell); assert(plain.page() != Page::Codes); }
    // Paging left reaches it too, and right wraps to it from Health.
    Navigator paged(0);
    paged.set_conditions(codes, 0);
    assert(paged.swipe(SwipeDirection::Right, 10) && paged.page() == Page::Codes);
}
} // namespace

int main() {
    test_lamp_states();
    test_loop_values();
    test_codes_page();
    test_log_line();
    test_codes_page_in_rotation();
    std::cout << "Bike status assertions passed\n";
}
