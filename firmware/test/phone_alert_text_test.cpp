// Host tests for the portable ANCS parts of the phone alerts (mfd/phone_alert_text.h): the app allowlist, which
// Notification Source events are fetched, the bounded request queue and the sender-name cleaning. Names below are
// SYNTHETIC. The bundle identifiers net.whatsapp.WhatsApp and com.apple.MobileSMS, the U+200E at the start of every
// WhatsApp title, and the 100-event reconnect burst with 99 events flagged PreExisting were observed on the bench
// (docs/verification-ancs.md, 2026-12-11). The Teams identifier is the expected one and was not observed.
#include "mfd/phone_alert_text.h"
#include <cassert>
#include <cstring>
#include <iostream>
#include <string>

namespace {
std::string clean(const std::string &utf8, size_t cap = MFD_ALERT_SENDER_MAX) {
    char out[MFD_ALERT_SENDER_MAX + 8];
    const size_t n = mfd_alert_clean_title(reinterpret_cast<const uint8_t *>(utf8.data()), utf8.size(), out, cap);
    assert(n == std::strlen(out));
    assert(n < cap);
    return out;
}

void test_allowlist() {
    auto app = [](const char *id) { return mfd_alert_app_from_bundle(id, std::strlen(id)); };
    assert(app("net.whatsapp.WhatsApp") == MFD_ALERT_APP_WHATSAPP);
    assert(app("com.apple.MobileSMS") == MFD_ALERT_APP_IMESSAGE);
    assert(app("com.microsoft.skype.teams") == MFD_ALERT_APP_TEAMS);
    // WhatsApp Business is excluded (owner, 2026-12-11), and so is anything that only starts like an allowed app.
    assert(app("net.whatsapp.WhatsAppSMB") == MFD_ALERT_APP_NONE);
    assert(app("net.whatsapp.WhatsApp.extra") == MFD_ALERT_APP_NONE);
    assert(app("net.whatsapp.WhatsAp") == MFD_ALERT_APP_NONE);
    assert(app("com.apple.mobilephone") == MFD_ALERT_APP_NONE);
    assert(app("com.google.Maps") == MFD_ALERT_APP_NONE);
    assert(app("") == MFD_ALERT_APP_NONE);
    // The length decides: a longer buffer with the right prefix is not a match, a shorter length is not either.
    assert(mfd_alert_app_from_bundle("com.apple.MobileSMSxx", 19) == MFD_ALERT_APP_IMESSAGE);
    assert(mfd_alert_app_from_bundle("com.apple.MobileSMS", 18) == MFD_ALERT_APP_NONE);
}

void test_event_decision() {
    // Added and new: fetch. The bench's message notifications were category 4 with flags 0x10.
    assert(mfd_ancs_event_action(0, 0x10, 4) == MFD_ANCS_FETCH);
    assert(mfd_ancs_event_action(0, 0x00, 0) == MFD_ANCS_FETCH);
    // The reconnect backlog: every flag combination seen on the bench carries 0x04 and is skipped.
    for (uint8_t flags : {0x15, 0x35, 0x1d, 0x04, 0x14}) assert(mfd_ancs_event_action(0, flags, 4) == MFD_ANCS_IGNORE);
    // Modified is not a new message; unknown event ids are ignored.
    assert(mfd_ancs_event_action(1, 0x10, 4) == MFD_ANCS_IGNORE);
    assert(mfd_ancs_event_action(3, 0x10, 4) == MFD_ANCS_IGNORE);
    assert(mfd_ancs_event_action(255, 0, 0) == MFD_ANCS_IGNORE);
    // Removed clears a matching alert, whatever its flags.
    assert(mfd_ancs_event_action(2, 0x10, 4) == MFD_ANCS_REMOVED);
    assert(mfd_ancs_event_action(2, 0x14, 1) == MFD_ANCS_REMOVED);
    // An incoming call (category 1) is fetched as a call, never as a message (stage 2). The bench call was flags 0x1a.
    assert(mfd_ancs_event_action(0, 0x1a, 1) == MFD_ANCS_FETCH_CALL);
    assert(mfd_ancs_event_action(0, 0x00, 1) == MFD_ANCS_FETCH_CALL);
    // PreExisting calls (the backlog) and Modified ones are not new calls.
    assert(mfd_ancs_event_action(0, 0x1e, 1) == MFD_ANCS_IGNORE);
    assert(mfd_ancs_event_action(0, 0x04, 1) == MFD_ANCS_IGNORE);
    assert(mfd_ancs_event_action(1, 0x1a, 1) == MFD_ANCS_IGNORE);
    // Missed calls (the badge is stage 3) and voicemail raise nothing yet.
    assert(mfd_ancs_event_action(0, 0x18, 2) == MFD_ANCS_IGNORE);
    assert(mfd_ancs_event_action(0, 0x10, 3) == MFD_ANCS_IGNORE);
    // The removal of a call is a removal like any other.
    assert(mfd_ancs_event_action(2, 0x1a, 1) == MFD_ANCS_REMOVED);
}

// The single decision on which apps raise a call alert (MFD_ALERT_CALL_ACCEPT_ANY_APP).
void test_call_apps() {
    auto app = [](const char *id) { return mfd_alert_call_app_from_bundle(id, std::strlen(id)); };
    assert(app("com.apple.mobilephone") == MFD_ALERT_APP_PHONE);  // observed on the bench, 2026-12-11
    assert(app("net.whatsapp.WhatsApp") == MFD_ALERT_APP_WHATSAPP);
    assert(app("com.microsoft.skype.teams") == MFD_ALERT_APP_TEAMS);
    // WhatsApp Business stays excluded as a source, calls included, fallback or not.
    assert(app("net.whatsapp.WhatsAppSMB") == MFD_ALERT_APP_NONE);
#if MFD_ALERT_CALL_ACCEPT_ANY_APP
    // The fallback: a category 1 notification from any other app is a call with the plain handset.
    assert(app("com.example.unknowncaller") == MFD_ALERT_APP_PHONE);
    assert(app("net.whatsapp.WhatsApp.extra") == MFD_ALERT_APP_PHONE);
    assert(app("") == MFD_ALERT_APP_PHONE);
#else
    assert(app("com.example.unknowncaller") == MFD_ALERT_APP_NONE);
    assert(app("") == MFD_ALERT_APP_NONE);
#endif
    assert(MFD_ALERT_CALL_ACCEPT_ANY_APP == 1);  // placeholder as recorded in docs/research/phone-alerts.md
}

void test_call_queue_kind() {
    mfd_ancs_queue q{};
    mfd_ancs_queue_push(&q, 1, 1, 0);
    mfd_ancs_queue_push_kind(&q, 2, 1, 0, 1);
    mfd_ancs_queue_push_kind(&q, 3, 2, MFD_ALERT_APP_PHONE, 1);
    mfd_ancs_entry e{};
    assert(mfd_ancs_queue_pop(&q, &e) && e.uid == 1 && e.call == 0);
    assert(mfd_ancs_queue_pop(&q, &e) && e.uid == 2 && e.call == 1 && e.stage == 1);
    assert(mfd_ancs_queue_pop(&q, &e) && e.uid == 3 && e.call == 1 && e.app == MFD_ALERT_APP_PHONE);
    // Removal by UID covers calls as well.
    mfd_ancs_queue_push_kind(&q, 9, 1, 0, 1);
    assert(mfd_ancs_queue_remove(&q, 9) == 1 && q.count == 0);
}

// The quiet window and calls: a call inside the window is dropped and counted like a message; just after it, fetched.
void test_quiet_window_and_calls() {
    mfd_ancs_quiet q{};
    const uint64_t t0 = 50000;
    mfd_ancs_quiet_start(&q, t0);
    assert(mfd_ancs_event_action_quiet(&q, t0 + 1000, 0, 0x1a, 1) == MFD_ANCS_IGNORE && q.dropped == 1);
    assert(mfd_ancs_event_action_quiet(&q, t0 + MFD_ANCS_QUIET_MS - 1, 0, 0x1a, 1) == MFD_ANCS_IGNORE && q.dropped == 2);
    assert(mfd_ancs_event_action_quiet(&q, t0 + MFD_ANCS_QUIET_MS, 0, 0x1a, 1) == MFD_ANCS_FETCH_CALL && q.dropped == 2);
    // PreExisting calls are ignored with or without the window; a removal is never held back.
    assert(mfd_ancs_event_action_quiet(&q, t0 + 10000, 0, 0x1e, 1) == MFD_ANCS_IGNORE && q.dropped == 2);
    mfd_ancs_quiet_start(&q, t0 + 20000);
    assert(mfd_ancs_event_action_quiet(&q, t0 + 20500, 2, 0x1a, 1) == MFD_ANCS_REMOVED);
}

// The bench burst: 100 Added events, 99 PreExisting, the allowed ones among them. Nothing of it is requested, and
// nothing of it reaches the queue; a live message after it is.
void test_reconnect_burst() {
    mfd_ancs_queue q{};
    unsigned fetched = 0;
    for (unsigned i = 0; i < 100; ++i) {
        const uint8_t flags = i == 57 ? 0x10 : 0x15;
        if (mfd_ancs_event_action(0, flags, 4) == MFD_ANCS_FETCH) {
            mfd_ancs_queue_push(&q, 1000 + i, 1, 0);
            ++fetched;
        }
    }
    assert(fetched == 1 && q.count == 1 && q.dropped == 0);
    mfd_ancs_entry e{};
    assert(mfd_ancs_queue_pop(&q, &e) && e.uid == 1057 && e.stage == 1);
    assert(!mfd_ancs_queue_pop(&q, &e));
}

void test_quiet_window() {
    mfd_ancs_quiet q{};
    const uint64_t t0 = 50000;
    // Before any subscription nothing is quiet (and nothing can arrive).
    assert(!mfd_ancs_quiet_active(&q, t0));
    assert(mfd_ancs_event_action_quiet(&q, t0, 0, 0x10, 4) == MFD_ANCS_FETCH);
    mfd_ancs_quiet_start(&q, t0);
    assert(MFD_ANCS_QUIET_MS == 3000u);
    // Inside the window a new notification is dropped and counted, whatever its flags (the stray one on the bench came
    // 1.2 s after subscribing).
    assert(mfd_ancs_event_action_quiet(&q, t0, 0, 0x10, 4) == MFD_ANCS_IGNORE && q.dropped == 1);
    assert(mfd_ancs_event_action_quiet(&q, t0 + 1200, 0, 0x10, 4) == MFD_ANCS_IGNORE && q.dropped == 2);
    assert(mfd_ancs_event_action_quiet(&q, t0 + MFD_ANCS_QUIET_MS - 1, 0, 0x00, 0) == MFD_ANCS_IGNORE && q.dropped == 3);
    // At the edge and just after it the event is posted.
    assert(!mfd_ancs_quiet_active(&q, t0 + MFD_ANCS_QUIET_MS));
    assert(mfd_ancs_event_action_quiet(&q, t0 + MFD_ANCS_QUIET_MS, 0, 0x10, 4) == MFD_ANCS_FETCH);
    assert(mfd_ancs_event_action_quiet(&q, t0 + MFD_ANCS_QUIET_MS + 1, 0, 0x10, 4) == MFD_ANCS_FETCH && q.dropped == 3);
    // Events that were never fetched are not counted; Removed passes inside the window.
    mfd_ancs_quiet_start(&q, t0 + 10000);
    assert(mfd_ancs_event_action_quiet(&q, t0 + 10001, 0, 0x15, 4) == MFD_ANCS_IGNORE && q.dropped == 3);
    assert(mfd_ancs_event_action_quiet(&q, t0 + 10001, 1, 0x10, 4) == MFD_ANCS_IGNORE && q.dropped == 3);
    assert(mfd_ancs_event_action_quiet(&q, t0 + 10001, 2, 0x10, 4) == MFD_ANCS_REMOVED);
    // A new subscription restarts the window.
    assert(mfd_ancs_event_action_quiet(&q, t0 + 12000, 0, 0x10, 4) == MFD_ANCS_IGNORE && q.dropped == 4);  // 2 s into it
    mfd_ancs_quiet_start(&q, t0 + 12500);                                                                   // re-subscribed
    assert(mfd_ancs_event_action_quiet(&q, t0 + 14000, 0, 0x10, 4) == MFD_ANCS_IGNORE && q.dropped == 5);  // would be past the first
    assert(mfd_ancs_event_action_quiet(&q, t0 + 12500 + MFD_ANCS_QUIET_MS, 0, 0x10, 4) == MFD_ANCS_FETCH);
    // Stopping (link lost) ends it; a clock that runs backwards is not quiet.
    mfd_ancs_quiet_start(&q, t0 + 20000);
    mfd_ancs_quiet_stop(&q);
    assert(!mfd_ancs_quiet_active(&q, t0 + 20001));
    mfd_ancs_quiet_start(&q, t0 + 30000);
    assert(!mfd_ancs_quiet_active(&q, t0 + 29000));
}

void test_queue_bounds() {
    mfd_ancs_queue q{};
    // Fill past the bound: the oldest are dropped and counted, the queue never holds more than MFD_ANCS_QUEUE_MAX.
    for (uint32_t i = 1; i <= 20; ++i) {
        mfd_ancs_queue_push(&q, i, 1, 0);
        assert(q.count <= MFD_ANCS_QUEUE_MAX);
    }
    assert(q.count == MFD_ANCS_QUEUE_MAX && q.dropped == 20 - MFD_ANCS_QUEUE_MAX);
    mfd_ancs_entry e{};
    for (uint32_t want = 20 - MFD_ANCS_QUEUE_MAX + 1; want <= 20; ++want) {
        assert(mfd_ancs_queue_pop(&q, &e) && e.uid == want);
    }
    assert(q.count == 0 && !mfd_ancs_queue_pop(&q, &e));
    // Wrap-around keeps order, the stage and the app travel with the entry, and clear empties it.
    for (uint32_t i = 0; i < 5; ++i) mfd_ancs_queue_push(&q, i, 2, uint8_t(i + 1));
    assert(mfd_ancs_queue_pop(&q, &e) && e.uid == 0 && e.stage == 2 && e.app == 1);
    for (uint32_t i = 5; i < 12; ++i) mfd_ancs_queue_push(&q, i, 1, 0);
    assert(q.count == MFD_ANCS_QUEUE_MAX);                      // 4 left + 7 pushed = 11: uids 1, 2 and 3 were dropped
    assert(mfd_ancs_queue_pop(&q, &e) && e.uid == 4 && e.stage == 2 && e.app == 5);
    mfd_ancs_queue_clear(&q);
    assert(q.count == 0);
}

void test_queue_remove() {
    mfd_ancs_queue q{};
    for (uint32_t i = 1; i <= 6; ++i) mfd_ancs_queue_push(&q, i % 3 + 10, i % 2 ? 1 : 2, 0);  // uids 11 12 10 11 12 10
    assert(q.count == 6);
    assert(mfd_ancs_queue_remove(&q, 11) == 2 && q.count == 4);
    assert(mfd_ancs_queue_remove(&q, 99) == 0 && q.count == 4);
    mfd_ancs_entry e{};
    const uint32_t want[] = {12, 10, 12, 10};
    for (uint32_t w : want) assert(mfd_ancs_queue_pop(&q, &e) && e.uid == w);
    assert(!mfd_ancs_queue_pop(&q, &e));
    // Removal in a wrapped queue keeps the order.
    for (uint32_t i = 0; i < 6; ++i) mfd_ancs_queue_push(&q, i, 1, 0);
    mfd_ancs_queue_pop(&q, &e);
    mfd_ancs_queue_pop(&q, &e);
    for (uint32_t i = 6; i < 10; ++i) mfd_ancs_queue_push(&q, i, 1, 0);
    assert(mfd_ancs_queue_remove(&q, 5) == 1 && q.count == 7);
    for (uint32_t w : {2u, 3u, 4u, 6u, 7u, 8u, 9u}) assert(mfd_ancs_queue_pop(&q, &e) && e.uid == w);
}

void test_clean_plain_and_marks() {
    assert(clean("Alex Rider") == "Alex Rider");
    assert(clean("") == "");
    // WhatsApp: U+200E (E2 80 8E) in front of the name. Other directional and zero-width marks too.
    assert(clean("\xE2\x80\x8E" "Sam Doe") == "Sam Doe");
    assert(clean("\xE2\x80\x8E" "Sam" "\xE2\x80\x8F" " Doe" "\xE2\x80\xAC") == "Sam Doe");
    assert(clean("\xE2\x80\xAA" "Sam" "\xE2\x81\xA6" "\xE2\x81\xA9" "\xEF\xBB\xBF" "\xE2\x80\x8B") == "Sam");
    assert(clean("\xE2\x80\x8E") == "");
    // The bench title: 3 bytes of mark plus a 4-byte name is a length of 7.
    assert(clean("\xE2\x80\x8E" "Ravi") == "Ravi");
}

void test_clean_spaces_and_controls() {
    assert(clean("  Alex   Rider  ") == "Alex Rider");
    assert(clean("Alex\nRider\t") == "Alex Rider");
    assert(clean("Alex\xC2\xA0" "Rider") == "Alex Rider");              // no-break space
    assert(clean("Alex\xE3\x80\x80" "Rider") == "Alex Rider");          // ideographic space
    assert(clean(std::string("A\0B", 3)) == "A B");
    assert(clean("\x7F" "A") == "A");
}

void test_clean_letters() {
    assert(clean("Jos\xC3\xA9 \xC3\x81lvarez") == "Jose Alvarez");
    assert(clean("Zo\xC3\xAB \xC3\x96zt\xC3\xBCrk") == "Zoe Ozturk");
    assert(clean("S\xC3\xB8ren \xC3\x86gir") == "Soren AEgir");
    assert(clean("Stra\xC3\x9F" "e") == "Strasse");
    assert(clean("\xC3\x9E" "or") == "Thor");
    assert(clean("\xC5\x81" "ukasz \xC5\x9A" "wi\xC4\x99" "ty") == "Lukasz Swiety");
    assert(clean("Dvo\xC5\x99\xC3\xA1k") == "Dvorak");
    assert(clean("\xC5\x92uvre \xC5\x93uf") == "OEuvre oeuf");
    assert(clean("a\xC3\x97" "b") == "ab");  // the multiplication sign is not a letter
    // Combining marks are dropped: "e" + U+0301.
    assert(clean("Jose\xCC\x81") == "Jose");
}

void test_clean_symbols_and_scripts() {
    // Emoji and symbols are removed; the words around them stay.
    assert(clean("Mom \xE2\x9D\xA4\xEF\xB8\x8F") == "Mom");
    assert(clean("\xF0\x9F\x8F\x8D\xEF\xB8\x8F Rider \xF0\x9F\x94\xA5") == "Rider");
    assert(clean("\xF0\x9F\x98\x80") == "");
    // Curly punctuation becomes ASCII.
    assert(clean("O\xE2\x80\x99" "Brien") == "O'Brien");
    assert(clean("\xE2\x80\x9C" "Bo\xE2\x80\x9D") == "\"Bo\"");
    assert(clean("A\xE2\x80\x93" "B") == "A-B");
    assert(clean("Wait\xE2\x80\xA6") == "Wait...");
    // Another writing system: one '?' for each run.
    assert(clean("\xD0\x90\xD0\xBB\xD0\xB5\xD0\xBA\xD1\x81") == "?");
    assert(clean("\xE6\x9D\x8E\xE6\x98\x8E Li") == "? Li");
    assert(clean("Ana \xD0\x90\xD0\xB1 Bo") == "Ana ? Bo");
    assert(clean("\xCE\xA9mega") == "?mega");
}

void test_clean_bytes_and_bounds() {
    // Invalid UTF-8 is skipped, never copied. A sequence cut off at the end (ANCS cuts at a byte count) is dropped.
    assert(clean("A\xFF" "B") == "AB");
    assert(clean("A\x80" "B") == "AB");
    assert(clean("A\xC3(B") == "A(B");
    assert(clean("Jos\xC3") == "Jos");
    assert(clean("Jos\xE2\x80") == "Jos");
    assert(clean("Jos\xF0\x9F\x98") == "Jos");
    assert(clean("A\xC0\x80" "B") == "AB");  // overlong lead C0
    // Output never exceeds the capacity, and is always terminated.
    const std::string long_name(200, 'x');
    for (size_t cap : {1u, 2u, 3u, 8u, 64u}) {
        char out[80];
        std::memset(out, 'Z', sizeof(out));
        const size_t n = mfd_alert_clean_title(reinterpret_cast<const uint8_t *>(long_name.data()), long_name.size(), out, cap);
        assert(n == cap - 1 && out[n] == '\0');
    }
    char zero[1] = {'Z'};
    assert(mfd_alert_clean_title(reinterpret_cast<const uint8_t *>("A"), 1, zero, 0) == 0 && zero[0] == 'Z');
    // Expansions (ss, AE, ...) stop at the capacity too.
    char tiny[4];
    assert(mfd_alert_clean_title(reinterpret_cast<const uint8_t *>("\xC3\x9F\xC3\x9F\xC3\x9F"), 6, tiny, sizeof(tiny)) <= 3);
    // Every byte of every 1 to 2 byte sequence, and a spread of 3 and 4 byte ones, cleans to printable ASCII.
    for (uint32_t cp = 0x80; cp < 0x30000; cp += (cp < 0x3000 ? 1 : 37)) {
        std::string s;
        if (cp < 0x800) s = {char(0xC0 | (cp >> 6)), char(0x80 | (cp & 0x3F))};
        else if (cp < 0x10000) s = {char(0xE0 | (cp >> 12)), char(0x80 | ((cp >> 6) & 0x3F)), char(0x80 | (cp & 0x3F))};
        else s = {char(0xF0 | (cp >> 18)), char(0x80 | ((cp >> 12) & 0x3F)), char(0x80 | ((cp >> 6) & 0x3F)), char(0x80 | (cp & 0x3F))};
        for (char c : clean("a" + s + "b")) assert(c >= 0x20 && c < 0x7F);
    }
}
}  // namespace

int main() {
    test_allowlist();
    test_event_decision();
    test_call_apps();
    test_call_queue_kind();
    test_quiet_window_and_calls();
    test_reconnect_burst();
    test_quiet_window();
    test_queue_bounds();
    test_queue_remove();
    test_clean_plain_and_marks();
    test_clean_spaces_and_controls();
    test_clean_letters();
    test_clean_symbols_and_scripts();
    test_clean_bytes_and_bounds();
    std::cout << "phone_alert_text_test: ok\n";
    return 0;
}
