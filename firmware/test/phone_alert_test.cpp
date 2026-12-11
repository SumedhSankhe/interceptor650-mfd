// Host tests for the phone alert model (mfd/phone_alert.hpp): the active message alert, its 6 s timer, the restart and
// "+N more" count on a new message, the clear on removal, and the scripted mock source. Names are SYNTHETIC.
#include "mfd/phone_alert.hpp"
#include <cassert>
#include <iostream>
#include <string>

using namespace mfd::alerts;
using T = ScriptedEvent::Type;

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
    m.on_removed(99, 0);  // another notification: nothing happens
    assert(m.view(100));
    m.on_removed(10, 0);
    assert(!m.view(100));
    // A removal of an older message of the run changes nothing; the newest is the one that counts.
    m.on_message(App::WhatsApp, "A", 11, 0);
    m.on_message(App::WhatsApp, "B", 12, 500);
    m.on_removed(11, 0);
    auto v = m.view(600);
    assert(v && v->sender == "B" && v->more == 1);
    m.on_removed(12, 0);
    assert(!m.view(600));
    // After a clear the next message starts a new run.
    m.on_message(App::WhatsApp, "C", 13, 700);
    assert(m.view(700)->more == 0);
    // A removal after the alert ended does nothing and does not revive it.
    m.on_removed(13, 0);
    assert(!m.view(700));
    m.on_removed(13, 0);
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
    assert(app_from_code(MFD_ALERT_APP_PHONE) == App::Phone);
    assert(!app_from_code(MFD_ALERT_APP_NONE));
    assert(!app_from_code(200));
}

void test_mock_source() {
    AlertModel m;
    MockAlertSource src({{2000, T::Message, App::WhatsApp, "First", 1},
                         {3000, T::Message, App::IMessage, "Second", 2},
                         {3500, T::Removed, App::WhatsApp, "", 2},
                         {9000, T::Message, App::Teams, "Third", 3}});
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
    MockAlertSource all({{0, T::Message, App::WhatsApp, "A", 1}, {10, T::Message, App::Teams, "B", 2}});
    assert(all.poll(late, 20) == 2);
    assert(late.view(20)->sender == "B" && late.view(20)->more == 1);
}

// ---- Calls (stage 2) -------------------------------------------------------------------------------------------------

void test_call_start_and_clear_by_uid() {
    AlertModel m;
    assert(call_max_ms == 90000);  // placeholder (owner brief, 2026-12-11)
    m.on_call(App::Phone, "Alex Rider", 40, 1000);
    auto v = m.view(1000);
    assert(v && v->kind == Kind::Call && v->app == App::Phone && v->sender == "Alex Rider" && v->more == 0);
    assert(v->remaining_ms == call_max_ms);
    // No timer of its own: a call is still there far past a message's duration.
    v = m.view(1000 + 60000);
    assert(v && v->kind == Kind::Call && v->remaining_ms == call_max_ms - 60000);
    m.on_removed(41, 2000);  // another notification (the missed-call one has another uid): nothing happens
    assert(m.view(2000));
    m.on_removed(40, 3000);
    assert(!m.view(3000));
    assert(!m.showing(3000));
    m.on_removed(40, 3001);  // again: nothing is revived
    assert(!m.view(3001));
}

void test_call_clears_on_link_loss() {
    AlertModel m;
    m.on_call(App::WhatsApp, "Lee", 5, 0);
    assert(m.view(500));
    m.on_link_lost(1000);
    assert(!m.view(1000));
    m.on_link_lost(1001);  // nothing to clear
    assert(!m.view(1001));
    // A message alert is not a call: link loss leaves it to run out.
    m.on_message(App::IMessage, "Sam", 6, 2000);
    m.on_link_lost(2100);
    assert(m.view(2100) && m.view(2100)->kind == Kind::Message);
}

void test_call_safety_cap() {
    AlertModel m;
    m.on_call(App::Teams, "Priya", 9, 10000);
    assert(m.view(10000 + call_max_ms - 1));
    assert(m.view(10000 + call_max_ms - 1)->remaining_ms == 1);
    assert(!m.view(10000 + call_max_ms));  // gone at exactly the cap
    assert(!m.showing(10000 + call_max_ms + 5000));
    // A removal that arrives after the cap does nothing.
    m.on_removed(9, 10000 + call_max_ms + 100);
    assert(!m.view(10000 + call_max_ms + 100));
}

void test_call_beats_message_and_message_after_call() {
    AlertModel m;
    m.on_message(App::IMessage, "Sam", 1, 0);  // on show
    m.on_call(App::Phone, "Alex", 2, 1000);
    auto v = m.view(1000);
    assert(v && v->kind == Kind::Call && v->sender == "Alex");
    // The message that was on show is dropped: it does not come back when the call ends before its 6 s.
    m.on_removed(2, 3000);
    assert(!m.view(3000));
    assert(!m.view(4000));

    // A message during a call waits; its fresh 6 s start when the call clears.
    m.on_call(App::Phone, "Alex", 3, 20000);
    m.on_message(App::WhatsApp, "Lee", 4, 25000);
    v = m.view(25000);
    assert(v && v->kind == Kind::Call);
    assert(m.view(50000)->kind == Kind::Call);  // far past 6 s, still the call
    m.on_removed(3, 60000);
    v = m.view(60000);
    assert(v && v->kind == Kind::Message && v->sender == "Lee" && v->app == App::WhatsApp && v->more == 0);
    assert(v->remaining_ms == message_duration_ms);
    v = m.view(60000 + message_duration_ms - 1);
    assert(v && v->remaining_ms == 1);
    assert(!m.view(60000 + message_duration_ms));
}

void test_message_after_call_ended_by_cap_and_link_loss() {
    AlertModel m;
    m.on_call(App::Phone, "A", 1, 0);
    m.on_message(App::IMessage, "Sam", 2, 5000);
    // The call was never removed: it ends at the cap and the message starts then.
    assert(m.view(call_max_ms - 1)->kind == Kind::Call);
    auto v = m.view(call_max_ms + 100);
    assert(v && v->kind == Kind::Message && v->remaining_ms == message_duration_ms - 100);
    assert(!m.view(call_max_ms + message_duration_ms));

    AlertModel l;
    l.on_call(App::Phone, "A", 1, 0);
    l.on_message(App::IMessage, "Sam", 2, 5000);
    l.on_link_lost(8000);
    v = l.view(8000);
    assert(v && v->kind == Kind::Message && v->remaining_ms == message_duration_ms);
    assert(!l.view(8000 + message_duration_ms));
}

void test_messages_during_a_call_count_up() {
    AlertModel m;
    m.on_call(App::Phone, "A", 1, 0);
    m.on_message(App::IMessage, "One", 2, 1000);
    m.on_message(App::WhatsApp, "Two", 3, 2000);
    m.on_removed(1, 3000);
    auto v = m.view(3000);
    assert(v && v->kind == Kind::Message && v->sender == "Two" && v->more == 1);
    // Removed while waiting: nothing is shown after the call.
    AlertModel w;
    w.on_call(App::Phone, "A", 1, 0);
    w.on_message(App::IMessage, "One", 2, 1000);
    w.on_removed(2, 1500);
    w.on_removed(1, 2000);
    assert(!w.view(2000));
}

void test_second_call_replaces_first() {
    AlertModel m;
    m.on_call(App::Phone, "First", 1, 0);
    m.on_call(App::WhatsApp, "Second", 2, 5000);
    auto v = m.view(5000);
    assert(v && v->kind == Kind::Call && v->sender == "Second" && v->app == App::WhatsApp);
    assert(v->remaining_ms == call_max_ms);  // the cap restarts
    m.on_removed(1, 6000);                   // the first call's removal: the second stays
    assert(m.view(6000) && m.view(6000)->sender == "Second");
    m.on_removed(2, 7000);
    assert(!m.view(7000));
    // A message waiting out the first call keeps waiting through the second.
    AlertModel w;
    w.on_call(App::Phone, "First", 1, 0);
    w.on_message(App::IMessage, "Sam", 2, 1000);
    w.on_call(App::Phone, "Second", 3, 2000);
    assert(w.view(2000)->kind == Kind::Call);
    w.on_removed(3, 9000);
    assert(w.view(9000) && w.view(9000)->kind == Kind::Message && w.view(9000)->remaining_ms == message_duration_ms);
}

void test_call_after_message_run_ended() {
    AlertModel m;
    m.on_message(App::IMessage, "Sam", 1, 0);
    m.on_message(App::IMessage, "Sam", 2, 1000);
    m.on_call(App::Phone, "A", 3, 20000);
    m.on_removed(3, 21000);
    assert(!m.view(21000));
    m.on_message(App::IMessage, "New", 4, 22000);
    assert(m.view(22000)->more == 0);
}

void test_caller_empty_and_bounds() {
    AlertModel m;
    m.on_call(App::Phone, "", 1, 0);
    auto v = m.view(0);
    assert(v && v->kind == Kind::Call && v->sender.empty());
    const std::string number = "+1 408 555 0100";
    m.on_call(App::Phone, number, 2, 1);
    assert(m.view(1)->sender == number);
    m.on_call(App::Phone, std::string(500, 'n'), 3, 2);
    assert(m.view(2)->sender.size() == sender_capacity - 1);
    m.on_call(App::Phone, "Z", 4, 3);  // a shorter caller leaves nothing of the longer one
    assert(m.view(3)->sender == "Z");
}

void test_clear_all() {
    AlertModel m;
    m.on_call(App::Phone, "A", 1, 0);
    m.on_message(App::IMessage, "B", 2, 1);
    m.clear();
    assert(!m.view(2));
}

void test_mock_source_calls() {
    AlertModel m;
    MockAlertSource src({{1000, T::Call, App::Phone, "Alex", 7},
                         {2000, T::Message, App::IMessage, "Sam", 8},
                         {3000, T::Removed, App::Phone, "", 7},
                         {20000, T::Call, App::Teams, "Priya", 9},
                         {21000, T::LinkLost, App::Phone, "", 0}});
    assert(src.poll(m, 1500) == 1 && m.view(1500)->kind == Kind::Call);
    assert(src.poll(m, 3000) == 2);
    assert(m.view(3000)->kind == Kind::Message && m.view(3000)->sender == "Sam");
    assert(src.poll(m, 20500) == 1 && m.view(20500)->app == App::Teams);
    assert(src.poll(m, 22000) == 1 && !m.view(22000) && src.done());
}
}  // namespace

void test_missed_badge() {
    // The badge is a count beside the clock; capped at 9 ("9+"); none for zero. It is not an alert: it has no timer and
    // an alert on show does not change it.
    assert(missed_badge(0).shown == 0 && missed_badge(0).text().empty());
    assert(missed_badge(1).text() == "1" && !missed_badge(1).plus);
    assert(missed_badge(2).text() == "2");
    assert(missed_badge(9).text() == "9" && !missed_badge(9).plus);
    assert(missed_badge(10).text() == "9+" && missed_badge(10).plus);
    assert(missed_badge(1000000).text() == "9+");
    // the same text the C tracker produces
    for (unsigned n = 0; n < 30; ++n) {
        char b[4];
        mfd_missed_badge_text(n, b);
        assert(missed_badge(n).text() == b);
    }
    // a missed call counted by the tracker reaches the badge; a call alert on show does not touch the count
    mfd_missed m;
    mfd_missed_reset(&m);
    mfd_missed_event(&m, 1000, 0, 0x1a, 1, 5, 0);
    mfd_missed_event(&m, 3000, 2, 0x1a, 1, 5, 0);
    mfd_missed_event(&m, 3030, 0, 0x18, 2, 6, 0);
    AlertModel a;
    a.on_call(App::Phone, "Alex Rider", 5, 1000);
    assert(a.showing(1500));
    assert(missed_badge(mfd_missed_count(&m, 3100)).text() == "1");
    a.on_removed(5, 3000);
    assert(!a.showing(3100) && missed_badge(mfd_missed_count(&m, 3100)).text() == "1");
}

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
    test_call_start_and_clear_by_uid();
    test_call_clears_on_link_loss();
    test_call_safety_cap();
    test_call_beats_message_and_message_after_call();
    test_message_after_call_ended_by_cap_and_link_loss();
    test_messages_during_a_call_count_up();
    test_second_call_replaces_first();
    test_call_after_message_run_ended();
    test_caller_empty_and_bounds();
    test_clear_all();
    test_mock_source_calls();
    test_missed_badge();
    std::cout << "phone_alert_test: ok\n";
    return 0;
}
