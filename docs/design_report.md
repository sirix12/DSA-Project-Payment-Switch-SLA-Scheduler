# SLA Scheduler for Banking and Fintech Transactions in Sri Lanka

**Architectural Scope:** Stateless Payment Switch / Ingress Gateway Layer (fronting Core Banking Systems and LankaPay rails)  
**Core Guarantee:** Strict $O(1)$ zero-allocation hot path with bounded worst-case wait times

---

## 1. The Problem & Exact Architectural Layer

Digital payment traffic in Sri Lanka arrives in sharp bursts—Sinhala and Tamil New Year (Avurudu) retail surges, month-end salary days, and festival merchant promos—while downstream **Core Banking Systems (CBS)** and interbank settlement rails (**LankaPay CEFT / JustPay / LankaQR**) process transactions at a bounded throughput.

This scheduler sits at the **Stateless Payment Switch / Ingress Gateway Layer** *in front of* the CBS and ledger:

```text
Mobile Apps (FriMi / Genie / Bank Apps) & POS Terminals
                        │
                        ▼
   ┌──────────────────────────────────────────┐
   │  Stateless Payment Switch SLA Scheduler  │  <-- Fixed in-memory arena
   │  (Gate -> Queues -> Wheel -> 3:1 WRR)    │      No debit occurs here
   └──────────────────────────────────────────┘
                        │  Dispatched at CBS rate
                        ▼
   Core Banking System (CBS) / LankaPay Rails    <-- ACID, WAL, fraud, ledger
```

Scoping the scheduler to the **ingress switch** (rather than the durable ledger) explains why an in-memory fixed arena, zero-allocation hot path, and 80% load shedding are both **practical and necessary**:
- Requests rejected at the switch door fail fast (*"Busy, try again"*) **before any account is debited**.
- Durability (WAL/database commits), idempotency keys, and fraud rules execute downstream once a transaction is admitted and dispatched.

---

## 2. Priority Tiers (Aligned with Sri Lankan Payment Rails)

| Tier | Representative Traffic | Why This Tier | Policy |
| :--- | :--- | :--- | :--- |
| **VIP** | **LankaQR / POS checkouts**, **CEFT real-time transfers**, **RTGS cut-off legs** | A customer is standing at a checkout counter or hitting a hard settlement cut-off (tight 5–10 s SLA) | Always served first; reserved final 20% arena headroom; **3 of every 4** dispatches under contention |
| **Standard** | **SLIPS batch legs**, **utility bill schedules**, **standing orders**, **balance/statement lookups** | Deferrable / non-blocking traffic tolerant of short queuing | Shed at $\ge 80\%$ occupancy; moves to **Promoted** when soft-SLA expires |
| **Promoted** | Overdue `Standard` requests | Prevents indefinite starvation during sustained `VIP` bursts | Guaranteed **1 of every 4** dispatches under contention |

---

## 3. Four Cooperating $O(1)$ Data Structures

1. **Fixed Memory Arena + 80% Admission Gate (`MemoryArena.hpp`)**
   - Pre-allocates $N$ contiguous `Payment` slots (`40` in the interactive demo; configurable to `50,000+`).
   - Uses a pre-reserved free-list stack (`std::vector<int>`) for $O(1)$ allocation and release with **zero dynamic allocation** during scheduling.
   - Enforces the **80% Admission Gate** via an exact integer check (`usedCount() * 5 >= cap * 4`), shedding `Standard` traffic at $\ge 32/40$ slots so the final 8 slots stay open for live `VIP` checkouts.

2. **Index-Based Intrusive Doubly-Linked FIFO Queues (`PaymentQueue.hpp`)**
   - Three separate FIFO queues (`VIP`, `Standard`, `Promoted`) each store only `head`, `tail`, and `count`.
   - The `qPrev` and `qNext` links (sentinel `-1`) live **directly inside `Payment`**.
   - Avoids raw pointers *and* avoids `std::list<int>` (whose `push_back` heap-allocates per node and whose `remove()` scans linearly in $O(N)$). Unlinking any expired `Standard` transaction on SLA promotion is strictly **$O(1)$**.

3. **Hashed Circular Timing Wheel (`TimingWheel.hpp`)**
   - $W$ circular buckets (`10` in the demo), where each bucket is an index-based intrusive doubly-linked list (`wPrev`, `wNext`).
   - Bucket placement: `bucket = (cursor + ticks) % W`, multi-round carry: `rounds = (ticks - 1) / W`.
   - Scheduling and removing a timer on dispatch are strictly **$O(1)$**. Each tick inspects only the single bucket under `cursor` ($O(k)$ where $k$ is the bucket's occupancy), reusing a pre-allocated scratch buffer.

4. **3:1 Weighted Round-Robin (WRR) Dispatcher (`SlaScheduler.hpp`)**
   - Uses a single integer `credit` counter ($0..3$).
   - When both `VIP` and `Promoted` are non-empty, dispatches `VIP` on credits `0, 1, 2` and `Promoted` on credit `3`, then resets.
   - When uncontended, drains `VIP` $\to$ `Promoted` $\to$ `Standard` freely with zero penalty.

---

## 4. Exact Time & Space Complexity

Let $N$ = arena capacity, $W$ = number of timing wheel buckets, and $k$ = entries in the single bucket under the cursor.

| Operation | Algorithm / Data Structure | Time | Space | Why Not the Obvious Alternative? |
| :--- | :--- | :--- | :--- | :--- |
| Admission gate check | Integer check `used * 5 >= N * 4` | $O(1)$ | $O(1)$ | No scan of waiting requests |
| Allocate / Free slot | Pop / push `freeStack` | $O(1)$ | $O(N)$ total | `new`/`malloc` fragments heap and adds jitter |
| Enqueue / Dequeue | Index-based intrusive doubly-linked list | $O(1)$ | $O(1)$ per slot | 3 tier queues encode priority without an $O(\log N)$ heap |
| Promote expired `Standard` | Intrusive `unlink(idx)` + `pushBack(idx)` | $O(1)$ | $O(1)$ | `std::list::remove()` or `std::vector::erase()` is $O(N)$ |
| Schedule / Remove timer | Hashed timing wheel + intrusive bucket unlink | $O(1)$ | $O(W)$ buckets | Min-heap is $O(\log N)$ and lacks $O(1)$ arbitrary delete |
| Tick expiration | Walk only `buckets[cursor]` | $O(k)$ per tick (amortized $O(1)$) | $O(1)$ extra | Full-arena scan is $O(N)$ every tick |
| Dispatch next request | 3:1 WRR `credit` counter | $O(1)$ | $O(1)$ | Strict priority starves `Standard`; WFQ needs an $O(\log N)$ heap |
| Audit log / recent dispatches | Bounded `std::deque` ring buffer | $O(1)$ | $O(L)$ fixed | `std::vector::insert(begin())` shifts $O(L)$ elements |

**Total Memory:** Strictly fixed at $O(N + W)$ after startup.

---

## 5. Worked Contention Trace & Bounded-Wait Proof

### Peak-Hour 3:1 Trace
Suppose 4 live `VIP` checkouts (`LankaQR-A`, `POS-Tap-B`, `CEFT-C`, `RTGS-D`) and 3 promoted `Standard` requests (`SLIPS-X`, `CEB-Bill-Y`, `Stmt-Z`) are waiting at 1 dispatch/tick:

| Step | Dispatched | Tier | Reason |
| :---: | :--- | :--- | :--- |
| 1 | `LankaQR-A` | VIP | Contended — VIP credit 1 of 3 |
| 2 | `POS-Tap-B` | VIP | Contended — VIP credit 2 of 3 |
| 3 | `CEFT-C` | VIP | Contended — VIP credit 3 of 3 |
| 4 | `SLIPS-X` | Promoted | Guaranteed 1-in-4 turn; credit resets to 0 |
| 5 | `RTGS-D` | VIP | Contended — VIP credit 1 of 3 |
| 6 | `CEB-Bill-Y` | Promoted | VIP empty — free drain |
| 7 | `Stmt-Z` | Promoted | VIP empty — free drain |

### Bounded Worst-Case Wait Proof (for Admitted Standard Requests)
Let an admitted `Standard` request have soft-SLA $S$ ticks, and suppose $p$ requests are already ahead of it in the `Promoted` queue at the moment it promotes. At 1 dispatch per tick under continuous `VIP` contention, at least 1 `Promoted` request is dispatched every 4 ticks. Therefore its worst-case total wait $W_{\max}$ is bounded by:

$$W_{\max} \le S + 4(p + 1)$$

For example, if $S = 10$ ticks and $p = 2$ requests are ahead of it in `Promoted`, it is guaranteed to be dispatched within $10 + 4(3) = 22$ ticks—even under an infinite stream of `VIP` arrivals.

---

## 6. Empirical Scalability Benchmark (C++17, `-O2`)

Measured via `./sla_scheduler --bench` on 500 middle-of-queue SLA promotions at 70% arena occupancy, comparing our **index-based intrusive `SlaScheduler`** against a naive **`std::list<int>::remove()`** baseline:

| Arena $N$ | Active (70%) | Intrusive $O(1)$ (ns/op) | `std::list::remove` $O(N)$ (ns/op) | Speedup |
| ---: | ---: | ---: | ---: | ---: |
| 100 | 70 | 58.1 | 76.1 | **1.3x** |
| 1,000 | 700 | 58.8 | 503.4 | **8.6x** |
| 10,000 | 7,000 | 53.3 | 6,324.0 | **118.6x** |
| 50,000 | 35,000 | 55.3 | 33,548.0 | **606.4x** |

Our scheduler stays flat at **~53–58 ns/op** across a 500x increase in arena size, empirically confirming $O(1)$ scaling.

---

## 7. Production Boundaries (Honest Engineering Limits)

This project models the **in-flight scheduling and admission-control core** of a payment switch. A full production deployment adds orthogonal layers outside this scheduler:
- **Durability & ACID:** Handled by the downstream CBS/database once dispatched.
- **Idempotency Keys:** Duplicate double-tap submissions are deduplicated by a separate client idempotency key store.
- **Concurrency & Real Clocks:** Production runs with sharded/lock-free queues or per-core event loops driven by monotonic OS timers rather than simulated ticks.
- **Compliance & Fraud:** Velocity limits, AML/fraud checks, and CBS account locking run in adjacent gateway/core services.

---

## 8. Viva Defense Q&A Cheat Sheet

**Q1: Why use a Hashed Timing Wheel instead of a Min-Heap (`std::priority_queue`)?**  
A Min-Heap costs $O(\log N)$ per insert and $O(\log N)$ per extract-min, and **cannot remove an arbitrary timer in $O(1)$** when a transaction dispatches before its deadline. A Hashed Timing Wheel with intrusive buckets gives **$O(1)$ insert, $O(1)$ removal on dispatch**, and amortized $O(1)$ tick expiry—the exact reason Linux, Netty, and Kafka Purgatory use timing wheels for network/RPC timeouts.

**Q2: What happens if many timers collide in the same Timing Wheel bucket?**  
A single tick costs $O(k)$ where $k$ is the bucket size. Choosing $W$ large enough relative to the SLA distribution spreads timers evenly so expected $k \approx N / W$. For very wide SLA ranges (milliseconds to hours), a **Hierarchical Timing Wheel** (cascading wheels like seconds/minutes/hours) bounds $k$ without inflating $W$.

**Q3: Why index-based intrusive lists instead of `std::list` or raw pointers?**  
`std::list` allocates a separate heap node on every `push_back` (defeating the fixed arena) and `std::list::remove()` scans linearly in $O(N)$—606x slower at $N=50{,}000$ in our benchmark. Using integer slot indices (`qPrev`/`qNext` with `-1` sentinel) inside `MemoryArena` gives the exact same $O(1)$ unlinking as raw-pointer intrusive lists with **zero heap allocations, better cache locality, and no dangling-pointer bugs**.

**Q4: If banking needs ACID durability, why use an in-memory arena here?**  
Because this scheduler sits at the **Stateless Payment Switch / Ingress Layer** *before* any money moves. Its job is bounding in-flight concurrency and enforcing SLAs so the downstream CBS doesn't collapse during Avurudu surges. If a switch node crashes, in-flight requests that haven't reached the CBS simply time out cleanly without a partial debit.

**Q5: Why is LankaQR `VIP` and SLIPS `Standard` instead of Corporate Payroll `VIP`?**  
In real Sri Lankan payment rails, a customer scanning LankaQR or tapping a POS card at checkout has a strict 5–10 second interactive SLA. SLIPS batch legs, scheduled utility bills, and statement lookups are deferrable background workloads that tolerate short queuing—and the `Promoted` 1-in-4 lane guarantees they still finish within a calculable bound.

**Q6: Why doesn't a `VIP` request get dropped when it breaches its SLA?**  
In payments, silently dropping a live `VIP` checkout that is already at the front of the queue risks inconsistent UX if the client hasn't timed out yet. Logging an `SLA Breach` surfaces operational degradation to monitoring while keeping the request at the front of `VIP` for immediate dispatch.

**Q7: How do you prove Standard requests cannot starve?**  
By invariant: every admitted `Standard` request enters the Timing Wheel with a finite SLA $S$. At tick `admitted + S`, it moves to `Promoted`. Under contention, the 3:1 WRR counter guarantees 1 `Promoted` dispatch every 4 ticks, giving the closed-form upper bound $W_{\max} \le S + 4(p + 1)$.
