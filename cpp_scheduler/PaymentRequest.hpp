#ifndef PAYMENT_REQUEST_HPP
#define PAYMENT_REQUEST_HPP

#include <cstddef>
#include <string>

// Ingress tiers accepted by the payment switch (Promoted is an internal state)
enum class IngressTier { VIP, Standard };

// Internal scheduling tiers:
// - VIP:      Live interactive checkouts (LankaQR, POS, CEFT, RTGS cut-offs)
// - Standard: Deferrable traffic (SLIPS batches, utility bills, statements)
// - Promoted: Standard requests whose soft-SLA expired (guaranteed 1-in-4 turn)
enum class Tier : std::size_t { VIP = 0, Standard = 1, Promoted = 2 };

constexpr std::size_t tierIndex(Tier t) { return static_cast<std::size_t>(t); }

constexpr Tier toTier(IngressTier t) {
    return t == IngressTier::VIP ? Tier::VIP : Tier::Standard;
}

inline const char* tierName(Tier t) {
    switch (t) {
        case Tier::VIP:      return "VIP";
        case Tier::Standard: return "Standard";
        case Tier::Promoted: return "Promoted";
    }
    return "Standard";
}

// Intrusive doubly-linked list node embedded in Payment (-1 = null).
// `owner` identifies the owning IntrusiveList to prevent cross-list corruption.
struct ListLinks {
    static constexpr int NONE = -1;
    int prev = NONE;
    int next = NONE;
    const void* owner = nullptr;
};

// One pre-allocated slot in MemoryArena.
// Embeds integer links for BOTH the tier queue and timing wheel so enqueue,
// dequeue, promotion, and deadline cancellation are O(1) with zero node allocs.
struct Payment {
    static constexpr int NONE = -1;

    int id = 0;
    std::string ref;           // e.g. "LankaQR-A", "SLIPS-X"
    Tier tier = Tier::Standard;

    int slot       = NONE;
    int admittedAt = 0;

    ListLinks queue;           // Tier FIFO queue links
    ListLinks wheel;           // TimingWheel bucket links
    int bucket = NONE;
    int rounds = 0;

    void clear() { *this = Payment(); }
};

#endif // PAYMENT_REQUEST_HPP
