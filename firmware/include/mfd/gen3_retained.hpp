#pragma once
// A list of retained drawing primitives for the gen3 Telemetry, Navigation and Hybrid faces. A face draws the same
// sequence of primitives every render; for each one the list says whether the object made for it last time can stay
// as it is, can be changed in place, or must be rebuilt together with everything after it (so z-order never changes).
// Portable and host-tested (firmware/test/gen3_retained_test.cpp). `Handle` is the object type (a pointer on the
// board). `Key` is the primitive's parameters and must provide:
//   bool operator==(const Key &) const;       the object already shows exactly this
//   bool updatable(const Key &want) const;    the object can be changed in place to show `want`
#include <cstddef>
#include <vector>

namespace mfd::gen3 {

enum class RetainedStep { Reuse, Update, Rebuild };

template <class Key, class Handle>
class RetainedList {
public:
    struct Decision {
        RetainedStep step;
        Handle handle{};              // the existing object (Reuse, Update); empty for Rebuild
        std::vector<Handle> dropped;  // Rebuild: objects to delete, everything from this position on
        Key previous{};               // Update: what the object showed before
    };

    void begin() { cursor_ = 0; }

    // The next primitive of this render. For Rebuild the caller deletes `dropped`, creates the new object and gives
    // it to `attach`.
    Decision next(const Key &want) {
        if (cursor_ < entries_.size()) {
            auto &e = entries_[cursor_];
            if (e.key == want) {
                ++cursor_;
                return {RetainedStep::Reuse, e.handle, {}, {}};
            }
            if (e.key.updatable(want)) {
                Key old = e.key;
                e.key = want;
                ++cursor_;
                return {RetainedStep::Update, e.handle, {}, old};
            }
        }
        Decision d{RetainedStep::Rebuild, Handle{}, {}, {}};
        for (std::size_t i = cursor_; i < entries_.size(); ++i) d.dropped.push_back(entries_[i].handle);
        entries_.resize(cursor_);
        entries_.push_back({want, Handle{}});
        ++cursor_;
        return d;
    }

    // After a Rebuild: the object just created for the newest entry.
    void attach(Handle handle) { entries_.back().handle = handle; }

    // End of a render: primitives the face no longer draws. Returns their objects to delete.
    std::vector<Handle> finish() {
        std::vector<Handle> dropped;
        for (std::size_t i = cursor_; i < entries_.size(); ++i) dropped.push_back(entries_[i].handle);
        entries_.resize(cursor_);
        return dropped;
    }

    // Forget everything (the screen was cleaned, so there is nothing to delete).
    void reset() {
        entries_.clear();
        cursor_ = 0;
    }

    std::size_t size() const { return entries_.size(); }
    Handle first() const { return entries_.empty() ? Handle{} : entries_.front().handle; }

private:
    struct Entry {
        Key key;
        Handle handle;
    };
    std::vector<Entry> entries_;
    std::size_t cursor_ = 0;
};

} // namespace mfd::gen3
