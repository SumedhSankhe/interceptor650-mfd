#include "mfd/obd_decision.hpp"
#include <cassert>
#include <iostream>
#include <string>
using namespace mfd;
using namespace mfd::obd;

namespace {
constexpr ReplyFacts in_time{true, true, false};

Support interceptor() {
    Support s;
    assert(s.record(Header::from("7E8"), 0x00, "B7 BE C0 11"));
    assert(s.record(Header::from("7E8"), 0x20, "80 00 00 01"));
    assert(s.record(Header::from("7E8"), 0x40, "00 00 00 10"));
    return s;
}

void test_header() {
    assert(Header::from("7E8").view() == "7E8");
    assert(Header::from("18 DA F1 10").view() == "18DAF110");
    assert(Header::from("").view() == "-" && Header::from("48 6B 10").view() == "486B10");
    assert(Header::from("7E8") == Header::from("7 E8"));
    assert(!(Header::from("7E8") == Header::from("7E9")));
}

void test_support_is_tristate() {
    Support s;
    assert(s.size() == 0 && !s.supports(0x0C).has_value() && !s.supports(0x5C).has_value());
    assert(!s.record(Header::from("7E8"), 0, "00 00") && s.size() == 0);  // malformed: no responder created
    assert(s.record(Header::from("7E8"), 0, "B7 BE C0 11"));
    assert(s.supports(0x0C) == true && s.supports(0x0F) == true && s.supports(0x02) == false);
    assert(!s.supports(0x42).has_value());  // 0x42 is in the 0x40 range, which was not read
    assert(!s.supports(0x5C).has_value());  // range 0x40 never read: unknown, not supported
    assert(s.supports(Header::from("7E8"), 0x0C) == true && !s.supports(Header::from("7E9"), 0x0C).has_value());
    assert(s.record(Header::from("7E8"), 0x40, "00 00 00 10") && s.supports(0x5C) == true);
    assert(s.supports(0x20) == true && !s.supports(0x60 + 1).has_value());
    // Re-reading a range replaces it: bits an ECU stops reporting are dropped.
    assert(s.record(Header::from("7E8"), 0x00, "00 00 00 00") && s.supports(0x0C) == false);
    s.reset();
    assert(s.size() == 0 && !s.supports(0x0C).has_value() && !s.supports(0x5C).has_value());
    // Responders are independent and bounded.
    for (auto h : {"7E8", "7E9", "7EA", "7EB"}) assert(s.record(Header::from(h), 0, "80 00 00 00"));
    assert(!s.record(Header::from("7EC"), 0, "80 00 00 00") && s.size() == Support::capacity);
    assert(s.supports(1) == true && s.supports(2) == false);
}

void test_value_selection() {
    auto support = interceptor();
    Support two = interceptor();
    assert(two.record(Header::from("7E9"), 0x00, "00 00 08 00"));  // 7E9 does not advertise 0C
    // One advertising responder.
    auto e = evaluate("010C", "7E8 04 41 0C 1A F8", true, in_time, support);
    assert(e.valid && e.outcome == Outcome::Ok && e.value && e.value->number == 1726 && !e.conflict);
    // A non-advertising responder's value is not selected, and the reply is not an error by itself.
    e = evaluate("010C", "7E9 04 41 0C 00 00", true, in_time, two);
    assert(e.outcome == Outcome::Ok && !e.value && !e.conflict);
    // Two advertising responders that agree are fine; differing values are a conflict that yields no value.
    assert(two.record(Header::from("7E9"), 0x00, "00 10 00 00"));
    assert(two.supports(Header::from("7E9"), 0x0C) == true);
    e = evaluate("010C", "7E8 04 41 0C 1A F8\r7E9 04 41 0C 1A F8", true, in_time, two);
    assert(e.value && e.value->number == 1726 && !e.conflict);
    e = evaluate("010C", "7E8 04 41 0C 1A F8\r7E9 04 41 0C 1A F9", true, in_time, two);
    assert(e.conflict && !e.value && e.outcome == Outcome::Ok);
    // The same responder twice: the last frame wins.
    e = evaluate("010C", "7E8 04 41 0C 1A F8\r7E8 04 41 0C 1A F9", true, in_time, support);
    assert(e.value && e.value->number == 1726.25 && !e.conflict);
}

void test_reply_grading() {
    auto support = interceptor();
    // Multi-line replies, echoes and status lines.
    auto e = evaluate("010C", "010C\rSEARCHING...\r7E8 04 41 0C 1A F8\r", true, in_time, support);
    assert(e.outcome == Outcome::Ok && e.value->number == 1726);
    // Graded failures.
    assert(evaluate("010C", "NO DATA", true, in_time, support).outcome == Outcome::NoData);
    for (auto text : {"?", "STOPPED", "BUFFER FULL", "CAN ERROR", "UNABLE TO CONNECT"}) {
        auto f = evaluate("010C", text, true, in_time, support);
        assert(f.outcome == Outcome::Error && !f.value);
    }
    assert(evaluate("010C", "", true, in_time, support).outcome == Outcome::Empty);
    assert(evaluate("010C", "7E8 05 41 0C 00 00", true, in_time, support).outcome == Outcome::Malformed);
    assert(evaluate("010C", "7E8 04 41 0C 1A", true, in_time, support).outcome == Outcome::Malformed);
    // A negative response to another service is not a negative response to this request.
    int frames = 0;
    auto n = evaluate("010C", "7E8 03 7F 09 12", true, in_time, support,
                      [&](const Header &, Kind kind, const std::optional<Value> &) {
        assert(kind == Kind::Malformed);
        ++frames;
    });
    assert(frames == 1 && n.outcome == Outcome::Malformed && !n.value);
    frames = 0;
    n = evaluate("010C", "7E8 03 7F 01 12", true, in_time, support,
                 [&](const Header &, Kind kind, const std::optional<Value> &) {
        assert(kind == Kind::Negative);
        ++frames;
    });
    assert(frames == 1 && n.outcome == Outcome::Malformed && !n.value);
    // A late or overflowed reply is never evidence: nothing is recorded or selected, but it is graded.
    Support fresh;
    auto late = evaluate("0100", "7E8 06 41 00 B7 BE C0 11", true, {true, false, false}, fresh);
    assert(!late.valid && !late.bitmap_ok && late.outcome == Outcome::Timeout && fresh.size() == 0);
    late = evaluate("010C", "7E8 04 41 0C 1A F8", true, {true, false, false}, support);
    assert(!late.value && late.outcome == Outcome::Timeout);
    auto over = evaluate("010C", "7E8 04 41 0C 1A F8", true, {true, true, true}, support);
    assert(!over.valid && !over.value && over.outcome == Outcome::Malformed);
    auto noprompt = evaluate("010C", "7E8 04 41 0C 1A F8", true, {false, true, false}, support);
    assert(!noprompt.valid && !noprompt.value);
}

void test_bitmaps_and_adapter_answers() {
    Support s;
    auto e = evaluate("0100", "SEARCHING...\r7E8 06 41 00 B7 BE C0 11", true, in_time, s);
    assert(e.bitmap_ok && e.outcome == Outcome::Ok && s.supports(0x20) == true);
    e = evaluate("0120", "7E8 06 41 40 00 00 00 10", true, in_time, s);  // answers 0140, not the request
    assert(!e.bitmap_ok && e.outcome == Outcome::Malformed && !s.supports(0x40).has_value());
    e = evaluate("0120", "7E8 06 41 20 80 00 00 01", true, in_time, s);
    assert(e.bitmap_ok && s.supports(0x40) == true);
    // Adapter commands.
    Support none;
    e = evaluate("ATE0", "ATE0\rOK", false, in_time, none);
    assert(e.acknowledged && e.outcome == Outcome::Ok);
    e = evaluate("ATH1", "?", false, in_time, none);
    assert(!e.acknowledged && e.outcome == Outcome::Error);
    e = evaluate("ATRV", "ATRV\r12.4V", false, in_time, none);
    assert(e.outcome == Outcome::Ok && e.answer == "12.4V" && !e.value);
    e = evaluate("ATRV", "NO DATA", false, in_time, none);
    assert(e.outcome == Outcome::NoData && e.answer.empty());
    // Unknown support yields no event. Known support behaves as before.
    assert(!event(0x0C, std::nullopt, Value{1, "rpm"}, 5, 1));
    assert(event(0x0C, true, Value{1, "rpm"}, 5, 1)->reading.quality == Quality::Valid);
    assert(event(0x0C, false, {}, 5, 1)->reading.quality == Quality::Unsupported);
    assert(event(0x0C, true, {}, 5, 1)->reading.quality == Quality::Error);
    assert(name(Outcome::NoData) == "no_data" && name(Outcome::Timeout) == "timeout");
}
} // namespace

int main() {
    test_header();
    test_support_is_tristate();
    test_value_selection();
    test_reply_grading();
    test_bitmaps_and_adapter_answers();
    std::cout << "OBD decision assertions passed\n";
}
