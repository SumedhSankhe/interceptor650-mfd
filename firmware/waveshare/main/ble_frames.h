// Portable framing for the BLE bench. Shared with the host unit test; no ESP-IDF dependencies.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FRAME_MIN 5
#define FRAME_MAX 512
#define ELM_MAX_DATA 64
#define ELM_TEXT_MAX (1 + 8 + 3 * ELM_MAX_DATA + 3)

// kind, big-endian sequence, then a deterministic body. Kind B carries synthetic
// millivolts and decidegrees; kind N a synthetic maneuver and metres. A lower-case
// kind is the echo of the same upper-case frame with every body byte inverted by 0x5a.
uint8_t frame_byte(char kind, uint32_t seq, size_t index);
void frame_build(uint8_t *out, char kind, uint32_t seq, size_t size);
bool frame_check(const uint8_t *data, size_t size, char *kind, uint32_t *seq);

struct seq_track {
    uint32_t count, last, missing, duplicate, reordered, corrupt;
    uint64_t bytes;
    int64_t first_us, last_us, min_gap_us, max_gap_us;
};
void seq_track_add(struct seq_track *track, bool valid, uint32_t seq, size_t size, int64_t now_us);

// Synthetic adapter-style text exchange: a CR-terminated request and a reply that
// ends with a '>' prompt and may arrive in arbitrary chunks. These are not ELM327 commands.
size_t elm_request(char *out, uint32_t seq, unsigned data_bytes);
size_t elm_response(char *out, uint32_t seq, unsigned data_bytes);
bool elm_parse_request(const char *text, size_t length, uint32_t *seq, unsigned *data_bytes);
struct elm_assembler {
    char text[ELM_TEXT_MAX + 1];
    size_t used;
};
// Returns 1 when the prompt completed the reply, 0 when more is needed and -1 on
// overflow or data after the prompt. The caller resets `used` before each request.
int elm_feed(struct elm_assembler *assembler, const uint8_t *chunk, size_t length);

// Synthetic metric polling for the concurrent bench: "M<seq:8 hex><metric:2 hex>\r" and a reply
// "R<seq:8 hex> <payload>\r\r>" assembled with elm_feed(). The encodings are bench-defined and
// deterministic in the sequence number. They are not OBD-II PIDs, ELM327 commands or ECU values.
enum metric {
    METRIC_BATTERY = 1,     // two bytes, millivolts
    METRIC_OIL = 2,         // one byte, degrees Celsius + 40
    METRIC_INTAKE = 3,      // one byte, degrees Celsius + 40
    METRIC_RPM = 4,         // two bytes, quarter revolutions per minute (candidate metric only)
    METRIC_UNSUPPORTED = 5, // reply "?"
    METRIC_UNAVAILABLE = 6, // reply "NA"
    METRIC_LAST = METRIC_UNAVAILABLE
};
size_t metric_request(char *out, uint32_t seq, unsigned metric);
bool metric_parse_request(const char *text, size_t length, uint32_t *seq, unsigned *metric);
size_t metric_response(char *out, uint32_t seq, unsigned metric);
// Decoded value of a supported metric for one sequence number (millivolts, degrees Celsius or rpm).
int metric_value(uint32_t seq, unsigned metric);

// Bluetooth Current Time characteristic layout (10 bytes, little-endian year). Returns false for
// an out-of-range field. Day of week and adjust reason are not checked.
#define CTIME_SIZE 10
bool ctime_decode(const uint8_t *value, size_t size, int64_t *unix_s, unsigned *fraction256);
