// Host tests for the K1G packet framing and record decoding (mfd/k1g.hpp). Packet layouts: better-dash notes and
// TripperDash++ behaviour (docs/research/v1-v2-integration/6-app-source.md).
#include "mfd/k1g.hpp"
#include <array>
#include <cassert>
#include <cstring>
#include <iostream>
#include <vector>

using namespace mfd::k1g;

namespace {
using Bytes = std::vector<std::uint8_t>;

Segment seg(Type t, std::uint8_t sub, const Bytes &payload) {
    return Segment{static_cast<std::uint8_t>(t), sub, payload.data(), payload.size()};
}

Bytes pack(const std::vector<Segment> &segments, std::uint8_t seq = 0) {
    Bytes out(512);
    const auto n = build_envelope(segments.data(), segments.size(), seq, out.data(), out.size());
    assert(n != 0);
    out.resize(n);
    return out;
}

// A 24-byte packet with one 06 06 segment holding a 3-byte payload (hex bytes 0E 33 34), used as a decode vector.
const Bytes announce = {0x00, 0x18, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x02, 0x01, 0x00, 0x05,
                        0x4B, 0x31, 0x47, 0x20, 0x02, 0x06, 0x06, 0x00, 0x03, 0x0E, 0x33, 0x34};

void check_decode_vector() {
    assert(envelope_valid(announce.data(), announce.size()));
    assert(sequence_of(announce.data(), announce.size()) == 2);
    std::array<Segment, max_segments> segs{};
    const auto n = decode(announce.data(), announce.size(), segs.data(), segs.size());
    assert(n == 1);
    assert(segs[0].type == 0x06 && segs[0].sub == 0x06 && segs[0].size == 3);
    assert(segs[0].payload[0] == 0x0E && segs[0].payload[2] == 0x34);
    // Rebuilding the same packet gives the same bytes: seg_count is the true count plus one, outer_len is patched.
    const Segment s = segs[0];
    assert(pack({s}, 2) == announce);
    // The same record read as a clock: 14:51:52.
    StatusRecords st;
    assert(apply(st, segs[0]));
    assert(st.clock && *st.clock == (ClockHms{14, 51, 52}));
}

void check_heartbeat_ack() {
    std::array<std::uint8_t, 17> out{};
    assert(build_heartbeat_ack(0x05, out.data(), out.size()) == 17);
    const Bytes expect = {0x00, 0x11, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x01,
                          0x01, 0x00, 0x05, 0x4B, 0x31, 0x47, 0x00, 0x05};
    assert(Bytes(out.begin(), out.end()) == expect);
    assert(build_heartbeat_ack(0, out.data(), 16) == 0);
}

void check_envelope_rules() {
    const auto bare = pack({}, 7);
    assert(bare.size() == header_size);
    assert(envelope_valid(bare.data(), bare.size()));
    assert(has_magic(bare.data(), bare.size()));
    assert(bare[3] == 1);  // zero segments: seg_count 1
    std::array<Segment, max_segments> segs{};
    assert(decode(bare.data(), bare.size(), segs.data(), segs.size()) == 0);

    auto two = pack({seg(Type::nav_info, 0x02, {0x0B}), seg(Type::nav_info, 0x04, {0x01, 0xF4})});
    assert(two[3] == 3 && two[0] == 0 && two[1] == two.size());
    assert(decode(two.data(), two.size(), segs.data(), segs.size()) == 2);

    auto wrong_length = two;
    wrong_length[1] = static_cast<std::uint8_t>(two.size() + 1);
    assert(!envelope_valid(wrong_length.data(), wrong_length.size()));
    auto no_magic = two;
    no_magic[12] = 'X';
    assert(!envelope_valid(no_magic.data(), no_magic.size()));
    assert(!has_magic(no_magic.data(), no_magic.size()));
    assert(decode(no_magic.data(), no_magic.size(), segs.data(), segs.size()) == 0);

    std::array<std::uint8_t, 20> tiny{};
    assert(build_envelope(nullptr, 0, 0, tiny.data(), 16) == 0);  // does not fit
    const auto big = seg(Type::nav_info, 0x01, Bytes(40, 'a'));
    assert(build_envelope(&big, 1, 0, tiny.data(), tiny.size()) == 0);
}

void check_short_and_malformed_packets() {
    std::array<Segment, max_segments> segs{};
    assert(decode(nullptr, 24, segs.data(), segs.size()) == 0);
    assert(decode(announce.data(), announce.size(), nullptr, 4) == 0);
    for (std::size_t n = 0; n < 8; ++n) assert(decode(announce.data(), n, segs.data(), segs.size()) == 0);  // under 8 bytes
    // Every truncation of a valid packet decodes without reading past the end; only the whole packet gives its segment.
    for (std::size_t n = 0; n < announce.size(); ++n) {
        const auto count = decode(announce.data(), n, segs.data(), segs.size());
        assert(count == 0);
        assert(!envelope_valid(announce.data(), n));
    }
    // A packet that is exactly the 17-byte header and 3 stray bytes: not enough for a segment header.
    Bytes stray = pack({}, 1);
    stray.insert(stray.end(), {0x05, 0x02, 0x00});
    assert(decode(stray.data(), stray.size(), segs.data(), segs.size()) == 0);
    // Garbage before the magic is skipped (the magic is searched for), and a segment limit is respected.
    Bytes lead = {0xDE, 0xAD};
    const auto body = pack({seg(Type::nav_info, 0x02, {0x09}), seg(Type::nav_info, 0x06, {unit_metres})}, 3);
    lead.insert(lead.end(), body.begin(), body.end());
    assert(decode(lead.data(), lead.size(), segs.data(), segs.size()) == 2);
    assert(decode(body.data(), body.size(), segs.data(), 1) == 1);
    // A zero-length segment is allowed and keeps the parse aligned.
    const auto empty_seg = pack({seg(Type::nav_info, 0x01, {}), seg(Type::nav_info, 0x02, {0x09})});
    assert(decode(empty_seg.data(), empty_seg.size(), segs.data(), segs.size()) == 2);
}

void check_truncated_segment_is_dropped() {
    auto p = pack({seg(Type::nav_info, 0x02, {0x0B}), seg(Type::nav_info, 0x04, {0x01, 0xF4})});
    p.resize(p.size() - 1);  // the second segment now runs past the end
    std::array<Segment, max_segments> segs{};
    assert(decode(p.data(), p.size(), segs.data(), segs.size()) == 1);
    assert(segs[0].sub == 0x02);
}

void check_classify() {
    assert(classify(seg(Type::session, 0x04, {0x01})) == Kind::request_pubkey);
    assert(classify(seg(Type::session, 0x00, Bytes(128, 1))) == Kind::session_key);
    assert(classify(seg(Type::session, 0x00, Bytes(127, 1))) == Kind::other);  // wrong ciphertext size
    assert(classify(seg(Type::status, 0x04, {0x50})) == Kind::heartbeat);
    assert(classify(seg(Type::status, 0x05, {0x55})) == Kind::projection);
    assert(classify(seg(Type::status, 0x06, {1, 2, 3})) == Kind::clock);
    assert(classify(seg(Type::status, 0x0D, {0xAA})) == Kind::decimal_flag);
    assert(classify(seg(Type::status, 0x0F, {0x55})) == Kind::charging);
    assert(classify(seg(Type::nav_info, 0x02, {0x0B})) == Kind::nav_info);
    assert(classify(seg(Type::auth, 0x01, {0x01})) == Kind::other);  // board -> phone only
    assert(classify(Segment{0x09, 0x00, nullptr, 0}) == Kind::other);  // button family: not handled
    assert(classify(Segment{0x42, 0x00, nullptr, 0}) == Kind::other);
}

void check_auth_replies() {
    const Bytes modulus(128, 0xAB), exponent = {0x01, 0x00, 0x01};
    const auto p = pack({modulus_segment(modulus.data(), modulus.size()),
                         exponent_segment(exponent.data(), exponent.size()), auth_result_segment(true)});
    std::array<Segment, max_segments> segs{};
    assert(decode(p.data(), p.size(), segs.data(), segs.size()) == 3);
    assert(segs[0].type == 0x07 && segs[0].sub == 0x00 && segs[0].size == 128);
    assert(segs[1].type == 0x07 && segs[1].sub == 0x03 && segs[1].size == 3);
    assert(segs[2].type == 0x07 && segs[2].sub == 0x01 && segs[2].size == 1 && segs[2].payload[0] == 1);
    const Segment fail = auth_result_segment(false);
    assert(fail.payload[0] == 0);
}

void check_nav_records() {
    const Bytes stop = {'5', ' ', 'm', 'i', 'n', ' ', 't', 'o', ' ', 'X', 0};
    const auto p = pack({seg(Type::nav_info, 0x01, stop),
                         seg(Type::nav_info, 0x02, {0x0B}),
                         seg(Type::nav_info, 0x03, {0xFF}),
                         seg(Type::nav_info, 0x04, {0x01, 0xF4}),  // 500
                         seg(Type::nav_info, 0x05, {0x00, 0x64}),
                         seg(Type::nav_info, 0x06, {unit_metres}),
                         seg(Type::nav_info, 0x07, {unit_feet}),
                         seg(Type::nav_info, 0x08, {'1', '8', '3', '2'}),
                         seg(Type::nav_info, 0x54, {0x30}),  // ETA format flag: ignored
                         seg(Type::nav_info, 0x09, {0x03, 0xE8}),  // 1000
                         seg(Type::nav_info, 0x46, {unit_km_tenths}),
                         seg(Type::nav_info, 0x0A, {0xAA}),
                         seg(Type::nav_info, 0x0B, {'0', '1', '2', '3', '4', '5'}),
                         seg(Type::nav_info, 0x55, {0x20})},  // time-left unit: ignored
                        9);
    std::array<Segment, max_segments> segs{};
    const auto n = decode(p.data(), p.size(), segs.data(), segs.size());
    assert(n == 14);
    NavRecords nav;
    std::size_t applied = 0;
    for (std::size_t i = 0; i < n; ++i) applied += apply(nav, segs[i]) ? 1 : 0;
    assert(applied == 12);  // the two flag records (05 54 and 05 55) are the ones not applied
    assert(nav.next_stop_set && std::strcmp(nav.next_stop.data(), "5 min to X") == 0);
    assert(nav.primary_glyph == 0x0B && nav.secondary_glyph == 0xFF);
    assert(nav.primary_distance == 500 && nav.secondary_distance == 100 && nav.total_distance == 1000);
    assert(nav.primary_unit == unit_metres && nav.secondary_unit == unit_feet && nav.total_unit == unit_km_tenths);
    assert(nav.eta && *nav.eta == (ClockHm{18, 32}));
    assert(nav.time_left && *nav.time_left == (Duration{1, 23, 45}));
    assert(nav.time_left->total_minutes() == (1u * 24 + 23) * 60 + 45);
    assert(nav.comma_decimal == true);
    assert(nav.has_guidance_fields());
    // The point separator.
    NavRecords other;
    assert(apply(other, seg(Type::nav_info, 0x0A, {0x55})) && other.comma_decimal == false);
}

void check_guidance_field_detection() {
    NavRecords nav;
    assert(!nav.has_guidance_fields());
    // The next-stop text and the decimal flag are not guidance.
    assert(apply(nav, seg(Type::nav_info, 0x01, {'a', 0})));
    assert(apply(nav, seg(Type::nav_info, 0x0A, {0xAA})));
    assert(!nav.has_guidance_fields());
    assert(apply(nav, seg(Type::nav_info, 0x46, {unit_metres})));
    assert(nav.has_guidance_fields());
}

void check_units() {
    assert(unit_km_tenths == 0x10 && unit_mi_tenths == 0x20 && unit_metres == 0x30 && unit_feet == 0x50);
    NavRecords nav;
    for (std::uint8_t u : {unit_km_tenths, unit_mi_tenths, unit_metres, unit_feet}) {
        assert(apply(nav, seg(Type::nav_info, 0x06, {u})));
        assert(nav.primary_unit == u);
        assert(apply(nav, seg(Type::nav_info, 0x46, {u})));
        assert(nav.total_unit == u);
    }
    // A unit byte is stored as sent; deciding it is unknown is the navigation layer's job.
    assert(apply(nav, seg(Type::nav_info, 0x06, {0x99})) && nav.primary_unit == 0x99);
}

void check_time_battery_charging() {
    StatusRecords st;
    // 06 06: hour, minute, second as binary bytes.
    assert(apply(st, seg(Type::status, 0x06, {23, 59, 59})) && st.clock == (ClockHms{23, 59, 59}));
    assert(apply(st, seg(Type::status, 0x06, {0, 0, 0})) && st.clock == (ClockHms{0, 0, 0}));
    StatusRecords bad;
    assert(!apply(bad, seg(Type::status, 0x06, {24, 0, 0})));
    assert(!apply(bad, seg(Type::status, 0x06, {1, 60, 0})));
    assert(!apply(bad, seg(Type::status, 0x06, {1, 2, 60})));
    assert(!apply(bad, seg(Type::status, 0x06, {1, 2})));
    assert(!apply(bad, seg(Type::status, 0x06, {1, 2, 3, 4})));
    assert(!bad.clock);
    // 06 04: percent plus 100 (0xA2 is 62 %).
    assert(apply(st, seg(Type::status, 0x04, {0xA2})) && st.battery_percent == 62);
    assert(apply(st, seg(Type::status, 0x04, {100})) && st.battery_percent == 0);
    assert(apply(st, seg(Type::status, 0x04, {200})) && st.battery_percent == 100);
    assert(!apply(bad, seg(Type::status, 0x04, {99})));
    assert(!apply(bad, seg(Type::status, 0x04, {201})));
    assert(!apply(bad, seg(Type::status, 0x04, {})));
    assert(!apply(bad, seg(Type::status, 0x04, {0xA2, 0xA2})));
    assert(!bad.battery_percent);
    // 06 0F: 0x55 charging, 0xAA not; anything else is rejected.
    assert(apply(st, seg(Type::status, 0x0F, {0x55})) && st.charging == true);
    assert(apply(st, seg(Type::status, 0x0F, {0xAA})) && st.charging == false);
    assert(!apply(bad, seg(Type::status, 0x0F, {0x01})) && !bad.charging);
    // Flags.
    assert(apply(st, seg(Type::status, 0x05, {0x55})) && st.projection_on == true);
    assert(apply(st, seg(Type::status, 0x0D, {0xAA})) && st.decimal_flag_on == false);
    // Other status records (GPS 03, signal 01, cellular level 08, temperature 10) are ignored.
    for (std::uint8_t sub : {0x01, 0x03, 0x08, 0x10}) assert(!apply(bad, seg(Type::status, sub, {0x55})));
}

void check_eta_and_time_left_digits() {
    NavRecords nav;
    assert(apply(nav, seg(Type::nav_info, 0x08, {'0', '0', '0', '0'})) && *nav.eta == (ClockHm{0, 0}));
    assert(apply(nav, seg(Type::nav_info, 0x08, {'2', '3', '5', '9'})) && *nav.eta == (ClockHm{23, 59}));
    NavRecords bad;
    assert(!apply(bad, seg(Type::nav_info, 0x08, {'2', '4', '0', '0'})));
    assert(!apply(bad, seg(Type::nav_info, 0x08, {'1', '2', '6', '0'})));
    assert(!apply(bad, seg(Type::nav_info, 0x08, {'1', 'x', '3', '0'})));
    assert(!apply(bad, seg(Type::nav_info, 0x08, {'1', '2', '3'})));
    assert(!apply(bad, seg(Type::nav_info, 0x0B, {'0', '0', '2', '4', '0', '0'})));  // 24 hours
    assert(!apply(bad, seg(Type::nav_info, 0x0B, {'0', '0', '0', '0', '6', '0'})));  // 60 minutes
    assert(!apply(bad, seg(Type::nav_info, 0x0B, {'0', '0', '0', '0', '0'})));
    assert(!apply(bad, seg(Type::nav_info, 0x0B, {'0', '0', '0', '0', 'a', '0'})));
    assert(!bad.eta && !bad.time_left);
    assert(apply(nav, seg(Type::nav_info, 0x0B, {'9', '9', '2', '3', '5', '9'})) && nav.time_left->days == 99);
}

void check_unknowns_and_malformed_are_ignored() {
    NavRecords nav;
    // A distance record that is not two bytes, a glyph that is not one byte, and a separator that is neither 0x55 nor 0xAA
    // change nothing.
    assert(!apply(nav, seg(Type::nav_info, 0x04, {0x01})));
    assert(!apply(nav, seg(Type::nav_info, 0x04, {0x01, 0x02, 0x03})));
    assert(!apply(nav, seg(Type::nav_info, 0x02, {0x01, 0x02})));
    assert(!apply(nav, seg(Type::nav_info, 0x02, {})));
    assert(!apply(nav, seg(Type::nav_info, 0x0A, {0x11})));
    assert(!apply(nav, seg(Type::nav_info, 0x08, {'1', '8'})));
    assert(!nav.primary_distance && !nav.primary_glyph && !nav.comma_decimal && !nav.eta);
    // Call (05 21), message, music and unnamed sub-types, and every status type with the wrong family, are never stored.
    for (unsigned sub = 0; sub < 0x100; ++sub) {
        if ((sub >= 0x01 && sub <= 0x0B) || sub == 0x46) continue;
        NavRecords n2;
        assert(!apply(n2, seg(Type::nav_info, static_cast<std::uint8_t>(sub), {0x01, 0x02})));
        assert(!apply(n2, seg(Type::nav_info, static_cast<std::uint8_t>(sub), {0x0A})));
        assert(!n2.has_guidance_fields() && !n2.next_stop_set);
    }
    StatusRecords st;
    assert(!apply(st, seg(Type::auth, 0x01, {0x01})));
    assert(!apply(st, Segment{0x09, 0x00, nullptr, 0}));
    assert(!apply(nav, seg(Type::status, 0x04, {0xA2})));  // wrong family for NavRecords
    assert(!apply(st, seg(Type::nav_info, 0x04, {0x01, 0x02})));
    assert(!st.clock && !st.battery_percent && !st.charging && !st.projection_on && !st.decimal_flag_on);
}

void check_next_stop_limits() {
    NavRecords nav;
    const Bytes long_text(61, 'a');  // 61 bytes with no NUL: read as 60 characters
    assert(apply(nav, seg(Type::nav_info, 0x01, long_text)));
    assert(std::strlen(nav.next_stop.data()) == 60);
    assert(!apply(nav, seg(Type::nav_info, 0x01, Bytes(62, 'a'))));  // too long: rejected
    assert(!apply(nav, seg(Type::nav_info, 0x01, {})));              // empty: rejected
    const Bytes short_text = {'A', 0};
    assert(apply(nav, seg(Type::nav_info, 0x01, short_text)));
    assert(std::strcmp(nav.next_stop.data(), "A") == 0);  // the earlier long text is cleared
}
}  // namespace

int main() {
    check_decode_vector();
    check_heartbeat_ack();
    check_envelope_rules();
    check_short_and_malformed_packets();
    check_truncated_segment_is_dropped();
    check_classify();
    check_auth_replies();
    check_nav_records();
    check_guidance_field_detection();
    check_units();
    check_time_battery_charging();
    check_eta_and_time_left_digits();
    check_unknowns_and_malformed_are_ignored();
    check_next_stop_limits();
    std::cout << "k1g tests passed\n";
}
