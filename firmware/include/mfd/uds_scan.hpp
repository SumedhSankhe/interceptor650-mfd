#pragma once
// Read-only UDS service 0x22 identifier scanner (#130): the portable logic. No I/O, no time source of its own, no
// allocation. firmware/waveshare/main/scanner.cpp drives it on the board; firmware/test/uds_scan_test.cpp tests it.
// Design: docs/research/did-scanner.md.
//
// Read-only by construction. Every byte written to the adapter is built by make_wire(), which accepts only:
//   * a short list of adapter set-up and status commands (ATE0 ATL0 ATS1 ATH1 ATDPN ATRV ATSH7E0 ATSH7DF),
//   * Mode 01 reads, Mode 03/07/0A trouble-code reads, Mode 09 reads 0900, 0904 and 0906 (never 0902, the VIN),
//   * service 0x22 with a two-byte identifier that is not on the "identifies the bike" list.
// Nothing else exists here: no 0x10, 0x27, 0x2E, 0x2F, 0x31, 0x14, 0x11, 0x28, 0x85, 0x34-0x37, Mode 04, ATZ, ATSP,
// ATWS, ATCV or ATPP. The tests prove each is refused.
#include "mfd/obd.hpp"
#include "mfd/obd_decision.hpp"
#include "mfd/obd_dtc.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string_view>

namespace mfd::uds {
using View = std::string_view;

// ---------------------------------------------------------------------------------------------------------------
// Request allowlist
// ---------------------------------------------------------------------------------------------------------------
// Identifiers that identify this particular bike. Never requested (the allowlist refuses them), per the owner's
// rule: ISO 14229-1 Annex C names F18B manufacturing date, F18C ECU serial number, F190 VIN, F198 repair shop code
// or tester serial number, F199 programming date and F19D installation date.
inline constexpr std::array<std::uint16_t, 6> identifying_dids = {0xF18B, 0xF18C, 0xF190, 0xF198, 0xF199, 0xF19D};
inline bool identifying(std::uint16_t did) {
    return std::find(identifying_dids.begin(), identifying_dids.end(), did) != identifying_dids.end();
}

struct Wire {
    std::array<char, 9> text{};
    std::uint8_t size = 0;
    View view() const { return View(text.data(), size); }
};

inline int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
inline std::optional<unsigned> parse_hex(View s) {  // upper-case hex digits only
    if (s.empty() || s.size() > 4) return {};
    unsigned v = 0;
    for (char c : s) {
        int d = hex_value(c);
        if (d < 0) return {};
        v = v * 16 + unsigned(d);
    }
    return v;
}

// `cmd` is a command without its carriage return. Returns the wire bytes (with the CR) or nothing if refused.
inline std::optional<Wire> make_wire(View cmd) {
    constexpr View adapter[] = {"ATE0", "ATL0", "ATS1", "ATH1", "ATDPN", "ATRV", "ATSH7E0", "ATSH7DF"};
    bool ok = false;
    if (std::find(std::begin(adapter), std::end(adapter), cmd) != std::end(adapter)) {
        ok = true;
    } else if (cmd == "03" || cmd == "07" || cmd == "0A") {
        ok = true;
    } else if (cmd.size() == 4 && cmd.substr(0, 2) == "01" && parse_hex(cmd.substr(2))) {
        ok = true;
    } else if (cmd == "0900" || cmd == "0904" || cmd == "0906") {
        ok = true;
    } else if (cmd.size() == 6 && cmd.substr(0, 2) == "22") {
        const auto did = parse_hex(cmd.substr(2));
        ok = did && !identifying(std::uint16_t(*did));
    }
    if (!ok) return {};
    Wire w;
    std::memcpy(w.text.data(), cmd.data(), cmd.size());
    w.text[cmd.size()] = '\r';
    w.size = std::uint8_t(cmd.size() + 1);
    return w;
}
inline std::optional<Wire> did_wire(std::uint16_t did) {
    char cmd[7];
    std::snprintf(cmd, sizeof cmd, "22%04X", unsigned(did));
    return make_wire(View(cmd, 6));
}

// ---------------------------------------------------------------------------------------------------------------
// Replies to a service 0x22 request
// ---------------------------------------------------------------------------------------------------------------
enum class Result : std::uint8_t {
    Positive,    // 62 DID data...
    Negative,    // 7F 22 NRC
    NoData,      // the adapter printed NO DATA: nothing answered
    Error,       // an adapter or bus error line (CAN ERROR, BUFFER FULL, ?, ...)
    Malformed,   // frames that do not make one coherent ISO 15765-2 message
    Unexpected,  // a complete message that is neither the positive nor the negative response to this request
    Overflow,    // the bounded reply buffer overflowed (a long reply)
    Timeout,     // no prompt in time
};
inline View name(Result r) {
    constexpr View n[] = {"positive", "negative", "nodata", "error", "malformed", "unexpected", "overflow", "timeout"};
    return n[static_cast<unsigned>(r)];
}
inline char letter(Result r) {
    constexpr char n[] = {'P', 'N', 'D', 'E', 'M', 'U', 'O', 'T'};
    return n[static_cast<unsigned>(r)];
}
// Answered at all: the service exists and the ECU said something about this identifier.
inline bool conclusive(Result r) { return r == Result::Positive || r == Result::Negative || r == Result::NoData; }

struct Reply {
    static constexpr std::size_t max_data = 120;
    Result result = Result::Error;
    std::uint8_t nrc = 0;
    std::uint16_t length = 0;  // data bytes in the message (may exceed max_data; only max_data are kept)
    std::array<std::uint8_t, max_data> data{};
};

// Parse the adapter's text for "22 DID" with headers on (ATH1) and spaces on (ATS1). One responder is followed (the
// first header seen); frames from another header are ignored. Single frames and first/consecutive frames are
// reassembled with sequence and length checks. The adapter sends the flow-control frame itself and prints nothing for it.
struct Message {
    Result result = Result::Error;  // Positive here means only "one complete message was assembled"
    std::array<std::uint8_t, 260> bytes{};
    std::size_t size = 0;
};
// `cmd` is the request without its CR (the echo to skip). Works for any request: 22 DID, a Mode 01 PID.
inline Message assemble(View cmd, View text, bool prompt, bool timely, bool overflow) {
    Message out;
    if (!timely) { out.result = Result::Timeout; return out; }
    if (overflow) { out.result = Result::Overflow; return out; }
    if (!prompt) { out.result = Result::Error; return out; }
    auto &msg = out.bytes;
    std::size_t expected = 0, have = 0;
    unsigned next_seq = 1;
    char owner[4] = {0, 0, 0, 0};
    bool started = false, no_data = false, error = false, bad = false;
    // The shared parser's Line classification does not fit a four-digit request, so the lines are walked here.
    while (!text.empty()) {
        const auto end = text.find_first_of("\r\n");
        View line = text.substr(0, end);
        text.remove_prefix(end == View::npos ? text.size() : end + 1);
        const auto first = line.find_first_not_of(obd::line_whitespace);
        if (first == View::npos) continue;
        line = line.substr(first, line.find_last_not_of(obd::line_whitespace) - first + 1);
        // The command echo (ATE0 not yet in force): the request characters, spaces ignored.
        {
            std::size_t n = 0;
            for (char c : line) {
                if (c == ' ') continue;
                if (n == cmd.size() || c != cmd[n]) { n = cmd.size() + 1; break; }
                ++n;
            }
            if (n == cmd.size()) continue;
        }
        if (line == "NO DATA") { no_data = true; continue; }
        if (line.substr(0, 9) == "SEARCHING" || line.substr(0, 8) == "BUS INIT") continue;
        // Tokens: header, PCI, data. Every token is two hex digits except a three-digit 11-bit header.
        std::array<std::uint8_t, 16> bytes{};
        std::size_t count = 0;
        bool header_ok = false, token_error = false;
        char header[4] = {0, 0, 0, 0};
        View rest = line;
        bool first_token = true;
        while (!rest.empty()) {
            const auto token = obd::pop(rest);
            if (first_token) {
                first_token = false;
                if (token.size() == 3 && parse_hex(token)) {
                    std::memcpy(header, token.data(), 3);
                    header_ok = true;
                    continue;
                }
            }
            const auto v = token.size() == 2 ? parse_hex(token) : std::nullopt;
            if (!v || count == bytes.size()) { token_error = true; break; }
            bytes[count++] = std::uint8_t(*v);
        }
        if (token_error || !header_ok) { error = true; continue; }
        if (!started) { std::memcpy(owner, header, 4); started = true; }
        if (std::memcmp(owner, header, 3) != 0) continue;  // another responder
        if (!count) { bad = true; continue; }
        const unsigned type = bytes[0] >> 4, low = bytes[0] & 15u;
        if (type == 0) {  // single frame
            if (have || low == 0 || low > count - 1 || low > 7) { bad = true; continue; }
            std::memcpy(msg.data(), bytes.data() + 1, low);
            have = expected = low;
        } else if (type == 1) {  // first frame
            if (have || count < 2) { bad = true; continue; }
            expected = (std::size_t(low) << 8) | bytes[1];
            const std::size_t take = std::min<std::size_t>(count - 2, 6);
            if (expected <= 7 || expected > msg.size() || take < 6) { bad = true; continue; }
            std::memcpy(msg.data(), bytes.data() + 2, take);
            have = take;
            next_seq = 1;
        } else if (type == 2) {  // consecutive frame
            if (!have || have >= expected || low != (next_seq & 15u)) { bad = true; continue; }
            const std::size_t take = std::min<std::size_t>(expected - have, count - 1);
            std::memcpy(msg.data() + have, bytes.data() + 1, take);
            have += take;
            ++next_seq;
        } else {
            bad = true;  // flow control or an unknown frame type is not a reply
        }
    }
    if (bad || (started && have != expected) || (started && !have)) { out.result = Result::Malformed; return out; }
    if (!started) {
        out.result = no_data ? Result::NoData : Result::Error;
        if (!no_data && !error) out.result = Result::Error;
        return out;
    }
    if (error) { out.result = Result::Malformed; return out; }
    out.result = Result::Positive;
    out.size = expected;
    return out;
}
inline Reply parse_reply(std::uint16_t did, View text, bool prompt, bool timely, bool overflow) {
    char cmd[7];
    std::snprintf(cmd, sizeof cmd, "22%04X", unsigned(did));
    const Message m = assemble(View(cmd, 6), text, prompt, timely, overflow);
    Reply out;
    if (m.result != Result::Positive) { out.result = m.result; return out; }
    const auto &msg = m.bytes;
    const std::size_t expected = m.size;
    if (msg[0] == 0x62 && expected >= 3 && msg[1] == (did >> 8) && msg[2] == (did & 255)) {
        out.result = Result::Positive;
        out.length = std::uint16_t(expected - 3);
        std::memcpy(out.data.data(), msg.data() + 3, std::min<std::size_t>(out.length, out.data.size()));
    } else if (msg[0] == 0x7F && expected >= 3 && msg[1] == 0x22) {
        out.result = Result::Negative;
        out.nrc = msg[2];
    } else {
        out.result = Result::Unexpected;
    }
    return out;
}

// Does the service exist? A positive answer, or any negative response other than "service not supported" (0x11) or
// "service not supported in active session" (0x7F), proves it is implemented. Both of those say it is not (in this
// session). NO DATA, errors and timeouts say nothing.
inline bool proves_service(const Reply &r) {
    return r.result == Result::Positive || (r.result == Result::Negative && r.nrc != 0x11 && r.nrc != 0x7F);
}
inline bool denies_service(const Reply &r) { return r.result == Result::Negative && (r.nrc == 0x11 || r.nrc == 0x7F); }

// ---------------------------------------------------------------------------------------------------------------
// The scan plan: an ordered list of disjoint identifier ranges covering all 65536 values exactly once.
// Position ("ordinal") i is the i-th identifier of the concatenated plan, so progress is one integer.
// ---------------------------------------------------------------------------------------------------------------
// Tier A: ISO 14229-1 Annex C identification block and its neighbours (public standard, not specific to this ECU).
// Tier B: low blocks that manufacturers commonly use. A heuristic: no public source maps this ECU (see the design
//         note), so these are cheap guesses, about 3 thousand identifiers.
// Tier C: everything else. Only scanned when the owner asks for it ("scan full on").
enum class Tier : std::uint8_t { A, B, C };
struct Range { std::uint16_t first, last; Tier tier; };
inline constexpr Range plan[] = {
    {0xF180, 0xF19F, Tier::A}, {0xF100, 0xF17F, Tier::A}, {0xF1A0, 0xF1FF, Tier::A},
    {0x0000, 0x03FF, Tier::B}, {0x1000, 0x13FF, Tier::B}, {0x2000, 0x23FF, Tier::B},
    {0x0400, 0x0FFF, Tier::C}, {0x1400, 0x1FFF, Tier::C}, {0x2400, 0xEFFF, Tier::C}, {0xF000, 0xF0FF, Tier::C},
    {0xF200, 0xFFFF, Tier::C},
};
inline constexpr std::uint32_t plan_total = 65536;
inline constexpr std::uint32_t plan_size() {
    std::uint32_t n = 0;
    for (const auto &r : plan) n += std::uint32_t(r.last - r.first) + 1;
    return n;
}
// First ordinal beyond a tier (and all earlier ones).
inline constexpr std::uint32_t tier_end(Tier tier) {
    std::uint32_t n = 0;
    for (const auto &r : plan) {
        if (r.tier > tier) break;
        n += std::uint32_t(r.last - r.first) + 1;
    }
    return n;
}
inline std::optional<std::uint16_t> did_at(std::uint32_t ordinal) {
    for (const auto &r : plan) {
        const std::uint32_t size = std::uint32_t(r.last - r.first) + 1;
        if (ordinal < size) return std::uint16_t(r.first + ordinal);
        ordinal -= size;
    }
    return {};
}

// ---------------------------------------------------------------------------------------------------------------
// CRC-32 (the zlib/PNG polynomial) and the log record format
// ---------------------------------------------------------------------------------------------------------------
inline std::uint32_t crc32(const void *data, std::size_t size, std::uint32_t crc = 0) {
    const auto *p = static_cast<const std::uint8_t *>(data);
    crc = ~crc;
    for (std::size_t i = 0; i < size; ++i) {
        crc ^= p[i];
        for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

// One record is one text line:  KIND,SEQ,MONO_MS,UNIX_MS,BODY*CRC32\n
// KIND is one letter, SEQ a counter per session, MONO_MS the board's monotonic milliseconds, UNIX_MS the real time in
// milliseconds (0 while the clock is unset), BODY free text without '*' or newline, CRC32 eight upper-case hex digits
// over every byte before the '*'. A line without its newline, or whose checksum fails, is a partial or damaged
// record and is discarded.
struct Record {
    char kind = 0;
    std::uint64_t seq = 0, mono_ms = 0, unix_ms = 0;
    View body;
};
inline std::size_t format_record(char *out, std::size_t size, char kind, std::uint64_t seq, std::uint64_t mono_ms,
                                 std::uint64_t unix_ms, View body) {
    if (size < 64 + body.size()) return 0;
    int n = std::snprintf(out, size, "%c,%llu,%llu,%llu,%.*s", kind, (unsigned long long)seq,
                          (unsigned long long)mono_ms, (unsigned long long)unix_ms, int(body.size()), body.data());
    if (n < 0 || std::size_t(n) + 12 > size) return 0;
    const auto crc = crc32(out, std::size_t(n));
    n += std::snprintf(out + n, size - std::size_t(n), "*%08X\n", unsigned(crc));
    return std::size_t(n);
}
// `line` is one line without its newline. Returns the record if it is complete and its checksum matches.
inline std::optional<Record> parse_record(View line) {
    while (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    const auto star = line.rfind('*');
    if (star == View::npos || line.size() != star + 9) return {};
    std::uint32_t want = 0;
    for (char c : line.substr(star + 1)) {
        const int d = hex_value(c);
        if (d < 0) return {};
        want = want * 16 + unsigned(d);
    }
    if (crc32(line.data(), star) != want) return {};
    View rest = line.substr(0, star);
    Record r;
    if (rest.size() < 2 || rest[1] != ',') return {};
    r.kind = rest[0];
    rest.remove_prefix(2);
    std::uint64_t *fields[3] = {&r.seq, &r.mono_ms, &r.unix_ms};
    for (auto *f : fields) {
        const auto comma = rest.find(',');
        if (comma == View::npos || comma == 0 || comma > 20) return {};
        std::uint64_t v = 0;
        for (char c : rest.substr(0, comma)) {
            if (c < '0' || c > '9') return {};
            v = v * 10 + std::uint64_t(c - '0');
        }
        *f = v;
        rest.remove_prefix(comma + 1);
    }
    r.body = rest;
    return r;
}
// The number of leading bytes of `data` that form complete lines (through the last newline). What follows is a
// partial record to discard.
inline std::size_t complete_prefix(View data) {
    const auto n = data.rfind('\n');
    return n == View::npos ? 0 : n + 1;
}

// ---------------------------------------------------------------------------------------------------------------
// Progress: the resume record kept in NVS
// ---------------------------------------------------------------------------------------------------------------
struct Progress {
    enum Flag : std::uint8_t { Unsupported = 1, SweepDone = 2, Full = 4, ProbeDone = 8 };
    std::uint32_t ordinal = 0;   // the next position to scan: everything before it was completed and flushed
    std::uint32_t answered = 0;  // identifiers that answered positively so far
    std::uint32_t sessions = 0;  // power-ups that reached the checkpoint code
    std::uint8_t gap_level = 0;  // RateTuner level
    std::uint8_t flags = 0;
    bool operator==(const Progress &o) const {
        return ordinal == o.ordinal && answered == o.answered && sessions == o.sessions && gap_level == o.gap_level &&
               flags == o.flags;
    }
};
inline constexpr std::size_t progress_size = 24;
inline std::array<std::uint8_t, progress_size> encode(const Progress &p) {
    std::array<std::uint8_t, progress_size> b{};
    auto put32 = [&](std::size_t at, std::uint32_t v) { for (int i = 0; i < 4; ++i) b[at + i] = std::uint8_t(v >> (8 * i)); };
    b[0] = 'S'; b[1] = 'C'; b[2] = 'N'; b[3] = 1;  // magic and version
    put32(4, p.ordinal); put32(8, p.answered); put32(12, p.sessions);
    b[16] = p.gap_level; b[17] = p.flags;
    put32(20, crc32(b.data(), 20));
    return b;
}
inline std::optional<Progress> decode_progress(const std::uint8_t *data, std::size_t size) {
    if (size != progress_size || data[0] != 'S' || data[1] != 'C' || data[2] != 'N' || data[3] != 1) return {};
    auto get32 = [&](std::size_t at) { std::uint32_t v = 0; for (int i = 3; i >= 0; --i) v = (v << 8) | data[at + i]; return v; };
    if (get32(20) != crc32(data, 20)) return {};
    Progress p;
    p.ordinal = get32(4); p.answered = get32(8); p.sessions = get32(12);
    p.gap_level = data[16]; p.flags = data[17];
    if (p.ordinal > plan_total) return {};
    return p;
}
// Where a new power-up starts: the saved position, backed up by the last chunk (re-scanning it is harmless and covers
// records that reached the card after the marker's fsync).
inline std::uint32_t resume_ordinal(const Progress &p, std::uint32_t chunk) { return p.ordinal > chunk ? p.ordinal - chunk : 0; }

// ---------------------------------------------------------------------------------------------------------------
// Request pacing: the highest rate the ECU and adapter sustain cleanly
// ---------------------------------------------------------------------------------------------------------------
// Levels are the idle gap between a reply and the next request. A level is lowered after `clean_to_step` clean
// replies in a row. Any unclean reply raises it one level and forbids going below that level again this session,
// so the pace settles at the fastest level that ran clean. The measured pace (replies per second) is logged with
// each checkpoint. Round-trip time (about 40 ms on the bench adapter) bounds the rate even at gap 0.
class RateTuner {
public:
    static constexpr std::array<std::uint32_t, 5> gaps_ms = {100, 50, 25, 10, 0};  // index 0 is the slowest
    static constexpr unsigned fastest = gaps_ms.size() - 1;
    explicit RateTuner(unsigned level = 0, unsigned clean_to_step = 40)
        : level_(std::min(level, fastest)), step_(clean_to_step) {}
    std::uint32_t gap_ms() const { return gaps_ms[level_]; }
    unsigned level() const { return level_; }
    unsigned cap() const { return cap_; }
    void clean() {
        if (++streak_ >= step_ && level_ < cap_) { ++level_; streak_ = 0; }
    }
    void unclean() {
        streak_ = 0;
        if (level_ > 0) --level_;
        cap_ = level_;  // the level that failed was one step faster; never go back above what ran clean
    }
private:
    unsigned level_, step_, streak_ = 0, cap_ = fastest;
};
} // namespace mfd::uds
