#pragma once
// Read-only Mode 09 (vehicle information) requests: 0900 (supported PIDs 01-20), 0904 (calibration ID, CALID)
// and 0906 (calibration verification number, CVN), per SAE J1979 / ISO 15031-5. Pure logic, no I/O or allocation.
// These three are the only Mode 09 requests that exist in this firmware. 0902 (VIN) and every other Mode 09 PID
// are never requested: the VIN is a private identifier and stays out of the logs (ADR in issue #127).
//
// What is documented and what is not. The reply layouts below are the J1979 ones. No Mode 09 reply from this
// ECU (Bosch ME17.9.71, responder 7E8) had been captured when this was written, so whether it answers at all,
// whether it sends the "number of data items" (NODI) byte, and how long the CALID is, are unknown. The parser
// therefore keeps the raw bytes of every reply and records which layout (if any) fit:
//   * 0900: "49 00" and four bitmap bytes. PID 01 is the most significant bit of the first byte.
//   * 0904: "49 04", then NODI (one byte, n), then n items of 16 ASCII bytes, zero padded (layout 1). A reply
//     that is a whole number of 16-byte items with no NODI byte is also accepted (layout 2).
//   * 0906: "49 06", then NODI (n), then n items of 4 bytes (layout 1), or bare 4-byte items (layout 2).
// Anything else (wrong length, other service, out-of-order frames) is an error that still carries the raw bytes.
// The two layouts cannot be confused: 1+16n and 1+4n are never a multiple of 16 or 4.
//
// Transport. Replies are read with headers on (ATH1): ISO 15765-4 CAN, 11-bit ("7E8 ...") or 29-bit
// ("18 DA F1 10 ..."). A reply is a single frame ("7E8 06 49 00 ...") or a first frame "7E8 10 LL ..." followed by
// consecutive frames "7E8 21 ...", "7E8 22 ...". The adapter sends the flow-control frame itself and does not
// print it. Reassembly is per responder header, bounded and checks the length, the sequence numbers and each
// frame's data length, the same rules as the trouble-code reader (obd_dtc.hpp). Non-CAN framing and the
// headers-off numbered-line format are not supported and read as errors.
#include "mfd/obd_decision.hpp"
#include <cstdio>

namespace mfd::obd {

enum class Mode09Pid : std::uint8_t { Supported, CalibrationId, Cvn };
inline constexpr unsigned mode09_count = 3;
inline View mode09_command(Mode09Pid pid) {  // the wire_requests entries without the CR
    constexpr View names[] = {"0900", "0904", "0906"};
    return names[static_cast<unsigned>(pid)];
}
inline std::uint8_t mode09_pid(Mode09Pid pid) {
    constexpr std::uint8_t pids[] = {0x00, 0x04, 0x06};
    return pids[static_cast<unsigned>(pid)];
}
inline View name(Mode09Pid pid) {
    constexpr View names[] = {"supported", "calibration_id", "cvn"};
    return names[static_cast<unsigned>(pid)];
}
// Bytes per data item of a PID (0 for the bitmap).
inline unsigned mode09_item_size(Mode09Pid pid) { return pid == Mode09Pid::CalibrationId ? 16 : pid == Mode09Pid::Cvn ? 4 : 0; }

// Ok: a reply that fit a layout. NoData: the adapter printed NO DATA. Negative: the ECU refused the request.
// Error: malformed, incomplete or otherwise unusable reply (raw bytes kept if any arrived). Timeout: no prompt in time.
enum class Mode09Status : std::uint8_t { NotRead, Ok, NoData, Negative, Error, Timeout };
inline View name(Mode09Status status) {
    constexpr View names[] = {"not_read", "ok", "no_data", "negative", "error", "timeout"};
    return names[static_cast<unsigned>(status)];
}

struct Mode09Read {
    static constexpr std::size_t capacity = 72;  // NODI plus four CALID items, with room to spare
    Mode09Pid pid = Mode09Pid::Supported;
    Mode09Status status = Mode09Status::NotRead;
    std::uint64_t link = 0;
    std::uint64_t read_ms = 0;
    std::uint8_t negative_code = 0;  // the negative-response code, 0 if none
    // Which layout the reply fit: 0 none, 1 NODI byte then items, 2 bare items, 3 the four bitmap bytes.
    std::uint8_t layout = 0;
    std::uint8_t items = 0;
    std::uint8_t responders = 0;     // responders that sent a complete message. Only the first one's bytes are kept.
    std::uint8_t length = 0;         // bytes in `data`
    bool truncated = false;          // the payload was longer than `capacity`
    Header responder{};
    std::array<std::uint8_t, capacity> data{};  // the payload after the service byte and the PID byte
    void reset(Mode09Pid p, std::uint64_t l, std::uint64_t at) {
        pid = p; status = Mode09Status::NotRead; link = l; read_ms = at; negative_code = 0; layout = 0; items = 0;
        responders = 0; length = 0; truncated = false; responder = Header{}; data = {};
    }
};

// Whether 0900's payload advertises a Mode 09 PID (1 to 32). Unknown (no bitmap) is nullopt.
inline std::optional<bool> mode09_advertises(const Mode09Read &bitmap, unsigned pid) {
    if (bitmap.pid != Mode09Pid::Supported || bitmap.status != Mode09Status::Ok || bitmap.length != 4 || pid < 1 || pid > 32)
        return {};
    std::uint32_t bits = 0;
    for (int i = 0; i < 4; ++i) bits = (bits << 8) | bitmap.data[static_cast<std::size_t>(i)];
    return ((bits >> (32 - pid)) & 1u) != 0;
}

// Reassembly workspace for one reply: about 0.4 KB. Keep one per state machine in static storage.
class Mode09Reader {
public:
    static constexpr std::size_t responders = Support::capacity;
    static constexpr std::size_t max_message = 96;  // service, PID and up to 94 payload bytes

    // Grade one reply to the 0900, 0904 or 0906 request. `out` was reset by the caller (link and time are set).
    void parse(Mode09Pid pid, View text, bool headers, ReplyFacts facts, Mode09Read &out) {
        pid_ = pid;
        t_ = {};
        for (auto &slot : slots_) { slot.used = false; slot.active = false; }
        if (!facts.timely) { out.status = Mode09Status::Timeout; return; }
        if (facts.overflow || !facts.prompt || !headers) { out.status = Mode09Status::Error; return; }
        parse_reply(mode09_command(pid), text, true, [&](Line line) {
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
        if (t_.negative) out.status = Mode09Status::Negative;
        else if (t_.malformed || t_.error) out.status = Mode09Status::Error;
        else if (out.responders && out.layout) out.status = Mode09Status::Ok;
        else if (out.responders) out.status = Mode09Status::Error;  // a message arrived but no layout fit
        else if (t_.no_data) out.status = Mode09Status::NoData;
        else out.status = Mode09Status::Error;  // nothing recognisable at all
    }

private:
    struct Slot {
        Header header{};
        bool used = false, active = false;
        std::uint16_t expected = 0, got = 0;
        std::uint8_t next_sn = 0;
        std::array<std::uint8_t, max_message> buf{};
    };
    struct Tally { bool malformed = false, negative = false, error = false, no_data = false; };

    Slot *slot_for(const Header &h) {
        for (auto &slot : slots_) if (slot.used && slot.header == h) return &slot;
        for (auto &slot : slots_) {
            if (slot.used) continue;
            slot.used = true; slot.active = false; slot.header = h; slot.expected = slot.got = 0;
            return &slot;
        }
        return nullptr;
    }

    void frame(View raw, Mode09Read &out) {
        View rest = raw;
        Header header;
        if (raw.size() > 2 && raw[2] != ' ') {                  // 11-bit CAN: "7E8 ..."
            header = Header::from(raw.substr(0, 3));
            rest.remove_prefix(3);
        } else if (raw.size() > 11 && (raw.substr(0, 6) == "18 DA " || raw.substr(0, 6) == "18 DB ")) {
            header = Header::from(raw.substr(0, 11));           // 29-bit CAN: "18 DA F1 10 ..."
            rest.remove_prefix(11);
        } else { t_.malformed = true; return; }                 // not CAN, or not a frame at all
        if (!rest.empty() && rest.front() == ' ') rest.remove_prefix(1);
        std::array<std::uint8_t, 16> b{};
        std::size_t n = 0;
        while (!rest.empty()) {
            const auto token = pop(rest);
            if (token.size() != 2 || n == b.size() || hex(token) < 0) { t_.malformed = true; return; }
            b[n++] = static_cast<std::uint8_t>(hex(token));
        }
        if (n < 1 || n > 8) { t_.malformed = true; return; }
        Slot *slot = slot_for(header);
        if (!slot) { t_.malformed = true; return; }             // more responders than the workspace holds
        const unsigned type = b[0] >> 4;
        if (type == 0) {                                        // single frame
            const std::size_t len = b[0] & 15u;
            if (slot->active) { t_.malformed = true; slot->active = false; }
            if (len < 1 || len > 7 || n - 1 < len) { t_.malformed = true; return; }
            message(header, b.data() + 1, len, out);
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
                message(header, slot->buf.data(), slot->expected, out);
            }
        } else {
            t_.malformed = true;                                // flow control is the adapter's job; reserved
        }
    }

    void message(const Header &header, const std::uint8_t *d, std::size_t n, Mode09Read &out) {
        if (n < 1) { t_.malformed = true; return; }
        if (d[0] == 0x7F) {                                     // negative response: service, code
            if (n >= 3 && d[1] == 0x09) { t_.negative = true; out.negative_code = d[2]; }
            else t_.malformed = true;
            return;
        }
        if (n < 2 || d[0] != 0x49 || d[1] != mode09_pid(pid_)) { t_.malformed = true; return; }
        if (out.responders++) return;                           // keep the first responder's message only
        out.responder = header;
        const std::size_t len = n - 2;
        const std::size_t kept = std::min(len, Mode09Read::capacity);
        std::copy_n(d + 2, kept, out.data.begin());
        out.length = static_cast<std::uint8_t>(kept);
        out.truncated = kept != len;
        if (out.truncated) return;                              // too long to check a layout against
        const unsigned item = mode09_item_size(pid_);
        if (!item) {                                            // 0900: the four bitmap bytes
            if (len == 4) out.layout = 3;
            return;
        }
        if (len >= 1 + item && d[2] >= 1 && len == 1 + std::size_t(d[2]) * item) {
            out.layout = 1;
            out.items = d[2];
        } else if (len >= item && len % item == 0) {
            out.layout = 2;
            out.items = static_cast<std::uint8_t>(len / item);
        }
    }

    Mode09Pid pid_ = Mode09Pid::Supported;
    Tally t_{};
    std::array<Slot, responders> slots_{};
};

// "pid=0904 name=calibration_id status=ok link=1 t=1234 layout=1 items=1 responders=1 hdr=7E8 nrc=00 len=17
// hex=01 .. ascii=...". `ascii` is only written for a CALID: each 16-byte item with trailing zero bytes dropped and
// other non-printable bytes shown as '.', items separated by '|'. The first byte is NODI in layout 1.
// Returns the length written.
inline std::size_t format_mode09(const Mode09Read &read, char *out, std::size_t size) {
    if (!size) return 0;
    const View cmd = mode09_command(read.pid), nm = name(read.pid), st = name(read.status);
    const View hdr = read.responder.size ? read.responder.view() : View("-");
    int n = std::snprintf(out, size,
                          "pid=%.*s name=%.*s status=%.*s link=%llu t=%llu layout=%u items=%u responders=%u hdr=%.*s nrc=%02X len=%u%s hex=",
                          int(cmd.size()), cmd.data(), int(nm.size()), nm.data(), int(st.size()), st.data(),
                          static_cast<unsigned long long>(read.link), static_cast<unsigned long long>(read.read_ms),
                          unsigned(read.layout), unsigned(read.items), unsigned(read.responders), int(hdr.size()), hdr.data(),
                          unsigned(read.negative_code), unsigned(read.length), read.truncated ? " truncated=1" : "");
    std::size_t used = n < 0 ? 0 : std::min<std::size_t>(std::size_t(n), size - 1);
    constexpr char digits[] = "0123456789ABCDEF";
    if (!read.length && used + 1 < size) out[used++] = '-';
    for (unsigned i = 0; i < read.length && used + 3 < size; ++i) {
        if (i) out[used++] = ' ';
        out[used++] = digits[read.data[i] >> 4];
        out[used++] = digits[read.data[i] & 15];
    }
    if (read.pid == Mode09Pid::CalibrationId && read.layout && used + 8 < size) {
        for (const char c : View(" ascii=")) out[used++] = c;
        const std::size_t skip = read.layout == 1 ? 1 : 0;
        for (unsigned item = 0; item < read.items; ++item) {
            const std::size_t begin = skip + item * 16, end = std::min<std::size_t>(begin + 16, read.length);
            std::size_t last = end;
            while (last > begin && read.data[last - 1] == 0) --last;
            if (item && used + 2 < size) out[used++] = '|';
            for (std::size_t i = begin; i < last && used + 2 < size; ++i)
                out[used++] = read.data[i] >= 0x20 && read.data[i] < 0x7F ? static_cast<char>(read.data[i]) : '.';
        }
    }
    out[used] = '\0';
    return used;
}
} // namespace mfd::obd
