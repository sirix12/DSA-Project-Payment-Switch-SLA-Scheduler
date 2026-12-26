#include "SlaScheduler.hpp"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <limits>
#include <list>
#include <string>

static void require(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "  [FAIL] " << msg << "\n";
        std::exit(1);
    }
}

static bool readInt(int& out) {
    while (true) {
        if (std::cin >> out) return true;
        if (std::cin.eof())  return false;
        std::cin.clear();
        std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
        std::cout << "  Invalid input, try again: ";
    }
}

static void line(char c = '-', int w = 78) { std::cout << std::string(w, c) << "\n"; }

static void header(const std::string& title) {
    line('='); std::cout << "  " << title << "\n"; line('=');
}

static void showDashboard(const SlaScheduler& s) {
    const MemoryArena& arena = s.getArena();
    const Stats& st = s.getStats();
    const int cap  = arena.capacity();
    const int gate = (cap * 4 + 4) / 5; // ceil(80% of cap)
    const int cols = 10;

    std::cout << "\n";
    line('=');
    std::cout << "  PAYMENT SWITCH SLA SCHEDULER | Tick: " << s.tick()
              << " | Wheel Cursor: #" << s.getWheel().getCursor() << "\n";
    line('=');

    std::cout << "  ARENA: " << arena.usedCount() << "/" << cap
              << " (" << arena.occupancyPct() << "%) | Std Gate: "
              << (s.isStdGateClosed() ? "[CLOSED - VIP ONLY]" : "[OPEN]") << "\n";

    for (int start = 0; start < cap; start += cols) {
        int end = std::min(start + cols, cap);
        std::cout << "    " << std::setw(2) << start << "-" << std::setw(2) << (end - 1) << ": ";
        for (int i = start; i < end; ++i) {
            if (i == gate) std::cout << "| ";
            if (!arena.isOccupied(i)) {
                std::cout << "[ . ] ";
            } else {
                Tier t = arena.at(i).tier;
                if (t == Tier::VIP)           std::cout << "[VIP] ";
                else if (t == Tier::Promoted) std::cout << "[PRM] ";
                else                          std::cout << "[STD] ";
            }
        }
        if (gate >= start && gate < end) std::cout << "(| = 80% Gate)";
        std::cout << "\n";
    }

    line();
    int cur = s.getWheel().getCursor();
    std::cout << "  WHEEL: ";
    for (int b = 0; b < s.getWheel().size(); ++b) {
        int n = s.getWheel().bucketCount(b);
        if (b == cur) std::cout << "[->" << b << ":" << n << "<-] ";
        else          std::cout << "[" << b << ":" << n << "] ";
    }
    std::cout << "\n";

    line();
    std::cout << "  WRR (3:1): " << (s.contended() ? "CONTENDED" : "Free drain")
              << " | Credit: " << s.wRRcredit() << "/3 | Out: " << st.dispatched
              << " (VIP=" << st.out(Tier::VIP)
              << ", PRM=" << st.out(Tier::Promoted)
              << ", STD=" << st.out(Tier::Standard) << ")\n"
              << "  STATS    : Promoted=" << st.promoted << " | Breaches=" << st.breaches
              << " | Rejected=" << st.rejected << " | MaxStdWait=" << st.maxStdWait << "t\n";

    auto printQ = [&](const char* name, Tier t) {
        const PaymentQueue& q = s.getQueue(t);
        std::cout << "    " << std::left << std::setw(9) << name << "[" << q.size() << "]: ";
        if (q.empty()) { std::cout << "(empty)\n"; return; }
        q.forEach([&](int idx) {
            const Payment& p = arena.at(idx);
            std::cout << "#" << p.id << "(" << p.ref << ") ";
        }, 5);
        if (q.size() > 5) std::cout << "+" << (q.size() - 5) << " more";
        std::cout << "\n";
    };

    line();
    printQ("VIP",      Tier::VIP);
    printQ("Standard", Tier::Standard);
    printQ("Promoted", Tier::Promoted);
    line('=');
}

// Demo 1: 3:1 Contention (Live LankaQR/CEFT vs Promoted SLIPS/Bills)
static void demoContention() {
    header("DEMO 1: Peak-Hour 3:1 Contention Dispatching");
    SlaScheduler s;
    s.submit(IngressTier::VIP,      "LankaQR-A",  10);
    s.submit(IngressTier::VIP,      "POS-Tap-B",  10);
    s.submit(IngressTier::VIP,      "CEFT-C",     10);
    s.submit(IngressTier::VIP,      "RTGS-D",     10);
    s.submit(IngressTier::Standard, "SLIPS-X",    1);
    s.submit(IngressTier::Standard, "CEB-Bill-Y", 1);
    s.submit(IngressTier::Standard, "Stmt-Z",     1);

    s.step(0); // Advance 1 tick -> Standard items promote
    showDashboard(s);

    std::cout << "\nDispatching 7 transactions (expected: V, V, V, P, V, P, P):\n";
    for (int i = 1; i <= 7; ++i) {
        auto rec = s.dispatchOne();
        if (!rec) break;
        std::cout << "  Step " << i << ": #" << rec->id
                  << " [" << tierName(rec->tier) << "] " << rec->ref << "\n";
    }
}

// Demo 2: 80% Admission Gate Surge Protection
static void demoAdmissionGate() {
    header("DEMO 2: 80% Admission Gate (Avurudu Surge Protection)");
    SlaScheduler s;
    for (int i = 1; i <= 32; ++i) s.submit(IngressTier::Standard, "Bg-" + std::to_string(i), 20);

    std::cout << "  Arena: " << s.getArena().usedCount() << "/" << s.getArena().capacity()
              << " (" << s.getArena().occupancyPct() << "%) -> Std Gate Closed: "
              << (s.isStdGateClosed() ? "YES" : "NO") << "\n";

    bool stdOk = s.submit(IngressTier::Standard, "Stmt-33", 15);
    std::cout << "  33rd Standard request: " << (stdOk ? "ADMITTED" : "[SHED BEFORE DEBIT]") << "\n";

    bool vipOk = s.submit(IngressTier::VIP, "LankaQR-Live", 10);
    std::cout << "  Live LankaQR (VIP)   : " << (vipOk ? "[ADMITTED into VIP headroom]" : "REJECTED") << "\n";
}

// Automated Correctness Self-Tests (always active, even under -DNDEBUG)
static void runSelfTests() {
    header("AUTOMATED CORRECTNESS SELF-TESTS");

    // 1. 3:1 WRR order (also verifies dispatchOne() works with logging disabled)
    {
        SlaScheduler s(40, 10, false);
        for (int i = 0; i < 4; ++i) s.submit(IngressTier::VIP, "V", 10);
        for (int i = 0; i < 3; ++i) s.submit(IngressTier::Standard, "S", 1);
        s.step(0);
        Tier expected[7] = {Tier::VIP, Tier::VIP, Tier::VIP, Tier::Promoted,
                            Tier::VIP, Tier::Promoted, Tier::Promoted};
        for (int i = 0; i < 7; ++i) {
            auto rec = s.dispatchOne();
            require(rec.has_value() && rec->tier == expected[i], "3:1 WRR order mismatch");
        }
        std::cout << "  [PASS] 1. 3:1 WRR contention order (V,V,V,P,V,P,P)\n";
    }

    // 2. 80% gate
    {
        SlaScheduler s;
        for (int i = 0; i < 32; ++i) require(s.submit(IngressTier::Standard, "S", 20), "std admit");
        require(s.isStdGateClosed(), "80% gate should close at 32/40");
        require(!s.submit(IngressTier::Standard, "S33", 20), "33rd std should shed");
        for (int i = 0; i < 8; ++i) require(s.submit(IngressTier::VIP, "V", 10), "vip headroom");
        require(s.getArena().isFull(), "arena should be full at 40/40");
        require(!s.submit(IngressTier::VIP, "V9", 10), "full arena should reject vip");
        std::cout << "  [PASS] 2. 80% Admission Gate (32/40 sheds Standard, reserves 8 for VIP)\n";
    }

    // 3. Intrusive middle-of-queue SLA promotion preserves FIFO order
    {
        SlaScheduler s;
        s.submit(IngressTier::Standard, "First", 10);
        s.submit(IngressTier::Standard, "MiddleFast", 1);
        s.submit(IngressTier::Standard, "Last", 10);
        s.step(0);
        require(s.getQueue(Tier::Promoted).size() == 1 && s.getQueue(Tier::Standard).size() == 2,
                "middle promotion queue sizes");
        auto r1 = s.dispatchOne(), r2 = s.dispatchOne(), r3 = s.dispatchOne();
        require(r1 && r1->ref == "MiddleFast" && r2 && r2->ref == "First" && r3 && r3->ref == "Last",
                "middle promotion FIFO order");
        std::cout << "  [PASS] 3. Intrusive O(1) middle-of-queue promotion preserves FIFO order\n";
    }

    // 4. Multi-round timing wheel (85 ticks)
    {
        SlaScheduler s;
        s.submit(IngressTier::Standard, "LongSLIPS", 85);
        for (int t = 1; t <= 84; ++t) {
            s.step(0);
            require(s.getQueue(Tier::Promoted).empty(), "premature expiration");
        }
        s.step(0);
        require(s.getQueue(Tier::Promoted).size() == 1, "expected expiration on tick 85");
        std::cout << "  [PASS] 4. Multi-round timing wheel expires 85-tick SLA on exact tick 85\n";
    }
}

// Viva Scalability Benchmark: Intrusive O(1) Promotion vs std::list::remove() O(N)
static void runBenchmark() {
    header("SCALABILITY BENCHMARK: Intrusive O(1) Promotion vs std::list::remove() O(N)");
    std::cout << std::left
              << std::setw(12) << "Arena N"
              << std::setw(14) << "Active (70%)"
              << std::setw(22) << "Intrusive O(1) ns/op"
              << std::setw(26) << "std::list::remove ns/op"
              << "Speedup\n";
    line();

    for (int N : {100, 1000, 10000, 50000}) {
        int active = (N * 7) / 10;
        int ops = std::min(500, active / 2);
        int mid = active / 2 - ops / 2;

        SlaScheduler sched(N, 64, false);
        for (int i = 0; i < active; ++i) {
            int sla = (i >= mid && i < mid + ops) ? 1 : 50;
            sched.submit(IngressTier::Standard, "", sla);
        }

        auto t0 = std::chrono::steady_clock::now();
        sched.step(0);
        auto t1 = std::chrono::steady_clock::now();
        double o1Ns = std::chrono::duration<double, std::nano>(t1 - t0).count() / ops;
        require(sched.getStats().promoted == ops, "benchmark promoted count");

        std::list<int> naive;
        for (int i = 0; i < active; ++i) naive.push_back(i);

        auto t2 = std::chrono::steady_clock::now();
        for (int i = 0; i < ops; ++i) naive.remove(mid + i);
        auto t3 = std::chrono::steady_clock::now();
        double onNs = std::chrono::duration<double, std::nano>(t3 - t2).count() / ops;
        require(static_cast<int>(naive.size()) == active - ops, "benchmark naive count");

        double speedup = o1Ns > 0.0 ? (onNs / o1Ns) : 0.0;
        std::cout << std::left
                  << std::setw(12) << N
                  << std::setw(14) << active
                  << std::setw(22) << std::fixed << std::setprecision(1) << o1Ns
                  << std::setw(26) << std::fixed << std::setprecision(1) << onNs
                  << std::fixed << std::setprecision(1) << speedup << "x\n";
    }
    line('=');
}

static void interactiveLoop() {
    SlaScheduler s;
    s.submit(IngressTier::VIP,      "LankaQR-01",  8);
    s.submit(IngressTier::VIP,      "CEFT-01",     9);
    s.submit(IngressTier::Standard, "SLIPS-01",    5);
    s.submit(IngressTier::Standard, "CEB-Bill-01", 6);

    while (true) {
        showDashboard(s);
        std::cout << "  1.Step  2.Step N  3.+VIP  4.+Std  5.+LongSLA(85t)  6.Logs  7.Reset  0.Back\n"
                  << "  Choice: ";
        int ch = 0;
        if (!readInt(ch) || ch == 0) break;

        if (ch == 1) {
            s.step(1);
        } else if (ch == 2) {
            int n = 0;
            std::cout << "  N: ";
            if (readInt(n)) {
                for (int i = 0; i < n; ++i) s.step(1);
            }
        } else if (ch == 3 || ch == 4) {
            std::string ref;
            int sla = 1;
            std::cout << "  Ref & SLA ticks: ";
            if (std::cin >> ref && readInt(sla)) {
                s.submit(ch == 3 ? IngressTier::VIP : IngressTier::Standard, ref, sla);
            }
        } else if (ch == 5) {
            s.submit(IngressTier::Standard, "SLIPS-Long", 85);
        } else if (ch == 6) {
            for (const auto& e : s.getLogs()) std::cout << "  " << e << "\n";
        } else if (ch == 7) {
            s.reset();
        }
    }
}

int main(int argc, char* argv[]) {
    if (argc > 1) {
        std::string arg = argv[1];
        if (arg == "--test")  { runSelfTests(); return 0; }
        if (arg == "--bench") { runSelfTests(); runBenchmark(); return 0; }
    }

    while (true) {
        std::cout << "\n";
        header("SLA SCHEDULER — SRI LANKA PAYMENT SWITCH (C++17)");
        std::cout << "  1. Demo 1: Peak-Hour 3:1 Contention\n"
                  << "  2. Demo 2: 80% Admission Gate Surge Protection\n"
                  << "  3. Interactive Dashboard\n"
                  << "  4. Self-Tests & O(1) vs O(N) Benchmark\n"
                  << "  5. Exit\n  Choice: ";
        int ch = 0;
        if (!readInt(ch) || ch == 5) break;

        if (ch == 1)      demoContention();
        else if (ch == 2) demoAdmissionGate();
        else if (ch == 3) interactiveLoop();
        else if (ch == 4) { runSelfTests(); runBenchmark(); }
    }
    return 0;
}
