#pragma once
// Read-only diagnostic trouble code (DTC) replies: Modes 03 (stored), 07 (pending) and 0A (permanent), per SAE
// J1979 / ISO 15031-5 and the J2012 code layout. Pure logic, no I/O or allocation. Only these three request
// services exist here. Mode 04 (clear), Mode 02 (freeze frame) and Mode 09 (VIN) are never built.
//
// Reply formats this parser accepts, always with headers on (ATH1), which the acquisition init guarantees:
//   * ISO 15765-4 CAN, 11-bit "7E8 ..." and 29-bit "18 DA F1 10 ...". One responder per header. A reply is an
//     ISO 15765-2 message: a single frame ("7E8 02 43 00") or a first frame "7E8 10 LL ..." followed by
//     consecutive frames "7E8 21 ...", "7E8 22 ...". The adapter sends the flow-control frame itself and does
//     not print it. Reassembly is per responder header, bounded, and checks the first-frame length, the
//     sequence numbers and each frame's data length. Anything out of order, short, long or unfinished marks
//     the read as an error. Nothing is guessed.
//   * Non-CAN (J1850, ISO 9141-2, ISO 14230-4): three header bytes, data, one check byte (not verified).
//     Each line is one message of at most three DTCs.
//   * The headers-off multi-line format ("0:" / "1:" lines and a byte-count line) is not supported and is
//     rejected as malformed. It is not used, because ATH1 is set.
//
// Layout of a service 03/07/0A message after the service byte (0x43, 0x47, 0x4A):
//   * CAN: ISO 15031-5 defines a "number of DTCs" byte N followed by N two-byte codes. This is the layout used
//     first. It is accepted only if it is consistent with the message length: 1 + 2N bytes, and any bytes after
//     them are zero padding. If it is not consistent and the length is even, the bytes are read as bare two-byte
//     codes with no count byte (some responders and older documents). If neither fits the message is malformed.
//     When both fit (for example "01 01 33 00"), the count layout wins. The raw bytes are always kept.
//   * Non-CAN: no count byte. Two-byte codes, zero padded.
//   * A code of 00 00 is padding and is skipped. It is never reported as P0000.
// "No codes" is a message that decoded with zero codes (CAN: "43 00"). It is DtcStatus::None and is not the
// same as DtcStatus::NoData (the adapter printed NO DATA: nothing answered), NotRead, Error or Timeout.
#include "mfd/obd_decision.hpp"
#include <cstdio>

namespace mfd::obd {

enum class DtcMode : std::uint8_t { Stored, Pending, Permanent };
inline constexpr unsigned dtc_mode_count = 3;
inline View dtc_command(DtcMode mode) {  // the wire_requests entries without the CR
    constexpr View names[] = {"03", "07", "0A"};
    return names[static_cast<unsigned>(mode)];
}
inline std::uint8_t dtc_service(DtcMode mode) {
    constexpr std::uint8_t services[] = {0x03, 0x07, 0x0A};
    return services[static_cast<unsigned>(mode)];
}
inline View name(DtcMode mode) {
    constexpr View names[] = {"stored", "pending", "permanent"};
    return names[static_cast<unsigned>(mode)];
}

// Ok: at least one code. None: the responder said there are no codes. NoData: the adapter printed NO DATA.
// Error: malformed, incomplete, negative or otherwise unusable reply. Timeout: no prompt in time.
enum class DtcStatus : std::uint8_t { NotRead, Ok, None, NoData, Error, Timeout };
inline View name(DtcStatus status) {
    constexpr View names[] = {"not_read", "ok", "none", "no_data", "error", "timeout"};
    return names[static_cast<unsigned>(status)];
}

struct DtcCode {
    std::array<char, 6> text{};          // "P0133", NUL terminated
    std::array<std::uint8_t, 2> raw{};   // the two bytes as received
    Header responder{};
};
// SAE J2012 / J1979 layout: bits 7-6 of the first byte select P, C, B or U; bits 5-4 the first digit (0-3); the
// remaining three nibbles are hexadecimal digits.
inline void decode_dtc(std::uint8_t a, std::uint8_t b, DtcCode &out) {
    constexpr char letters[] = {'P', 'C', 'B', 'U'}, digits[] = "0123456789ABCDEF";
    out.raw = {a, b};
    out.text = {letters[a >> 6], digits[(a >> 4) & 3], digits[a & 15], digits[b >> 4], digits[b & 15], '\0'};
}

// One read of one mode. Also the store's entry. `codes` is meaningful up to `count`. When status is Error the
// codes decoded before the fault are kept and may be partial. Codes beyond capacity are counted in `overflow`.
struct DtcRead {
    static constexpr std::size_t capacity = 32;
    DtcMode mode = DtcMode::Stored;
    DtcStatus status = DtcStatus::NotRead;
    std::uint64_t link = 0;
    std::uint64_t read_ms = 0;
    std::uint16_t overflow = 0;
    std::uint8_t count = 0;
    std::uint8_t negative_code = 0;  // the negative-response code (J1979 / ISO 14229), 0 if none
    // Which message layout the last decoded message used: 0 none, 1 count byte then codes, 2 bare codes. Kept so
    // a log shows what a responder really sends (the count byte is an assumption to confirm on the bike).
    std::uint8_t layout = 0;
    std::array<DtcCode, capacity> codes{};
    void reset(DtcMode m, std::uint64_t l, std::uint64_t at) {
        mode = m; status = DtcStatus::NotRead; link = l; read_ms = at; overflow = 0; count = 0; negative_code = 0; layout = 0;
    }
    void add(std::uint8_t a, std::uint8_t b, const Header &responder) {
        if (!a && !b) return;  // padding
        if (count == capacity) { ++overflow; return; }
        decode_dtc(a, b, codes[count]);
        codes[count].responder = responder;
        ++count;
    }
};

// Reassembly workspace for one reply. Keep one per state machine in static storage (about 1.2 KB). It is large
// for a task stack. parse() holds no other large objects.
class DtcReader {
public:
    static constexpr std::size_t responders = Support::capacity;
    static constexpr std::size_t max_message = 272;  // service byte, count byte and up to 135 codes

    // Grade one reply to the Mode 03, 07 or 0A request. `headers` is whether ATH1 is in force. The result is
    // written into `out` (its link and read_ms are set by the caller beforehand through reset()).
    void parse(DtcMode mode, View text, bool headers, ReplyFacts facts, DtcRead &out) {
        mode_ = mode;
        headers_ = headers;
        t_ = {};
        for (auto &slot : slots_) { slot.used = false; slot.active = false; }
        out.count = 0;
        out.overflow = 0;
        out.negative_code = 0;
        out.layout = 0;
        if (!facts.timely) { out.status = DtcStatus::Timeout; return; }
        if (facts.overflow || !facts.prompt) { out.status = DtcStatus::Error; return; }
        parse_reply(dtc_command(mode), text, true, [&](Line line) {
            switch (line.kind) {
            case Kind::Echo: case Kind::Status: return;
            case Kind::Error:
                if (line.raw == "NO DATA") t_.no_data = true; else t_.error = true;
                return;
            case Kind::Unrecognized: case Kind::Answer: t_.malformed = true; return;
            default: frame(line.raw, out); return;
            }
        });
        for (const auto &slot : slots_) if (slot.used && slot.active) t_.malformed = true;  // a frame is missing
        if (t_.malformed || t_.negative || t_.error) out.status = DtcStatus::Error;
        else if (out.count || out.overflow) out.status = DtcStatus::Ok;
        else if (t_.messages) out.status = DtcStatus::None;
        else if (t_.no_data) out.status = DtcStatus::NoData;
        else out.status = DtcStatus::Error;  // nothing recognisable at all
    }

private:
    struct Slot {
        Header header{};
        bool used = false, active = false;
        std::uint16_t expected = 0, got = 0;
        std::uint8_t next_sn = 0;
        std::array<std::uint8_t, max_message> buf{};
    };
    struct Tally { bool malformed = false, negative = false, error = false, no_data = false; unsigned messages = 0; };

    Slot *slot_for(const Header &h) {
        for (auto &slot : slots_) if (slot.used && slot.header == h) return &slot;
        for (auto &slot : slots_) {
            if (slot.used) continue;
            slot.used = true; slot.active = false; slot.header = h; slot.expected = slot.got = 0;
            return &slot;
        }
        return nullptr;
    }

    void frame(View raw, DtcRead &out) {
        if (!headers_) { t_.malformed = true; return; }
        View rest = raw;
        Header header;
        bool can = true;
        if (raw.size() > 2 && raw[2] != ' ') {                  // 11-bit CAN: "7E8 ..."
            header = Header::from(raw.substr(0, 3));
            rest.remove_prefix(3);
        } else if (raw.size() > 11 && (raw.substr(0, 6) == "18 DA " || raw.substr(0, 6) == "18 DB ")) {
            header = Header::from(raw.substr(0, 11));           // 29-bit CAN: "18 DA F1 10 ..."
            rest.remove_prefix(11);
        } else if (raw.size() > 8) {                            // three header bytes, data, check byte
            header = Header::from(raw.substr(0, 8));
            rest.remove_prefix(8);
            can = false;
        } else { t_.malformed = true; return; }
        if (!rest.empty() && rest.front() == ' ') rest.remove_prefix(1);
        std::array<std::uint8_t, 16> b{};
        std::size_t n = 0;
        while (!rest.empty()) {
            const auto token = pop(rest);
            if (token.size() != 2 || n == b.size() || hex(token) < 0) { t_.malformed = true; return; }
            b[n++] = static_cast<std::uint8_t>(hex(token));
        }
        if (!can) {
            if (n < 2) { t_.malformed = true; return; }
            message(header, b.data(), n - 1, false, out);       // the last byte is the check byte
            return;
        }
        if (n < 1 || n > 8) { t_.malformed = true; return; }
        Slot *slot = slot_for(header);
        if (!slot) { t_.malformed = true; return; }             // more responders than the workspace holds
        const unsigned type = b[0] >> 4;
        if (type == 0) {                                        // single frame
            const std::size_t len = b[0] & 15u;
            if (slot->active) { t_.malformed = true; slot->active = false; }
            if (len < 1 || len > 7 || n - 1 < len) { t_.malformed = true; return; }
            message(header, b.data() + 1, len, true, out);
        } else if (type == 1) {                                 // first frame
            const std::size_t len = (b[0] & 15u) * 256u + b[1];
            if (slot->active) t_.malformed = true;              // the previous message never finished
            slot->active = false;
            if (n != 8 || len < 8 || len > max_message) { t_.malformed = true; return; }
            std::copy_n(b.begin() + 2, 6, slot->buf.begin());
            slot->expected = static_cast<std::uint16_t>(len);
            slot->got = 6;
            slot->next_sn = 1;
            slot->active = true;
        } else if (type == 2) {                                 // consecutive frame
            if (!slot->active || (b[0] & 15u) != slot->next_sn) {
                t_.malformed = true;                            // no first frame, or a frame is out of order
                slot->active = false;
                return;
            }
            const std::size_t count = n - 1, remaining = std::size_t(slot->expected - slot->got);
            const bool length_ok = remaining > 7 ? count == 7 : (count == remaining || count == 7);
            if (!length_ok) { t_.malformed = true; slot->active = false; return; }
            const std::size_t take = std::min(count, remaining);
            std::copy_n(b.begin() + 1, take, slot->buf.begin() + slot->got);
            slot->got = static_cast<std::uint16_t>(slot->got + take);
            slot->next_sn = (slot->next_sn + 1) & 15u;
            if (slot->got == slot->expected) {
                slot->active = false;
                message(header, slot->buf.data(), slot->expected, true, out);
            }
        } else {
            t_.malformed = true;                                // flow control is the adapter's job; reserved
        }
    }

    void message(const Header &header, const std::uint8_t *d, std::size_t n, bool can, DtcRead &out) {
        if (n < 1) { t_.malformed = true; return; }
        if (d[0] == 0x7F) {                                     // negative response: service, code
            if (n >= 3 && d[1] == dtc_service(mode_)) { t_.negative = true; out.negative_code = d[2]; }
            else t_.malformed = true;
            return;
        }
        if (d[0] != dtc_service(mode_) + 0x40) { t_.malformed = true; return; }
        ++d; --n;
        if (can && n >= 1) {
            const std::size_t codes = d[0];
            bool padding_zero = 1 + 2 * codes <= n;
            for (std::size_t i = 1 + 2 * codes; padding_zero && i < n; ++i) padding_zero = d[i] == 0;
            if (padding_zero) {                                 // count layout
                for (std::size_t i = 0; i < codes; ++i) out.add(d[1 + 2 * i], d[2 + 2 * i], header);
                out.layout = 1;
                ++t_.messages;
                return;
            }
        }
        if (n == 0 || n % 2) { t_.malformed = true; return; }  // neither layout fits
        for (std::size_t i = 0; i < n; i += 2) out.add(d[i], d[i + 1], header);
        out.layout = 2;
        ++t_.messages;
    }

    DtcMode mode_ = DtcMode::Stored;
    bool headers_ = true;
    Tally t_{};
    std::array<Slot, responders> slots_{};
};

// The latest read of each mode on the current link. A failed re-read replaces the list, so outdated codes are
// never shown as current. The store never invents a state: an unread mode is NotRead.
class DtcStore {
public:
    static constexpr std::uint64_t default_stale_ms = 180000;  // 3 x the default 60 s read interval
    // Start a link (0: no link). Everything from another link is cleared and rejected.
    void begin_link(std::uint64_t link) {
        link_ = link;
        for (std::size_t i = 0; i < lists_.size(); ++i) lists_[i].reset(static_cast<DtcMode>(i), 0, 0);
    }
    bool apply(const DtcRead &read, std::uint64_t now) {
        const auto index = static_cast<std::size_t>(read.mode);
        if (!link_ || read.link != link_ || index >= lists_.size() || read.read_ms > now ||
            read.status == DtcStatus::NotRead) return false;
        auto &list = lists_[index];
        if (list.status != DtcStatus::NotRead && read.read_ms < list.read_ms) return false;
        list = read;
        return true;
    }
    const DtcRead &list(DtcMode mode) const { return lists_.at(static_cast<std::size_t>(mode)); }
    // Older than stale_ms: the list is no longer current, whatever its status says.
    bool stale(DtcMode mode, std::uint64_t now, std::uint64_t stale_ms) const {
        const auto &l = list(mode);
        return l.status != DtcStatus::NotRead && (now < l.read_ms || now - l.read_ms >= stale_ms);
    }
    std::uint64_t link() const { return link_; }
private:
    std::array<DtcRead, dtc_mode_count> lists_{};
    std::uint64_t link_ = 0;
};

// "mode=03 name=stored status=ok link=1 t=1234 n=2 overflow=0 codes=P0133,C0123". Returns the length written.
inline std::size_t format_dtc(const DtcRead &read, char *out, std::size_t size) {
    if (!size) return 0;
    int n = std::snprintf(out, size, "mode=%.*s name=%.*s status=%.*s link=%llu t=%llu n=%u overflow=%u layout=%u nrc=%02X codes=",
                          int(dtc_command(read.mode).size()), dtc_command(read.mode).data(),
                          int(name(read.mode).size()), name(read.mode).data(),
                          int(name(read.status).size()), name(read.status).data(),
                          static_cast<unsigned long long>(read.link), static_cast<unsigned long long>(read.read_ms),
                          unsigned(read.count), unsigned(read.overflow), unsigned(read.layout), unsigned(read.negative_code));
    std::size_t used = n < 0 ? 0 : std::min<std::size_t>(std::size_t(n), size - 1);
    if (!read.count && used + 1 < size) { out[used++] = '-'; }
    for (unsigned i = 0; i < read.count && used + 7 < size; ++i) {
        if (i) out[used++] = ',';
        for (char c : read.codes[i].text) if (c) out[used++] = c;
    }
    out[used] = '\0';
    return used;
}
} // namespace mfd::obd
