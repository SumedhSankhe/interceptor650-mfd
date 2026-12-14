// Host tests for the RTP H.264 depacketiser (mfd/rtp_h264.hpp): single NAL units, STAP-A, FU-A, loss, timestamp changes, the wait for an
// IDR picture, buffer limits and malformed packets. Packets are built here as the phone's packetiser writes them (RFC 6184): payload
// type 96, a marker bit on the last packet of a picture, at most 1,200 bytes a packet.
#include "mfd/rtp_h264.hpp"
#include <array>
#include <cassert>
#include <cstring>
#include <iostream>
#include <vector>

using mfd::rtp::H264Depacketiser;
using Event = H264Depacketiser::Event;
using Bytes = std::vector<std::uint8_t>;

namespace {
struct Stream {
    std::uint16_t seq = 100;
    std::uint32_t ts = 90000;
    Bytes packet(const Bytes &payload, bool marker, std::uint32_t timestamp, bool bump = true) {
        Bytes p(12);
        p[0] = 0x80;
        p[1] = static_cast<std::uint8_t>((marker ? 0x80 : 0) | 96);
        p[2] = static_cast<std::uint8_t>(seq >> 8);
        p[3] = static_cast<std::uint8_t>(seq);
        p[4] = static_cast<std::uint8_t>(timestamp >> 24);
        p[5] = static_cast<std::uint8_t>(timestamp >> 16);
        p[6] = static_cast<std::uint8_t>(timestamp >> 8);
        p[7] = static_cast<std::uint8_t>(timestamp);
        p[11] = 1;
        if (bump) ++seq;
        p.insert(p.end(), payload.begin(), payload.end());
        return p;
    }
};

Bytes nal(std::uint8_t type, std::size_t body, std::uint8_t fill = 0x11) {
    Bytes n(1 + body, fill);
    n[0] = static_cast<std::uint8_t>(0x60 | type);
    return n;
}
Bytes stap(const std::vector<Bytes> &units) {
    Bytes p = {0x78};  // STAP-A, nal_ref_idc 3
    for (const auto &u : units) {
        p.push_back(static_cast<std::uint8_t>(u.size() >> 8));
        p.push_back(static_cast<std::uint8_t>(u.size()));
        p.insert(p.end(), u.begin(), u.end());
    }
    return p;
}
// FU-A packets for one NAL unit split into `parts` fragments.
std::vector<Bytes> fua(std::uint8_t type, std::size_t body, unsigned parts) {
    std::vector<Bytes> out;
    const std::size_t per = body / parts;
    for (unsigned i = 0; i < parts; ++i) {
        Bytes p = {0x7C, static_cast<std::uint8_t>((i == 0 ? 0x80 : 0) | (i + 1 == parts ? 0x40 : 0) | type)};
        p.insert(p.end(), i + 1 == parts ? body - per * (parts - 1) : per, static_cast<std::uint8_t>(0x30 + i));
        out.push_back(p);
    }
    return out;
}

struct Rig {
    std::array<std::uint8_t, 4096> buf{};
    H264Depacketiser d{buf.data(), buf.size()};
    Stream s;
    Event feed(const Bytes &p) { return d.push(p.data(), p.size()); }
    // A keyframe picture as the phone sends it: SPS and PPS packets, then the IDR in FU-A fragments, marker on the last.
    Event keyframe(std::uint32_t ts, unsigned parts = 3) {
        feed(s.packet(nal(7, 9), false, ts));
        feed(s.packet(nal(8, 3), false, ts));
        const auto frags = fua(5, 900, parts);
        Event e = Event::None;
        for (std::size_t i = 0; i < frags.size(); ++i) e = feed(s.packet(frags[i], i + 1 == frags.size(), ts));
        return e;
    }
    Event delta(std::uint32_t ts, std::size_t body = 200) { return feed(s.packet(nal(1, body), true, ts)); }
};

void check_start_codes_and_single_nal() {
    Rig r;
    assert(r.keyframe(1000) == Event::FrameReady);
    assert(r.d.frame_has_idr());
    const auto *f = r.d.frame();
    const std::size_t n = r.d.frame_size();
    // SPS (10 bytes), PPS (4), IDR (1 + 900): each behind a 4-byte start code.
    assert(n == 4 + 10 + 4 + 4 + 4 + 901);
    assert(f[0] == 0 && f[1] == 0 && f[2] == 0 && f[3] == 1 && (f[4] & 0x1F) == 7);
    assert(f[4 + 10] == 0 && f[4 + 10 + 3] == 1 && (f[4 + 10 + 4] & 0x1F) == 8);
    const std::size_t idr = 4 + 10 + 4 + 4;
    assert(f[idr] == 0 && f[idr + 3] == 1 && (f[idr + 4] & 0x1F) == 5 && (f[idr + 4] & 0x60) == 0x60);  // header rebuilt from FU-A
    // The FU payload bytes follow in order across the fragments.
    assert(f[idr + 5] == 0x30 && f[idr + 5 + 299] == 0x30 && f[idr + 5 + 300] == 0x31 && f[idr + 5 + 899] == 0x32);
    r.d.release();
    assert(r.delta(2000) == Event::FrameReady && !r.d.frame_has_idr() && r.d.frame_size() == 4 + 201);
    const auto &st = r.d.stats();
    assert(st.frames == 2 && st.idr_frames == 1 && st.lost == 0 && st.dropped == 0 && st.malformed == 0);
}

void check_stap_a() {
    Rig r;
    const auto e = r.feed(r.s.packet(stap({nal(7, 9), nal(8, 3)}), false, 1000));
    assert(e == Event::None);
    const auto frags = fua(5, 300, 2);
    r.feed(r.s.packet(frags[0], false, 1000));
    assert(r.feed(r.s.packet(frags[1], true, 1000)) == Event::FrameReady && r.d.frame_has_idr());
    assert(r.d.frame_size() == 4 + 10 + 4 + 4 + 4 + 301);
    // A STAP-A whose length runs past the packet damages the picture.
    Rig bad;
    Bytes broken = stap({nal(7, 9)});
    broken[2] = 0x7F;
    bad.feed(bad.s.packet(broken, false, 1000));
    bad.feed(bad.s.packet(nal(5, 50), true, 1000));
    assert(bad.d.frame_size() == 0 && bad.d.stats().dropped == 1);
}

void check_waits_for_an_idr_picture() {
    Rig r;
    // Delta pictures before any keyframe are discarded, not handed out.
    assert(r.delta(1000) == Event::None && r.d.waiting_for_idr() && r.d.stats().waiting == 1);
    assert(r.delta(1250) == Event::None && r.d.stats().waiting == 2);
    assert(r.keyframe(1500) == Event::FrameReady && !r.d.waiting_for_idr());
    r.d.release();
    assert(r.delta(1750) == Event::FrameReady);
}

void check_loss_damages_and_waits() {
    Rig r;
    assert(r.keyframe(1000) == Event::FrameReady);
    r.d.release();
    assert(r.delta(1250) == Event::FrameReady);
    r.d.release();
    // A lost packet inside a multi-packet picture: the picture is dropped and the next ones wait for an IDR.
    const auto frags = fua(1, 600, 3);
    r.feed(r.s.packet(frags[0], false, 1500));
    r.s.seq++;  // the second fragment never arrives
    assert(r.feed(r.s.packet(frags[2], true, 1500)) == Event::None);
    assert(r.d.stats().lost == 1 && r.d.stats().dropped == 1 && r.d.waiting_for_idr());
    assert(r.delta(1750) == Event::None && r.d.stats().waiting == 1);
    assert(r.keyframe(2000) == Event::FrameReady);  // an IDR picture ends the wait
    // A whole picture lost (single-packet pictures): the gap alone makes the next picture wait.
    r.d.release();
    r.s.seq += 4;
    assert(r.delta(3000) == Event::None && r.d.stats().lost == 5);
    // Sequence numbers wrap.
    Rig w;
    w.s.seq = 65534;
    assert(w.keyframe(1000) == Event::FrameReady);
    w.d.release();
    assert(w.delta(1250) == Event::FrameReady && w.d.stats().lost == 0);
}

void check_missing_marker_drops_the_open_picture() {
    Rig r;
    assert(r.keyframe(1000) == Event::FrameReady);
    r.d.release();
    // A picture whose marker packet is lost: it is dropped when the next timestamp starts.
    const auto frags = fua(1, 500, 2);
    r.feed(r.s.packet(frags[0], false, 1250));
    r.s.seq++;  // the marker packet is lost
    assert(r.delta(1500) == Event::None);  // the new picture's gap also counts as loss
    assert(r.d.stats().dropped >= 1 && r.d.waiting_for_idr());
}

void check_fu_without_start_is_damaged() {
    Rig r;
    const auto frags = fua(5, 300, 3);
    r.feed(r.s.packet(nal(7, 9), false, 1000));
    // Fragment 0 (the start) is missing: the later ones cannot be placed.
    r.s.seq++;
    r.feed(r.s.packet(frags[1], false, 1000));
    assert(r.feed(r.s.packet(frags[2], true, 1000)) == Event::None);
    assert(r.d.stats().dropped >= 1);
}

void check_limits_and_garbage() {
    Rig r;
    // A picture larger than the buffer is damaged, not truncated.
    assert(r.feed(r.s.packet(nal(5, 3000), false, 1000)) == Event::None);
    assert(r.feed(r.s.packet(nal(5, 3000), true, 1000)) == Event::None && r.d.stats().dropped == 1);
    // Malformed packets are counted and refused.
    const Bytes short_packet(8, 0);
    assert(r.d.push(short_packet.data(), short_packet.size()) == Event::None);
    Bytes wrong_version = r.s.packet(nal(1, 10), true, 5);
    wrong_version[0] = 0x40;
    assert(r.feed(wrong_version) == Event::None);
    assert(r.d.stats().malformed == 2);
    // Padding that is larger than the packet, an extension header that runs off the end.
    Bytes pad = r.s.packet(nal(1, 10), true, 6);
    pad[0] |= 0x20;
    pad.back() = 0;
    assert(r.feed(pad) == Event::None);
    Bytes ext = r.s.packet(nal(1, 4), true, 7);
    ext[0] |= 0x10;
    assert(r.feed(ext) == Event::None);
    // An empty payload.
    const Bytes headers_only = r.s.packet({}, true, 8);
    assert(headers_only.size() == 12 && r.d.push(headers_only.data(), headers_only.size()) == Event::None);
    // Interleaved types (STAP-B 25, FU-B 29) are counted and make the picture unusable.
    Rig u;
    assert(u.feed(u.s.packet(Bytes{0x79, 1, 2, 3}, true, 1000)) == Event::None);
    assert(u.d.stats().unsupported == 1);
    // No buffer: refuses everything.
    H264Depacketiser none(nullptr, 0);
    const Bytes ok = Stream{}.packet(nal(1, 4), true, 1);
    assert(none.push(ok.data(), ok.size()) == Event::None && none.stats().malformed == 1);
}

void check_header_extension_csrc_and_padding() {
    Rig r;
    // CSRC list (2 entries), an extension of one word, and 3 padding bytes around a single IDR NAL unit.
    Bytes p(12);
    p[0] = 0x80 | 0x20 | 0x10 | 2;
    p[1] = 0x80 | 96;
    p[2] = 0;
    p[3] = 5;
    for (int i = 0; i < 8; ++i) p.push_back(0xEE);  // two CSRCs
    p.insert(p.end(), {0xBE, 0xDE, 0x00, 0x01, 0xAA, 0xAA, 0xAA, 0xAA});  // extension header: one 32-bit word
    const Bytes n5 = nal(5, 20, 0x42);
    p.insert(p.end(), n5.begin(), n5.end());
    p.insert(p.end(), {0, 0, 3});
    assert(r.feed(p) == Event::FrameReady && r.d.frame_has_idr() && r.d.frame_size() == 4 + n5.size());
    assert(r.d.frame()[5] == 0x42);
}

void check_resync_and_reset() {
    Rig r;
    assert(r.keyframe(1000) == Event::FrameReady);
    r.d.release();
    r.d.resync();  // the consumer was behind
    assert(r.d.waiting_for_idr() && r.delta(1250) == Event::None);
    assert(r.keyframe(1500) == Event::FrameReady);
    r.d.release();
    // reset(): a new stream whose sequence starts elsewhere is not a loss.
    const auto lost_before = r.d.stats().lost;
    r.d.reset();
    r.s.seq = 5000;
    assert(r.keyframe(9000) == Event::FrameReady && r.d.stats().lost == lost_before);
    // push() while a picture is pending releases it first.
    assert(r.delta(9250) == Event::FrameReady);
    assert(r.d.frame_size() == 4 + 201);
}
}  // namespace

int main() {
    check_start_codes_and_single_nal();
    check_stap_a();
    check_waits_for_an_idr_picture();
    check_loss_damages_and_waits();
    check_missing_marker_drops_the_open_picture();
    check_fu_without_start_is_damaged();
    check_limits_and_garbage();
    check_header_extension_csrc_and_padding();
    check_resync_and_reset();
    std::cout << "rtp_h264 tests passed\n";
}
