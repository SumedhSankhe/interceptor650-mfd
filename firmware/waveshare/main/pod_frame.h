// Tripper pod frame helpers: pure C, no ESP-IDF or NimBLE dependency (host-testable).
// Every frame is 20 bytes: 18 payload bytes, then CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF, no
// reflection, no final XOR) over bytes 0-17, big-endian in bytes 18-19. Measured on the owner's pod, 2026-12-02.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define POD_FRAME_SIZE 20
#define POD_PAYLOAD_SIZE 18

static inline uint16_t pod_crc16(const uint8_t *data, size_t size) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < size; ++i) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    }
    return crc;
}

// Length 20 and a matching CRC.
static inline bool pod_frame_valid(const uint8_t *frame, size_t size) {
    return size == POD_FRAME_SIZE &&
           pod_crc16(frame, POD_PAYLOAD_SIZE) == (uint16_t)(((uint16_t)frame[18] << 8) | frame[19]);
}

// The hour byte of the app's set-time frame `50 hh mm`: bits 7-6 the half of the day, bits 5-0 the 12-hour hour.
// Observed from the official iOS app: 0x89 at 9:52 PM, 0x8A at 10:3x PM, 0x8B at 11:51 PM (2026-12-02) and 0x4C at
// 12:08 AM (2026-12-03), so 10 = PM and 01 = AM, with midnight sent as 12 AM. 12 PM (expected 0x8C) is not yet
// captured. Any other half code or hour is refused.
static inline bool pod_time_hour24(uint8_t hour_byte, unsigned *hour24) {
    const unsigned half = hour_byte >> 6, h12 = hour_byte & 0x3F;
    if ((half != 1 && half != 2) || h12 < 1 || h12 > 12)
        return false;
    *hour24 = h12 % 12 + (half == 2 ? 12 : 0);
    return true;
}

// Builds a frame from up to 18 payload bytes (the rest zero).
static inline void pod_frame_build(uint8_t out[POD_FRAME_SIZE], const uint8_t *payload, size_t size) {
    memset(out, 0, POD_FRAME_SIZE);
    if (size > POD_PAYLOAD_SIZE)
        size = POD_PAYLOAD_SIZE;
    if (payload && size)
        memcpy(out, payload, size);
    const uint16_t crc = pod_crc16(out, POD_PAYLOAD_SIZE);
    out[18] = (uint8_t)(crc >> 8);
    out[19] = (uint8_t)crc;
}
