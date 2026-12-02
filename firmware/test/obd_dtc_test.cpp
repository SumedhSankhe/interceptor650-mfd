// Tests for the read-only trouble-code parser (obd_dtc.hpp): DTC letter decoding, "no codes" versus NO DATA,
// single and multi-frame ISO-TP replies, malformed sequences, bounded capacity and the store.
// Every vector here is SYNTHETIC. No trouble-code read has been captured on the motorcycle yet. The ISO 15765-2
// framing and the J1979 / J2012 layouts are standard. Run from the repository root.
#include "mfd/obd_dtc.hpp"
#include <cassert>
#include <cstdio>
#include <iostream>
#include <memory>
#include <string>
#include <vector>
using namespace mfd::obd;

namespace {
std::string hex2(unsigned v) {
    char b[4];
    std::snprintf(b, sizeof b, "%02X", v);
    return b;
}
// The ELM327 output for one ISO 15765-2 message from `header` with headers and spaces on: a single frame, or a
// first frame and consecutive frames padded with 00 to eight bytes. `pad` is the filler byte.
std::string iso_tp(const std::string &header, const std::vector<unsigned> &msg, unsigned pad = 0) {
    std::string out;
    if (msg.size() <= 7) {
        out = header + " " + hex2(unsigned(msg.size()));
        for (auto b : msg) out += " " + hex2(b);
        for (size_t i = msg.size(); i < 7; ++i) out += " " + hex2(pad);
        return out + "\r";
    }
    out = header + " " + hex2(0x10 | unsigned(msg.size() >> 8)) + " " + hex2(unsigned(msg.size() & 255));
    for (size_t i = 0; i < 6; ++i) out += " " + hex2(msg[i]);
    out += "\r";
    unsigned sn = 1;
    for (size_t at = 6; at < msg.size(); at += 7, sn = (sn + 1) & 15) {
        out += header + " " + hex2(0x20 | sn);
        for (size_t i = 0; i < 7; ++i) out += " " + hex2(at + i < msg.size() ? msg[at + i] : pad);
        out += "\r";
    }
    return out;
}
std::vector<unsigned> message(unsigned service, const std::vector<unsigned> &codes) {  // count layout, 2 bytes each
    std::vector<unsigned> m = {service, unsigned(codes.size() / 2)};
    m.insert(m.end(), codes.begin(), codes.end());
    return m;
}

// One reader and one result per test: both are large, so they are kept off the stack.
DtcReader &reader() { static DtcReader r; return r; }
DtcRead &read(DtcMode mode, const std::string &text, bool headers = true, ReplyFacts facts = {true, true, false}) {
    static DtcRead out;
    out.reset(mode, 1, 100);
    reader().parse(mode, text + "\r", headers, facts, out);  // the assembler's text stops before the prompt
    return out;
}
std::string codes_of(const DtcRead &r) {
    std::string s;
    for (unsigned i = 0; i < r.count; ++i) s += (i ? " " : "") + std::string(r.codes[i].text.data());
    return s;
}

void test_letters() {
    struct Case { unsigned a, b; const char *text; };
    // First byte bits 7-6: P, C, B, U. Bits 5-4: first digit. The rest are hex digits (SAE J2012).
    for (auto c : {Case{0x01, 0x33, "P0133"}, Case{0x41, 0x23, "C0123"}, Case{0x81, 0x23, "B0123"},
                   Case{0xC1, 0x23, "U0123"}, Case{0x00, 0x01, "P0001"}, Case{0x2A, 0xBC, "P2ABC"},
                   Case{0x3F, 0xFF, "P3FFF"}, Case{0x7F, 0xFF, "C3FFF"}, Case{0xBF, 0xFF, "B3FFF"},
                   Case{0xFF, 0xFF, "U3FFF"}, Case{0x16, 0x00, "P1600"}, Case{0xD0, 0x0E, "U100E"}}) {
        DtcCode code;
        decode_dtc(std::uint8_t(c.a), std::uint8_t(c.b), code);
        assert(std::string(code.text.data()) == c.text && code.raw[0] == c.a && code.raw[1] == c.b);
    }
}

void test_none_versus_no_data() {
    auto &none = read(DtcMode::Stored, "7E8 02 43 00");
    assert(none.status == DtcStatus::None && none.count == 0 && none.layout == 1);
    // A padded "no codes" answer is still none, and 00 00 is padding rather than P0000.
    assert(read(DtcMode::Stored, "7E8 06 43 00 00 00 00 00").status == DtcStatus::None);
    assert(read(DtcMode::Stored, iso_tp("7E8", {0x43, 0x00}, 0x55)).status == DtcStatus::None);
    assert(read(DtcMode::Pending, "7E8 02 47 00").status == DtcStatus::None);
    assert(read(DtcMode::Permanent, "7E8 02 4A 00").status == DtcStatus::None);
    // NO DATA: nothing answered. A different state from "no codes".
    auto &none_data = read(DtcMode::Stored, "NO DATA");
    assert(none_data.status == DtcStatus::NoData && none_data.count == 0);
    assert(read(DtcMode::Stored, "03\rNO DATA").status == DtcStatus::NoData);  // echo on
    assert(read(DtcMode::Stored, "SEARCHING...\rNO DATA").status == DtcStatus::NoData);
    assert(DtcStatus::None != DtcStatus::NoData && DtcRead{}.status == DtcStatus::NotRead);
    // Other adapter errors and silence are errors, never "none".
    for (const char *e : {"?", "CAN ERROR", "BUS ERROR", "UNABLE TO CONNECT", "BUFFER FULL", ""})
        assert(read(DtcMode::Stored, e).status == DtcStatus::Error);
}

void test_single_frame() {
    auto &two = read(DtcMode::Stored, "7E8 06 43 02 01 33 02 34");
    assert(two.status == DtcStatus::Ok && two.count == 2 && codes_of(two) == "P0133 P0234" && two.layout == 1);
    assert(two.codes[0].responder.view() == "7E8" && two.codes[1].raw[0] == 0x02 && two.codes[1].raw[1] == 0x34);
    // Zero padding after the codes, inside or outside the frame's length.
    assert(codes_of(read(DtcMode::Stored, "7E8 06 43 01 01 33 00 00")) == "P0133");
    assert(codes_of(read(DtcMode::Stored, "7E8 04 43 01 01 33 00 00 00")) == "P0133");
    // Letters survive the whole path. One of each.
    assert(codes_of(read(DtcMode::Stored, iso_tp("7E8", message(0x43, {0x01, 0x33, 0x41, 0x23, 0x81, 0x23, 0xC1, 0x23}))))
           == "P0133 C0123 B0123 U0123");
    // Pending and permanent use their own service bytes.
    assert(codes_of(read(DtcMode::Pending, "7E8 04 47 01 01 33")) == "P0133");
    assert(codes_of(read(DtcMode::Permanent, "7E8 04 4A 01 01 33")) == "P0133");
    assert(read(DtcMode::Pending, "7E8 04 43 01 01 33").status == DtcStatus::Error);  // wrong service byte
    assert(read(DtcMode::Stored, "7E8 04 47 01 01 33").status == DtcStatus::Error);
    // No count byte: the length is even and does not fit the count layout. Two codes, raw kept.
    auto &bare = read(DtcMode::Stored, "7E8 05 43 01 33 02 34");
    assert(bare.status == DtcStatus::Ok && codes_of(bare) == "P0133 P0234" && bare.layout == 2);
    // Count byte that does not match the length, and odd leftovers, are malformed.
    assert(read(DtcMode::Stored, "7E8 06 43 03 01 33 02 34").status == DtcStatus::Error);
    assert(read(DtcMode::Stored, "7E8 06 43 01 01 33 02 34").status == DtcStatus::Error);  // count 1, but 4 bytes follow
    // Known limit of reading both layouts by length: a truncated count message (count 1, one byte) has an even
    // length and reads as one bare code. The layout field records which reading was used.
    assert(read(DtcMode::Stored, "7E8 03 43 01 01").layout == 2);
    assert(read(DtcMode::Stored, "7E8 01 43").status == DtcStatus::Error);
    // 29-bit header.
    auto &wide = read(DtcMode::Stored, "18 DA F1 10 06 43 02 01 33 02 34");
    assert(wide.status == DtcStatus::Ok && wide.codes[0].responder.view() == "18DAF110" && wide.count == 2);
    // Negative response.
    auto &neg = read(DtcMode::Permanent, "7E8 03 7F 0A 12");
    assert(neg.status == DtcStatus::Error && neg.negative_code == 0x12 && neg.count == 0);
    assert(read(DtcMode::Permanent, "7E8 03 7F 03 12").status == DtcStatus::Error);  // for another service
}

void test_multi_frame() {
    // Two frames: P0133 P0234 C0123 (count 3), first frame 6 bytes, one consecutive frame padded.
    auto &two = read(DtcMode::Stored, "7E8 10 08 43 03 01 33 02 34\r7E8 21 41 23 00 00 00 00 00");
    assert(two.status == DtcStatus::Ok && codes_of(two) == "P0133 P0234 C0123" && two.layout == 1);
    // Three frames: seven codes.
    const std::vector<unsigned> seven = {0x01, 0x33, 0x02, 0x34, 0x03, 0x01, 0x04, 0x20, 0x05, 0x01, 0x06, 0x02, 0x07, 0x03};
    auto &three = read(DtcMode::Stored, "7E8 10 10 43 07 01 33 02 34\r7E8 21 03 01 04 20 05 01 06\r"
                                         "7E8 22 02 07 03 00 00 00 00");
    assert(three.status == DtcStatus::Ok && three.count == 7 && three.codes[6].raw[0] == 0x07 &&
           codes_of(three) == "P0133 P0234 P0301 P0420 P0501 P0602 P0703");
    assert(iso_tp("7E8", message(0x43, seven)) == "7E8 10 10 43 07 01 33 02 34\r7E8 21 03 01 04 20 05 01 06\r"
                                                  "7E8 22 02 07 03 00 00 00 00\r");
    // The same with unpadded final frame and other filler bytes, split by echo or status lines.
    assert(read(DtcMode::Stored, "SEARCHING...\r" + iso_tp("7E8", message(0x43, seven), 0xAA)).count == 7);
    assert(read(DtcMode::Pending, iso_tp("7E8", message(0x47, seven))).count == 7);
    assert(read(DtcMode::Stored, "7E8 10 08 43 03 01 33 02 34\r7E8 21 41 23").status == DtcStatus::Ok);  // exact length
    // Sequence numbers wrap 15 -> 0. 40 codes need 82 bytes, 59 codes need 120 (16 consecutive frames).
    std::vector<unsigned> many;
    for (unsigned i = 0; i < 59; ++i) { many.push_back(0x01); many.push_back(i + 1); }
    auto &wrap = read(DtcMode::Stored, iso_tp("7E8", message(0x43, many)));
    assert(wrap.status == DtcStatus::Ok && wrap.count == 32 && wrap.overflow == 27);  // capacity 32, overflow counted
    assert(std::string(wrap.codes[31].text.data()) == "P0120" && std::string(wrap.codes[0].text.data()) == "P0101");
    // Responders interleaved on the bus are reassembled apart.
    auto &mixed = read(DtcMode::Stored, "7E8 10 08 43 03 01 33 02 34\r7E9 02 43 00\r7E8 21 41 23 00 00 00 00 00\r"
                                        "7EA 10 08 43 02 81 00 81 01\r7EA 21 00 00 00 00 00 00 00");
    assert(mixed.status == DtcStatus::Ok && mixed.count == 5 && mixed.codes[0].responder.view() == "7E8" &&
           mixed.codes[3].responder.view() == "7EA" && std::string(mixed.codes[3].text.data()) == "B0100");
    // 29-bit consecutive frames.
    assert(read(DtcMode::Stored, "18 DA F1 10 10 08 43 03 01 33 02 34\r18 DA F1 10 21 41 23 00 00 00 00 00").count == 3);
}

void test_malformed_sequences() {
    const auto bad = [](const std::string &text) {
        auto &r = read(DtcMode::Stored, text);
        return r.status == DtcStatus::Error;
    };
    // Out of order: frame 22 before 21.
    assert(bad("7E8 10 10 43 07 01 33 02 34\r7E8 22 02 07 03 00 00 00 00\r7E8 21 03 01 04 20 05 01 06"));
    // Missing frame: 21 never arrives, or the last one is lost, or the reply is only the first frame.
    assert(bad("7E8 10 10 43 07 01 33 02 34\r7E8 22 02 07 03 00 00 00 00"));
    assert(bad("7E8 10 10 43 07 01 33 02 34\r7E8 21 03 01 04 20 05 01 06"));
    assert(bad("7E8 10 08 43 03 01 33 02 34"));
    // No codes are reported from a read that failed. Partial results stay marked as errors.
    assert(read(DtcMode::Stored, "7E8 10 10 43 07 01 33 02 34").count == 0);
    // A consecutive frame with no first frame, a repeated sequence number, a duplicate frame.
    assert(bad("7E8 21 41 23 00 00 00 00 00"));
    assert(bad("7E8 10 10 43 07 01 33 02 34\r7E8 21 03 01 04 20 05 01 06\r7E8 21 03 01 04 20 05 01 06"));
    // Wrong length: the last frame is shorter than the first frame promised, or a middle frame is short.
    assert(bad("7E8 10 10 43 07 01 33 02 34\r7E8 21 03 01 04 20 05 01 06\r7E8 22 02 07"));
    assert(bad("7E8 10 10 43 07 01 33 02 34\r7E8 21 03 01 04\r7E8 22 02 07 03"));
    // First frame length: too short for a multi-frame message, too long for the buffer, short first frame.
    assert(bad("7E8 10 06 43 01 01 33 00 00"));
    assert(bad("7E8 11 20 43 01 01 33 02 34"));  // 288 bytes
    assert(bad("7E8 10 10 43 07 01 33"));
    // A flow-control frame is never printed by the adapter. Reserved types are rejected.
    assert(bad("7E8 30 00 00 00 00 00 00 00"));
    assert(bad("7E8 40 00 00 00 00 00 00 00"));
    // A new message starting while one is unfinished.
    assert(bad("7E8 10 10 43 07 01 33 02 34\r7E8 02 43 00"));
    // Frames of more than eight bytes, odd tokens, lowercase, headers-off style.
    assert(bad("7E8 06 43 02 01 33 02 34 00 00"));
    assert(bad("7E8 06 43 02 01 3 02 34"));
    assert(bad("7e8 06 43 02 01 33 02 34"));
    assert(bad("00A\r0: 43 04 01 33 02 34\r1: 03 45 04 56 00 00 00"));
    assert(bad("43 02 01 33 02 34"));  // headers on, but no header: three header bytes are assumed and fail
    // Headers off in the adapter state: hex lines are refused whatever they hold.
    assert(read(DtcMode::Stored, "7E8 02 43 00", false).status == DtcStatus::Error);
    // Too many responders for the workspace.
    assert(bad("7E1 02 43 00\r7E2 02 43 00\r7E3 02 43 00\r7E4 02 43 00\r7E5 02 43 00"));
    // Two good responders and one bad: the bad one wins the status, the good codes stay visible.
    auto &partial = read(DtcMode::Stored, "7E8 06 43 02 01 33 02 34\r7E9 10 10 43 07 01 33 02 34");
    assert(partial.status == DtcStatus::Error && partial.count == 2);
    // Late, overflowed or unprompted replies are never evidence.
    assert(read(DtcMode::Stored, "7E8 02 43 00", true, {true, false, false}).status == DtcStatus::Timeout);
    assert(read(DtcMode::Stored, "7E8 02 43 00", true, {true, true, true}).status == DtcStatus::Error);
    assert(read(DtcMode::Stored, "7E8 02 43 00", true, {false, true, false}).status == DtcStatus::Error);
    assert(read(DtcMode::Stored, "7E8 06 43 02 01 33 02 34", true, {true, false, false}).count == 0);
}

void test_non_can() {
    // J1850 style: three header bytes, service, up to three codes with no count byte, zero padding, check byte.
    auto &r = read(DtcMode::Stored, "48 6B 10 43 01 33 02 34 00 00 AB");
    assert(r.status == DtcStatus::Ok && codes_of(r) == "P0133 P0234" && r.layout == 2 &&
           r.codes[0].responder.view() == "486B10");
    assert(read(DtcMode::Stored, "48 6B 10 43 00 00 00 00 00 00 AB").status == DtcStatus::None);
    assert(read(DtcMode::Stored, "48 6B 10 43 01 33 02 AB").status == DtcStatus::Error);  // odd
    assert(codes_of(read(DtcMode::Stored, "48 6B 10 43 01 33 41 23 C1 23 AB")) == "P0133 C0123 U0123");
}

void test_store() {
    auto store = std::make_unique<DtcStore>();
    assert(store->list(DtcMode::Stored).status == DtcStatus::NotRead && !store->stale(DtcMode::Stored, 1000000000ull, 1));
    const auto first_ptr = std::make_unique<DtcRead>(read(DtcMode::Stored, "7E8 06 43 02 01 33 02 34"));
    const DtcRead &first = *first_ptr;
    assert(!store->apply(first, 200));  // no link yet
    store->begin_link(1);
    assert(!store->apply(first, 50));   // from the future
    assert(store->apply(first, 200) && store->list(DtcMode::Stored).count == 2 &&
           store->list(DtcMode::Pending).status == DtcStatus::NotRead);
    const auto other_ptr = std::make_unique<DtcRead>(read(DtcMode::Pending, "7E8 02 47 00"));
    other_ptr->link = 2;
    assert(!store->apply(*other_ptr, 200));
    // A failed re-read replaces the list: outdated codes are never shown as current.
    const auto failed_ptr = std::make_unique<DtcRead>(read(DtcMode::Stored, "NO DATA"));
    failed_ptr->read_ms = 300;
    assert(store->apply(*failed_ptr, 300) && store->list(DtcMode::Stored).status == DtcStatus::NoData &&
           store->list(DtcMode::Stored).count == 0);
    const auto older_ptr = std::make_unique<DtcRead>(read(DtcMode::Stored, "7E8 02 43 00"));
    older_ptr->read_ms = 250;
    assert(!store->apply(*older_ptr, 300));  // older than what is stored
    assert(!store->stale(DtcMode::Stored, 300 + DtcStore::default_stale_ms - 1, DtcStore::default_stale_ms) &&
           store->stale(DtcMode::Stored, 300 + DtcStore::default_stale_ms, DtcStore::default_stale_ms));
    store->begin_link(2);
    assert(store->list(DtcMode::Stored).status == DtcStatus::NotRead && !store->apply(first, 400));
    // Text for the log.
    char text[200];
    const auto n = format_dtc(first, text, sizeof text);
    assert(n == std::string(text).size() && std::string(text).find("status=ok") != std::string::npos &&
           std::string(text).find("codes=P0133,P0234") != std::string::npos &&
           std::string(text).find("name=stored") != std::string::npos);
    auto &quiet = read(DtcMode::Permanent, "7E8 02 4A 00");
    format_dtc(quiet, text, sizeof text);
    assert(std::string(text).find("status=none") != std::string::npos && std::string(text).find("codes=-") != std::string::npos);
    char tiny[12];
    format_dtc(first, tiny, sizeof tiny);
    assert(std::string(tiny).size() < sizeof tiny);
    assert(format_dtc(first, tiny, 0) == 0);
}

void test_allowlist() {
    for (auto mode : {DtcMode::Stored, DtcMode::Pending, DtcMode::Permanent}) {
        const auto wire = request(dtc_command(mode));
        assert(wire && wire->size() == dtc_command(mode).size() + 1);
    }
    for (auto bad : {"04", "02", "0201", "0202", "0902", "09", "05", "06", "08", "0B", "0C", "0D"}) assert(!request(bad));
}
} // namespace

int main() {
    test_letters();
    test_none_versus_no_data();
    test_single_frame();
    test_multi_frame();
    test_malformed_sequences();
    test_non_can();
    test_store();
    test_allowlist();
    std::cout << "OBD trouble-code assertions passed\n";
}
