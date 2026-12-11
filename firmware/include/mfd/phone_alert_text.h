#pragma once
// Phone alerts, the portable parts of the ANCS client (docs/research/phone-alerts.md): which apps raise an alert, which
// Notification Source events are fetched, a bounded request queue, and the cleaning of the sender name for the face.
// C and C++, header only, no I/O, no allocation. Host-tested by firmware/test/phone_alert_text_test.cpp.
//
// Privacy: the sender name is personal data. It lives in RAM for the life of an alert and is never logged.
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ---- Apps -----------------------------------------------------------------------------------------------------------
enum mfd_alert_app {
    MFD_ALERT_APP_NONE = 0,
    MFD_ALERT_APP_WHATSAPP = 1,
    MFD_ALERT_APP_IMESSAGE = 2,
    MFD_ALERT_APP_TEAMS = 3,
    MFD_ALERT_APP_PHONE = 4,  // calls only: the regular phone app, and the fallback for any other app (a plain handset icon)
};

static inline int mfd_alert_str_is(const char *id, size_t len, const char *want) {
    size_t i = 0;
    for (; i < len; ++i)
        if (want[i] == '\0' || id[i] != want[i])
            return 0;
    return want[i] == '\0';
}

// The AppIdentifier allowlist (owner, 2026-12-11). Exact match: WhatsApp Business (net.whatsapp.WhatsAppSMB) is
// deliberately not on it. net.whatsapp.WhatsApp and com.apple.MobileSMS were observed on the bench (2026-12-11); the
// Teams identifier is the expected one and has not been observed.
static inline enum mfd_alert_app mfd_alert_app_from_bundle(const char *id, size_t len) {
    if (mfd_alert_str_is(id, len, "net.whatsapp.WhatsApp"))
        return MFD_ALERT_APP_WHATSAPP;
    if (mfd_alert_str_is(id, len, "com.apple.MobileSMS"))
        return MFD_ALERT_APP_IMESSAGE;
    if (mfd_alert_str_is(id, len, "com.microsoft.skype.teams"))
        return MFD_ALERT_APP_TEAMS;
    return MFD_ALERT_APP_NONE;
}

// ---- Calls: which app an incoming call came from -----------------------------------------------------------------------
// Stage 2 decision (owner brief, 2026-12-11), made in one place. A category 1 (IncomingCall) notification is a call
// whatever app raised it: WhatsApp and Teams calls ring through CallKit and their bundle and category were not observed on
// the bench, so only the regular phone app (com.apple.mobilephone, observed) is certain. With MFD_ALERT_CALL_ACCEPT_ANY_APP
// set to 1, a call from any other app is accepted too and shown with the plain handset icon; set it to 0 and only the
// three named apps raise a call alert. WhatsApp Business (net.whatsapp.WhatsAppSMB) stays excluded as a source (owner,
// 2026-12-11), also for calls, whatever the fallback says.
#define MFD_ALERT_CALL_ACCEPT_ANY_APP 1  // PLACEHOLDER until WhatsApp and Teams calls are observed

static inline enum mfd_alert_app mfd_alert_call_app_from_bundle(const char *id, size_t len) {
    if (mfd_alert_str_is(id, len, "net.whatsapp.WhatsApp"))
        return MFD_ALERT_APP_WHATSAPP;
    if (mfd_alert_str_is(id, len, "com.microsoft.skype.teams"))
        return MFD_ALERT_APP_TEAMS;
    if (mfd_alert_str_is(id, len, "com.apple.mobilephone"))
        return MFD_ALERT_APP_PHONE;
    if (mfd_alert_str_is(id, len, "net.whatsapp.WhatsAppSMB"))
        return MFD_ALERT_APP_NONE;
#if MFD_ALERT_CALL_ACCEPT_ANY_APP
    return MFD_ALERT_APP_PHONE;
#else
    return MFD_ALERT_APP_NONE;
#endif
}

// ---- Notification Source events ---------------------------------------------------------------------------------
enum { MFD_ANCS_EVENT_ADDED = 0, MFD_ANCS_EVENT_MODIFIED = 1, MFD_ANCS_EVENT_REMOVED = 2 };
enum { MFD_ANCS_FLAG_SILENT = 0x01, MFD_ANCS_FLAG_IMPORTANT = 0x02, MFD_ANCS_FLAG_PREEXISTING = 0x04 };
enum { MFD_ANCS_CAT_INCOMING_CALL = 1, MFD_ANCS_CAT_MISSED_CALL = 2, MFD_ANCS_CAT_VOICEMAIL = 3 };

enum mfd_ancs_action {
    MFD_ANCS_IGNORE = 0,  // nothing is requested
    MFD_ANCS_FETCH,       // request the AppIdentifier of a message
    MFD_ANCS_FETCH_CALL,  // request the AppIdentifier of an incoming call
    MFD_ANCS_REMOVED,     // the notification is gone: clear a matching alert
};

// A new notification (Added, not PreExisting) is fetched. PreExisting events are the backlog iOS resends on every
// reconnect (about 100 on the bench, 99 of them flagged); they are skipped before any request. Modified events are not
// new messages. An IncomingCall (category 1) is a call alert, never a message, whichever app raised it. Missed calls
// and voicemail are skipped here (the missed-call badge is a later stage).
static inline enum mfd_ancs_action mfd_ancs_event_action(uint8_t event_id, uint8_t flags, uint8_t category) {
    if (event_id == MFD_ANCS_EVENT_REMOVED)
        return MFD_ANCS_REMOVED;
    if (event_id != MFD_ANCS_EVENT_ADDED || (flags & MFD_ANCS_FLAG_PREEXISTING))
        return MFD_ANCS_IGNORE;
    if (category == MFD_ANCS_CAT_INCOMING_CALL)
        return MFD_ANCS_FETCH_CALL;
    if (category == MFD_ANCS_CAT_MISSED_CALL || category == MFD_ANCS_CAT_VOICEMAIL)
        return MFD_ANCS_IGNORE;
    return MFD_ANCS_FETCH;
}

// ---- Quiet window after subscribing ---------------------------------------------------------------------------------
// After every reconnect iOS sent one stale notification of an allowlisted app without the PreExisting flag, about 1.2 s
// after the subscription (bench, 2026-12-11). Owner decision, 2026-12-11: for a fixed window after each completed
// subscription the client posts no alerts. Events inside it are dropped before any attribute request and counted.
// Accepted trade-off: a real message that arrives inside the window is lost. Removed events are not affected.
#define MFD_ANCS_QUIET_MS 3000u  // PLACEHOLDER: from the 1.2 s observed; confirm on the bench

struct mfd_ancs_quiet {
    int armed;           // a subscription has completed on this link
    uint64_t since_ms;   // when
    uint32_t dropped;    // events dropped inside a window, over the life of the client
};

static inline void mfd_ancs_quiet_start(struct mfd_ancs_quiet *q, uint64_t now_ms) {
    q->armed = 1;  // a new subscription restarts the window
    q->since_ms = now_ms;
}

static inline void mfd_ancs_quiet_stop(struct mfd_ancs_quiet *q) { q->armed = 0; }

// True while events are dropped: from the subscription up to, not including, MFD_ANCS_QUIET_MS later.
static inline int mfd_ancs_quiet_active(const struct mfd_ancs_quiet *q, uint64_t now_ms) {
    return q->armed && now_ms >= q->since_ms && now_ms - q->since_ms < MFD_ANCS_QUIET_MS;
}

// Decide an event with the window applied: a fetch inside the window becomes IGNORE and is counted.
static inline enum mfd_ancs_action mfd_ancs_event_action_quiet(struct mfd_ancs_quiet *q, uint64_t now_ms, uint8_t event_id,
                                                               uint8_t flags, uint8_t category) {
    const enum mfd_ancs_action action = mfd_ancs_event_action(event_id, flags, category);
    if ((action == MFD_ANCS_FETCH || action == MFD_ANCS_FETCH_CALL) && mfd_ancs_quiet_active(q, now_ms)) {
        ++q->dropped;
        return MFD_ANCS_IGNORE;
    }
    return action;
}

// ---- Bounded request queue --------------------------------------------------------------------------------------
// One Control Point request is in flight at a time; the rest wait here. Full: the oldest entry is dropped and counted.
#define MFD_ANCS_QUEUE_MAX 8

struct mfd_ancs_entry {
    uint32_t uid;
    uint8_t stage;  // 1 = AppIdentifier, 2 = Title
    uint8_t app;    // stage 2: the app found by stage 1
    uint8_t call;   // 1: an incoming call, 0: a message
};

struct mfd_ancs_queue {
    struct mfd_ancs_entry entry[MFD_ANCS_QUEUE_MAX];
    uint8_t head, count;
    uint32_t dropped;
};

static inline void mfd_ancs_queue_clear(struct mfd_ancs_queue *q) { q->head = q->count = 0; }

static inline void mfd_ancs_queue_push_kind(struct mfd_ancs_queue *q, uint32_t uid, uint8_t stage, uint8_t app, uint8_t call) {
    if (q->count == MFD_ANCS_QUEUE_MAX) {
        q->head = (uint8_t)((q->head + 1) % MFD_ANCS_QUEUE_MAX);
        --q->count;
        ++q->dropped;
    }
    struct mfd_ancs_entry *e = &q->entry[(q->head + q->count) % MFD_ANCS_QUEUE_MAX];
    e->uid = uid;
    e->stage = stage;
    e->app = app;
    e->call = call;
    ++q->count;
}

static inline void mfd_ancs_queue_push(struct mfd_ancs_queue *q, uint32_t uid, uint8_t stage, uint8_t app) {
    mfd_ancs_queue_push_kind(q, uid, stage, app, 0);
}

static inline int mfd_ancs_queue_pop(struct mfd_ancs_queue *q, struct mfd_ancs_entry *out) {
    if (!q->count)
        return 0;
    *out = q->entry[q->head];
    q->head = (uint8_t)((q->head + 1) % MFD_ANCS_QUEUE_MAX);
    --q->count;
    return 1;
}

// Removes every entry for `uid` (the notification was removed before its request was sent). Returns how many.
static inline unsigned mfd_ancs_queue_remove(struct mfd_ancs_queue *q, uint32_t uid) {
    unsigned removed = 0;
    uint8_t kept = 0;
    struct mfd_ancs_entry keep[MFD_ANCS_QUEUE_MAX];
    for (uint8_t i = 0; i < q->count; ++i) {
        const struct mfd_ancs_entry e = q->entry[(q->head + i) % MFD_ANCS_QUEUE_MAX];
        if (e.uid == uid)
            ++removed;
        else
            keep[kept++] = e;
    }
    for (uint8_t i = 0; i < kept; ++i)
        q->entry[i] = keep[i];
    q->head = 0;
    q->count = kept;
    return removed;
}

// ---- Sender name ------------------------------------------------------------------------------------------------
// The face's fonts draw printable ASCII only. The cleaned name is that, from the UTF-8 title:
//   - directional and zero-width marks (U+200B..U+200F, U+202A..U+202E, U+2060..U+206F, U+FEFF, ...), variation
//     selectors, combining marks, emoji and symbols are removed (WhatsApp starts every title with U+200E);
//   - Latin letters with accents become their base letters (Latin-1 and Latin Extended-A), a few curly punctuation
//     marks become ASCII, other writing systems become '?' (one for each run);
//   - controls and spaces collapse to single spaces; the ends are trimmed;
//   - bytes that are not valid UTF-8, and a sequence cut off at the end (ANCS cuts at a byte count), are skipped.
// Returns the length; `out` is always NUL terminated (cap >= 1).
#define MFD_ALERT_SENDER_MAX 64  // bytes of the cleaned name including the NUL

static inline const char *mfd_alert_ascii_for(uint32_t cp) {
    static const char latin_ext_a[] = "AaAaAaCcCcCcCcDd" "DdEeEeEeEeEeGgGg" "GgGgHhHhIiIiIiIi" "IiIiJjKkkLlLlLlL"
                                      "lLlNnNnNnnNnOoOo" "OoOoRrRrRrSsSsSs" "SsTtTtTtUuUuUuUu" "UuUuWwYyYZzZzZzs";
    static const char latin1_upper[] = "AAAAAAACEEEEIIII" "DNOOOOO?OUUUUYTs";  // U+00C0..U+00DF; entries 6, 23, 30, 31 special
    static const char latin1_lower[] = "aaaaaaaceeeeiiii" "dnooooo?ouuuuyty";  // U+00E0..U+00FF
    static char one[2];
    if (cp >= 0xC0 && cp <= 0xFF) {
        switch (cp) {
        case 0xC6: return "AE";
        case 0xDE: return "Th";
        case 0xDF: return "ss";
        case 0xE6: return "ae";
        case 0xFE: return "th";
        case 0xD7:
        case 0xF7: return "";
        default: break;
        }
        one[0] = cp < 0xE0 ? latin1_upper[cp - 0xC0] : latin1_lower[cp - 0xE0];
        one[1] = '\0';
        return one;
    }
    if (cp >= 0x100 && cp <= 0x17F) {
        switch (cp) {
        case 0x132: return "IJ";
        case 0x133: return "ij";
        case 0x149: return "'n";
        case 0x152: return "OE";
        case 0x153: return "oe";
        default: break;
        }
        one[0] = latin_ext_a[cp - 0x100];
        one[1] = '\0';
        return one;
    }
    switch (cp) {
    case 0xA0:
    case 0x3000: return " ";
    case 0x2018: case 0x2019: case 0x201A: case 0x201B: return "'";
    case 0x201C: case 0x201D: case 0x201E: case 0x201F: return "\"";
    case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2015: return "-";
    case 0x2026: return "...";
    default: break;
    }
    if ((cp >= 0x2000 && cp <= 0x200A) || cp == 0x2028 || cp == 0x2029 || cp == 0x202F || cp == 0x205F)
        return " ";
    // Removed: marks, joiners, selectors, combining marks, tags, symbols, emoji, private use, specials.
    if (cp == 0xAD || cp == 0x34F || cp == 0x61C || cp == 0x180E || cp == 0xFEFF)
        return "";
    if ((cp >= 0x80 && cp < 0xC0) || (cp >= 0x300 && cp <= 0x36F) || (cp >= 0x2000 && cp <= 0x2BFF) ||
        (cp >= 0x2E00 && cp <= 0x2E7F) || (cp >= 0x3001 && cp <= 0x303F) || (cp >= 0xE000 && cp <= 0xF8FF) ||
        (cp >= 0xFE00 && cp <= 0xFE0F) || (cp >= 0xFFF0 && cp <= 0xFFFF) || cp >= 0x1F000)
        return "";
    return "?";  // another writing system: the face has no glyphs for it
}

static inline size_t mfd_alert_clean_title(const uint8_t *in, size_t n, char *out, size_t cap) {
    size_t used = 0;
    int pending_space = 0, last_question = 0;
    if (cap == 0)
        return 0;
    for (size_t i = 0; i < n && used + 1 < cap;) {
        const uint8_t b = in[i];
        uint32_t cp;
        size_t len;
        if (b < 0x80) {
            cp = b;
            len = 1;
        } else if (b >= 0xC2 && b <= 0xDF) {
            len = 2;
            cp = b & 0x1Fu;
        } else if (b >= 0xE0 && b <= 0xEF) {
            len = 3;
            cp = b & 0x0Fu;
        } else if (b >= 0xF0 && b <= 0xF4) {
            len = 4;
            cp = b & 0x07u;
        } else {
            ++i;  // a stray continuation byte or an invalid lead
            continue;
        }
        if (i + len > n)
            break;  // cut off at the end
        int ok = 1;
        for (size_t k = 1; k < len; ++k) {
            if ((in[i + k] & 0xC0) != 0x80) {
                ok = 0;
                break;
            }
            cp = (cp << 6) | (in[i + k] & 0x3Fu);
        }
        if (!ok) {
            ++i;
            continue;
        }
        i += len;
        const char *text;
        char single[2];
        if (cp < 0x20 || cp == 0x7F) {
            text = " ";
        } else if (cp < 0x80) {
            single[0] = (char)cp;
            single[1] = '\0';
            text = single;
        } else {
            text = mfd_alert_ascii_for(cp);
        }
        for (const char *p = text; *p; ++p) {
            if (*p == ' ') {
                pending_space = used != 0;
                last_question = 0;
                continue;
            }
            if (*p == '?' && last_question && cp >= 0x80)
                continue;  // one '?' per run of foreign letters
            if (pending_space && used + 2 < cap) {
                out[used++] = ' ';
            }
            pending_space = 0;
            if (used + 1 >= cap)
                break;
            out[used++] = *p;
            last_question = *p == '?' && cp >= 0x80;
        }
    }
    out[used] = '\0';
    return used;
}

#ifdef __cplusplus
}
#endif
