#include "ble_frames.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

uint8_t frame_byte(char kind, uint32_t seq, size_t index) {
    const char upper = (char)toupper((unsigned char)kind);
    uint8_t value;
    if (index == 0)
        return (uint8_t)kind;
    if (index < 5)
        return (uint8_t)(seq >> (32 - 8 * index));
    value = (uint8_t)(seq + index * 31);
    if (upper == 'B' && index < 9) {
        const uint16_t millivolts = (uint16_t)(11800 + seq % 2600);
        const uint16_t decidegrees = (uint16_t)(150 + seq % 900);
        const uint16_t field = index < 7 ? millivolts : decidegrees;
        value = (uint8_t)(index % 2 ? field >> 8 : field);
    } else if (upper == 'N' && index < 10) {
        const uint32_t metres = 50 + seq % 1951;
        value = index == 5 ? (uint8_t)(1 + seq % 9) : (uint8_t)(metres >> (8 * (9 - index)));
    }
    return kind == upper ? value : (uint8_t)(value ^ 0x5a);
}

void frame_build(uint8_t *out, char kind, uint32_t seq, size_t size) {
    for (size_t i = 0; i < size; ++i)
        out[i] = frame_byte(kind, seq, i);
}

bool frame_check(const uint8_t *data, size_t size, char *kind, uint32_t *seq) {
    if (size < FRAME_MIN || size > FRAME_MAX || !isalpha(data[0]))
        return false;
    *kind = (char)data[0];
    *seq = (uint32_t)data[1] << 24 | (uint32_t)data[2] << 16 | (uint32_t)data[3] << 8 | data[4];
    for (size_t i = 5; i < size; ++i)
        if (data[i] != frame_byte(*kind, *seq, i))
            return false;
    return true;
}

void seq_track_add(struct seq_track *track, bool valid, uint32_t seq, size_t size, int64_t now_us) {
    if (!valid) {
        ++track->corrupt;
        return;
    }
    if (track->count) {
        const int64_t gap = now_us - track->last_us;
        if (seq == track->last) {
            ++track->duplicate;
            return;
        }
        if (seq < track->last) {
            ++track->reordered;
            return;
        }
        track->missing += seq - track->last - 1;
        if (track->count == 1 || gap < track->min_gap_us)
            track->min_gap_us = gap;
        if (gap > track->max_gap_us)
            track->max_gap_us = gap;
    } else {
        track->first_us = now_us;
    }
    ++track->count;
    track->bytes += size;
    track->last = seq;
    track->last_us = now_us;
}

size_t elm_request(char *out, uint32_t seq, unsigned data_bytes) {
    return (size_t)sprintf(out, "Q%08X%02X\r", (unsigned)seq, data_bytes);
}

size_t elm_response(char *out, uint32_t seq, unsigned data_bytes) {
    size_t used = (size_t)sprintf(out, "R%08X", (unsigned)seq);
    for (unsigned i = 0; i < data_bytes; ++i)
        used += (size_t)sprintf(out + used, " %02X", frame_byte('E', seq, 5 + i));
    memcpy(out + used, "\r\r>", 4);
    return used + 3;
}

bool elm_parse_request(const char *text, size_t length, uint32_t *seq, unsigned *data_bytes) {
    unsigned sequence, count;
    char tail;
    char copy[13];
    if (length != 12 || text[0] != 'Q' || text[11] != '\r')
        return false;
    for (size_t i = 1; i < 11; ++i)
        if (!isxdigit((unsigned char)text[i]) || islower((unsigned char)text[i]))
            return false;
    memcpy(copy, text, 12);
    copy[12] = 0;
    if (sscanf(copy, "Q%8X%2X%c", &sequence, &count, &tail) != 3 || tail != '\r' ||
        !count || count > ELM_MAX_DATA)
        return false;
    *seq = sequence;
    *data_bytes = count;
    return true;
}

int elm_feed(struct elm_assembler *assembler, const uint8_t *chunk, size_t length) {
    if (assembler->used && assembler->text[assembler->used - 1] == '>')
        return -1;
    if (length > ELM_TEXT_MAX - assembler->used) {
        assembler->used = ELM_TEXT_MAX;
        assembler->text[ELM_TEXT_MAX - 1] = '!';
        return -1;
    }
    for (size_t i = 0; i + 1 < length; ++i)
        if (chunk[i] == '>')
            return -1;
    memcpy(assembler->text + assembler->used, chunk, length);
    assembler->used += length;
    assembler->text[assembler->used] = 0;
    return length && chunk[length - 1] == '>' ? 1 : 0;
}

int metric_value(uint32_t seq, unsigned metric) {
    switch (metric) {
    case METRIC_BATTERY:
        return 11800 + (int)(seq % 2600);
    case METRIC_OIL:
        return 15 + (int)(seq % 120);
    case METRIC_INTAKE:
        return 5 + (int)(seq % 45);
    case METRIC_RPM:
        return (int)(seq % 9000);
    default:
        return 0;
    }
}

size_t metric_request(char *out, uint32_t seq, unsigned metric) {
    return (size_t)sprintf(out, "M%08X%02X\r", (unsigned)seq, metric);
}

bool metric_parse_request(const char *text, size_t length, uint32_t *seq, unsigned *metric) {
    unsigned sequence, id;
    char copy[13];
    if (length != 12 || text[0] != 'M' || text[11] != '\r')
        return false;
    for (size_t i = 1; i < 11; ++i)
        if (!isxdigit((unsigned char)text[i]) || islower((unsigned char)text[i]))
            return false;
    memcpy(copy, text, 12);
    copy[12] = 0;
    if (sscanf(copy, "M%8X%2X", &sequence, &id) != 2 || !id || id > METRIC_LAST)
        return false;
    *seq = sequence;
    *metric = id;
    return true;
}

size_t metric_response(char *out, uint32_t seq, unsigned metric) {
    size_t used = (size_t)sprintf(out, "R%08X", (unsigned)seq);
    const int value = metric_value(seq, metric);
    switch (metric) {
    case METRIC_BATTERY:
        used += (size_t)sprintf(out + used, " %02X %02X", (unsigned)value >> 8, (unsigned)value & 0xff);
        break;
    case METRIC_OIL:
    case METRIC_INTAKE:
        used += (size_t)sprintf(out + used, " %02X", (unsigned)(value + 40));
        break;
    case METRIC_RPM:
        used += (size_t)sprintf(out + used, " %02X %02X", (unsigned)(value * 4) >> 8,
                                (unsigned)(value * 4) & 0xff);
        break;
    case METRIC_UNSUPPORTED:
        used += (size_t)sprintf(out + used, " ?");
        break;
    default:
        used += (size_t)sprintf(out + used, " NA");
        break;
    }
    memcpy(out + used, "\r\r>", 4);
    return used + 3;
}

static int64_t days_from_civil(int year, unsigned month, unsigned day) {
    year -= month <= 2;
    const int64_t era = (year >= 0 ? year : year - 399) / 400;
    const unsigned yoe = (unsigned)(year - era * 400);
    const unsigned doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

bool ctime_decode(const uint8_t *value, size_t size, int64_t *unix_s, unsigned *fraction256) {
    static const uint8_t month_days[12] = {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (size < CTIME_SIZE)
        return false;
    const unsigned year = value[0] | (unsigned)value[1] << 8, month = value[2], day = value[3];
    const unsigned hour = value[4], minute = value[5], second = value[6];
    if (year < 1582 || year > 9999 || month < 1 || month > 12 || day < 1 ||
        day > month_days[month - 1] || hour > 23 || minute > 59 || second > 59)
        return false;
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    if (month == 2 && day == 29 && !leap)
        return false;
    *unix_s = days_from_civil((int)year, month, day) * 86400 + hour * 3600 + minute * 60 + second;
    *fraction256 = value[8];
    return true;
}
