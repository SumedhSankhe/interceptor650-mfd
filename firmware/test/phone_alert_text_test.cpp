// Host tests for the portable ANCS parts of the phone alerts (mfd/phone_alert_text.h): the app allowlist, which
// Notification Source events are fetched, the bounded request queue and the sender-name cleaning. Names below are
// SYNTHETIC. The bundle identifiers net.whatsapp.WhatsApp and com.apple.MobileSMS, the U+200E at the start of every
// WhatsApp title, and the 100-event reconnect burst with 99 events flagged PreExisting were observed on the bench
// (docs/verification/phone/ancs.md, 2026-12-11). The Teams identifier is the expected one and was not observed.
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

// ---- Missed calls (Stage 3). The timings below are the Stage 2 bench log's (2026-12-11): the missed-call notification
// is Added 30 ms (regular call) or 120 ms (WhatsApp) after the ringing one is Removed, and a WhatsApp one is then
// Removed and re-Added with a new uid, the Added 1 ms after the Removed, about every 1.5 s. The uids are synthetic.
struct Missed {
    mfd_missed m;
    Missed() { mfd_missed_reset(&m); }
    void ev(uint64_t t, uint8_t id, uint8_t cat, uint32_t uid, uint8_t flags = 0x18, bool quiet = false) {
        mfd_missed_event(&m, t, id, flags, cat, uid, quiet);
    }
    void ring(uint64_t t, uint32_t uid) { ev(t, 0, 1, uid, 0x1a); }
    void end(uint64_t t, uint32_t uid) { ev(t, 2, 1, uid, 0x1a); }
    void miss(uint64_t t, uint32_t uid, uint8_t flags = 0x18) { ev(t, 0, 2, uid, flags); }
    void gone(uint64_t t, uint32_t uid) { ev(t, 2, 2, uid); }
    unsigned n(uint64_t t) const { return mfd_missed_count(&m, t); }
};

void test_missed_regular_call() {
    Missed x;
    x.ring(1000, 10);
    assert(x.n(1000) == 0);  // ringing is not a miss
    x.end(20500, 10);
    assert(x.n(20500) == 0);  // not yet: no category 2
    x.miss(20530, 11);  // 30 ms later
    assert(x.n(20530) == 1);
    assert(x.n(600000) == 1);  // stays, nothing times it out
}

void test_missed_whatsapp_churn_counts_once() {
    Missed x;
    x.ring(1000, 20);
    x.end(23300, 20);
    x.miss(23420, 21);  // 120 ms later
    assert(x.n(23420) == 1);
    uint32_t uid = 21;
    for (uint64_t t = 24920; t < 40000; t += 1500) {  // Removed, then Added 1 ms later with a new uid, 1.5 s apart
        x.gone(t, uid);
        assert(x.n(t) == 1);  // a removal waiting out its settle time still counts
        x.miss(t + 1, ++uid);
        assert(x.n(t + 1) == 1 && x.n(t + 700) == 1);
    }
    assert(uid > 30);  // about ten re-adds in the run
    assert(x.n(60000) == 1);
}

void test_missed_two_calls_two_counts() {
    Missed x;
    x.ring(1000, 1);
    x.end(5000, 1);
    x.miss(5030, 2);
    x.ring(9000, 3);
    x.end(12000, 3);
    x.miss(12120, 4);
    assert(x.n(12120) == 2);
    x.gone(13620, 4);  // one churn step on the second
    x.miss(13621, 5);
    assert(x.n(13700) == 2);
    // two calls whose misses both churn: each replacement goes to the newest removal, the count stays 2
    x.gone(15000, 2);
    x.miss(15001, 6);
    assert(x.n(15002) == 2);
    x.gone(15120, 5);
    x.miss(15121, 7);
    assert(x.n(15200) == 2 && x.n(60000) == 2);
}

void test_missed_preexisting_and_quiet_never_count() {
    Missed x;
    // the backlog after a reconnect: a ringing call and missed calls, all flagged PreExisting
    x.ev(100, 0, 1, 0, 0x1d);
    x.ev(110, 2, 1, 0, 0x1d);
    x.ev(120, 0, 2, 1, 0x1c);
    x.ev(130, 0, 2, 2, 0x1d);
    assert(x.n(200) == 0 && x.n(60000) == 0);
    // a call that rings inside the quiet window is not followed, so its miss does not count
    x.ev(2000, 0, 1, 5, 0x1a, true);
    x.end(4000, 5);
    x.miss(4030, 6);
    assert(x.n(4100) == 0);
    // and a category 2 Added inside the quiet window does not count even right after a followed call
    x.ring(10000, 8);
    x.end(10500, 8);
    x.ev(10520, 0, 2, 9, 0x18, true);
    assert(x.n(10600) == 0);
    // a missed call with no ringing call before it (the board was not there) does not count
    x.miss(30000, 12);
    assert(x.n(30000) == 0);
}

void test_missed_answered_call_counts_nothing() {
    Missed x;
    x.ring(1000, 1);
    x.end(9000, 1);  // answered on the phone: Removed with no category 2 after it
    assert(x.n(9100) == 0 && x.n(20000) == 0);
    // a category 2 that arrives long after (an unrelated notification) is not this call's miss
    x.miss(9000 + MFD_MISSED_MATCH_MS, 3);
    assert(x.n(12000) == 0);
    // the window is half open: one millisecond inside counts
    x.ring(30000, 4);
    x.end(31000, 4);
    x.miss(31000 + MFD_MISSED_MATCH_MS - 1, 5);
    assert(x.n(33000) == 1);
    // the ring Removed twice, or a Removed of a uid never seen ringing, does not make a pending miss
    Missed y;
    y.end(500, 77);
    y.miss(520, 78);
    assert(y.n(600) == 0);
}

void test_missed_clear_on_removal() {
    Missed x;
    x.ring(1000, 1);
    x.end(2000, 1);
    x.miss(2030, 2);
    x.ring(5000, 3);
    x.end(6000, 3);
    x.miss(6120, 4);
    assert(x.n(7000) == 2);
    x.gone(10000, 2);  // regular call cleared on the phone, not replaced
    assert(x.n(10000) == 2);  // still waiting out the settle time
    assert(x.n(10000 + MFD_MISSED_SETTLE_MS - 1) == 2);
    assert(x.n(10000 + MFD_MISSED_SETTLE_MS) == 1);  // gone at exactly the settle time
    x.gone(20000, 4);
    x.gone(20000, 4);  // the same removal twice changes nothing
    assert(x.n(20000 + MFD_MISSED_SETTLE_MS) == 0);
    // a removal of an unknown uid changes nothing
    Missed y;
    y.ring(1, 1);
    y.end(2, 1);
    y.miss(3, 2);
    y.gone(100000, 99);
    assert(y.n(200000) == 1);
    // a later call counts again after the count went to zero
    x.ring(30000, 8);
    x.end(31000, 8);
    x.miss(31030, 9);
    assert(x.n(31030) == 1);
}

void test_missed_link_loss() {
    Missed x;
    x.ring(1000, 1);
    x.end(2000, 1);
    x.miss(2030, 2);
    x.ring(3000, 3);  // ringing when the link drops: cannot be followed to a miss
    x.ring(3100, 4);
    x.end(3500, 4);   // its end is a pending one when the link drops
    mfd_missed_link_lost(&x.m, 3600);
    x.miss(3620, 5);  // not counted: its call end was dropped
    assert(x.n(3600) == 0 && x.n(3700) == 0);  // owner decision: link loss resets the count to 0
    // the new connection numbers uids from 0 again: a removal of uid 2 there is another notification and changes nothing
    x.gone(8000, 2);
    assert(x.n(20000) == 0);
    // calls missed after the reconnect count again, and clear normally
    x.ring(30000, 0);
    x.end(31000, 0);
    x.miss(31030, 1);
    assert(x.n(31030) == 1);
    x.ring(40000, 2);
    x.end(41000, 2);
    x.miss(41030, 3);
    assert(x.n(41030) == 2);
    x.gone(42000, 1);
    assert(x.n(42000 + MFD_MISSED_SETTLE_MS) == 1);
    // a second drop wipes those too
    mfd_missed_link_lost(&x.m, 50000);
    assert(x.n(50000) == 0);
    // a removal in progress at link loss is gone too
    Missed y;
    y.ring(1, 1);
    y.end(2, 1);
    y.miss(3, 2);
    y.gone(1000, 2);
    mfd_missed_link_lost(&y.m, 1100);
    assert(y.n(1100) == 0);
    // power-off clears everything
    mfd_missed_reset(&x.m);
    assert(x.n(100000) == 0);
}

void test_missed_capacity_and_badge() {
    Missed x;
    for (unsigned i = 0; i < MFD_MISSED_MAX + 3; ++i) {  // more calls than entries: counted, never lost
        const uint64_t t = 1000 + i * 10000;
        x.ring(t, 100 + i);
        x.end(t + 500, 100 + i);
        x.miss(t + 530, 200 + i);
    }
    assert(x.n(1000000) == MFD_MISSED_MAX + 3);
    char b[4];
    mfd_missed_badge_text(0, b);
    assert(std::strcmp(b, "") == 0);
    mfd_missed_badge_text(1, b);
    assert(std::strcmp(b, "1") == 0);
    mfd_missed_badge_text(2, b);
    assert(std::strcmp(b, "2") == 0);
    mfd_missed_badge_text(9, b);
    assert(std::strcmp(b, "9") == 0);
    mfd_missed_badge_text(10, b);
    assert(std::strcmp(b, "9+") == 0);
    mfd_missed_badge_text(5000, b);
    assert(std::strcmp(b, "9+") == 0);
    // more ringing calls than the follow list holds: the oldest is dropped, the rest still work
    Missed y;
    for (uint32_t u = 1; u <= MFD_MISSED_RINGING_MAX + 2; ++u) y.ring(u, u);
    y.end(100, MFD_MISSED_RINGING_MAX + 2);
    y.miss(120, 50);
    assert(y.n(200) == 1);
    y.end(300, 1);  // dropped from the list: not followed
    y.miss(320, 51);
    assert(y.n(400) == 1);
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
    test_missed_regular_call();
    test_missed_whatsapp_churn_counts_once();
    test_missed_two_calls_two_counts();
    test_missed_preexisting_and_quiet_never_count();
    test_missed_answered_call_counts_nothing();
    test_missed_clear_on_removal();
    test_missed_link_loss();
    test_missed_capacity_and_badge();
    std::cout << "phone_alert_text_test: ok\n";
    return 0;
}
