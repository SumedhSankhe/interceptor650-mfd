// Unified link log: one line format for the phone (Royal Enfield app, Tripper pod) link and the OBD adapter link,
// and the counters behind the periodic LINKSTAT line. Logging only: nothing here changes how a link behaves.
// The counters and the LINKSTAT format are portable (include/mfd/link_stats.hpp); the line reference is
// docs/log-download.md ("Link and bus lines").
//
//   LINK src=<phone|obd> ev=<event> [key=value ...]     one line per event, through ESP_LOGI with tag "link"
//
// Threading: link_event and the link_note_* calls may come from any task. Each counter has one writing task (see
// link_stats.hpp); link_stat_log() is called by one task only (the OBD supervisor, every 5 s).
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { LINK_PHONE = 0, LINK_OBD = 1 } link_src_t;

// Logs "LINK src=<src> ev=<ev> <printf-formatted key=value fields>". fmt must not be empty (use link_event_bare).
// Values must not contain spaces; the fields are cut at 150 characters.
void link_event(link_src_t src, const char *ev, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
void link_event_bare(link_src_t src, const char *ev); // "LINK src=<src> ev=<ev>" with no fields

void link_note_connect(link_src_t src, int ready); // a connection was made: ++connects; ready=1 up, 0 linking
void link_note_ready(link_src_t src);              // a linking connection became usable
void link_note_down(link_src_t src);               // the link is gone (a failed attempt, or after a disconnect)
void link_note_disconnect(link_src_t src, int reason); // ++disconnects, remember the reason, down
void link_note_rx(link_src_t src);                 // phone: a pod frame; obd: an OBD value the application accepted
void link_note_bad(link_src_t src);                // phone: a frame the pod frame check refused
void link_note_aux(link_src_t src);                // obd: the adapter answered (any reply text)
void link_stat_log(void);                          // one LINKSTAT line

#ifdef __cplusplus
}
#endif
