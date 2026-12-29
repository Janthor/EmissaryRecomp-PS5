/*
 * Probe (task 6.7, step d2): can an installed title use native TLS, and is spread-out code slow because of the L3 or
 * of the pages? No game. Built by tls_probe.sh, for the console and for the PC (the comparison). This file is built as
 * the game is, with emulated TLS; tls_probe_native.cpp has the native half.
 *
 *   /app0/userdata/tls_probe.log   one line per result (PC: the file in argv[1]), also klog (PC: stdout)
 *
 * Parts, in the order they run, so that the riskiest costs no other result: 4 locality of code; 3 %fs:0 per thread;
 * 1 native TLS per thread; 2 cost per access. Each says "start" before it starts and "PASS" or "FAIL" after (1 and 3).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "tls_probe.h"

#include "libco.h"

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <unistd.h>

#ifdef MKW_PLATFORM_PS5
#include <ps5platform/kernel.h>
#include <ps5platform/klog.h>
#endif

extern "C" void* __emutls_get_address(void* control);

// The emulated TLS variable beside the native ones, as the game's are today
__thread uint64_t probe_emulated = 0x5555aaaa5555aaaaull;

namespace {

/* ------------------------------------------------------------------ the log, as machine_probe.cpp */

int g_log = -1;
const auto g_begin = std::chrono::steady_clock::now();

double Seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now() - g_begin).count(); }

// On disk before the call returns: a crash names the step before it
__attribute__((format(printf, 1, 2))) void say(const char* format, ...) {
    char line[512];
    va_list arguments;
    va_start(arguments, format);
    int length = std::vsnprintf(line, sizeof(line) - 1, format, arguments);
    va_end(arguments);
    length = std::min(length, static_cast<int>(sizeof(line)) - 2);
    line[length] = '\n';
    line[length + 1] = 0;
    if (g_log >= 0) {
        (void)!write(g_log, line, length + 1);
        fsync(g_log);
    }
#ifdef MKW_PLATFORM_PS5
    char tagged[560];
    std::snprintf(tagged, sizeof(tagged), "[probe] %s", line);
    sceKernelDebugOutText(0, tagged);
#else
    std::fputs(line, stdout);
    std::fflush(stdout);
#endif
}

bool Pin(int cpu) {
#ifdef MKW_PLATFORM_PS5
    return scePthreadSetaffinity(pthread_self(), 1ull << cpu) == 0;
#else
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(cpu, &set);
    return pthread_setaffinity_np(pthread_self(), sizeof(set), &set) == 0;
#endif
}

/* ------------------------------------------------------------------ timing, as machine_probe.cpp */

struct Result {
    double median, min;
};

volatile uint64_t g_sink;

// ns per operation of `run`, which does `operations` of them: one warm-up, then 7 repetitions
template <class Run>
Result Measure(uint64_t operations, Run run) {
    run();
    double ns[7];
    for (double& each : ns) {
        const auto start = std::chrono::steady_clock::now();
        run();
        each = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count() / operations;
    }
    std::sort(ns, ns + 7);
    return {ns[3], ns[0]};
}

uint64_t Random() {
    static uint64_t state = 0x9e3779b97f4a7c15ull;
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state;
}

/* ------------------------------------------------------------------ 4: locality of code */

}  // namespace

// Empty functions (one `ret`) at four spacings; the line within a page rotates in all but the first. Zero fill: never
// run, and llvm-objdump skips it (check-elf.sh).
extern "C" uint8_t probe_64[], probe_320[], probe_4160[], probe_8256[];
#define STUBS(name, count, skip) \
    ".balign 4096\n.globl " #name "\n" #name ":\n.rept " #count "\nret\n.skip " #skip ", 0\n.endr\n"
asm(".pushsection .text.probe,\"ax\",@progbits\n"
    STUBS(probe_64, 16384, 63) STUBS(probe_320, 16384, 319) STUBS(probe_4160, 16384, 4159) STUBS(probe_8256, 8192, 8255)
    ".popsection\n");

namespace {

// ns per call, calling `count` stubs in a random order through a table
Result CodeWalk(const uint8_t* base, size_t count, size_t stride) {
    std::vector<void (*)()> table(count);
    for (size_t i = 0; i < count; ++i) table[i] = reinterpret_cast<void (*)()>(const_cast<uint8_t*>(base + i * stride));
    for (size_t i = count - 1; i > 0; --i) std::swap(table[i], table[Random() % (i + 1)]);
    constexpr size_t kCalls = 1 << 18;
    return Measure(kCalls, [&] {
        for (size_t done = 0, i = 0; done < kCalls; ++done) {
            table[i]();
            if (++i == count) i = 0;
        }
    });
}

void Locality() {
    const struct {
        const uint8_t* base;
        size_t stride, stubs;
    } layouts[] = {{probe_64, 64, 16384}, {probe_320, 320, 16384}, {probe_4160, 4160, 16384}, {probe_8256, 8256, 8192}};
    say("== 4 start: empty functions in random order, ns/call median/min, by the bytes between them (t %.1f s)",
        Seconds());
    for (size_t count : {16u, 64u, 256u, 1024u, 4096u, 8192u, 16384u}) {
        char line[256] = "";
        for (const auto& each : layouts) {
            if (count > each.stubs) continue;
            const Result result = CodeWalk(each.base, count, each.stride);
            std::snprintf(line + std::strlen(line), sizeof(line) - std::strlen(line),
                          "  %zu B (%zu KiB) %6.2f/%6.2f", each.stride, count * each.stride >> 10, result.median,
                          result.min);
        }
        say("4 stubs %5zu:%s", count, line);
    }
}

/* ------------------------------------------------------------------ %fs:0, and a __emutls_get_address of our own */

__attribute__((always_inline)) inline uintptr_t ThreadBase() {
    uintptr_t value;
    asm volatile("movq %%fs:0, %0" : "=r"(value));
    return value;
}

// compiler-rt's __emutls_control: what the compiler passes for each emulated variable
struct EmutlsControl {
    size_t size, align;
    uintptr_t index;  // from 1, given at the first use
    void* value;
};
EmutlsControl g_counted{sizeof(uint64_t), alignof(uint64_t), 0, nullptr};

// Plan B (6.7, step d2): the addresses of a thread's emulated variables, found by its %fs:0. A thread claims a slot
// and clears it before it ends, because the next thread may get the same %fs:0: a real one would need that hook.
struct PlanBSlot {
    std::atomic<uintptr_t> owner;
    void* variable[64];
};
PlanBSlot g_plan_b[64];

PlanBSlot& SlotOf(uintptr_t self) { return g_plan_b[(self >> 6 ^ self >> 12 ^ self >> 18) % 64]; }

__attribute__((noinline)) void* PlanB(EmutlsControl* control) {
    const uintptr_t self = ThreadBase();
    PlanBSlot& slot = SlotOf(self);
    const uintptr_t at = control->index - 1;  // 0 before the first use: out of range, the slow way
    if (slot.owner.load(std::memory_order_relaxed) == self && at < 64 && slot.variable[at]) return slot.variable[at];
    void* const address = __emutls_get_address(control);
    uintptr_t none = 0;
    if ((slot.owner.compare_exchange_strong(none, self) || none == self) && control->index - 1 < 64)
        slot.variable[control->index - 1] = address;
    return address;
}

void PlanBForget() {
    PlanBSlot& slot = SlotOf(ThreadBase());
    if (slot.owner.load() != ThreadBase()) return;
    std::fill(std::begin(slot.variable), std::end(slot.variable), nullptr);
    slot.owner.store(0);
}

/* ------------------------------------------------------------------ 1 and 3: threads and fibers */

constexpr int kThreads = 3, kSwitches = 1000;
const char* const kNames[] = {"main", "std::thread", "pthread, 1 MiB stack", "late thread"};

struct Thread {
    int who = 0;
    bool native = false;
    std::atomic<int>* arrived = nullptr;  // all of them write before any of them checks
    uintptr_t base = 0;
    uintptr_t address[4] = {};
    std::atomic<int> at_exit{0};
    int failures = 0;
};

// libco keeps the running fiber in one global, as the game has all its fibers on one thread: one thread at a time here
std::mutex g_fibers;
Thread* g_fiber_thread;
cothread_t g_back;
uint64_t g_tag;
int g_fiber_failures;

// Each switch in: what the thread wrote is here; what the fiber writes is what the thread must find
void Fiber() {
    for (;;) {
        Thread& thread = *g_fiber_thread;
        if (ThreadBase() != thread.base) ++g_fiber_failures;
        if (thread.native) {
            if (native_holds(g_tag)) ++g_fiber_failures;
            native_write(++g_tag);
        } else {
            if (probe_emulated != g_tag || PlanB(&g_counted) != __emutls_get_address(&g_counted)) ++g_fiber_failures;
            probe_emulated = ++g_tag;
        }
        co_switch(g_back);
    }
}

void Check(Thread& thread, bool right, const char* what) {
    if (right) return;
    ++thread.failures;
    say("%c %s: WRONG: %s", thread.native ? '1' : '3', kNames[thread.who], what);
}

void RunThread(Thread& thread) {
    const int part = thread.native ? 1 : 3;
    say("%d %s: try %%fs:0", part, kNames[thread.who]);
    thread.base = ThreadBase();
    say("%d %s: %%fs:0 %p, pthread_self %p", part, kNames[thread.who], reinterpret_cast<void*>(thread.base),
        reinterpret_cast<void*>(pthread_self()));
    const uint64_t tag = 0x7a6000000000ull + (part << 16) + (thread.who << 8);
    if (thread.native) {
        say("1 %s: try native TLS", kNames[thread.who]);
        const unsigned bad = native_initial();
        native_addresses(thread.address);
        say("1 %s: initial values %s (bits 0x%x); from %%fs:0: value %td, zeroed %td, aligned %td (mod 64 %zu)",
            kNames[thread.who], bad ? "WRONG" : "right", bad,
            static_cast<ptrdiff_t>(thread.address[0] - thread.base),
            static_cast<ptrdiff_t>(thread.address[1] - thread.base),
            static_cast<ptrdiff_t>(thread.address[2] - thread.base), static_cast<size_t>(thread.address[2] % 64));
        Check(thread, !bad, "initial values");
        native_at_exit(&thread.at_exit);
        native_write(tag);
    } else {
        Check(thread, probe_emulated == 0x5555aaaa5555aaaaull, "initial value of the emulated variable");
        probe_emulated = tag;
        thread.address[0] = reinterpret_cast<uintptr_t>(&probe_emulated);
        auto* const counted = static_cast<uint64_t*>(PlanB(&g_counted));
        Check(thread, counted == __emutls_get_address(&g_counted) && counted == PlanB(&g_counted), "plan B's address");
        thread.address[1] = reinterpret_cast<uintptr_t>(counted);
    }

    ++*thread.arrived;
    while (thread.arrived->load() < kThreads && thread.who < kThreads) sched_yield();
    Check(thread, thread.native ? !native_holds(tag) : probe_emulated == tag, "another thread's write is seen here");

    {
        const std::lock_guard<std::mutex> lock(g_fibers);
        g_fiber_thread = &thread;
        g_tag = tag;
        g_fiber_failures = 0;
        g_back = co_active();
        const cothread_t fiber = co_create(64 << 10, Fiber);
        for (int i = 0; fiber && i < kSwitches; ++i) co_switch(fiber);
        Check(thread, fiber && g_tag == tag + kSwitches && !g_fiber_failures, "across libco switches");
        if (thread.native)
            Check(thread, !native_holds(g_tag), "the fiber's write is not seen by its thread");
        else
            Check(thread, probe_emulated == g_tag, "the fiber's write is not seen by its thread");
        if (fiber) co_delete(fiber);
    }

    // %fs:0 stays the same on other CPUs and after the fibers
    for (int cpu : {4, 6, 2}) {
        Pin(cpu);
        sched_yield();
        Check(thread, ThreadBase() == thread.base, "%fs:0 changed");
    }
    PlanBForget();
}

void* StartThread(void* thread) {
    RunThread(*static_cast<Thread*>(thread));
    return nullptr;
}

// Main, two more alive with it, and one made after those two ended
bool Threads(bool native) {
    const int part = native ? 1 : 3;
    say("== %d start: %s, per thread (t %.1f s)", part, native ? "native TLS" : "%fs:0, emulated TLS and plan B",
        Seconds());
    Thread threads[kThreads + 1];
    std::atomic<int> arrived{0};
    for (int who = 0; who <= kThreads; ++who) {
        threads[who].who = who;
        threads[who].native = native;
        threads[who].arrived = &arrived;
    }
    std::thread second(RunThread, std::ref(threads[1]));
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 1u << 20);
    pthread_t third{};
    const int made = pthread_create(&third, &attributes, StartThread, &threads[2]);
    pthread_attr_destroy(&attributes);
    if (made != 0) {
        say("%d pthread_create: %d", part, made);
        ++arrived;  // the others must not wait for it
    }
    RunThread(threads[0]);
    second.join();
    if (made == 0) pthread_join(third, nullptr);
    std::thread(RunThread, std::ref(threads[kThreads])).join();

    int failures = made != 0;
    for (const Thread& thread : threads) failures += thread.failures;
    for (int a = 0; a < kThreads; ++a)
        for (int b = a + 1; b < kThreads; ++b) {
            if (threads[a].base == threads[b].base) ++failures, say("%d %%fs:0 NOT UNIQUE: %d and %d", part, a, b);
            if (threads[a].address[0] == threads[b].address[0]) ++failures, say("%d SHARED address: %d and %d", part, a, b);
        }
    bool reused = false;
    for (int a = 1; a < kThreads; ++a) reused |= threads[a].base == threads[kThreads].base;
    say("%d late thread's %%fs:0 is %s", part, reused ? "one that an ended thread had" : "a new one");
    if (native) {
        for (int who = 1; who <= kThreads; ++who) {
            const int seen = threads[who].at_exit.load();
            say("1 %s: a thread_local's destructor at thread exit %s", kNames[who],
                seen == 1 ? "read native TLS right" : seen == 0 ? "DID NOT RUN" : "read it WRONG");
            failures += seen != 1;
        }
        for (int who = 1; who <= kThreads; ++who)  // static TLS: the same place under every thread's %fs:0
            failures += threads[who].address[0] - threads[who].base != threads[0].address[0] - threads[0].base;
    }
    say("== %d %s: %d failures, %d threads, %d fiber switches each", part, failures ? "FAIL" : "PASS", failures,
        kThreads + 1, 2 * kSwitches);
    return !failures;
}

/* ------------------------------------------------------------------ 2: cost per access */

volatile uint64_t g_global;
__thread volatile uint64_t t_emulated;

__attribute__((noinline)) void Nothing() { asm volatile(""); }
__attribute__((noinline)) void BumpGlobal() { g_global = g_global + 1; }
__attribute__((noinline)) void BumpEmulated() { t_emulated = t_emulated + 1; }  // the address is looked up every call
__attribute__((noinline)) void BumpPlanB() {
    auto* const counted = static_cast<volatile uint64_t*>(PlanB(&g_counted));
    *counted = *counted + 1;
}
__attribute__((noinline)) void ReadBase() { g_sink = ThreadBase(); }

void Costs(bool native) {
    say("== 2 start: one access, ns/call median/min; subtract the empty call (t %.1f s)", Seconds());
    const struct {
        const char* name;
        void (*call)();
    } calls[] = {
        {"empty call", Nothing},
        {"global variable +1", BumpGlobal},
        {"native TLS +1 (local-exec)", native ? native_bump : nullptr},
        {"emulated TLS +1 (today)", BumpEmulated},
        {"plan B +1 (%fs:0, our lookup)", BumpPlanB},
        {"read %fs:0", ReadBase},
    };
    PlanB(&g_counted);
    constexpr int kCalls = 100000;
    for (const auto& each : calls) {
        if (!each.call) {
            say("2 %-32s not measured: part 1 failed", each.name);
            continue;
        }
        void (*volatile call)() = each.call;
        const Result result = Measure(kCalls, [&] {
            for (int i = 0; i < kCalls; ++i) call();
        });
        say("2 %-32s ns/call %7.2f/%7.2f", each.name, result.median, result.min);
    }
    say("2 plan B's slot is this thread's: %s", SlotOf(ThreadBase()).owner.load() == ThreadBase() ? "yes" : "NO");
}

}  // namespace

int main(int argc, char** argv) {
#ifdef MKW_PLATFORM_PS5
    const char* const path = "/app0/userdata/tls_probe.log";
    (void)argc;
    (void)argv;
#else
    const char* const path = argc > 1 ? argv[1] : "tls_probe.log";
#endif
    g_log = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    say("tls probe: log %s%s", path, g_log < 0 ? " NOT OPENED" : "");
    // The title leaves by itself even if a step hangs
    std::thread([] {
        sleep(55);
        say("watchdog: 55 s, leaving");
        _exit(2);
    }).detach();

    say("pinned to cpu 2: %s", Pin(2) ? "yes" : "no");
    Locality();
    Pin(2);
    const bool base = Threads(false);
    Pin(2);
    const bool native = Threads(true);
    Pin(2);
    Costs(native);
    say("DONE in %.1f s: part 3 %s, part 1 %s", Seconds(), base ? "PASS" : "FAIL", native ? "PASS" : "FAIL");
    return base && native ? 0 : 1;
}
