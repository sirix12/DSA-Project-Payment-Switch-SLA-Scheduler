# SLA Scheduler for Banking & Fintech Transactions in Sri Lanka (C++17)

A concise, viva-ready **$O(1)$ zero-allocation** multi-tier priority scheduler for the **Stateless Payment Switch / Ingress Layer** fronting Sri Lankan Core Banking Systems (CBS) and LankaPay rails.

## File Map (4 Core Pillars)

| File | Responsibility | Key Complexity |
| :--- | :--- | :--- |
| `PaymentRequest.hpp` | `IngressTier`, `Tier`, `ListLinks`, and `Payment` slot struct with embedded queue & wheel links | $O(1)$ per slot |
| `MemoryArena.hpp` | Pure fixed-size slot pool (`slots[]`, `freeStack[]`) with double-release & bounds guards | $O(1)$ alloc / release |
| `PaymentQueue.hpp` | Generic `IntrusiveList<ListLinks Payment::*>` (`pushBack`, `popFront`, `unlink`, `forEach`) | $O(1)$ all ops, 0 node allocs |
| `TimingWheel.hpp` | Circular hashed timing wheel reusing `IntrusiveList<&Payment::wheel>` with multi-round carry | $O(1)$ insert/cancel, $O(k)$ tick |
| `SlaScheduler.hpp` | Ties the 4 pillars together: 80% Standard admission gate, tier queues, wheel, and 3:1 WRR | $O(1)$ per decision |
| `main.cpp` | 2 guided demos, interactive CLI dashboard, 4 automated self-tests, and $O(1)$ vs $O(N)$ promotion benchmark | — |

## Build & Run

```bash
cd cpp_scheduler
make                     # Compile with -std=c++17 -Wall -Wextra -O2
./sla_scheduler          # Interactive menu
./sla_scheduler --test   # Run 4 automated correctness self-tests
./sla_scheduler --bench  # Run self-tests + O(1) promotion vs std::list::remove() benchmark
```
