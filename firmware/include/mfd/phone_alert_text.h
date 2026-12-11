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
// and voicemail are skipped here (the missed-call badge, Stage 3, follows them in mfd_missed_event below).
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

// ---- Missed calls: the count behind the badge (Stage 3) ----------------------------------------------------------------
// Owner decisions, 2026-12-11: no popup, a small badge with a count beside the clock; only calls missed while the board is
// connected count (missed calls resent on reconnect are flagged PreExisting and never count); the count clears when the
// phone removes the missed-call notification, or when the board powers off (RAM only), whichever comes first.
//
// The rule rests on the Stage 2 bench log (2026-12-11, docs/research/phone-alerts.md "Stage 3"):
//  - Regular call: the ringing notification (category 1, uid A) is Removed, and 30 ms later a category 2 notification (uid B)
//    is Added. WhatsApp call: the same, 120 ms later.
//  - A WhatsApp missed-call notification is then Removed and re-Added with a NEW uid about every 1.5 s, the Added event 1 ms
//    after the Removed one, for at least 11 s (observed uids B, C, D, E, F ...). Counting Added events would overcount.
// So a missed call is counted once, when a category 2 Added event follows the end of a ringing call this board saw while
// connected (a Removed event of a category 1 uid that was Added, not PreExisting and outside the quiet window) within
// MFD_MISSED_MATCH_MS. A category 2 Added event right after the Removed event of a counted notification is the phone
// replacing it (the churn): it takes over the entry and adds nothing. A counted notification that is Removed and not
// replaced within MFD_MISSED_SETTLE_MS is gone: the call leaves the count. A call that ends with no category 2 after it
// (answered, or declined) counts nothing. The notification's app is not part of the rule: the event carries none, and the
// log does not need it.
//
// Link loss (also a Service Changed resubscription): the counted calls stay, because the owner named only removal and
// power-off as clearing. Their uids belong to the lost connection (a new connection numbers from 0 again, bench), so the
// phone removing them later cannot be matched: they leave the count only at power-off. A removal already in progress is
// taken as done. A ringing call or a pending end is dropped: it can no longer be followed to a miss.
#define MFD_MISSED_MATCH_MS 2000u   // max gap from a ringing call's end to its category 2 Added (observed 30 and 120 ms)
#define MFD_MISSED_SETTLE_MS 2000u  // a removed notification not re-added within this is gone (churn gap observed: 1 ms)
#define MFD_MISSED_MAX 16           // tracked missed calls; more are counted but can only clear at power-off
#define MFD_MISSED_RINGING_MAX 4    // ringing calls followed at once
#define MFD_MISSED_BADGE_CAP 9      // the badge shows 9+ above this

struct mfd_missed_entry {
    uint32_t uid;
    uint64_t removed_ms;
    uint8_t used;
    uint8_t removed;  // the phone removed it at removed_ms; gone for good MFD_MISSED_SETTLE_MS later unless replaced
    uint8_t orphan;   // its connection was lost: a uid can no longer be matched to it
};

struct mfd_missed {
    uint32_t ringing[MFD_MISSED_RINGING_MAX];  // uids of calls seen ringing (new, outside the quiet window)
    uint8_t ringing_count;
    uint64_t ended_ms[MFD_MISSED_RINGING_MAX];  // when a followed call ended: waiting for its category 2
    uint8_t ended_count;
    struct mfd_missed_entry entry[MFD_MISSED_MAX];
    uint32_t overflow;  // counted missed calls that did not fit in `entry`
};

static inline void mfd_missed_reset(struct mfd_missed *m) {  // power-off: the count lives in RAM only
    m->ringing_count = 0;
    m->ended_count = 0;
    m->overflow = 0;
    for (unsigned i = 0; i < MFD_MISSED_MAX; ++i)
        m->entry[i].used = 0;
}

static inline int mfd_missed_gone(const struct mfd_missed_entry *e, uint64_t now_ms) {
    return e->removed && now_ms >= e->removed_ms && now_ms - e->removed_ms >= MFD_MISSED_SETTLE_MS;
}

// Bring the state up to now_ms: drop removals that were not replaced and ends that found no category 2.
static inline void mfd_missed_settle(struct mfd_missed *m, uint64_t now_ms) {
    for (unsigned i = 0; i < MFD_MISSED_MAX; ++i)
        if (m->entry[i].used && mfd_missed_gone(&m->entry[i], now_ms))
            m->entry[i].used = 0;
    uint8_t keep = 0;
    for (uint8_t i = 0; i < m->ended_count; ++i)
        if (now_ms < m->ended_ms[i] || now_ms - m->ended_ms[i] < MFD_MISSED_MATCH_MS)
            m->ended_ms[keep++] = m->ended_ms[i];
    m->ended_count = keep;
}

// Missed calls in the count at now_ms (a removal still waiting out its settle time counts).
static inline unsigned mfd_missed_count(const struct mfd_missed *m, uint64_t now_ms) {
    unsigned n = m->overflow;
    for (unsigned i = 0; i < MFD_MISSED_MAX; ++i)
        if (m->entry[i].used && !mfd_missed_gone(&m->entry[i], now_ms))
            ++n;
    return n;
}

// One Notification Source event, as the client receives it. `quiet` is true inside the quiet window after a subscription.
static inline void mfd_missed_event(struct mfd_missed *m, uint64_t now_ms, uint8_t event_id, uint8_t flags, uint8_t category,
                                    uint32_t uid, int quiet) {
    mfd_missed_settle(m, now_ms);
    if (event_id == MFD_ANCS_EVENT_ADDED) {
        if ((flags & MFD_ANCS_FLAG_PREEXISTING) || quiet)
            return;  // the backlog and the stale notification after a subscription never count
        if (category == MFD_ANCS_CAT_INCOMING_CALL) {
            for (uint8_t i = 0; i < m->ringing_count; ++i)
                if (m->ringing[i] == uid)
                    return;
            if (m->ringing_count == MFD_MISSED_RINGING_MAX) {  // drop the oldest
                for (uint8_t i = 1; i < m->ringing_count; ++i)
                    m->ringing[i - 1] = m->ringing[i];
                --m->ringing_count;
            }
            m->ringing[m->ringing_count++] = uid;
        } else if (category == MFD_ANCS_CAT_MISSED_CALL) {
            if (m->ended_count) {  // a followed call just ended: this is its miss (the oldest end first)
                for (uint8_t i = 1; i < m->ended_count; ++i)
                    m->ended_ms[i - 1] = m->ended_ms[i];
                --m->ended_count;
                for (unsigned i = 0; i < MFD_MISSED_MAX; ++i) {
                    if (!m->entry[i].used) {
                        m->entry[i].used = 1;
                        m->entry[i].uid = uid;
                        m->entry[i].removed = 0;
                        m->entry[i].orphan = 0;
                        m->entry[i].removed_ms = 0;
                        return;
                    }
                }
                ++m->overflow;
                return;
            }
            // The phone replacing a counted notification (removed, then added with a new uid): the newest removal takes it.
            int best = -1;
            for (unsigned i = 0; i < MFD_MISSED_MAX; ++i)
                if (m->entry[i].used && m->entry[i].removed && !m->entry[i].orphan &&
                    (best < 0 || m->entry[i].removed_ms >= m->entry[best].removed_ms))
                    best = (int)i;
            if (best >= 0) {
                m->entry[best].uid = uid;
                m->entry[best].removed = 0;
            }
        }
    } else if (event_id == MFD_ANCS_EVENT_REMOVED) {
        if (category == MFD_ANCS_CAT_INCOMING_CALL) {
            for (uint8_t i = 0; i < m->ringing_count; ++i) {
                if (m->ringing[i] != uid)
                    continue;
                for (uint8_t j = (uint8_t)(i + 1); j < m->ringing_count; ++j)
                    m->ringing[j - 1] = m->ringing[j];
                --m->ringing_count;
                if (m->ended_count == MFD_MISSED_RINGING_MAX) {
                    for (uint8_t j = 1; j < m->ended_count; ++j)
                        m->ended_ms[j - 1] = m->ended_ms[j];
                    --m->ended_count;
                }
                m->ended_ms[m->ended_count++] = now_ms;
                break;
            }
        } else if (category == MFD_ANCS_CAT_MISSED_CALL) {
            for (unsigned i = 0; i < MFD_MISSED_MAX; ++i)
                if (m->entry[i].used && !m->entry[i].orphan && !m->entry[i].removed && m->entry[i].uid == uid) {
                    m->entry[i].removed = 1;
                    m->entry[i].removed_ms = now_ms;
                    break;
                }
        }
    }
}

// The phone link was lost or the subscription restarted: see "Link loss" above.
static inline void mfd_missed_link_lost(struct mfd_missed *m, uint64_t now_ms) {
    (void)now_ms;
    m->ringing_count = 0;
    m->ended_count = 0;
    for (unsigned i = 0; i < MFD_MISSED_MAX; ++i) {
        if (!m->entry[i].used)
            continue;
        if (m->entry[i].removed)
            m->entry[i].used = 0;  // the phone had removed it: done
        else
            m->entry[i].orphan = 1;
    }
}

// The badge text for a count: "" for none, "1" to "9", "9+" above the cap. `out` holds at least 3 bytes.
static inline void mfd_missed_badge_text(unsigned count, char *out) {
    if (count == 0) {
        out[0] = '\0';
    } else if (count > MFD_MISSED_BADGE_CAP) {
        out[0] = (char)('0' + MFD_MISSED_BADGE_CAP);
        out[1] = '+';
        out[2] = '\0';
    } else {
        out[0] = (char)('0' + count);
        out[1] = '\0';
    }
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
