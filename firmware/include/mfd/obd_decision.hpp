#pragma once
// Portable decisions over parsed OBD replies: which responder supports a PID, which value a poll yields and
// how a whole reply is graded. Pure logic. No I/O, time source or allocation. Shared by the acquisition state
// machine (obd_acquisition.hpp) and the offline replay tool (simulator/obd_replay.cpp).
#include "mfd/obd.hpp"

namespace mfd::obd {

// Responder header without spaces, for example "7E8" or "18DAF110". Headers off is "-".
struct Header {
    std::array<char,12> text{};
    std::uint8_t size = 0;
    static Header from(View raw) {
        Header h;
        for (char c : raw) {
            if (c == ' ') continue;
            if (h.size == h.text.size()) { h.size = 0; break; }  // not a header this code knows
            h.text[h.size++] = c;
        }
        if (!h.size) { h.text[0] = '-'; h.size = 1; }
        return h;
    }
    View view() const { return View(text.data(), size); }
    bool operator==(const Header &other) const { return view() == other.view(); }
};

// Supported-PID bitmaps per responder. Support is tri-state: true, false (the range was read and the bit is
// clear) or unknown (the range was never read by any responder). Unknown is never treated as supported.
class Support {
public:
    static constexpr std::size_t capacity = 4;
    void reset() { count_ = 0; entries_ = {}; }
    // Returns false for a malformed bitmap or when more than `capacity` responders would be tracked.
    bool record(const Header &header, unsigned base, View data) {
        Entry *entry = find(header);
        if (!entry) {
            if (count_ == capacity) return false;
            entry = &entries_[count_];
            entry->header = header;
            entry->maps.reset();
            ++count_;
            if (!entry->maps.record(base, data)) { --count_; return false; }
            return true;
        }
        return entry->maps.record(base, data);
    }
    // Any responder advertising the PID makes it supported. Otherwise false if some responder read its range.
    std::optional<bool> supports(unsigned pid) const {
        std::optional<bool> result;
        for (std::size_t i = 0; i < count_; ++i) {
            auto s = entries_[i].maps.supports(pid);
            if (s && *s) return true;
            if (s) result = false;
        }
        return result;
    }
    std::optional<bool> supports(const Header &header, unsigned pid) const {
        const Entry *entry = find(header);
        return entry ? entry->maps.supports(pid) : std::optional<bool>{};
    }
    std::size_t size() const { return count_; }
    const Header &header(std::size_t i) const { return entries_.at(i).header; }
    const Bitmaps &bitmaps(std::size_t i) const { return entries_.at(i).maps; }
private:
    struct Entry { Header header; Bitmaps maps; };
    Entry *find(const Header &h) {
        for (std::size_t i = 0; i < count_; ++i) if (entries_[i].header == h) return &entries_[i];
        return nullptr;
    }
    const Entry *find(const Header &h) const {
        for (std::size_t i = 0; i < count_; ++i) if (entries_[i].header == h) return &entries_[i];
        return nullptr;
    }
    std::array<Entry,capacity> entries_{};
    std::size_t count_ = 0;
};

enum class Outcome { Ok, Timeout, NoData, Error, Malformed, Empty };
inline View name(Outcome outcome) {
    constexpr View names[] = {"ok","timeout","no_data","error","malformed","empty"};
    return names[static_cast<unsigned>(outcome)];
}

// What the transport knows about one reply.
struct ReplyFacts {
    bool prompt;    // the ELM '>' prompt arrived
    bool timely;    // ... within the request deadline
    bool overflow;  // the bounded buffer overflowed
};
struct Evaluation {
    Outcome outcome = Outcome::Empty;
    bool valid = false;          // prompt, in time, no overflow: the only replies that count as evidence
    bool acknowledged = false;   // an "OK" answer line
    View answer{};               // last answer line of an AT command
    bool bitmap_ok = false;      // at least one bitmap was decoded and recorded
    bool conflict = false;       // advertising responders gave different values
    std::optional<Value> value;  // the value of a PID poll, only from responders that advertise it
};

inline int request_pid(View cmd) { return cmd.substr(0,2) == "01" ? hex(cmd.substr(2)) : -1; }
inline bool is_bitmap_request(View cmd) { int pid = request_pid(cmd); return pid >= 0 && pid % 32 == 0; }

// Grade one reply. Bitmaps are recorded into `support` and values selected only if the reply is valid, so a
// late or overflowed reply never adds support and never yields a value. `visit(header, kind, value)` is called
// for each valid frame that is negative, malformed or a decoded or undecodable Mode 01 value.
template<class Visit>
inline Evaluation evaluate(View cmd, View text, bool headers, ReplyFacts facts, Support &support, Visit visit) {
    Evaluation r;
    r.valid = facts.prompt && facts.timely && !facts.overflow;
    const int pid = request_pid(cmd);
    const bool bitmap = is_bitmap_request(cmd);
    const bool at = cmd.substr(0,2) == "AT";
    struct Seen { Header header; std::optional<Value> value; };
    std::array<Seen,Support::capacity> seen{};
    std::size_t seen_count = 0;
    bool positive = false, ok = false, error = false, no_data = false, malformed = false;
    auto remember = [&](const Header &h, std::optional<Value> v) {
        for (std::size_t i = 0; i < seen_count; ++i) if (seen[i].header == h) { seen[i].value = v; return; }
        if (seen_count == seen.size()) { malformed = true; return; }
        seen[seen_count++] = Seen{h, v};
    };
    parse_reply(cmd, text, headers, [&](Line line) {
        const Header h = Header::from(line.header);
        if (line.kind == Kind::Answer) { r.answer = line.raw; r.acknowledged |= line.raw == "OK"; }
        if (line.kind == Kind::Error) { error = true; no_data |= line.raw == "NO DATA"; }
        malformed |= line.kind == Kind::Malformed || line.kind == Kind::Negative || line.kind == Kind::Unrecognized;
        if (!r.valid) return;
        if (line.kind == Kind::Negative || line.kind == Kind::Malformed) {
            remember(h, {});
            visit(h, line.kind, std::optional<Value>{});
        }
        if (line.kind != Kind::Ok) return;
        positive = true;
        if (bitmap) {
            if (support.record(h, static_cast<unsigned>(pid), line.payload)) ok = true;
            else malformed = true;
        } else if (pid >= 0) {
            auto v = decode(pid, line.payload);
            remember(h, v);
            if (v) ok = true; else malformed = true;
            visit(h, Kind::Ok, v);
        }
    });
    if (at) ok = r.valid && !error && !r.answer.empty();
    if (!bitmap && pid >= 0) {
        std::optional<Value> selected;
        for (std::size_t i = 0; i < seen_count; ++i) {
            if (!seen[i].value || support.supports(seen[i].header, static_cast<unsigned>(pid)) != true) continue;
            if (selected && selected->number != seen[i].value->number) r.conflict = true;
            selected = seen[i].value;
        }
        if (!r.conflict) r.value = selected;
    }
    r.bitmap_ok = bitmap && ok;
    r.outcome = !facts.timely ? Outcome::Timeout : facts.overflow ? Outcome::Malformed : ok ? Outcome::Ok :
        positive ? Outcome::Malformed : no_data ? Outcome::NoData : error ? Outcome::Error :
        malformed ? Outcome::Malformed : Outcome::Empty;
    return r;
}
inline Evaluation evaluate(View cmd, View text, bool headers, ReplyFacts facts, Support &support) {
    return evaluate(cmd, text, headers, facts, support,
                    [](const Header &, Kind, const std::optional<Value> &) {});
}
} // namespace mfd::obd
