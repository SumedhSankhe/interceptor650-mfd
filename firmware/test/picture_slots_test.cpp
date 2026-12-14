// Host tests for the picture buffer bookkeeping (mfd/picture_slots.hpp): simulated interleavings of the decoder (claim_back, publish) and the
// face (take).
#include "mfd/picture_slots.hpp"
#include <cassert>
#include <iostream>

using namespace mfd::picture;

namespace {
// The decoder finishes one picture: claim, "fill", publish. Returns the buffer index it wrote.
int decode(PictureSlots &s, std::uint64_t ms, int w = 528, int h = 304) {
    const int i = s.claim_back();
    assert(i != s.newest() && i != s.held());
    s.publish(i, w, h, ms);
    return i;
}

void check_basic_flow() {
    PictureSlots s;
    Snapshot snap;
    assert(!s.take(snap));  // nothing yet
    const int a = decode(s, 100);
    assert(s.take(snap) && snap.index == a && snap.serial == 1 && snap.time_ms == 100 && snap.width == 528 && snap.height == 304);
    assert(s.held() == a);
    const int b = decode(s, 350);
    assert(b != a);
    assert(s.take(snap) && snap.index == b && snap.serial == 2 && snap.time_ms == 350);
}

void check_two_pictures_between_ticks() {
    PictureSlots s;
    Snapshot snap;
    const int a = decode(s, 100);
    assert(s.take(snap) && snap.index == a);
    const int b = decode(s, 200);
    const int c = decode(s, 300);  // a second picture before the next tick: it never lands on the held buffer a
    assert(c != a && c != b && b != a);
    assert(s.take(snap) && snap.index == c && snap.serial == 3 && snap.time_ms == 300);
    // The buffer taken before (a) is free again once the face has moved on, and b is free too.
    const int d = decode(s, 400);
    assert(d != c);
}

void check_front_equals_shown() {
    PictureSlots s;
    Snapshot snap;
    decode(s, 100);
    assert(s.take(snap));
    // No new picture: the next take returns the same buffer, and the writer still avoids it (newest and held are the same buffer).
    Snapshot again;
    assert(s.take(again) && again.index == snap.index && again.serial == snap.serial);
    const int i = s.claim_back();
    assert(i != snap.index);
    // Many pictures with the face not looking: only two buffers are ever written besides the held one.
    for (int k = 0; k < 20; ++k) assert(decode(s, 200 + k) != snap.index);
}

void check_take_just_updated() {
    PictureSlots s;
    Snapshot snap;
    const int a = decode(s, 100);
    assert(s.take(snap) && snap.index == a);
    // The face takes right after the writer published: the snapshot is the new picture and its metadata.
    const int b = decode(s, 250, 520, 300);
    assert(s.take(snap) && snap.index == b && snap.width == 520 && snap.height == 300 && snap.serial == 2);
}

void check_writer_finishes_between_the_two_front_loads() {
    PictureSlots s;
    Snapshot snap;
    decode(s, 100);
    assert(s.take(snap));
    // The face has read the newest buffer (a) and the writer publishes two more pictures before the face marks it held. The first claim
    // may legitimately pick `a` (it is the newest at that moment only until the first publish); the face must then retry and take the
    // newest picture, labelled with its own serial, and the writer must never pick that buffer afterwards.
    int writes_during = 0;
    Snapshot got;
    const bool ok = s.take(got, [&] {
        if (writes_during++ == 0) {
            decode(s, 200);
            decode(s, 300);  // may reuse the buffer the face first read
        }
    });
    assert(ok && got.index == s.newest() && got.serial == 3 && got.time_ms == 300);
    for (int k = 0; k < 10; ++k) assert(decode(s, 400 + k) != got.index);  // the taken buffer is never written
    assert(s.held() == got.index);
}

void check_metadata_matches_the_buffer() {
    PictureSlots s;
    Snapshot snap;
    // Alternate sizes and times: every snapshot's metadata is the one published with that buffer, whatever came after.
    std::uint32_t published = 0;
    for (int k = 0; k < 30; ++k) {
        ++published;
        decode(s, 1000 + std::uint64_t(k), 500 + k, 300 + k);
        if (k % 3 == 0) {
            assert(s.take(snap));
            assert(snap.serial == published && snap.time_ms == 1000 + std::uint64_t(k) && snap.width == 500 + k && snap.height == 300 + k);
            decode(s, 5000, 1, 1);
            ++published;  // a later picture never changes what the held buffer's snapshot said
            assert(snap.width == 500 + k);
        }
    }
}

void check_retry_after_the_writer_cycled_back_to_the_first_buffer() {
    PictureSlots s;
    Snapshot snap;
    const int a = decode(s, 100);
    assert(s.take(snap) && snap.index == a);  // held = a
    const int b = decode(s, 200);
    assert(b != a);
    // The face reads newest = b (held is still a). In the hook the writer publishes c, then b again (b is free: not newest after c, not
    // held), so the face's first-read buffer was rewritten; its re-check fails and it retries to the newest picture.
    int round = 0;
    int c = -1, b_again = -1;
    Snapshot got;
    assert(s.take(got, [&] {
        if (round++ == 0) {
            c = decode(s, 300);
            b_again = decode(s, 400);
        }
    }));
    assert(c != b && b_again == b);
    assert(got.index == b_again && got.serial == 4 && got.time_ms == 400);
    assert(s.held() == got.index);
    for (int k = 0; k < 6; ++k) assert(decode(s, 500 + k) != got.index);
}

void check_a_busy_writer_makes_take_give_up_not_loop() {
    PictureSlots s;
    Snapshot snap, first;
    decode(s, 100);
    assert(s.take(first));  // the face holds this buffer
    unsigned calls = 0;
    // The writer publishes at every attempt: take() gives up after its bounded retries and says so.
    assert(!s.take(snap, [&] {
        ++calls;
        decode(s, 200 + calls);
    }));
    assert(calls == 8);
    assert(s.held() == first.index);  // the buffer the canvas shows is still protected after the give-up
    assert(s.take(snap));  // the next call, with the writer quiet, succeeds
}
}  // namespace

int main() {
    check_basic_flow();
    check_two_pictures_between_ticks();
    check_front_equals_shown();
    check_take_just_updated();
    check_writer_finishes_between_the_two_front_loads();
    check_metadata_matches_the_buffer();
    check_retry_after_the_writer_cycled_back_to_the_first_buffer();
    check_a_busy_writer_makes_take_give_up_not_loop();
    std::cout << "picture_slots tests passed\n";
}
