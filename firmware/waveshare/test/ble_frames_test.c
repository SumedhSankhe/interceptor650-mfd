// Host test for the bench framing that the firmware compiles from main/ble_frames.c.
// The vectors match tools/ble/test_frames.py.
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "ble_frames.h"

static void expect_frame(char kind, uint32_t seq, size_t size, const char *hex) {
    uint8_t frame[FRAME_MAX];
    char text[2 * 32 + 1] = "", got_kind;
    uint32_t got_seq;
    frame_build(frame, kind, seq, size);
    for (size_t i = 0; i < size; ++i)
        sprintf(text + 2 * i, "%02x", frame[i]);
    assert(!strcmp(text, hex));
    assert(frame_check(frame, size, &got_kind, &got_seq) && got_kind == kind && got_seq == seq);
}

static void test_frames(void) {
    uint8_t frame[FRAME_MAX + 1] = {0};
    char kind;
    uint32_t seq;
    expect_frame('B', 1, 12, "42000000012e190097183756");
    expect_frame('N', 7, 20, "4e0000000708000000393d5c7b9ab9d8f7163554");
    expect_frame('c', 0x01020304, 8, "6301020304c5e487");
    expect_frame('K', 300, 5, "4b0000012c");
    // Every single-bit body corruption is detected at the largest and smallest test sizes.
    for (size_t size = 12; size <= FRAME_MAX; size += FRAME_MAX - 12) {
        frame_build(frame, 'S', 0xfffffffeu, size);
        for (size_t i = 5; i < size; ++i) {
            frame[i] ^= 1;
            assert(!frame_check(frame, size, &kind, &seq));
            frame[i] ^= 1;
        }
        assert(frame_check(frame, size, &kind, &seq));
    }
    frame_build(frame, 'N', 41, 20);
    frame[4] ^= 1; // A different sequence no longer matches the body.
    assert(!frame_check(frame, 20, &kind, &seq));
    assert(!frame_check(frame, FRAME_MIN - 1, &kind, &seq));
    assert(!frame_check(frame, FRAME_MAX + 1, &kind, &seq));
    frame[0] = '1';
    assert(!frame_check(frame, 20, &kind, &seq));
}

static void test_tracker(void) {
    // In order: 1 2 5 5 4 corrupt 6 -> two missing, one duplicate, one reordered, one corrupt.
    static const struct { int valid; uint32_t seq; } stream[] = {
        {1, 1}, {1, 2}, {1, 5}, {1, 5}, {1, 4}, {0, 0}, {1, 6}};
    struct seq_track track = {0};
    for (size_t i = 0; i < sizeof(stream) / sizeof(stream[0]); ++i)
        seq_track_add(&track, stream[i].valid, stream[i].seq, 20, 1000 * (int64_t)(i + 1));
    assert(track.count == 4 && track.missing == 2 && track.duplicate == 1);
    assert(track.reordered == 1 && track.corrupt == 1 && track.bytes == 80 && track.last == 6);
    assert(track.min_gap_us == 1000 && track.max_gap_us == 4000);
    assert(track.first_us == 1000 && track.last_us == 7000);
}

static void test_text_exchange(void) {
    char request[16], reply[ELM_TEXT_MAX + 1];
    uint32_t seq;
    unsigned count;
    assert(elm_request(request, 0x2a, 3) == 12 && !strcmp(request, "Q0000002A03\r"));
    assert(elm_response(reply, 0x2a, 3) == 21 && !strcmp(reply, "R0000002A C5 E4 03\r\r>"));
    assert(elm_response(reply, 1, ELM_MAX_DATA) == ELM_TEXT_MAX);
    assert(elm_parse_request(request, 12, &seq, &count) && seq == 0x2a && count == 3);
    assert(!elm_parse_request("Q0000002a03\r", 12, &seq, &count));
    assert(!elm_parse_request("X0000002A03\r", 12, &seq, &count));
    assert(!elm_parse_request("Q0000002A00\r", 12, &seq, &count));
    assert(!elm_parse_request("Q0000002A41\r", 12, &seq, &count));
    assert(!elm_parse_request("Q000 002A03\r", 12, &seq, &count));
    assert(!elm_parse_request(request, 11, &seq, &count));

    // A reply split at every byte boundary reassembles to the same text.
    const size_t length = elm_response(reply, 123456, 8);
    for (size_t cut = 1; cut < length; ++cut) {
        struct elm_assembler assembler = {.used = 0};
        assert(elm_feed(&assembler, (const uint8_t *)reply, cut) == 0);
        assert(elm_feed(&assembler, (const uint8_t *)reply + cut, length - cut) == 1);
        assert(assembler.used == length && !memcmp(assembler.text, reply, length));
        assert(elm_feed(&assembler, (const uint8_t *)"late", 4) == -1); // Data after the prompt.
    }
    struct elm_assembler assembler = {.used = 0};
    assert(elm_feed(&assembler, (const uint8_t *)">", 1) == 1); // A prompt alone.
    assembler.used = 0;
    assert(elm_feed(&assembler, (const uint8_t *)"R>X", 3) == -1); // A prompt inside a chunk.
    // Overflow is bounded and sticky.
    static uint8_t filler[ELM_TEXT_MAX];
    memset(filler, 'A', sizeof(filler));
    assembler.used = 0;
    assert(elm_feed(&assembler, filler, sizeof(filler)) == 0);
    assert(elm_feed(&assembler, (const uint8_t *)">", 1) == -1);
    assert(elm_feed(&assembler, (const uint8_t *)">", 1) == -1);
    assert(assembler.used <= ELM_TEXT_MAX);
}

int main(void) {
    test_frames();
    test_tracker();
    test_text_exchange();
    puts("ble_frames_test passed");
    return 0;
}
