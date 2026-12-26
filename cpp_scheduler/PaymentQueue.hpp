#ifndef PAYMENT_QUEUE_HPP
#define PAYMENT_QUEUE_HPP

#include "MemoryArena.hpp"

// O(1) index-based intrusive doubly-linked list over MemoryArena slots.
// Shared by tier FIFO queues (&Payment::queue) and TimingWheel buckets (&Payment::wheel).
template <ListLinks Payment::*Link>
class IntrusiveList {
    MemoryArena* arena;
    int head  = Payment::NONE;
    int tail  = Payment::NONE;
    int count = 0;

public:
    explicit IntrusiveList(MemoryArena& a) : arena(&a) {}

    void reset() { head = tail = Payment::NONE; count = 0; }

    // O(1) append to tail (no-op if already linked in any list)
    void pushBack(int idx) {
        ListLinks& node = arena->at(idx).*Link;
        if (node.owner != nullptr) return;

        node.prev  = tail;
        node.next  = Payment::NONE;
        node.owner = this;

        if (tail != Payment::NONE) (arena->at(tail).*Link).next = idx;
        else                       head = idx;

        tail = idx;
        count++;
    }

    // O(1) pop from head
    int popFront() {
        if (head == Payment::NONE) return Payment::NONE;
        int idx = head;
        unlink(idx);
        return idx;
    }

    // O(1) remove from ANY position (no-op if not owned by this list)
    void unlink(int idx) {
        ListLinks& node = arena->at(idx).*Link;
        if (node.owner != this) return;

        if (node.prev != Payment::NONE) (arena->at(node.prev).*Link).next = node.next;
        else                            head = node.next;

        if (node.next != Payment::NONE) (arena->at(node.next).*Link).prev = node.prev;
        else                            tail = node.prev;

        node = ListLinks{};
        count--;
    }

    // Safe iteration (captures `next` before callback, so unlink inside fn is safe)
    template <typename Fn>
    void forEach(Fn&& fn, int limit = -1) const {
        int idx = head, visited = 0;
        while (idx != Payment::NONE && (limit < 0 || visited < limit)) {
            int next = (arena->at(idx).*Link).next;
            fn(idx);
            idx = next;
            visited++;
        }
    }

    int front() const { return head; }
    int size()  const { return count; }
    bool empty() const { return count == 0; }
};

using PaymentQueue = IntrusiveList<&Payment::queue>;

#endif // PAYMENT_QUEUE_HPP
