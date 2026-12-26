#ifndef TIMING_WHEEL_HPP
#define TIMING_WHEEL_HPP

#include "PaymentQueue.hpp"
#include <vector>

// Hashed Circular Timing Wheel with W buckets (default 10).
// Reuses IntrusiveList<&Payment::wheel> for O(1) schedule, O(1) cancel, and O(k) tick.
class TimingWheel {
    using Bucket = IntrusiveList<&Payment::wheel>;

    MemoryArena& arena;
    int numBuckets;
    int cursor = 0;
    std::vector<Bucket> buckets;

public:
    explicit TimingWheel(MemoryArena& a, int w = 10)
        : arena(a), numBuckets(w > 0 ? w : 10), buckets(numBuckets, Bucket(a)) {}

    void reset() {
        cursor = 0;
        for (auto& b : buckets) b.reset();
    }

    // O(1) insert into destination bucket with multi-round carry
    void schedule(int idx, int slaTicks) {
        Payment& p = arena.at(idx);
        if (p.wheel.owner != nullptr) return;

        int ticks = slaTicks > 0 ? slaTicks : 1;
        int bIdx  = (cursor + (ticks % numBuckets)) % numBuckets;

        p.bucket = bIdx;
        p.rounds = (ticks - 1) / numBuckets;
        buckets[bIdx].pushBack(idx);
    }

    // O(1) unlink from its bucket
    void cancel(int idx) {
        Payment& p = arena.at(idx);
        if (p.bucket == Payment::NONE) return;

        buckets[p.bucket].unlink(idx);
        p.bucket = Payment::NONE;
        p.rounds = 0;
    }

    // Advance cursor 1 step; collect expired slot indices into reusable out buffer
    void tick(std::vector<int>& expiredOut) {
        expiredOut.clear();
        cursor = (cursor + 1) % numBuckets;

        buckets[cursor].forEach([&](int idx) {
            Payment& p = arena.at(idx);
            if (p.rounds > 0) {
                p.rounds--;
            } else {
                cancel(idx);
                expiredOut.push_back(idx);
            }
        });
    }

    int getCursor() const { return cursor; }
    int size()      const { return numBuckets; }
    int bucketCount(int b) const { return (b >= 0 && b < numBuckets) ? buckets[b].size() : 0; }
};

#endif // TIMING_WHEEL_HPP
