#include "mfd/link_stats.hpp"
#include <cassert>
#include <cstring>
#include <iostream>
#include <string>

using namespace mfd::link;

namespace {
std::string line(const Stats &phone, const Stats &obd, std::uint32_t now_ms) {
    char buf[kMaxLine + 64];
    const std::size_t n = format_linkstat(buf, sizeof buf, phone, obd, now_ms);
    assert(n == std::strlen(buf));
    assert(n <= kMaxLine);
    return buf;
}

void fresh_links_print_dashes_and_zeros() {
    Stats phone, obd;
    assert(line(phone, obd, 1000) ==
           "LINKSTAT phone=down phone_age_ms=- phone_rx=0 phone_bad=0 phone_connects=0 phone_disconnects=0 "
           "phone_last_reason=- obd=down obd_age_ms=- obd_rx=0 obd_adapter_age_ms=- obd_connects=0 "
           "obd_disconnects=0 obd_last_reason=-");
}

void a_live_quiet_and_dead_link() {
    Stats phone, obd;
    phone.on_connect(State::Up);
    phone.on_rx(4000);
    phone.on_rx(4500);
    phone.on_bad();
    obd.on_connect(State::Linking);
    obd.set_state(State::Up);
    obd.on_aux(9000);
    obd.on_rx(8900);
    // Quiet: the link is up, the last frame is 5500 ms old. The phone link is not dead.
    assert(line(phone, obd, 10000) ==
           "LINKSTAT phone=up phone_age_ms=5500 phone_rx=2 phone_bad=1 phone_connects=1 phone_disconnects=0 "
           "phone_last_reason=- obd=up obd_age_ms=1100 obd_rx=1 obd_adapter_age_ms=1000 obd_connects=1 "
           "obd_disconnects=0 obd_last_reason=-");
    // Dead: the disconnect is counted with its reason, the age keeps counting from the last frame.
    phone.on_disconnect(0x208);
    obd.on_disconnect(0x213);
    const std::string dead = line(phone, obd, 12000);
    assert(dead.find("phone=down phone_age_ms=7500 ") != std::string::npos);
    assert(dead.find("phone_disconnects=1 phone_last_reason=0x208 ") != std::string::npos);
    assert(dead.find("obd=down ") != std::string::npos);
    assert(dead.find("obd_disconnects=1 obd_last_reason=0x213") != std::string::npos);
}

void a_disconnect_without_a_reason_keeps_the_last_one() {
    Stats phone;
    phone.on_connect(State::Up);
    phone.on_disconnect(0x213);
    phone.on_connect(State::Up);
    phone.on_disconnect(-1);  // host reset: counted, no HCI reason
    assert(phone.disconnects == 2 && phone.last_reason == 0x213 && phone.get_state() == State::Down);
}

void ages_survive_the_clock_wrap() {
    Stats phone, obd;
    phone.on_rx(0xFFFFFF00u);
    // 0x100 before the wrap and 0x2C after it: 300 ms.
    assert(line(phone, obd, 0x2Cu).find("phone_age_ms=300 ") != std::string::npos);
}

void the_widest_line_fits() {
    Stats phone, obd;
    phone.set_state(State::Linking);
    obd.set_state(State::Linking);
    for (Stats *s : {&phone, &obd}) {
        s->connects = s->disconnects = s->rx = s->bad = s->aux_rx = 0xFFFFFFFFu;
        s->last_rx_ms = s->last_aux_ms = 0;
        s->last_reason = 0x7FFFFFFF;
    }
    char buf[kMaxLine + 64];
    const std::size_t n = format_linkstat(buf, sizeof buf, phone, obd, 0xFFFFFFFFu);
    assert(n <= kMaxLine);
    std::cout << "widest LINKSTAT line: " << n << " of " << kMaxLine << " characters\n";
}

void a_short_buffer_is_cut_and_terminated() {
    Stats phone, obd;
    char buf[24];
    const std::size_t n = format_linkstat(buf, sizeof buf, phone, obd, 0);
    assert(n == std::strlen(buf));
    assert(n < sizeof buf);
    assert(std::strncmp(buf, "LINKSTAT phone=down", 19) == 0);
    assert(format_linkstat(buf, 0, phone, obd, 0) == 0);
}
}  // namespace

int main() {
    fresh_links_print_dashes_and_zeros();
    a_live_quiet_and_dead_link();
    a_disconnect_without_a_reason_keeps_the_last_one();
    ages_survive_the_clock_wrap();
    the_widest_line_fits();
    a_short_buffer_is_cut_and_terminated();
    std::cout << "link_stats_test: ok\n";
}
