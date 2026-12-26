#ifndef SLA_SCHEDULER_HPP
#define SLA_SCHEDULER_HPP

#include "PaymentRequest.hpp"
#include "MemoryArena.hpp"
#include "PaymentQueue.hpp"
#include "TimingWheel.hpp"
#include <array>
#include <deque>
#include <optional>
#include <string>
#include <vector>

struct DispatchRecord {
    int id;
    Tier tier;
    int tick;
    std::string ref;
};

struct Stats {
    int allocated = 0, dispatched = 0;
    std::array<int, 3> outByTier = {0, 0, 0};
    int promoted = 0, breaches = 0, rejected = 0;
    int maxStdWait = 0;

    int out(Tier t) const { return outByTier[tierIndex(t)]; }
};

// Multi-tier O(1) Payment Switch SLA Scheduler (4 Core Pillars):
//   1. MemoryArena (fixed slots) + 80% Standard admission gate
//   2. Three O(1) intrusive FIFO queues (VIP, Standard, Promoted)
//   3. Hashed Circular TimingWheel for SLA expiration
//   4. 3:1 Weighted Round-Robin dispatcher (3 VIP : 1 Promoted under contention)
class SlaScheduler {
    int clockTick = 0;
    int nextId    = 8800;
    int credit    = 0;        // 0,1,2 -> VIP turn; 3 -> Promoted turn
    bool logOn    = true;

    MemoryArena arena;
    TimingWheel wheel;
    std::array<PaymentQueue, 3> queues;

    Stats stats;
    std::deque<DispatchRecord> recent;
    std::deque<std::string> logs;
    std::vector<int> expiredBuf; // reused every tick (no per-tick alloc)

    void log(const std::string& tag, const std::string& msg) {
        if (!logOn) return;
        logs.push_front("[t" + std::to_string(clockTick) + "] (" + tag + ") " + msg);
        if (logs.size() > 60) logs.pop_back();
    }

    PaymentQueue& queue(Tier t) { return queues[tierIndex(t)]; }

public:
    explicit SlaScheduler(int arenaCap = 40, int wheelBuckets = 10, bool enableLog = true)
        : logOn(enableLog),
          arena(arenaCap),
          wheel(arena, wheelBuckets),
          queues{PaymentQueue(arena), PaymentQueue(arena), PaymentQueue(arena)} {
        expiredBuf.reserve(64);
    }

    SlaScheduler(const SlaScheduler&) = delete;
    SlaScheduler& operator=(const SlaScheduler&) = delete;

    bool isStdGateClosed() const { return arena.usedCount() * 5 >= arena.capacity() * 4; }

    // 1. Admit a transaction — O(1) (returns true if admitted, false if shed)
    bool submit(IngressTier ingress, const std::string& ref, int slaTicks) {
        if (arena.isFull()) {
            stats.rejected++;
            if (logOn) log("REJECT", ref + " refused: Arena full (100% backpressure before debit)");
            return false;
        }
        if (ingress == IngressTier::Standard && isStdGateClosed()) {
            stats.rejected++;
            if (logOn) {
                log("REJECT", ref + " refused: Standard gate closed (" +
                              std::to_string(arena.occupancyPct()) + "% >= 80%)");
            }
            return false;
        }

        int idx  = arena.alloc();
        int sla  = slaTicks > 0 ? slaTicks : 1;
        Tier tier = toTier(ingress);

        Payment& p   = arena.at(idx);
        p.id         = nextId++;
        p.ref        = ref;
        p.tier       = tier;
        p.admittedAt = clockTick;

        queue(tier).pushBack(idx);
        wheel.schedule(idx, sla);

        stats.allocated++;
        if (logOn) {
            log("ADMIT", "#" + std::to_string(p.id) + " [" + tierName(tier) + "] " +
                         ref + " slot=" + std::to_string(idx) + " sla=+" + std::to_string(sla) + "t");
        }
        return true;
    }

    // 2. Advance timing wheel & promote/breach expired items — O(k) for active bucket
    void expireDeadlines() {
        wheel.tick(expiredBuf);
        for (int idx : expiredBuf) {
            Payment& p = arena.at(idx);
            if (p.tier == Tier::Standard) {
                queue(Tier::Standard).unlink(idx);
                p.tier = Tier::Promoted;
                queue(Tier::Promoted).pushBack(idx);
                stats.promoted++;
                if (logOn) log("PROMOTE", "#" + std::to_string(p.id) + " " + p.ref + " -> Promoted");
            } else if (p.tier == Tier::VIP) {
                stats.breaches++;
                if (logOn) log("BREACH", "#" + std::to_string(p.id) + " " + p.ref + " VIP SLA breach");
            }
        }
    }

    // 3. Dispatch one transaction using 3:1 WRR — O(1)
    std::optional<DispatchRecord> dispatchOne() {
        auto& vipQ  = queue(Tier::VIP);
        auto& promQ = queue(Tier::Promoted);
        auto& stdQ  = queue(Tier::Standard);

        bool hasVip  = !vipQ.empty();
        bool hasProm = !promQ.empty();
        int idx = Payment::NONE;

        if (hasVip && hasProm) {
            if (credit < 3) { idx = vipQ.popFront();  credit++; }
            else            { idx = promQ.popFront(); credit = 0; }
        } else {
            credit = 0;
            if (hasVip)             idx = vipQ.popFront();
            else if (hasProm)       idx = promQ.popFront();
            else if (!stdQ.empty()) idx = stdQ.popFront();
            else return std::nullopt;
        }

        Payment& p = arena.at(idx);
        int wait = clockTick - p.admittedAt;
        if (p.tier != Tier::VIP && wait > stats.maxStdWait) stats.maxStdWait = wait;

        wheel.cancel(idx); // O(1) remove timer before freeing slot

        DispatchRecord rec{p.id, p.tier, clockTick, p.ref};
        stats.dispatched++;
        stats.outByTier[tierIndex(p.tier)]++;

        if (logOn) {
            recent.push_front(rec);
            if (recent.size() > 32) recent.pop_back();
            log("DISPATCH", "#" + std::to_string(rec.id) + " [" + tierName(rec.tier) + "] " +
                            rec.ref + " wait=" + std::to_string(wait) + "t");
        }

        arena.release(idx);
        return rec;
    }

    // 4. Advance clock by 1 tick
    void step(int budget = 1) {
        clockTick++;
        expireDeadlines();
        for (int i = 0; i < budget && dispatchOne().has_value(); ++i) {}
    }

    void reset() {
        clockTick = 0; nextId = 8800; credit = 0;
        arena.reset(); wheel.reset();
        for (auto& q : queues) q.reset();
        stats = Stats();
        recent.clear(); logs.clear();
        log("SYSTEM", "Scheduler reset");
    }

    // Read-only accessors for dashboard / tests
    int tick() const { return clockTick; }
    int wRRcredit() const { return credit; }
    bool contended() const {
        return !queues[tierIndex(Tier::VIP)].empty() &&
               !queues[tierIndex(Tier::Promoted)].empty();
    }
    const MemoryArena&  getArena() const { return arena; }
    const TimingWheel&  getWheel() const { return wheel; }
    const PaymentQueue& getQueue(Tier t) const { return queues[tierIndex(t)]; }
    const Stats&        getStats() const { return stats; }
    const std::deque<DispatchRecord>& getRecent() const { return recent; }
    const std::deque<std::string>&    getLogs()   const { return logs; }
};

#endif // SLA_SCHEDULER_HPP
