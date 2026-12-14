// Host tests for the NAV ride-log lines (mfd/nav_log.hpp): when a line is written, what it holds, and that no route text is ever in it.
#include "mfd/k1g_mock.hpp"
#include "mfd/nav_log.hpp"
#include <cassert>
#include <cstring>
#include <iostream>
#include <string>

namespace n = mfd::nav;
namespace k = mfd::k1g;
namespace nl = mfd::navlog;

namespace {
n::K1gProvider up_provider(std::uint64_t now = 100) {
    n::K1gProvider p;
    p.session_up(now);
    return p;
}
void send(n::K1gProvider &p, const n::sim::Tick &t, std::uint64_t now) {
    const auto b = n::sim::build_tick(t, 1);
    assert(p.ingest_packet(b.data(), b.size(), now));
}
n::sim::Tick turn(std::uint8_t glyph, std::uint16_t dist, std::uint8_t unit = k::unit_metres) {
    n::sim::Tick t;
    t.glyph = glyph;
    t.distance = dist;
    t.unit = unit;
    return t;
}
std::string line_of(nl::NavLogger &l, const n::NavState &st, std::uint64_t now, bool *wrote = nullptr) {
    char out[320];
    const bool w = l.state_line(st, now, out, sizeof out);
    if (wrote) *wrote = w;
    return w ? out : "";
}

void check_state_line_content() {
    auto p = up_provider();
    auto t = turn(0x14, 400);
    t.then_glyph = 0x09;
    t.then_distance = 80;
    t.total = 1230;
    t.total_unit = k::unit_km_tenths;
    t.next_stop = "12 min to HOME STREET 1";
    send(p, t, 1000);
    nl::NavLogger l;
    bool w = false;
    const auto line = line_of(l, p.get(1240), 1240, &w);
    assert(w);
    assert(line == "NAV state state=active session=1 seq=1 glyph=0x14 dist=400 unit=0x30 then=0x09 total=1230 total_unit=0x10 age_ms=240");
    // The next-stop text, however it arrived, is never in a line.
    assert(line.find("HOME") == std::string::npos && line.find("min to") == std::string::npos);
}

void check_state_classes_log_at_once() {
    nl::NavLogger l;
    bool w = false;
    n::K1gProvider down;
    auto line = line_of(l, down.get(0), 0, &w);  // the first line is always written
    assert(w && line.rfind("NAV state state=disconnected session=0 seq=0 glyph=- dist=- unit=- then=- total=- total_unit=- age_ms=-", 0) == 0);
    auto p = up_provider(1000);
    line = line_of(l, p.get(1100), 1100, &w);  // session up, nothing yet
    assert(w && line.find("state=unavailable") != std::string::npos && line.find("session=1") != std::string::npos);
    send(p, turn(0x15, 300), 1200);
    line = line_of(l, p.get(1250), 1250, &w);  // the class changes: at once, no rate limit
    assert(w && line.find("state=active") != std::string::npos && line.find("glyph=0x15") != std::string::npos);
    // Idle after the guidance stops while heartbeats continue.
    const auto hb = n::sim::build_heartbeat(80, 1);
    p.ingest_packet(hb.data(), hb.size(), 4000);
    line = line_of(l, p.get(4300), 4300, &w);
    assert(w && line.find("state=idle") != std::string::npos);
    // Rerouting and arrived carry their glyph.
    auto q = up_provider(0);
    send(q, turn(0x1C, 0), 100);
    nl::NavLogger l2;
    line = line_of(l2, q.get(150), 150, &w);
    assert(w && line.find("state=rerouting") != std::string::npos && line.find("glyph=0x1C") != std::string::npos &&
           line.find("dist=-") != std::string::npos);
}

void check_value_changes_are_rate_limited() {
    auto p = up_provider(0);
    nl::NavLogger l;
    bool w = false;
    send(p, turn(0x14, 400), 100);
    line_of(l, p.get(150), 150, &w);
    assert(w);  // the first line
    // The distance changes 450 ms after the line: held back (the minimum gap is one second).
    send(p, turn(0x14, 350), 600);
    line_of(l, p.get(700), 700, &w);
    assert(!w);
    // The gap has passed and the value still differs from the last line: written once.
    send(p, turn(0x14, 350), 1100);
    auto line = line_of(l, p.get(1150), 1150, &w);
    assert(w && line.find("dist=350") != std::string::npos);
    // The same step every second: nothing until max_state_gap_ms, then a keep-alive line.
    bool any_before = false;
    std::uint64_t first_again = 0;
    for (std::uint64_t t = 2100; t <= 13100; t += 1000) {
        send(p, turn(0x14, 350), t);
        line_of(l, p.get(t + 50), t + 50, &w);
        if (w && !first_again) first_again = t + 50;
        if (w && t + 50 < 1150 + nl::NavLogger::max_state_gap_ms) any_before = true;
    }
    assert(!any_before && first_again >= 1150 + nl::NavLogger::max_state_gap_ms && first_again < 1150 + nl::NavLogger::max_state_gap_ms + 1100);
    // A step that changes every second is written every second, no faster.
    auto q = up_provider(0);
    nl::NavLogger l2;
    unsigned lines = 0;
    for (std::uint64_t t = 100; t < 10100; t += 250) {
        send(q, turn(0x14, std::uint16_t(1000 - t / 10)), t);
        line_of(l2, q.get(t + 10), t + 10, &w);
        lines += w;
    }
    assert(lines >= 9 && lines <= 11);  // about one a second over ten seconds
}

void check_link_lines() {
    nl::NavLogger l;
    char out[200];
    n::K1gProvider p;
    assert(!l.link_line(p.get(0), 0, nullptr, out, sizeof out));  // nothing: link was never up
    p.session_up(1000);
    assert(l.link_line(p.get(1000), 1000, nullptr, out, sizeof out));
    assert(std::string(out) == "NAV link ev=up session=1");
    assert(!l.link_line(p.get(1500), 1500, nullptr, out, sizeof out));  // unchanged
    // The phone goes silent: down after link_timeout_ms, with the reason given.
    assert(!l.link_line(p.get(5900), 5900, "silent", out, sizeof out));
    assert(l.link_line(p.get(6100), 6100, "silent", out, sizeof out));
    assert(std::string(out) == "NAV link ev=down session=1 reason=silent");
    // The session ends.
    p.session_down(7000);
    assert(!l.link_line(p.get(7000), 7000, nullptr, out, sizeof out));  // still down
    // A new session: up with the new number.
    p.session_up(8000);
    assert(l.link_line(p.get(8000), 8000, nullptr, out, sizeof out));
    assert(std::string(out) == "NAV link ev=up session=2");
    // A new session while the link stays up: a line for the new session.
    p.session_up(8500);
    assert(l.link_line(p.get(8500), 8500, nullptr, out, sizeof out));
    assert(std::string(out) == "NAV link ev=up session=3");
}

void check_stat_line() {
    nl::NavCounters c;
    c.stations = 1;
    c.sessions = 2;
    c.handshakes = 3;
    c.auth_fail = 0;
    c.key_limited = 7;
    c.packets = 300;
    c.heartbeats = 120;
    c.records = 118;
    c.incomplete = 1;
    c.unsupported = 2;
    c.rtp_packets = 4000;
    c.rtp_frames = 400;
    c.rtp_lost = 5;
    c.rtp_dropped = 6;
    c.rtp_waiting = 7;
    c.decoded = 380;
    c.decode_fail = 1;
    c.drain_limit = 4;
    c.decode_ms_avg = 41;
    c.convert_ms_avg = 9;
    c.shown = 1;
    c.max_au_bytes = 52000;
    c.frame_age_ms = 180;
    c.map_state = "live";
    char out[512];
    assert(nl::format_stat(out, sizeof out, 321, c));
    assert(std::string(out) ==
           "NAV stat t_s=321 stations=1 sessions=2 handshakes=3 auth_fail=0 key_limited=7 pkts=300 hb=120 records=118 incomplete=1 unsupported=2 "
           "rtp_pkts=4000 rtp_frames=400 rtp_lost=5 rtp_dropped=6 rtp_waiting=7 decoded=380 decode_fail=1 drain_limit=4 decode_ms=41 convert_ms=9 "
           "shown=1 au_max=52000 frame_age_ms=180 map=live");
    char tiny[40];
    assert(!nl::format_stat(tiny, sizeof tiny, 321, c));  // never overruns
    c.map_state = nullptr;
    assert(nl::format_stat(out, sizeof out, 1, c) && std::string(out).find("map=-") != std::string::npos);
}

void check_worst_case_lines_fit() {
    // Every counter at the largest u32 and the longest state name: the line must fit the board's buffer with room to spare.
    nl::NavCounters c;
    std::uint32_t* fields[] = {&c.stations, &c.sessions, &c.handshakes, &c.auth_fail, &c.key_limited, &c.packets, &c.heartbeats, &c.records,
                               &c.incomplete, &c.unsupported, &c.rtp_packets, &c.rtp_frames, &c.rtp_lost, &c.rtp_dropped,
                               &c.rtp_waiting, &c.decoded, &c.decode_fail, &c.drain_limit, &c.decode_ms_avg, &c.convert_ms_avg,
                               &c.shown, &c.max_au_bytes, &c.frame_age_ms};
    for (auto* f : fields) *f = 0xFFFFFFFFu;
    c.map_state = "text_arrow";
    char out[nl::line_max];
    assert(nl::format_stat(out, sizeof out, 0xFFFFFFFFu, c));
    assert(std::strlen(out) + 64 < sizeof out);  // headroom for a few more counters
    // The state line with the widest values (all raw fields at their maximum).
    auto p = up_provider(0);
    n::sim::Tick t = turn(0xFF - 0xA5, 65535, k::unit_km_tenths);
    t.then_glyph = 0x59;
    t.total = 65535;
    t.total_unit = k::unit_mi_tenths;
    send(p, t, 100);
    nl::NavLogger l;
    char line[nl::line_max];
    assert(l.state_line(p.get(150), 150, line, sizeof line) && !l.overflowed() && std::strlen(line) + 64 < sizeof line);
    // A buffer that is too small is reported, not silently dropped.
    nl::NavLogger small;
    char tiny[40];
    assert(!small.state_line(p.get(150), 150, tiny, sizeof tiny) && small.overflowed());
}

void check_unit_bytes() {
    assert(nl::unit_byte(n::AppUnit::Metres) == k::unit_metres && nl::unit_byte(n::AppUnit::KmTenths) == k::unit_km_tenths &&
           nl::unit_byte(n::AppUnit::MilesTenths) == k::unit_mi_tenths && nl::unit_byte(n::AppUnit::Feet) == k::unit_feet &&
           nl::unit_byte(n::AppUnit::Unknown) == 0);
    // Every wire unit round-trips.
    for (std::uint8_t u : {k::unit_metres, k::unit_km_tenths, k::unit_mi_tenths, k::unit_feet})
        assert(nl::unit_byte(n::app_unit_of(u)) == u);
    // Miles and feet are logged as the phone sent them.
    auto p = up_provider(0);
    auto t = turn(0x15, 55, k::unit_feet);
    t.total = 123;
    t.total_unit = k::unit_mi_tenths;
    send(p, t, 100);
    nl::NavLogger l;
    const auto line = line_of(l, p.get(120), 120);
    assert(line.find("dist=55 unit=0x50") != std::string::npos && line.find("total=123 total_unit=0x20") != std::string::npos);
}
}  // namespace

int main() {
    check_state_line_content();
    check_state_classes_log_at_once();
    check_value_changes_are_rate_limited();
    check_link_lines();
    check_stat_line();
    check_worst_case_lines_fit();
    check_unit_bytes();
    std::cout << "nav_log tests passed\n";
}
