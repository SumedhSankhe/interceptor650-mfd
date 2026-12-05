// Host tests for the read-only UDS 0x22 scanner (#130): the request allowlist (forbidden services refused), reply
// parsing, the scan plan, the checksummed log records, the NVS progress record, the rate tuner and the session state
// machine against a scripted fake ECU (power cut, ignition off, resume, unsupported service).
// Every reply here is SYNTHETIC test data. None of it is an identifier or value from the motorcycle.
// Run from the repository root; see .github/workflows/host.yml.
#include "mfd/uds_session.hpp"
#include <cassert>
#include <cstdio>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>
using namespace mfd::uds;

namespace {
int checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); std::exit(1); } } while (0)

std::string hex2(unsigned v) { char b[4]; std::snprintf(b, sizeof b, "%02X", v); return b; }
// One ISO 15765-2 message from `header` as the adapter prints it with headers and spaces on (single or multi-frame).
std::string iso_tp(const std::string &header, const std::vector<unsigned> &msg) {
    std::string out;
    if (msg.size() <= 7) {
        out = header + " " + hex2(unsigned(msg.size()));
        for (auto b : msg) out += " " + hex2(b);
        for (size_t i = msg.size(); i < 7; ++i) out += " 00";
        return out + "\r";
    }
    out = header + " " + hex2(0x10 | unsigned(msg.size() >> 8)) + " " + hex2(unsigned(msg.size() & 255));
    for (size_t i = 0; i < 6; ++i) out += " " + hex2(msg[i]);
    out += "\r";
    unsigned sn = 1;
    for (size_t at = 6; at < msg.size(); at += 7, sn = (sn + 1) & 15) {
        out += header + " " + hex2(0x20 | sn);
        for (size_t i = 0; i < 7; ++i) out += " " + hex2(at + i < msg.size() ? msg[at + i] : 0);
        out += "\r";
    }
    return out;
}

// ---- allowlist ---------------------------------------------------------------------------------------------
void test_allowlist() {
    for (const char *ok : {"ATE0", "ATL0", "ATS1", "ATH1", "ATDPN", "ATRV", "ATSH7E0", "ATSH7DF", "0100", "010C", "0111",
                           "03", "07", "0A", "0900", "0902", "0904", "0906", "090A", "22F180", "22F187", "220100", "22FFFF", "22F190", "22F18C",
                           "2100", "21FF", "0600", "0601", "06FF"})
        CHECK(make_wire(ok));
    CHECK(make_wire("22F180")->view() == "22F180\r");
    CHECK(make_wire("22F180")->size == 7);
    // Forbidden by the owner's rules (#130): sessions, security, writes, I/O control, routines, clear, reset, comms
    // control, DTC setting, transfer; Mode 04; the VIN; ATZ, ATSP, ATWS, ATCV, ATPP.
    for (const char *no : {"1001", "1002", "1003", "10", "2701", "2702", "2703", "27", "2EF18000", "2E", "2F0100", "2F0103FF",
                           "3101", "3101FF00", "31", "14FFFFFF", "14", "1101", "1103", "11", "2801", "2803", "28", "8501", "8502",
                           "85", "34", "3400", "35", "3500", "36", "3601", "37", "3700", "04", "0901", "0903", "0905", "ATZ", "ATSP0", "ATSP6",
                           "ATSP", "ATWS", "ATCV", "ATCV1200", "ATPP", "ATPP01SV00", "ATPP01ON", "ATD", "ATWM", "ATSH7E8", "ATSH",
                           "ATFI", "ATBRD23", "ATBRT20", "ATMA", "ATAR", "AT", "", "22", "22F1", "22F18", "22F1800", "22f180",
                           "22F18G", "22 F180", "01", "010", "01000", "0101 ", "0902\r", "09", "0909", "090B", "0A00", "21", "210", "21000", "2G", "02", "0200",
                           "05", "06", "08", "0B", "AT@1", "ATI", "ATE1", "ATH0"})
        CHECK(!make_wire(no));
    // Every service byte with every argument shape: only 01, 03, 07, 09 and 22 can ever pass, and only as allowed.
    for (unsigned svc = 0; svc < 256; ++svc) {
        for (const std::string args : {"", "00", "01", "0100", "F180", "F190", "FF", "FFFF", "0000", "0102030405"}) {
            const std::string cmd = hex2(svc) + args;
            const auto w = make_wire(cmd);
            if (!w) continue;
            CHECK(svc == 0x01 || svc == 0x03 || svc == 0x06 || svc == 0x07 || svc == 0x09 || svc == 0x0A || svc == 0x21 || svc == 0x22);
            for (unsigned bad : {0x10u, 0x27u, 0x2Eu, 0x2Fu, 0x31u, 0x14u, 0x11u, 0x28u, 0x85u, 0x34u, 0x35u, 0x36u, 0x37u, 0x04u})
                CHECK(svc != bad);
            if (svc == 0x09) CHECK(cmd == "0900" || cmd == "0902" || cmd == "0904" || cmd == "0906" || cmd == "090A");
            if (svc == 0x06 || svc == 0x21) CHECK(cmd.size() == 4);
            if (svc == 0x22) CHECK(cmd.size() == 6);
            if (svc == 0x03 || svc == 0x07 || svc == 0x0A) CHECK(args.empty());
        }
    }
    // Owner decision 2026-12-05: identifying data may be requested (it stays in private logs). The list still exists so
    // the records and documentation can say which identifiers those are.
    for (std::uint16_t did : identifying_dids) {
        CHECK(did_wire(did));
        CHECK(identifying(did));
    }
    CHECK(!identifying(0xF187));
    CHECK(did_wire(0xF190)->view() == "22F190\r");
    // Keys: services and identifiers round-trip through the wire and the record text.
    CHECK(key_wire(make_key(0x21, 0x5A))->view() == "215A\r");
    CHECK(key_wire(make_key(0x06, 0x01))->view() == "0601\r");
    CHECK(key_wire(make_key(0x09, 0x02))->view() == "0902\r");
    CHECK(key_wire(make_key(0x22, 0xF187))->view() == "22F187\r");
    CHECK(!key_wire(make_key(0x10, 0x01)));   // no key can name a forbidden service
    CHECK(!key_wire(make_key(0x27, 0x01)));
    CHECK(!key_wire(make_key(0x2E, 0xF190)));
    CHECK(!key_wire(make_key(0x09, 0x01)));   // Mode 09 only for the allowed items
    for (std::uint32_t i = 0; i < plan_total; ++i) {
        const auto k = key_at(i);
        CHECK(k && key_wire(*k));
        char text[8];
        key_text(*k, text, sizeof text);
        CHECK(parse_key_text(text) == k);
    }
}

// ---- reply parsing -----------------------------------------------------------------------------------------
Reply parse(std::uint16_t did, const std::string &text) { return parse_reply(did, text, true, true, false); }
void test_reply() {
    auto r = parse(0xF187, iso_tp("7E8", {0x62, 0xF1, 0x87, 0xAA, 0xBB}));
    CHECK(r.result == Result::Positive && r.length == 2 && r.data[0] == 0xAA && r.data[1] == 0xBB);
    r = parse(0xF187, "22 F1 87\r" + iso_tp("7E8", {0x62, 0xF1, 0x87, 0x01}));  // echo (ATE0 not yet in force)
    CHECK(r.result == Result::Positive && r.length == 1);
    std::vector<unsigned> big = {0x62, 0x01, 0x23};
    for (unsigned i = 0; i < 20; ++i) big.push_back(0x30 + i);
    r = parse(0x0123, iso_tp("7E8", big));
    CHECK(r.result == Result::Positive && r.length == 20 && r.data[0] == 0x30 && r.data[19] == 0x43);
    r = parse(0x0123, iso_tp("7E8", {0x7F, 0x22, 0x31}));
    CHECK(r.result == Result::Negative && r.nrc == 0x31);
    CHECK(denies_service(parse(1, iso_tp("7E8", {0x7F, 0x22, 0x11}))));
    CHECK(denies_service(parse(1, iso_tp("7E8", {0x7F, 0x22, 0x7F}))));
    CHECK(proves_service(parse(1, iso_tp("7E8", {0x7F, 0x22, 0x31}))));
    CHECK(!proves_service(parse(1, iso_tp("7E8", {0x7F, 0x22, 0x11}))));
    CHECK(parse(5, "NO DATA\r").result == Result::NoData);
    for (const char *e : {"CAN ERROR\r", "BUFFER FULL\r", "?\r", "BUS BUSY\r", "FB ERROR\r", "\r"})
        CHECK(parse(5, e).result == Result::Error);
    CHECK(parse_reply(5, "", false, true, false).result == Result::Error);
    CHECK(parse_reply(5, "", true, false, false).result == Result::Timeout);
    CHECK(parse_reply(5, "7E8 03 62 00 05 00 00 00 00\r", true, true, true).result == Result::Overflow);
    // The wrong identifier or service in a well-formed message is Unexpected, never a positive for this request.
    CHECK(parse(0x0123, iso_tp("7E8", {0x62, 0x01, 0x24, 0x00})).result == Result::Unexpected);
    CHECK(parse(0x0123, iso_tp("7E8", {0x43, 0x00})).result == Result::Unexpected);
    CHECK(parse(0x0123, iso_tp("7E8", {0x7F, 0x10, 0x31})).result == Result::Unexpected);
    // Broken sequences are Malformed.
    std::string two = iso_tp("7E8", big);
    auto bad = two;
    bad.replace(bad.find(" 21 "), 4, " 23 ");
    CHECK(parse(0x0123, bad).result == Result::Malformed);
    CHECK(parse(0x0123, two.substr(0, two.find('\r') + 1)).result == Result::Malformed);  // consecutive frames missing
    CHECK(parse(0x0123, "7E8 21 00 00 00 00 00 00 00\r").result == Result::Malformed);   // consecutive without first
    CHECK(parse(0x0123, "7E8 03 62 01 23 00 00 00 00 00 00\r").result == Result::Positive);  // single frame, pad ignored
    CHECK(parse(0x0123, "7E8 09 62 01 23\r").result == Result::Malformed);                // length beyond the frame
    // A second responder's frames are ignored; the first is followed.
    r = parse(0x0123, iso_tp("7E8", {0x62, 0x01, 0x23, 0x55}) + iso_tp("7E9", {0x7F, 0x22, 0x31}));
    CHECK(r.result == Result::Positive && r.data[0] == 0x55);
    // A long data field is kept up to its capacity and its length is reported in full.
    std::vector<unsigned> huge = {0x62, 0x01, 0x23};
    for (unsigned i = 0; i < 150; ++i) huge.push_back(i);
    r = parse(0x0123, iso_tp("7E8", huge));
    CHECK(r.result == Result::Positive && r.length == 150 && r.data[Reply::max_data - 1] == Reply::max_data - 1);
}

void test_other_services() {
    auto kr = [](Key k, const std::string &t) { return parse_key_reply(k, t, true, true, false); };
    auto r = kr(make_key(0x21, 0x5A), iso_tp("7E8", {0x61, 0x5A, 0x11, 0x22}));
    CHECK(r.result == Result::Positive && r.length == 2 && r.data[0] == 0x11 && r.data[1] == 0x22);
    CHECK(kr(make_key(0x21, 0x5A), iso_tp("7E8", {0x61, 0x5B, 0x11})).result == Result::Unexpected);
    r = kr(make_key(0x21, 0x5A), iso_tp("7E8", {0x7F, 0x21, 0x11}));
    CHECK(r.result == Result::Negative && r.nrc == 0x11);
    CHECK(kr(make_key(0x21, 0x5A), iso_tp("7E8", {0x7F, 0x22, 0x11})).result == Result::Unexpected);  // another service's refusal
    r = kr(make_key(0x06, 0x01), iso_tp("7E8", {0x46, 0x01, 0x80, 0x0A, 0x00, 0x10, 0x00, 0x20, 0x00}));
    CHECK(r.result == Result::Positive && r.length == 7 && r.data[0] == 0x80);
    std::vector<unsigned> vin = {0x49, 0x02, 0x01};
    for (unsigned i = 0; i < 17; ++i) vin.push_back(0x41 + i);  // synthetic: not a VIN
    r = kr(make_key(0x09, 0x02), iso_tp("7E8", vin));
    CHECK(r.result == Result::Positive && r.length == 18 && r.data[0] == 0x01 && r.data[1] == 0x41);
    CHECK(kr(make_key(0x09, 0x0A), "NO DATA\r").result == Result::NoData);
}

// ---- plan --------------------------------------------------------------------------------------------------
void test_plan() {
    CHECK(plan_size() == plan_total);
    CHECK(plan_total == 65536 + 256 + 256 + 2);
    std::set<std::uint32_t> seen;
    for (std::uint32_t i = 0; i < plan_total; ++i) CHECK(seen.insert(*key_at(i)).second);
    CHECK(seen.size() == plan_total);
    CHECK(!key_at(plan_total));
    CHECK(*key_at(0) == make_key(0x22, 0xF180) && *key_at(31) == make_key(0x22, 0xF19F) && *key_at(32) == make_key(0x22, 0xF100));
    CHECK(tier_end(Tier::A) == 256);
    CHECK(tier_end(Tier::B) == 256 + 3 * 1024);
    CHECK(tier_end(Tier::X) == tier_end(Tier::B) + 256 + 256 + 2);
    CHECK(tier_end(Tier::C) == plan_total);
    // Tiers A and B keep their positions: a progress marker saved before tier X existed (3328) points at the first 0x21.
    CHECK(*key_at(tier_end(Tier::B)) == make_key(0x21, 0x00));
    CHECK(*key_at(tier_end(Tier::B) + 256) == make_key(0x06, 0x00));
    CHECK(*key_at(tier_end(Tier::X) - 2) == make_key(0x09, 0x02) && *key_at(tier_end(Tier::X) - 1) == make_key(0x09, 0x0A));
    for (std::uint32_t i = 0; i < tier_end(Tier::A); ++i) CHECK((*did_at(i) >> 8) == 0xF1);
    unsigned services22 = 0;
    for (std::uint32_t i = 0; i < plan_total; ++i) services22 += key_service(*key_at(i)) == 0x22;
    CHECK(services22 == 65536);
}

// ---- records -----------------------------------------------------------------------------------------------
void test_records() {
    char line[400];
    const auto n = format_record(line, sizeof line, 'Q', 12, 3456, 1764900000123ull, "F187,P,3,AABBCC");
    CHECK(n > 0 && line[n - 1] == '\n');
    const std::string text(line, n - 1);
    const auto r = parse_record(text);
    CHECK(r && r->kind == 'Q' && r->seq == 12 && r->mono_ms == 3456 && r->unix_ms == 1764900000123ull &&
          r->body == "F187,P,3,AABBCC");
    // The same literal line is parsed by tools/scanner/test_align.py: the two implementations agree.
    const auto lit = parse_record("Q,12,3456,1764900000123,F187,P,3,AABBCC*3373A1AF");
    CHECK(lit && lit->seq == 12 && lit->body == "F187,P,3,AABBCC");
    CHECK(!parse_record("Q,12,3456,1764900000123,F187,P,3,AABBCC*3373A1AE"));
    // The checksum is CRC-32 (zlib): the standard check value.
    CHECK(crc32("123456789", 9) == 0xCBF43926u);
    // Any damaged byte, a cut line, an empty line or a line with a changed checksum is rejected.
    for (size_t i = 0; i < text.size(); ++i) {
        auto t = text;
        t[i] = char(t[i] ^ 0x01);
        CHECK(!parse_record(t));
    }
    for (size_t cut = 0; cut < text.size(); ++cut) CHECK(!parse_record(text.substr(0, cut)));
    CHECK(!parse_record(""));
    // A file whose last record lost power mid-write: the partial tail is not part of the complete prefix.
    const std::string file = text + "\n" + text + "\n" + text.substr(0, 20);
    const auto keep = complete_prefix(file);
    CHECK(keep == 2 * (text.size() + 1));
    CHECK(complete_prefix("no newline") == 0);
    CHECK(complete_prefix("") == 0);
    // Body without room is refused rather than truncated.
    char tiny[16];
    CHECK(format_record(tiny, sizeof tiny, 'S', 1, 2, 3, "x") == 0);
}

// ---- progress ----------------------------------------------------------------------------------------------
void test_progress() {
    Progress p;
    p.ordinal = 1234; p.answered = 7; p.sessions = 3; p.gap_level = 2; p.flags = Progress::ProbeDone | Progress::Full;
    const auto b = encode(p);
    const auto q = decode_progress(b.data(), b.size());
    CHECK(q && *q == p);
    for (size_t i = 0; i < b.size(); ++i) {
        auto c = b;
        c[i] ^= 0x10;
        CHECK(!decode_progress(c.data(), c.size()));
    }
    CHECK(!decode_progress(b.data(), b.size() - 1));
    CHECK(!decode_progress(b.data(), 0));
    CHECK(resume_ordinal(p, 32) == 1202);
    Progress z;
    z.ordinal = 10;
    CHECK(resume_ordinal(z, 32) == 0);
    Progress huge;
    huge.ordinal = plan_total + 1;
    const auto h = encode(huge);
    CHECK(!decode_progress(h.data(), h.size()));
}

// ---- rate tuner --------------------------------------------------------------------------------------------
void test_tuner() {
    RateTuner t(0, 10);
    CHECK(t.gap_ms() == 100);
    for (int i = 0; i < 10; ++i) t.clean();
    CHECK(t.gap_ms() == 50);
    for (int i = 0; i < 100; ++i) t.clean();
    CHECK(t.gap_ms() == 0 && t.level() == RateTuner::fastest);
    t.unclean();  // gap 0 failed: back to 10 ms, and never faster again
    CHECK(t.gap_ms() == 10 && t.cap() == t.level());
    for (int i = 0; i < 1000; ++i) t.clean();
    CHECK(t.gap_ms() == 10);
    t.unclean();
    CHECK(t.gap_ms() == 25);
    for (int i = 0; i < 5; ++i) t.unclean();
    CHECK(t.gap_ms() == 100);
    for (int i = 0; i < 1000; ++i) t.clean();
    CHECK(t.gap_ms() == 100);  // capped at the slowest after repeated failures
    CHECK(RateTuner(99).level() == RateTuner::fastest);
}

// ---- session against a fake ECU ----------------------------------------------------------------------------
struct Ecu {
    bool awake = true;           // false: ignition off, nothing answers
    bool has_22 = true;
    bool all_11 = false;         // every 0x22 request gets 7F 22 11
    bool silent_unknown = false; // unknown identifiers print NO DATA instead of a negative response
    double volts = 12.4;
    std::set<unsigned> positive = {0xF187, 0xF1A0, 0x0102, 0x1005};
    std::vector<std::string> requests;
    std::string reply(const std::string &cmd) {
        requests.push_back(cmd);
        if (cmd == "ATE0" || cmd == "ATL0" || cmd == "ATS1" || cmd == "ATH1") return "OK\r";
        if (cmd == "ATRV") { char b[16]; std::snprintf(b, sizeof b, "%.1fV\r", volts); return b; }
        if (!awake) return "NO DATA\r";
        if (cmd == "0100") return iso_tp("7E8", {0x41, 0x00, 0xBE, 0x3F, 0xA8, 0x13});
        if (cmd == "03") return iso_tp("7E8", {0x43, 0x00});
        if (cmd == "0111") return iso_tp("7E8", {0x41, 0x11, 0x33});
        if (cmd == "010C") return iso_tp("7E8", {0x41, 0x0C, 0x0F, 0xA0});
        if (cmd.size() == 6 && cmd.substr(0, 2) == "22") {
            const unsigned did = unsigned(std::stoul(cmd.substr(2), nullptr, 16));
            if (!has_22) return "NO DATA\r";
            if (all_11) return iso_tp("7E8", {0x7F, 0x22, 0x11});
            if (positive.count(did)) return iso_tp("7E8", {0x62, did >> 8, did & 255, 0x10, 0x20, 0x30});
            if (silent_unknown) return "NO DATA\r";
            return iso_tp("7E8", {0x7F, 0x22, 0x31});
        }
        if (cmd == "0902") return iso_tp("7E8", {0x49, 0x02, 0x01, 0x53, 0x59, 0x4E, 0x54, 0x48, 0x45, 0x54, 0x49, 0x43, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x31});  // synthetic
        if (cmd == "090A") return "NO DATA\r";
        if (cmd.size() == 4 && cmd.substr(0, 2) == "21") return iso_tp("7E8", {0x7F, 0x21, 0x11});
        if (cmd.size() == 4 && cmd.substr(0, 2) == "06") return "NO DATA\r";
        return "?\r";
    }
};

struct Rig {
    Config cfg;
    Ecu ecu;
    std::unique_ptr<Session> s;
    std::uint64_t now = 1000;
    std::uint64_t reply_at = 0;
    std::string reply_text;
    bool have_reply = false;
    std::vector<Event> events;
    std::vector<std::string> writes;
    std::vector<Progress> checkpoints;
    std::vector<std::string> records;
    std::vector<Phase> phases;
    int drops = 0, closes = 0, opens = 0;
    std::uint64_t rtt = 40;
    bool link = false;

    Rig() { cfg.poll_period_ms = 1000; }
    void make(const Progress &p, const std::vector<Key> &answered, bool resumed) {
        s = std::make_unique<Session>(cfg, p, answered.data(), answered.size(), resumed);
    }
    void make() { make(Progress{}, {}, false); }
    void up() { link = true; s->link_up(now); }
    void down() { link = false; s->link_down(now); have_reply = false; }
    void step() {
        now += 1;
        if (link) {
            if (have_reply && now >= reply_at) {
                have_reply = false;
                s->notify(reply_text, true, false, now);
            }
            s->tick(now);
            if (have_reply && !s->pending()) have_reply = false;  // timed out: the late reply is discarded
            if (!have_reply) {
                if (auto w = s->next_write(now)) {
                    const std::string cmd(w->view().substr(0, w->size - 1));
                    CHECK(w->view().back() == '\r');
                    CHECK(make_wire(cmd));  // only allowlisted bytes ever reach the adapter
                    writes.push_back(cmd);
                    reply_text = ecu.reply(cmd);
                    reply_at = now + rtt;
                    have_reply = true;
                }
            }
            if (s->want_drop()) { ++drops; s->clear_drop(); }
        }
        Event e;
        while (s->take_event(e)) {
            events.push_back(e);
            if (e.kind == Event::Kind::Checkpoint) checkpoints.push_back(e.progress);
            if (e.kind == Event::Kind::CloseLog) ++closes;
            if (e.kind == Event::Kind::OpenLog) ++opens;
            if (e.kind == Event::Kind::Record) records.push_back(std::string(1, e.tag) + "," + std::string(e.text()));
        }
        if (phases.empty() || phases.back() != s->phase()) phases.push_back(s->phase());
    }
    bool run_until(const std::function<bool()> &done, std::uint64_t max_ms) {
        for (std::uint64_t i = 0; i < max_ms; ++i) {
            step();
            if (done()) return true;
        }
        return false;
    }
    int count(const std::string &cmd) const { int n = 0; for (auto &w : writes) n += w == cmd; return n; }
    bool saw_record(const std::string &prefix) const {
        for (auto &r : records) if (r.rfind(prefix, 0) == 0) return true;
        return false;
    }
};

void test_full_run() {
    Rig r;
    r.make();
    r.up();
    CHECK(r.run_until([&] { return r.s->phase() == Phase::Poll; }, 3'000'000));
    r.writes.pop_back();  // the first polling request, issued in the step that entered Poll
    // The session order: set-up, stored codes, the sweep of tiers A and B, stored codes again, then polling.
    const std::vector<Phase> want = {Phase::Setup, Phase::DtcStart, Phase::Probe, Phase::Sweep, Phase::DtcEnd,
                                     Phase::Poll};
    std::vector<Phase> got;
    for (auto p : r.phases) if (got.empty() || got.back() != p) got.push_back(p);
    if (got != want) { for (auto p : got) std::printf("%.*s ", int(name(p).size()), name(p).data()); std::printf("\n"); }
    CHECK(got == want);
    CHECK(r.count("03") == 2);
    CHECK(r.count("22F190") == 1 && r.count("22F18C") == 1 && r.count("22F198") == 1);  // identifying data may be asked
    CHECK(r.count("22F187") == 1 && r.count("22F180") == 1);
    // Tiers A and B were scanned, tier C was not; no DID twice.
    std::set<std::string> dids;
    int total = 0;
    for (auto &w : r.writes) if (w.size() == 6 && w.substr(0, 2) == "22") { dids.insert(w); ++total; }
    CHECK(total == int(dids.size()));
    CHECK(int(dids.size()) == int(tier_end(Tier::B)));
    // Tier X: every 0x21 and Mode 06 id once, and the two Mode 09 items.
    int local21 = 0, mode06 = 0;
    for (auto &w : r.writes) { local21 += w.size() == 4 && w.substr(0, 2) == "21"; mode06 += w.size() == 4 && w.substr(0, 2) == "06"; }
    CHECK(local21 == 256 && mode06 == 256);
    CHECK(r.count("0902") == 1 && r.count("090A") == 1);
    CHECK(dids.count("22F187") && dids.count("220102") && dids.count("221005") && !dids.count("224000"));
    CHECK(r.s->answered_count() == 5);  // four identifiers and the (synthetic) 0902
    CHECK(r.s->volts() > 12.3 && r.s->volts() < 12.5);  // the last ATRV, shown on the status screen
    // The identifiers that answered, in the order they did.
    std::vector<Key> answered;
    for (auto &e : r.events) if (e.kind == Event::Kind::Answered) answered.push_back(e.key);
    CHECK((answered == std::vector<Key>{make_key(0x22, 0xF187), make_key(0x22, 0xF1A0), make_key(0x22, 0x0102), make_key(0x22, 0x1005), make_key(0x09, 0x02)}));
    CHECK(r.saw_record("C,mode=03"));
    CHECK(r.saw_record("S,probe done proved=1"));
    // Checkpoints every 32 positions, never going backwards, the last at completion with SweepDone set.
    CHECK(!r.checkpoints.empty());
    for (size_t i = 1; i < r.checkpoints.size(); ++i) CHECK(r.checkpoints[i].ordinal >= r.checkpoints[i - 1].ordinal);
    CHECK(r.checkpoints.back().ordinal == tier_end(Tier::X));
    CHECK(r.checkpoints.back().flags & Progress::SweepDone);
    CHECK(r.checkpoints.back().flags & Progress::ProbeDone);
    CHECK(!(r.checkpoints.back().flags & Progress::Unsupported));
    CHECK(r.checkpoints[0].ordinal % 32 == 0);
    CHECK(r.checkpoints.back().gap_level == RateTuner::fastest);  // a clean ECU ends up at the fastest level

    // Polling: about once a second, only the answered identifiers plus the two reference PIDs.
    r.writes.clear();
    r.run_until([] { return false; }, 10'000);
    for (unsigned did : {0xF187u, 0xF1A0u, 0x0102u, 0x1005u}) {
        char cmd[8];
        std::snprintf(cmd, sizeof cmd, "22%04X", did);
        CHECK(r.count(cmd) >= 9 && r.count(cmd) <= 11);
    }
    CHECK(r.count("0111") >= 9 && r.count("0111") <= 11);
    CHECK(r.count("ATRV") >= 1 && r.count("ATRV") <= 3);
    for (auto &w : r.writes)
        CHECK(w == "0111" || w == "010C" || w == "ATRV" || w == "22F187" || w == "22F1A0" || w == "220102" || w == "221005" || w == "0902");
    bool sample = false;
    for (auto &rec : r.records) sample |= rec.rfind("K,F187,P,3,102030", 0) == 0;
    CHECK(sample);
}

void test_full_tier() {
    Rig r;
    Progress p;
    p.flags = Progress::Full;
    r.make(p, {}, false);
    r.up();
    CHECK(r.run_until([&] { return r.s->phase() == Phase::Poll; }, 6'000'000));
    r.writes.pop_back();  // the first polling request
    int total = 0;
    for (auto &w : r.writes) if (w.size() == 6 && w.substr(0, 2) == "22") ++total;
    CHECK(total == 65536);
    CHECK(r.checkpoints.back().ordinal == plan_total);
}

void test_unsupported() {
    Rig r;
    r.ecu.all_11 = true;
    r.make();
    r.up();
    CHECK(r.run_until([&] { return r.s->phase() == Phase::Stopped; }, 600'000));
    CHECK(r.saw_record("S,service 0x22 not available in the default session"));
    CHECK(r.checkpoints.back().flags & Progress::Unsupported);
    // Exactly the probe's identifiers were asked, then nothing: no escalation, no further requests.
    int dids = 0;
    for (auto &w : r.writes) dids += w.size() == 6 && w.substr(0, 2) == "22";
    CHECK(dids == int(r.cfg.probe_count));
    for (auto &w : r.writes) CHECK(w.substr(0, 2) != "10" && w.substr(0, 2) != "27");
    const auto before = r.writes.size();
    r.run_until([] { return false; }, 20'000);
    CHECK(r.writes.size() == before);
    // A later power-up with the saved flag stays stopped and sends nothing at all.
    Rig again;
    again.make(r.checkpoints.back(), {}, true);
    again.up();
    again.run_until([] { return false; }, 20'000);
    CHECK(again.s->phase() == Phase::Stopped && again.writes.empty());
}

void test_silent_service() {
    // Every 0x22 request prints NO DATA but 0100 answers: silence is not a denial, the scan continues.
    Rig r;
    r.ecu.has_22 = false;
    r.make();
    r.up();
    CHECK(r.run_until([&] { return r.s->phase() == Phase::Sweep; }, 600'000));
    CHECK(r.s->phase() == Phase::Sweep);
    CHECK(r.count("0100") >= 2);  // liveness checks every few NO DATA
}

bool answered_has_cmd(const std::string &w, const std::vector<Key> &answered) {
    for (auto k : answered) { const auto wire = key_wire(k); if (wire && w == wire->view().substr(0, wire->size - 1)) return true; }
    return false;
}

void test_resume() {
    Rig a;
    a.make();
    a.up();
    CHECK(a.run_until([&] { return a.s->ordinal() >= 700; }, 1'000'000));
    const auto last = a.checkpoints.back();
    CHECK(last.ordinal % 32 == 0 && last.ordinal <= a.s->ordinal() && last.ordinal + 32 >= a.s->ordinal());
    std::vector<Key> answered;
    for (auto &e : a.events) if (e.kind == Event::Kind::Answered) answered.push_back(e.key);
    // Power cut here. The next power-up restores the saved progress and the answered list.
    Rig b;
    b.make(last, answered, true);
    b.up();
    CHECK(b.run_until([&] { return b.writes.size() > 8; }, 100'000));
    std::string first_did;
    for (auto &w : b.writes) if (w.size() == 6 && w.substr(0, 2) == "22") { first_did = w; break; }
    char want[8];
    std::snprintf(want, sizeof want, "22%04X", unsigned(*did_at(last.ordinal - 32)));
    CHECK(first_did == want);  // the last chunk is scanned again
    CHECK(b.s->progress().sessions == last.sessions + 1);
    CHECK(b.run_until([&] { return b.s->phase() == Phase::Poll; }, 3'000'000));
    b.writes.pop_back();  // the first polling request
    // The probe is not repeated and the rate level carries over.
    CHECK(!b.saw_record("S,probe done"));
    CHECK(b.checkpoints.front().gap_level >= last.gap_level);
    // Nothing before the resume point was asked twice by this session except the re-scanned chunk.
    std::set<std::string> asked;
    for (auto &w : b.writes) if (w.size() == 6 && w.substr(0, 2) == "22") CHECK(asked.insert(w).second);
    // Everything asked is exactly the positions from the re-scanned chunk to the end of tier X (other than the poll).
    std::set<std::string> want_set;
    for (auto o = last.ordinal - 32; o < tier_end(Tier::X); ++o) { const auto w = key_wire(*key_at(o)); want_set.insert(std::string(w->view().substr(0, w->size - 1))); }
    std::set<std::string> got_set;
    for (auto &w : b.writes) if ((w.size() == 6 && w.substr(0, 2) == "22") || (w.size() == 4 && (w.substr(0, 2) == "21" || w.substr(0, 2) == "06")) || w == "0902" || w == "090A") got_set.insert(w);
    CHECK(got_set == want_set);
    // A completed sweep resumes straight into polling (after the stored-code read).
    Rig done;
    done.make();
    done.up();
    CHECK(done.run_until([&] { return done.s->phase() == Phase::Poll; }, 3'000'000));
    Rig c;
    c.make(done.checkpoints.back(), answered, true);
    c.up();
    c.run_until([] { return false; }, 5000);
    CHECK(c.s->phase() == Phase::Poll);
    CHECK(c.count("03") == 1);
    for (auto &w : c.writes) CHECK(!(w.size() == 6 && w.substr(0, 2) == "22") || answered_has_cmd(w, answered));
}

void test_ignition_off() {
    Rig r;
    r.make();
    r.up();
    CHECK(r.run_until([&] { return r.s->ordinal() >= 300; }, 1'000'000));
    const auto at = r.s->ordinal();
    const auto cps = r.checkpoints.size();
    r.ecu.awake = false;  // ignition off: the adapter stays up, the ECU goes quiet
    CHECK(r.run_until([&] { return r.s->phase() == Phase::Waiting; }, 120'000));
    CHECK(r.closes == 1);
    CHECK(r.checkpoints.size() > cps);
    CHECK(r.checkpoints.back().ordinal >= at && r.checkpoints.back().ordinal == r.s->ordinal());
    CHECK(r.saw_record("S,ecu stopped answering"));
    // While waiting only 0100 and ATRV are sent: no identifier requests, no flood.
    const auto n = r.writes.size();
    r.run_until([] { return false; }, 30'000);
    for (size_t i = n; i < r.writes.size(); ++i) CHECK(r.writes[i] == "0100" || r.writes[i] == "ATRV");
    CHECK(r.writes.size() - n <= 40);
    CHECK(r.s->ordinal() == r.checkpoints.back().ordinal);
    // Ignition on again: the log reopens, stored codes are read again, and the scan continues where it stopped.
    const int dtc = r.count("03");
    const auto stopped_at = r.s->ordinal();
    const auto wake = r.writes.size();
    r.ecu.awake = true;
    CHECK(r.run_until([&] { return r.s->phase() == Phase::Sweep; }, 60'000));
    CHECK(r.opens == 1);
    CHECK(r.count("03") == dtc + 1);
    r.run_until([&] { return r.s->ordinal() > stopped_at + 5; }, 60'000);
    std::string first;
    for (size_t i = wake; i < r.writes.size(); ++i) if (auto &w = r.writes[i]; w.size() == 6 && w.substr(0, 2) == "22") { first = w; break; }
    char want[8];
    std::snprintf(want, sizeof want, "22%04X", unsigned(*did_at(stopped_at)));
    CHECK(first == want);
}

void test_voltage_drop() {
    Rig r;
    r.cfg.voltage_period_ms = 2000;
    r.make();
    r.up();
    CHECK(r.run_until([&] { return r.s->phase() == Phase::Poll; }, 3'000'000));
    r.ecu.volts = 7.9;
    CHECK(r.run_until([&] { return r.s->phase() == Phase::Waiting; }, 20'000));
    CHECK(r.saw_record("S,supply voltage low"));
    CHECK(r.closes == 1);
}

void test_adapter_silence() {
    // The adapter itself stops answering (no prompt): the request times out, retries, then the link is dropped.
    Rig r;
    r.cfg.deadline_ms = 200;
    r.make();
    r.up();
    CHECK(r.run_until([&] { return r.s->ordinal() >= 100; }, 1'000'000));
    r.have_reply = false;
    r.rtt = 1'000'000;  // replies never come
    r.step();
    CHECK(r.run_until([&] { return r.drops == 1; }, 60'000));
    CHECK(r.s->phase() == Phase::Idle);
    CHECK(r.closes == 1);
    const auto at = r.s->ordinal();
    r.down();
    r.rtt = 40;
    r.up();
    CHECK(r.run_until([&] { return r.s->phase() == Phase::Sweep; }, 60'000));
    CHECK(r.opens == 1);
    CHECK(r.s->ordinal() >= at);
}

void test_garbage_cannot_escape() {
    // A hostile or damaged reply cannot make the session send anything off the allowlist: the harness checks every
    // write against make_wire(), and these runs feed replies that look like other services.
    Rig r;
    r.ecu.silent_unknown = true;
    r.make();
    r.up();
    r.run_until([&] { return r.s->ordinal() >= 200; }, 2'000'000);
    CHECK(r.s->ordinal() >= 200);
    for (auto &w : r.writes) CHECK(make_wire(w));
}

void test_events_and_dtc() {
    Rig r;
    r.make();
    r.up();
    r.run_until([&] { return r.s->phase() == Phase::Probe; }, 100'000);
    // Stored codes were read before the first identifier.
    size_t dtc = 0, first = r.writes.size();
    for (size_t i = 0; i < r.writes.size(); ++i) {
        if (r.writes[i] == "03" && !dtc) dtc = i + 1;
        if (r.writes[i].size() == 6 && r.writes[i].substr(0, 2) == "22") { first = i; break; }
    }
    CHECK(dtc && dtc - 1 < first);
    CHECK(r.writes[0] == "ATE0" && r.writes[1] == "ATL0" && r.writes[2] == "ATS1" && r.writes[3] == "ATH1");
    CHECK(r.writes[4] == "ATRV" && r.writes[5] == "0100");
}
} // namespace

int main() {
    test_allowlist();
    test_reply();
    test_other_services();
    test_plan();
    test_records();
    test_progress();
    test_tuner();
    test_events_and_dtc();
    test_full_run();
    test_full_tier();
    test_unsupported();
    test_silent_service();
    test_resume();
    test_ignition_off();
    test_voltage_drop();
    test_adapter_silence();
    test_garbage_cannot_escape();
    std::printf("uds_scan_test: %d checks passed\n", checks);
    return 0;
}
