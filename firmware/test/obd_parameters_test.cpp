// Tests for the all-PID runtime model (obd_parameters.hpp): decoding against the shared vectors and the measured
// Interceptor payloads, bitfield and enumerated PIDs, reply grading, the store's quality and staleness rules and
// the log text. Vectors marked SYNTHETIC are made up to exercise a layout. Everything else comes from
// tools/obd/values.tsv or tools/obd/reconstructed-64.tsv. Run from the repository root.
#include "mfd/obd_parameters.hpp"
#include <cassert>
#include <cmath>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>
using namespace mfd;
using namespace mfd::obd;

namespace {
std::vector<std::uint8_t> bytes_of(const std::string &text) {  // "19 58" or "1958"
    std::vector<std::uint8_t> out;
    std::string digits;
    for (char c : text) if (c != ' ') digits += c;
    for (size_t i = 0; i + 1 < digits.size(); i += 2) out.push_back(std::uint8_t(std::stoi(digits.substr(i, 2), nullptr, 16)));
    return out;
}
std::vector<std::vector<std::string>> table(const char *path) {
    std::ifstream in(path);
    assert(in);
    std::vector<std::vector<std::string>> rows;
    std::string row;
    while (std::getline(in, row)) {
        if (!row.empty() && row.back() == '\r') row.pop_back();
        std::istringstream fields(row);
        std::vector<std::string> cells;
        for (std::string cell; std::getline(fields, cell, '\t');) cells.push_back(cell);
        rows.push_back(cells);
    }
    return rows;
}
// One CAN single-frame reply as the adapter prints it with headers on.
std::string frame(const std::string &header, const std::string &cmd, const std::string &payload_hex) {
    const auto data = bytes_of(cmd.substr(0, 2) == "01" ? "41" + cmd.substr(2) + payload_hex : payload_hex);
    char pci[4];
    std::snprintf(pci, sizeof pci, "%02X", unsigned(data.size()));
    std::string out = header + " " + pci;
    for (auto b : data) { char t[4]; std::snprintf(t, sizeof t, " %02X", unsigned(b)); out += t; }
    return out;
}
Support bike_support() {  // the bitmaps measured on the motorcycle: B7BEC011, 80000001, 00000010
    Support s;
    assert(s.record(Header::from("7E8"), 0x00, "B7 BE C0 11") && s.record(Header::from("7E8"), 0x20, "80 00 00 01") &&
           s.record(Header::from("7E8"), 0x40, "00 00 00 10"));
    return s;
}
std::unique_ptr<Fields> decode(unsigned pid, const std::string &payload, size_t *count = nullptr) {
    auto fields = std::make_unique<Fields>();
    const auto raw = bytes_of(payload);
    const auto n = decode_fields(pid, raw.data(), raw.size(), *fields);
    if (count) *count = n;
    return fields;
}

void test_table() {
    std::map<unsigned, int> seen;
    for (const auto &def : param_defs) {
        assert(++seen[def.pid] == 1 && def.min_len >= 1 && def.min_len <= def.max_len && def.max_len <= max_raw);
        char cmd[5];
        std::snprintf(cmd, sizeof cmd, "01%02X", unsigned(def.pid));
        assert(request(cmd));  // every decodable PID is on the allowlist
        assert(find_param(def.pid) == &def);
        // The shortest valid payload decodes (all zero bytes). Anything shorter or longer is refused.
        std::vector<std::uint8_t> raw(def.min_len, 0);
        Fields f;
        assert(decode_fields(def.pid, raw.data(), raw.size(), f) > 0);
        raw.assign(def.max_len + 1u, 0);
        assert(decode_fields(def.pid, raw.data(), raw.size(), f) == 0);
        if (def.min_len > 1) assert(decode_fields(def.pid, raw.data(), def.min_len - 1u, f) == 0);
    }
    assert(!find_param(0x00) && !find_param(0x20) && !find_param(0x02) && !find_param(0x5D));
    Fields f;
    const std::uint8_t zero[2] = {};
    assert(decode_fields(0x02, zero, 1, f) == 0);  // freeze-frame DTC PID: unknown here
    // Every PID the bike advertises has a definition, so none is dropped. (Decoded from its measured bitmaps.)
    const auto s = bike_support();
    for (unsigned pid : {0x01u, 0x03u, 0x04u, 0x06u, 0x07u, 0x08u, 0x09u, 0x0Bu, 0x0Cu, 0x0Du, 0x0Eu, 0x0Fu, 0x11u,
                         0x12u, 0x1Cu, 0x21u, 0x5Cu})
        assert(s.supports(pid) == true && find_param(pid));
}

void test_shared_vectors() {
    unsigned rows = 0;
    for (const auto &row : table("tools/obd/values.tsv")) {
        assert(row.size() == 4);
        const unsigned pid = unsigned(std::stoi(row[0].substr(2), nullptr, 16));
        size_t n = 0;
        const auto f = decode(pid, row[1], &n);
        if (row[2] == "-") { assert(n == 0); ++rows; continue; }
        assert(n == 1 && std::fabs((*f)[0].value - std::stod(row[2])) < 1e-9 && (*f)[0].unit == row[3] &&
               (*f)[0].name == find_param(pid)->name && (*f)[0].known);
        ++rows;
    }
    assert(rows == table("tools/obd/values.tsv").size() && rows > 30);
}

// Payloads measured on the motorcycle (tools/obd/reconstructed-64.tsv), decoded values as in
// docs/verification/obd/vgate-bench.md. Each also goes through the reply grader and the store.
void test_measured_payloads() {
    struct Row { const char *cmd; double value[3]; const char *unit; };  // key-on, idle-1, idle-2
    const Row rows[] = {{"010C", {0, 1622, 1648.25}, "rpm"}, {"015C", {17, 19, 28}, "degC"}, {"010F", {18, 18, 18}, "degC"},
                        {"010B", {100, 62, 63}, "kPa"}, {"0111", {16.1, 15.7, 15.7}, "%"}, {"0104", {0, 23.5, 22.4}, "%"},
                        {"010E", {0, 21, 20}, "deg before TDC"}, {"0106", {0, 0, -4.7}, "%"}, {"0107", {0.8, 0.8, 0.8}, "%"},
                        {"010D", {0, 0, 0}, "km/h"}};
    const auto capture = table("tools/obd/reconstructed-64.tsv");
    assert(capture.size() > 10 && capture[0].size() == 4);
    const auto support = bike_support();
    for (size_t run = 0; run < 3; ++run) {
        auto store = std::make_unique<ParameterStore>();
        store->begin_link(7);
        for (const auto &row : rows) {
            std::string payload;
            for (const auto &c : capture) if (c[0] == row.cmd) payload = c[run + 1];
            assert(!payload.empty());
            const auto text = frame("7E8", row.cmd, payload);
            const auto reply = evaluate_parameter(row.cmd, text, true, {true, true, false}, support);
            assert(reply.outcome == Outcome::Ok && reply.have && reply.valid);
            ParameterEvent event;
            event.pid = std::uint8_t(request_pid(row.cmd));
            event.quality = Quality::Valid;
            event.link = 7;
            event.acquired_ms = 1000;
            event.raw_len = reply.raw_len;
            event.raw = reply.raw;
            assert(store->apply(event, 1000));
            const auto *entry = store->find(event.pid);
            assert(entry && store->quality(*entry, 1000) == Quality::Valid && entry->field_count == 1);
            assert(std::fabs(entry->fields[0].value - row.value[run]) < 0.05 && entry->fields[0].unit == row.unit);
            assert(entry->raw_len == bytes_of(payload).size() && entry->link == 7);  // raw bytes kept
        }
    }
}

void test_bitfields() {
    size_t n = 0;
    // 0101 monitor status (SYNTHETIC payloads). A = 0x83: MIL on, 3 stored codes.
    auto f = decode(0x01, "83 07 A5 65", &n);
    assert(n == 7 && (*f)[0].name == "mil" && (*f)[0].value == 1 && (*f)[0].label == "on" &&
           (*f)[1].name == "dtc_count" && (*f)[1].value == 3 && (*f)[1].unit == "count" &&
           (*f)[2].value == 0 && (*f)[2].label == "spark" && (*f)[3].value == 7 && (*f)[4].value == 0 &&
           (*f)[5].value == 0xA5 && (*f)[6].value == 0x65);
    f = decode(0x01, "00 78 00 00", &n);  // MIL off, no codes, compression ignition, all three tests incomplete
    assert((*f)[0].value == 0 && (*f)[0].label == "off" && (*f)[1].value == 0 && (*f)[2].value == 1 &&
           (*f)[2].label == "compression" && (*f)[3].value == 0 && (*f)[4].value == 7);
    f = decode(0x01, "7F 00 00 00", &n);  // 127 codes: the MIL bit is not part of the count
    assert((*f)[0].value == 0 && (*f)[1].value == 127);
    // 0103 fuel system status: one-hot codes (SYNTHETIC payloads); other values stay raw and unknown.
    struct Fuel { const char *payload; double a, b; const char *a_label; bool a_known; };
    for (auto c : {Fuel{"01 00", 1, 0, "open loop, insufficient engine temperature", true},
                   Fuel{"02 00", 2, 0, "closed loop, using oxygen sensor feedback", true},
                   Fuel{"04 00", 4, 0, "open loop, engine load or fuel cut", true},
                   Fuel{"08 00", 8, 0, "open loop, system failure", true},
                   Fuel{"10 00", 16, 0, "closed loop, feedback system fault", true},
                   Fuel{"00 00", 0, 0, "off", true}, Fuel{"03 00", 3, 0, "", false}, Fuel{"20 00", 32, 0, "", false},
                   Fuel{"FF 00", 255, 0, "", false}}) {
        f = decode(0x03, c.payload, &n);
        assert(n == 2 && (*f)[0].name == "fuel_system_1_status" && (*f)[0].value == c.a && (*f)[0].label == c.a_label &&
               (*f)[0].known == c.a_known && (*f)[1].name == "fuel_system_2_status" && (*f)[1].value == c.b &&
               (*f)[1].label == "off");
    }
    f = decode(0x03, "02 05", &n);
    assert((*f)[1].value == 5 && !(*f)[1].known && (*f)[1].label.empty());
    // 0112 secondary air status
    for (auto c : {std::pair<const char *, bool>{"01", true}, {"02", true}, {"04", true}, {"08", true}, {"00", false},
                   {"03", false}, {"10", false}, {"80", false}}) {
        f = decode(0x12, c.first, &n);
        assert(n == 1 && (*f)[0].known == c.second && (*f)[0].label.empty() != c.second);
    }
    // 011C OBD standard: 1 to 13 are named; reserved or unlisted values stay raw.
    f = decode(0x1C, "06", &n);
    assert(n == 1 && (*f)[0].value == 6 && (*f)[0].label == "EOBD (Europe)" && (*f)[0].known);
    for (unsigned v = 1; v <= 13; ++v) { char p[4]; std::snprintf(p, sizeof p, "%02X", v); assert(decode(0x1C, p)->at(0).known); }
    for (const char *p : {"00", "0E", "10", "11", "FA", "FB", "FF"}) {
        f = decode(0x1C, p, &n);
        assert(n == 1 && !(*f)[0].known && (*f)[0].label.empty() && (*f)[0].unit == "code");
    }
    // Lengths are strict for coded PIDs.
    for (auto c : {std::pair<unsigned, const char *>{0x01, "00 00 00"}, {0x01, "00 00 00 00 00"}, {0x03, "00"},
                   {0x03, "00 00 00"}, {0x12, ""}, {0x12, "01 01"}, {0x1C, "06 00"}, {0x21, "00"}, {0x21, "00 00 00"}}) {
        decode(c.first, c.second, &n);
        assert(n == 0);
    }
}

void test_reply_grading() {
    const auto support = bike_support();
    auto grade = [&](const char *cmd, const std::string &text, ReplyFacts facts = {true, true, false}) {
        return evaluate_parameter(cmd, text, true, facts, support);
    };
    // Coded PIDs are accepted by the grader although obd::decode() does not know them.
    auto r = grade("0101", frame("7E8", "0101", "83 07 A5 65"));
    assert(r.outcome == Outcome::Ok && r.have && r.raw_len == 4 && r.raw[0] == 0x83 && r.raw[3] == 0x65);
    assert(grade("0112", frame("7E8", "0112", "01")).raw_len == 1);
    // Wrong payload lengths are malformed. Only the advertising responder counts.
    assert(grade("0101", frame("7E8", "0101", "83 07 A5")).outcome == Outcome::Malformed);
    assert(grade("0112", frame("7E8", "0112", "01 02")).outcome == Outcome::Malformed);
    r = grade("010C", frame("7E9", "010C", "19 58"));  // 7E9 never advertised anything
    assert(!r.have && r.outcome == Outcome::Malformed);
    r = grade("010C", frame("7E9", "010C", "00 00") + "\r" + frame("7E8", "010C", "19 58"));
    assert(r.outcome == Outcome::Ok && r.raw[0] == 0x19);
    // NO DATA, errors, negative, echo and status lines.
    assert(grade("010C", "NO DATA").outcome == Outcome::NoData && !grade("010C", "NO DATA").have);
    assert(grade("010C", "CAN ERROR").outcome == Outcome::Error);
    assert(grade("010C", "7E8 03 7F 01 12").outcome == Outcome::Malformed);
    assert(grade("010C", "").outcome == Outcome::Empty);
    assert(grade("010C", "010C\rSEARCHING...\r" + frame("7E8", "010C", "19 58")).outcome == Outcome::Ok);
    // A late or overflowed reply never yields a value.
    r = grade("010C", frame("7E8", "010C", "19 58"), {true, false, false});
    assert(r.outcome == Outcome::Timeout && !r.have && !r.valid);
    assert(grade("010C", frame("7E8", "010C", "19 58"), {true, true, true}).outcome == Outcome::Malformed);
    // Two responders that advertise the PID and disagree: no value.
    Support two = bike_support();
    assert(two.record(Header::from("7E9"), 0x00, "B7 BE C0 11"));
    r = evaluate_parameter("010C", frame("7E8", "010C", "19 58") + "\r" + frame("7E9", "010C", "19 59"), true,
                           {true, true, false}, two);
    assert(r.outcome == Outcome::Malformed && !r.have);
    r = evaluate_parameter("010C", frame("7E8", "010C", "19 58") + "\r" + frame("7E9", "010C", "19 58"), true,
                           {true, true, false}, two);
    assert(r.outcome == Outcome::Ok && r.have);
    // Not a PID the table knows.
    assert(grade("0102", frame("7E8", "0102", "00")).outcome == Outcome::Malformed);
}

ParameterEvent make(unsigned pid, Quality q, std::uint64_t link, std::uint64_t at, const std::string &payload = "") {
    ParameterEvent e;
    e.pid = std::uint8_t(pid);
    e.quality = q;
    e.link = link;
    e.acquired_ms = at;
    const auto raw = bytes_of(payload);
    e.raw_len = std::uint8_t(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) e.raw[i] = raw[i];
    return e;
}

void test_store_rules() {
    auto store = std::make_unique<ParameterStore>();
    for (size_t i = 0; i < store->size(); ++i) assert(store->at(i).quality == Quality::Missing);
    assert(!store->apply(make(0x0C, Quality::Valid, 1, 10, "19 58"), 10));  // no link yet
    store->begin_link(1);
    assert(!store->apply(make(0x0C, Quality::Valid, 2, 10, "19 58"), 10));  // another link
    assert(!store->apply(make(0x0C, Quality::Valid, 1, 20, "19 58"), 10));  // from the future
    assert(!store->apply(make(0x02, Quality::Valid, 1, 10, "19 58"), 10));  // unknown PID
    assert(!store->apply(make(0x0C, Quality::Valid, 1, 10, "19"), 10));     // wrong length
    assert(!store->apply(make(0x0C, Quality::Stale, 1, 10, "19 58"), 10) &&
           !store->apply(make(0x0C, Quality::Missing, 1, 10), 10) &&
           !store->apply(make(0x0C, Quality::Simulated, 1, 10, "19 58"), 10));
    assert(store->find(0x0C)->quality == Quality::Missing);
    // Valid, then a failed poll inside the stale window: the value stays (as Telemetry does).
    assert(store->apply(make(0x0C, Quality::Valid, 1, 1000, "19 58"), 1000));
    assert(store->apply(make(0x0C, Quality::Error, 1, 2000), 2000));
    const auto *rpm = store->find(0x0C);
    assert(rpm->quality == Quality::Valid && rpm->fields[0].value == 1622 && rpm->acquired_ms == 1000);
    // Out-of-order older event is rejected.
    assert(!store->apply(make(0x0C, Quality::Valid, 1, 900, "00 00"), 2000));
    // Staleness at 3 s for a 1 s tier: the boundary.
    assert(store->quality(*rpm, 3999) == Quality::Valid && store->quality(*rpm, 4000) == Quality::Stale);
    assert(rpm->raw_len == 2 && rpm->fields[0].value == 1622);  // kept for diagnosis, but quality says Stale
    // With no fresh value an Error is stored, and it ages to Stale as well.
    assert(store->apply(make(0x0C, Quality::Error, 1, 5000), 5000));
    assert(rpm->quality == Quality::Error && rpm->raw_len == 0 && rpm->field_count == 0);
    assert(store->quality(*rpm, 7999) == Quality::Error && store->quality(*rpm, 8000) == Quality::Stale);
    assert(store->apply(make(0x0C, Quality::Valid, 1, 8000, "00 00"), 8000) && rpm->fields[0].value == 0 &&
           store->quality(*rpm, 8000) == Quality::Valid);  // a valid zero is a value
    // Unsupported never ages and replaces any value. A later Valid replaces it.
    assert(store->apply(make(0x42, Quality::Unsupported, 1, 100), 100));
    assert(store->quality(*store->find(0x42), 100000000) == Quality::Unsupported);
    assert(store->apply(make(0x42, Quality::Valid, 1, 200, "30 39"), 200) &&
           store->find(0x42)->fields[0].value == 12.345);
    // A new link clears everything and rejects the old link's events.
    store->begin_link(2);
    assert(store->find(0x0C)->quality == Quality::Missing && store->find(0x42)->quality == Quality::Missing &&
           store->find(0x0C)->raw_len == 0 && store->link() == 2);
    assert(!store->apply(make(0x0C, Quality::Valid, 1, 300, "19 58"), 300));
    store->begin_link(0);
    assert(!store->apply(make(0x0C, Quality::Valid, 0, 300, "19 58"), 300));
}

void test_staleness_per_tier() {
    auto store = std::make_unique<ParameterStore>();
    store->begin_link(1);
    struct Case { unsigned pid; const char *payload; std::uint64_t stale_ms; };
    // Priority: 3 s. Medium (polled every 3 s, which since #127 includes 0103, 0106 and 0108): 9 s. Slow: 30 s. Once per link and every 60 s: 180 s.
    // Status (0101, every 5 s, bike status on the face): 15 s. The floor is 3 s.
    for (auto c : {Case{0x0C, "00 00", 3000}, Case{0x5C, "50", 3000}, Case{0x0F, "50", 3000}, Case{0x0B, "50", 9000},
                   Case{0x11, "50", 9000}, Case{0x42, "30 39", 9000}, Case{0x07, "80", 30000}, Case{0x09, "80", 30000}, Case{0x06, "80", 9000},
                   Case{0x08, "80", 9000},
                   Case{0x1F, "00 10", 30000}, Case{0x2F, "80", 30000}, Case{0x01, "00 00 00 00", 15000},
                   Case{0x03, "01 00", 9000}, Case{0x12, "01", 180000}, Case{0x1C, "06", 180000},
                   Case{0x21, "00 0A", 180000}}) {
        assert(store->apply(make(c.pid, Quality::Valid, 1, 1000, c.payload), 1000));
        const auto *e = store->find(c.pid);
        assert(store->stale_after_ms(*e->def) == c.stale_ms);
        assert(store->quality(*e, 1000 + c.stale_ms - 1) == Quality::Valid);
        assert(store->quality(*e, 1000 + c.stale_ms) == Quality::Stale);
        assert(store->quality(*e, 500) == Quality::Stale);  // a clock that ran backwards is never "fresh"
    }
    // Configurable: factor, tier intervals and the floor.
    ParameterConfig cfg;
    cfg.interval_ms = {250, 500, 20000, 120000, 700};
    cfg.stale_factor = 4;
    cfg.min_stale_ms = 1000;
    auto custom = std::make_unique<ParameterStore>(cfg);
    assert(custom->stale_after_ms(*find_param(0x0C)) == 1000 && custom->stale_after_ms(*find_param(0x0B)) == 2000 &&
           custom->stale_after_ms(*find_param(0x07)) == 80000 && custom->stale_after_ms(*find_param(0x01)) == 2800 &&
           custom->stale_after_ms(*find_param(0x12)) == 480000);
    cfg.min_stale_ms = 3000;
    assert(ParameterStore(cfg).stale_after_ms(*find_param(0x0C)) == 3000);
}

void test_text() {
    auto store = std::make_unique<ParameterStore>();
    store->begin_link(5);
    char text[300];
    auto line = [&](unsigned pid, std::uint64_t now) {
        const auto n = format_parameter(*store, *store->find(pid), now, text, sizeof text);
        assert(n == std::string(text).size());
        return std::string(text);
    };
    assert(line(0x0C, 10).find("q=missing") != std::string::npos && line(0x0C, 10).find("raw=-") != std::string::npos);
    assert(store->apply(make(0x0C, Quality::Valid, 5, 1000, "19 58"), 1000));
    auto l = line(0x0C, 1120);
    assert(l == "pid=010C name=engine_rpm q=valid link=5 t=1000 age=120 raw=1958 engine_rpm=1622rpm");
    assert(line(0x0C, 4000).find("q=stale") != std::string::npos && line(0x0C, 4000).find("engine_rpm=") == std::string::npos);
    assert(store->apply(make(0x1C, Quality::Valid, 5, 1000, "FF"), 1000));
    assert(line(0x1C, 1000).find("obd_standard=255code(unknown)") != std::string::npos);
    assert(store->apply(make(0x01, Quality::Valid, 5, 1000, "83 07 A5 65"), 1000));
    l = line(0x01, 1000);
    assert(l.find("mil=1flag(on)") != std::string::npos && l.find("dtc_count=3count") != std::string::npos &&
           l.find("raw=8307A565") != std::string::npos);
    assert(store->apply(make(0x06, Quality::Valid, 5, 1000, "88 00"), 1000));
    assert(line(0x06, 1000).find("raw=8800 short_term_fuel_trim_bank1=6.2%") != std::string::npos);
    char tiny[16];
    assert(format_parameter(*store, *store->find(0x01), 1000, tiny, sizeof tiny) < sizeof tiny);
    assert(format_parameter(*store, *store->find(0x01), 1000, tiny, 0) == 0);
}
} // namespace

int main() {
    test_table();
    test_shared_vectors();
    test_measured_payloads();
    test_bitfields();
    test_reply_grading();
    test_store_rules();
    test_staleness_per_tier();
    test_text();
    std::cout << "OBD parameter model assertions passed\n";
}
