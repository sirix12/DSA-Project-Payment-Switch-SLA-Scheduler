#ifndef MEMORY_ARENA_HPP
#define MEMORY_ARENA_HPP

#include "PaymentRequest.hpp"
#include <vector>

// Fixed-size pre-allocated pool of Payment slots (default 40).
// O(1) alloc / release via freeStack; pure storage with no admission policy.
class MemoryArena {
    int cap;
    std::vector<Payment> slots;
    std::vector<int> freeStack;

public:
    explicit MemoryArena(int capacity = 40)
        : cap(capacity > 0 ? capacity : 40), slots(cap) {
        freeStack.reserve(cap);
        reset();
    }

    void reset() {
        freeStack.clear();
        for (int i = cap - 1; i >= 0; --i) {
            freeStack.push_back(i);
            slots[i].clear();
        }
    }

    int capacity()     const { return cap; }
    int freeCount()    const { return static_cast<int>(freeStack.size()); }
    int usedCount()    const { return cap - freeCount(); }
    int occupancyPct() const { return (usedCount() * 100) / cap; }
    bool isFull()      const { return freeStack.empty(); }

    bool isOccupied(int idx) const {
        return idx >= 0 && idx < cap && slots[idx].slot != Payment::NONE;
    }

    // O(1) allocate a free slot (returns Payment::NONE if full)
    int alloc() {
        if (isFull()) return Payment::NONE;
        int idx = freeStack.back();
        freeStack.pop_back();
        slots[idx].clear();
        slots[idx].slot = idx;
        return idx;
    }

    // O(1) release an occupied slot back to freeStack (guards double-release)
    void release(int idx) {
        if (!isOccupied(idx)) return;
        slots[idx].clear();
        freeStack.push_back(idx);
    }

    Payment& at(int idx) { return slots[idx]; }
    const Payment& at(int idx) const { return slots[idx]; }
};

#endif // MEMORY_ARENA_HPP
