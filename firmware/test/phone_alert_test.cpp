// Host tests for the phone alert model (mfd/phone_alert.hpp): the active message alert, its 6 s timer, the restart and
// "+N more" count on a new message, the clear on removal, and the scripted mock source. Names are SYNTHETIC.
#include "mfd/phone_alert.hpp"
#include <cassert>
#include <iostream>
#include <string>

using namespace mfd::alerts;

namespace {
void test_constants() {
    assert(message_duration_ms == 6000);  // placeholder, owner 2026-12-11; changing it is a deliberate edit
    assert(more_max == 99);
}

void test_single_message() {
    AlertModel m;
    assert(!m.view(0));
    m.on_message(App::WhatsApp, "Alex Rider", 7, 1000);
    auto v = m.view(1000);
    assert(v && v->app == App::WhatsApp && v->sender == "Alex Rider" && v->more == 0 && v->kind == Kind::Message);
    assert(v->remaining_ms == message_duration_ms);
    v = m.view(1000 + 5999);
    assert(v && v->remaining_ms == 1);
    assert(!m.view(1000 + 6000));  // gone at exactly the duration
    assert(!m.view(1000 + 60000));
    assert(!m.showing(1000 + 6000));
}

void test_new_message_restarts_and_counts() {
    AlertModel m;
    m.on_message(App::IMessage, "Sam", 1, 0);
    m.on_message(App::Teams, "Priya Nair", 2, 4000);
    auto v = m.view(4000);
    assert(v && v->app == App::Teams && v->sender == "Priya Nair" && v->more == 1 && v->remaining_ms == message_duration_ms);
    // The first message's own 6 s would have ended at 6000; the restart carries the alert to 10000.
    assert(m.view(9999));
    assert(!m.view(10000));
    m.on_message(App::WhatsApp, "Lee", 3, 9000);
    v = m.view(9000);
    assert(v && v->more == 2 && v->sender == "Lee");
    assert(m.view(14999) && !m.view(15000));
}

void test_run_ends_then_new_run_has_no_count() {
    AlertModel m;
    m.on_message(App::WhatsApp, "A", 1, 0);
    m.on_message(App::WhatsApp, "B", 2, 1000);
    assert(m.view(1000)->more == 1);
    assert(!m.view(1000 + message_duration_ms));
    m.on_message(App::WhatsApp, "C", 3, 20000);
    auto v = m.view(20000);
    assert(v && v->more == 0 && v->sender == "C");
}

void test_more_is_capped() {
    AlertModel m;
    for (unsigned i = 0; i < 150; ++i) m.on_message(App::IMessage, "X", i, i * 10);
    assert(m.view(1500)->more == more_max);
}

void test_removed_clears_the_one_on_show() {
    AlertModel m;
    m.on_message(App::WhatsApp, "A", 10, 0);
    m.on_removed(99);  // another notification: nothing happens
    assert(m.view(100));
    m.on_removed(10);
    assert(!m.view(100));
    // A removal of an older message of the run changes nothing; the newest is the one that counts.
    m.on_message(App::WhatsApp, "A", 11, 0);
    m.on_message(App::WhatsApp, "B", 12, 500);
    m.on_removed(11);
    auto v = m.view(600);
    assert(v && v->sender == "B" && v->more == 1);
    m.on_removed(12);
    assert(!m.view(600));
    // After a clear the next message starts a new run.
    m.on_message(App::WhatsApp, "C", 13, 700);
    assert(m.view(700)->more == 0);
    // A removal after the alert ended does nothing and does not revive it.
    m.on_removed(13);
    assert(!m.view(700));
    m.on_removed(13);
    assert(!m.view(701));
}

void test_clear() {
    AlertModel m;
    m.on_message(App::Teams, "A", 1, 0);
    m.clear();
    assert(!m.view(1));
    m.on_message(App::Teams, "B", 2, 2);
    assert(m.view(2)->more == 0);
}

void test_sender_bounds_and_empty() {
    AlertModel m;
    const std::string long_name(500, 'n');
    m.on_message(App::WhatsApp, long_name, 1, 0);
    auto v = m.view(0);
    assert(v && v->sender.size() == sender_capacity - 1 && v->sender == std::string(sender_capacity - 1, 'n'));
    m.on_message(App::WhatsApp, "", 2, 1);
    v = m.view(1);
    assert(v && v->sender.empty());
    // A shorter name after a longer one leaves nothing of the longer one.
    m.on_message(App::WhatsApp, "Abc", 3, 2);
    m.on_message(App::WhatsApp, "Z", 4, 3);
    assert(m.view(3)->sender == "Z");
}

void test_time_does_not_run_backwards() {
    AlertModel m;
    m.on_message(App::WhatsApp, "A", 1, 5000);
    auto v = m.view(4000);  // a time before the start counts as the start
    assert(v && v->remaining_ms == message_duration_ms);
}

void test_app_codes() {
    assert(app_from_code(MFD_ALERT_APP_WHATSAPP) == App::WhatsApp);
    assert(app_from_code(MFD_ALERT_APP_IMESSAGE) == App::IMessage);
    assert(app_from_code(MFD_ALERT_APP_TEAMS) == App::Teams);
    assert(!app_from_code(MFD_ALERT_APP_NONE));
    assert(!app_from_code(200));
}

void test_mock_source() {
    AlertModel m;
    MockAlertSource src({{2000, false, App::WhatsApp, "First", 1},
                         {3000, false, App::IMessage, "Second", 2},
                         {3500, true, App::WhatsApp, "", 2},
                         {9000, false, App::Teams, "Third", 3}});
    assert(src.poll(m, 1999) == 0 && !src.done() && !m.view(1999));
    assert(src.poll(m, 2000) == 1);
    assert(m.view(2000)->sender == "First");
    assert(src.poll(m, 3200) == 1);  // delivered once, with its own time
    assert(m.view(3200)->sender == "Second" && m.view(3200)->more == 1);
    assert(src.poll(m, 3200) == 0);
    assert(src.poll(m, 3600) == 1);  // the removal of uid 2
    assert(!m.view(3600));
    assert(src.poll(m, 100000) == 1 && src.done());
    assert(m.view(9000)->sender == "Third" && m.view(9000)->more == 0);
    // A late poll delivers everything that is due, in order, and the model ends in the state of the last one.
    AlertModel late;
    MockAlertSource all({{0, false, App::WhatsApp, "A", 1}, {10, false, App::Teams, "B", 2}});
    assert(all.poll(late, 20) == 2);
    assert(late.view(20)->sender == "B" && late.view(20)->more == 1);
}
}  // namespace

int main() {
    test_constants();
    test_single_message();
    test_new_message_restarts_and_counts();
    test_run_ends_then_new_run_has_no_count();
    test_more_is_capped();
    test_removed_clears_the_one_on_show();
    test_clear();
    test_sender_bounds_and_empty();
    test_time_does_not_run_backwards();
    test_app_codes();
    test_mock_source();
    std::cout << "phone_alert_test: ok\n";
    return 0;
}
