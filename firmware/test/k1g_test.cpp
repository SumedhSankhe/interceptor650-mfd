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

// The dash-side announce packet listed in the TripperDash++ emulator's notes (hex, 24 bytes): one 06 06 segment
// with a 3-byte payload. It is the only complete real-world packet in those notes; used here as a decode vector.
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
    assert(decode(no_magic.data(), no_magic.size(), segs.data(), segs.size()) == 0);

    std::array<std::uint8_t, 20> tiny{};
    assert(build_envelope(nullptr, 0, 0, tiny.data(), 16) == 0);  // does not fit
    const auto big = seg(Type::nav_info, 0x01, Bytes(40, 'a'));
    assert(build_envelope(&big, 1, 0, tiny.data(), tiny.size()) == 0);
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
    assert(classify(seg(Type::status, 0x0D, {0xAA})) == Kind::decimal_flag);
    assert(classify(seg(Type::nav_info, 0x02, {0x0B})) == Kind::nav_info);
    assert(classify(seg(Type::auth, 0x01, {0x01})) == Kind::other);  // dash -> phone only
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

void check_active_nav() {
    const Bytes road = {'M', 'a', 'i', 'n', ' ', 'S', 't', 0};
    const auto p = pack({seg(Type::nav_info, 0x01, road),
                         seg(Type::nav_info, 0x02, {0x0B}),
                         seg(Type::nav_info, 0x03, {0xFF}),
                         seg(Type::nav_info, 0x04, {0x01, 0xF4}),  // 500
                         seg(Type::nav_info, 0x05, {0x00, 0x64}),
                         seg(Type::nav_info, 0x06, {unit_metres}),
                         seg(Type::nav_info, 0x07, {unit_feet}),
                         seg(Type::nav_info, 0x08, {'1', '8', '3', '2'}),
                         seg(Type::nav_info, 0x09, {0x03, 0xE8}),  // 1000
                         seg(Type::nav_info, 0x0A, {0xAA}),
                         seg(Type::nav_info, 0x0B, {'0', '1', '2', '3', '4', '5'}),
                         seg(Type::nav_info, 0x46, {unit_km_tenths}),
                         seg(Type::nav_info, 0x54, {0x30}),  // ETA format flag: ignored
                         seg(Type::status, 0x05, {0x55}),
                         seg(Type::status, 0x0D, {0xAA})},
                        9);
    std::array<Segment, max_segments> segs{};
    const auto n = decode(p.data(), p.size(), segs.data(), segs.size());
    assert(n == 15);
    ActiveNav nav;
    std::size_t applied = 0;
    for (std::size_t i = 0; i < n; ++i) applied += apply(nav, segs[i]) ? 1 : 0;
    assert(applied == 14);  // the ETA format flag (05 54) is the one record not applied
    assert(nav.road_set && std::strcmp(nav.road.data(), "Main St") == 0);
    assert(nav.primary_maneuver == 0x0B && nav.secondary_maneuver == 0xFF);
    assert(nav.primary_distance == 500 && nav.secondary_distance == 100 && nav.total_distance == 1000);
    assert(nav.primary_unit == unit_metres && nav.secondary_unit == unit_feet && nav.total_unit == unit_km_tenths);
    assert(nav.eta && std::memcmp(nav.eta->data(), "1832", 4) == 0);
    assert(nav.remaining && std::memcmp(nav.remaining->data(), "012345", 6) == 0);
    assert(nav.projection == 0x55 && nav.decimal_flag == 0xAA && nav.comma_decimal == true);
}

void check_unknowns_and_malformed_are_ignored() {
    ActiveNav nav;
    // A distance record that is not two bytes, a maneuver that is not one byte, and a separator that is neither
    // 0x55 nor 0xAA change nothing.
    assert(!apply(nav, seg(Type::nav_info, 0x04, {0x01})));
    assert(!apply(nav, seg(Type::nav_info, 0x02, {0x01, 0x02})));
    assert(!apply(nav, seg(Type::nav_info, 0x0A, {0x11})));
    assert(!apply(nav, seg(Type::nav_info, 0x08, {'1', '8'})));
    assert(!nav.primary_distance && !nav.primary_maneuver && !nav.comma_decimal && !nav.eta);
    // Call, music and joystick families, and unnamed status or navigation sub-types, are never stored.
    for (std::uint8_t sub = 0; sub < 0x60; ++sub) {
        if (sub == 0x05 || sub == 0x0D) continue;
        assert(!apply(nav, seg(Type::status, sub, {0x0A})));
    }
    assert(!apply(nav, seg(Type::auth, 0x01, {0x01})));
    assert(!apply(nav, Segment{0x09, 0x00, nullptr, 0}));
    assert(!apply(nav, seg(Type::nav_info, 0x7F, {0x01})));
    assert(!nav.projection && !nav.decimal_flag && !nav.road_set);
}

void check_road_name_limits() {
    ActiveNav nav;
    const Bytes long_name(61, 'a');  // 60 characters and a NUL would be 61 bytes; 61 'a' bytes has no NUL
    assert(apply(nav, seg(Type::nav_info, 0x01, long_name)));
    assert(std::strlen(nav.road.data()) == 60);
    assert(!apply(nav, seg(Type::nav_info, 0x01, Bytes(62, 'a'))));  // too long: rejected
    assert(!apply(nav, seg(Type::nav_info, 0x01, {})));              // empty: rejected
    const Bytes short_name = {'A', 0};
    assert(apply(nav, seg(Type::nav_info, 0x01, short_name)));
    assert(std::strcmp(nav.road.data(), "A") == 0);  // the earlier long name is cleared
}
}  // namespace

int main() {
    check_decode_vector();
    check_heartbeat_ack();
    check_envelope_rules();
    check_truncated_segment_is_dropped();
    check_classify();
    check_auth_replies();
    check_active_nav();
    check_unknowns_and_malformed_are_ignored();
    check_road_name_limits();
    std::cout << "k1g tests passed\n";
}
