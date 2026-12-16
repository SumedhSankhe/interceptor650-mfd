#pragma once
// Triple-buffer bookkeeping for the Nav++ map picture (nav_video.cpp): which of three buffers the decoder may write, which holds the newest
// picture, and which one the face took last (the canvas may be drawing it). Portable: no ESP-IDF include, lock free, no allocation.
//
// One writer (the decoder task) and one reader (the LVGL task, between refreshes):
//   writer:  i = claim_back();  fill buffer i;  publish(i, width, height, time_ms);
//   reader:  take(snapshot)  -> the newest picture's buffer index and its metadata, and the buffer is held back from the writer until the
//            next take().
// Rules: claim_back() never returns the newest buffer or the held one; the metadata (serial, time, size) belongs to a buffer slot and is
// written before the buffer becomes the newest, so a snapshot's metadata always describes the buffer it names. take() marks the buffer
// held first and then checks that it is still the newest, retrying if the writer published meanwhile, so the writer can never pick the
// buffer a snapshot returned.
#include <atomic>
#include <cstdint>

namespace mfd::picture {

struct Snapshot {
    int index = -1;
    std::uint32_t serial = 0;
    std::uint64_t time_ms = 0;
    int width = 0, height = 0;
};

class PictureSlots {
public:
    static constexpr int count = 3;

    // Writer. A buffer that is neither the newest nor the held one; with three buffers there is always one.
    // The two sides are a store-then-load handshake (take: store held, load front; publish: store front, then claim_back: load held and front).
    // Release/acquire does not order a store before a later load of another variable, so both sides could miss each other's store and the
    // writer could claim the buffer take() returned. Every access of front_ and held_ on these paths is sequentially consistent, which does.
    int claim_back() const {
        const int newest = front_.load(std::memory_order_seq_cst);
        const int held = held_.load(std::memory_order_seq_cst);
        int i = 0;
        while (i == newest || i == held) ++i;
        return i;
    }

    // Writer. The buffer `index` (from claim_back) is complete: it becomes the newest picture.
    void publish(int index, int width, int height, std::uint64_t time_ms) {
        Meta &m = meta_[index];
        m.serial = ++serial_;
        m.time_ms = time_ms;
        m.width = width;
        m.height = height;
        front_.store(index, std::memory_order_seq_cst);
    }

    // Reader. False when no picture has been published. `between` runs after the newest buffer was read and before it is marked held; the
    // host test uses it to run the writer at that point (the default does nothing).
    template <class Between>
    bool take(Snapshot &out, Between &&between) {
        const int previous = held_.load(std::memory_order_seq_cst);
        for (int attempt = 0; attempt < 8; ++attempt) {
            const int f = front_.load(std::memory_order_seq_cst);
            if (f < 0) return false;
            between();
            held_.store(f, std::memory_order_seq_cst);
            if (front_.load(std::memory_order_seq_cst) != f) continue;  // the writer published meanwhile: take the newer one
            const Meta &m = meta_[f];
            out = Snapshot{f, m.serial, m.time_ms, m.width, m.height};
            return true;
        }
        held_.store(previous, std::memory_order_seq_cst);  // giving up: the buffer the canvas still shows stays protected
        return false;  // the writer published eight times during one call: the caller tries again at the next tick
    }
    bool take(Snapshot &out) {
        return take(out, [] {});
    }

    int newest() const { return front_.load(std::memory_order_acquire); }
    int held() const { return held_.load(std::memory_order_acquire); }
    std::uint32_t serial() const { return serial_.load(std::memory_order_acquire); }

private:
    struct Meta {
        std::uint32_t serial = 0;
        std::uint64_t time_ms = 0;
        int width = 0, height = 0;
    };
    Meta meta_[count];
    std::atomic<int> front_{-1}, held_{-1};
    std::atomic<std::uint32_t> serial_{0};
};

}  // namespace mfd::picture
