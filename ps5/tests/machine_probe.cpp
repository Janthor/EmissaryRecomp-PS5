/*
 * Probe (task 6.7, step b): the properties of the machine that may explain the slow re-run frame. No game. Built by
 * machine_probe.sh, for the console and for the PC (the comparison); the same code measures on both.
 *
 *   /app0/userdata/machine_probe.log   one line per result (PC: the file in argv[1]), also klog (PC: stdout)
 *
 * Parts, in order: CPUs; 1 page size of text, guest window, heap; 2 data latency by working set; 3 per-call costs;
 * 4 which CPUs share a core and an L3; 5 writable and executable memory, last: a crash there costs no other result,
 * and the last "try" line names it.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "lean_window.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <setjmp.h>
#include <signal.h>
#include <sys/mman.h>
#include <unistd.h>
#include <x86intrin.h>

#ifdef MKW_PLATFORM_PS5
#include <ps5platform/exec.h>
#include <ps5platform/kernel.h>
#include <ps5platform/klog.h>
#include <ps5platform/shm.h>
#else
#include <sys/syscall.h>
#endif

#ifdef MKW_PLATFORM_PS5
extern "C" int sceKernelClockGettime(int clock, struct timespec* out);  // exported, declared by no header
#endif

namespace {

/* ------------------------------------------------------------------ the log */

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
    // Not printf: console.c's batch gives klog only its first 4 KiB
    char tagged[560];
    std::snprintf(tagged, sizeof(tagged), "[probe] %s", line);
    sceKernelDebugOutText(0, tagged);
#else
    std::fputs(line, stdout);
    std::fflush(stdout);
#endif
}

/* ------------------------------------------------------------------ CPUs */

bool Pin(uint64_t mask) {
#ifdef MKW_PLATFORM_PS5
    return scePthreadSetaffinity(pthread_self(), mask) == 0;
#else
    cpu_set_t set;
    CPU_ZERO(&set);
    for (int cpu = 0; cpu < 64; ++cpu)
        if (mask >> cpu & 1) CPU_SET(cpu, &set);
    return pthread_setaffinity_np(pthread_self(), sizeof(set), &set) == 0;
#endif
}

uint64_t Mask() {
    uint64_t mask = 0;
#ifdef MKW_PLATFORM_PS5
    if (scePthreadGetaffinity(pthread_self(), &mask) != 0) return 0;
#else
    cpu_set_t set;
    if (pthread_getaffinity_np(pthread_self(), sizeof(set), &set) != 0) return 0;
    for (int cpu = 0; cpu < 64; ++cpu)
        if (CPU_ISSET(cpu, &set)) mask |= 1ull << cpu;
#endif
    return mask;
}

int CurrentCpu() {
#ifdef MKW_PLATFORM_PS5
    return sceKernelGetCurrentCpu();
#else
    return sched_getcpu();
#endif
}

/* ------------------------------------------------------------------ timing */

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

/* ------------------------------------------------------------------ data */

// A random cycle (Sattolo) through `nodes` cache lines, one every `stride` bytes. With a stride over a line, the line
// within the stride rotates, so that the nodes do not fall into the same cache set.
void** Chain(uint8_t* base, size_t nodes, size_t stride) {
    std::vector<uint32_t> order(nodes);
    for (size_t i = 0; i < nodes; ++i) order[i] = static_cast<uint32_t>(i);
    for (size_t i = nodes - 1; i > 0; --i) std::swap(order[i], order[Random() % i]);
    const auto at = [&](uint32_t k) {
        return reinterpret_cast<void**>(base + k * stride + (stride > 64 ? k % (stride / 64) * 64 : 0));
    };
    for (size_t i = 0; i < nodes; ++i) *at(order[i]) = at(order[(i + 1) % nodes]);
    return at(order[0]);
}

Result Chase(uint8_t* base, size_t nodes, size_t stride) {
    void** p = Chain(base, nodes, stride);
    for (size_t i = 0; i < nodes; ++i) p = static_cast<void**>(*p);  // every node once: warm
    constexpr size_t kAccesses = 1 << 19;
    return Measure(kAccesses, [&] {
        for (size_t i = 0; i < kAccesses; ++i) p = static_cast<void**>(*p);
        g_sink = reinterpret_cast<uintptr_t>(p);
    });
}

/* ------------------------------------------------------------------ code */

// Stubs of one `ret` each: probe_dense one per cache line, probe_sparse one per 4 KiB page (and the line within the
// page rotates). Zero fill: never run, and llvm-objdump skips it (check-elf.sh).
constexpr size_t kStubs = 16384, kDenseStride = 64, kSparseStride = 4096 + 64;

extern "C" uint8_t probe_dense[], probe_sparse[];
asm(".pushsection .text.probe,\"ax\",@progbits\n"
    ".balign 4096\n"
    ".globl probe_dense\n"
    "probe_dense:\n"
    ".rept 16384\n"
    "ret\n"
    ".skip 63, 0\n"
    ".endr\n"
    ".balign 4096\n"
    ".globl probe_sparse\n"
    "probe_sparse:\n"
    ".rept 16384\n"
    "ret\n"
    ".skip 4159, 0\n"
    ".endr\n"
    ".popsection\n");

// ns per call, calling `count` stubs in a random order through a table: the dense and sparse runs differ only in pages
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

void CodeTable(const char* name, const uint8_t* dense, const uint8_t* sparse) {
    say("1 code %s: stubs, ns/call dense (64 B apart) and sparse (one 4 KiB page each): median/min", name);
    for (size_t count : {size_t{16}, size_t{64}, size_t{256}, size_t{1024}, size_t{4096}, kStubs}) {
        const Result near = CodeWalk(dense, count, kDenseStride), far = CodeWalk(sparse, count, kSparseStride);
        say("1 code %s: stubs %5zu span %6zu KiB  dense %6.2f/%6.2f  sparse %6.2f/%6.2f  penalty %6.2f", name, count,
            count * kSparseStride >> 10, near.median, near.min, far.median, far.min, far.median - near.median);
    }
}

/* ------------------------------------------------------------------ 1: page size */

constexpr size_t kLarge = 2u << 20;
constexpr size_t kBuffer = 128u << 20;   // heap and large-aligned: the latency curve's
constexpr size_t kRegion = 64u << 20;    // every region's page-size walk

// What the OS itself says about the page holding `address`. On the console mincore is untried, and a refused call can
// end the title: the address is only noted here, and part 5 asks, under its guard.
#ifdef MKW_PLATFORM_PS5
std::vector<std::pair<const char*, const void*>> g_regions;

void AskOs(const char* name, const void* address) {
    say("1 %s: address %p (mod 2 MiB 0x%zx)", name, address, reinterpret_cast<uintptr_t>(address) % kLarge);
    g_regions.emplace_back(name, address);
}

void Mincore() {
    for (const auto& [name, address] : g_regions) {
        char vector[16] = {};
        auto* page = reinterpret_cast<char*>(reinterpret_cast<uintptr_t>(address) & ~uintptr_t{0x3fff});
        const int result = mincore(page, 0x4000, vector);
        say("5 mincore %s: %d errno %d, flags 0x%02x (FreeBSD: 0x20 and up means a large page)", name, result,
            result ? errno : 0, static_cast<unsigned char>(vector[0]));
    }
}
#else
void AskOs(const char* name, const void* address) {
    say("1 %s: address %p (mod 2 MiB 0x%zx)", name, address, reinterpret_cast<uintptr_t>(address) % kLarge);
    FILE* smaps = std::fopen("/proc/self/smaps", "r");
    if (!smaps) return;
    char line[512], report[256] = "";
    bool inside = false;
    while (std::fgets(line, sizeof(line), smaps)) {
        unsigned long long from, to, kib;
        char key[64];
        if (std::sscanf(line, "%llx-%llx ", &from, &to) == 2)
            inside = reinterpret_cast<uintptr_t>(address) >= from && reinterpret_cast<uintptr_t>(address) < to;
        else if (inside && std::sscanf(line, "%63[^:]: %llu kB", key, &kib) == 2 &&
                 (!std::strcmp(key, "Size") || !std::strcmp(key, "KernelPageSize") || std::strstr(key, "Huge") ||
                  std::strstr(key, "PmdMapped")) &&
                 (kib || !std::strcmp(key, "AnonHugePages")))
            std::snprintf(report + std::strlen(report), sizeof(report) - std::strlen(report), " %s=%llukB", key, kib);
    }
    std::fclose(smaps);
    say("1 %s: smaps%s", name, report);
}
#endif

// The same number of lines packed together, one per 4 KiB and one per 16 KiB: the differences are what translation
// costs. If the 16 KiB column rises at a quarter of the lines of the 4 KiB one, a TLB entry covers 16 KiB.
void PageTable(const char* name, uint8_t* base) {
    AskOs(name, base);
    for (size_t lines : {32u, 128u, 512u, 1536u, 4096u, 16384u}) {
        const Result dense = Chase(base, lines, 64), by4 = Chase(base, lines, 4096);
        char by16[64] = "";
        if (lines * 16384 <= kRegion) {
            const Result result = Chase(base, lines, 16384);
            std::snprintf(by16, sizeof(by16), "  per 16 KiB %6.2f/%6.2f penalty %6.2f", result.median, result.min,
                          result.median - dense.median);
        }
        say("1 data %s: lines %5zu  dense %6.2f/%6.2f  per 4 KiB %6.2f/%6.2f penalty %6.2f%s", name, lines,
            dense.median, dense.min, by4.median, by4.min, by4.median - dense.median, by16);
    }
}

// Memory that a large page could map: 2 MiB aligned both as memory and as address
uint8_t* MapLarge(size_t bytes) {
#ifdef MKW_PLATFORM_PS5
    int64_t start = -1;
    void* at = nullptr;
    int code = sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), bytes, kLarge,
                                             PS5_KERNEL_DIRECT_TYPE_CPU, &start);
    if (code == 0) code = ps5_vrange_reserve(bytes, nullptr, kLarge, &at);
    if (code == 0)
        code = sceKernelMapDirectMemory(&at, bytes, PS5_KERNEL_PROT_CPU_READ | PS5_KERNEL_PROT_CPU_WRITE,
                                        PS5_KERNEL_MAP_FIXED, start, kLarge);
    if (code != 0) {
        say("large-aligned direct memory of %zu MiB failed: 0x%08x", bytes >> 20, static_cast<unsigned>(code));
        return nullptr;
    }
    return static_cast<uint8_t*>(at);  // kept until the process ends
#else
    void* raw = mmap(nullptr, bytes + kLarge, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (raw == MAP_FAILED) return nullptr;
    auto* at = reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(raw) + kLarge - 1) & ~(kLarge - 1));
    madvise(at, bytes, MADV_HUGEPAGE);
    return at;
#endif
}

// The lean guest window as the runtime makes it (lean_window.cpp): a reservation with a shared object's view in it
uint8_t* GuestWindow(size_t bytes) {
    uint8_t* const base = LeanWindow::Reserve(bytes);
    std::string error = "reserve failed";
    const LeanWindow::View view{base, 0, bytes};
    if (!base || !LeanWindow::MapSharedViews(bytes, &view, 1, &error)) {
        say("guest window failed: %s", error.c_str());
        return nullptr;
    }
    return base;
}

/* ------------------------------------------------------------------ 3: per-call costs */

volatile uint64_t g_global;
thread_local volatile uint64_t t_local;
pthread_mutex_t g_mutex = PTHREAD_MUTEX_INITIALIZER;
std::atomic<uint64_t> g_atomic;

__attribute__((noinline)) void Nothing() { asm volatile(""); }
__attribute__((noinline)) void BumpGlobal() { g_global = g_global + 1; }
__attribute__((noinline)) void BumpThreadLocal() { t_local = t_local + 1; }  // the address is looked up every call
__attribute__((noinline)) void ReadClock() { g_sink = std::chrono::steady_clock::now().time_since_epoch().count(); }
__attribute__((noinline)) void ReadTsc() { g_sink = __rdtsc(); }
__attribute__((noinline)) void ReadKernelClock() {
    timespec t{};
#ifdef MKW_PLATFORM_PS5
    sceKernelClockGettime(CLOCK_MONOTONIC, &t);
#else
    syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t);
#endif
    g_sink = t.tv_nsec;
}
__attribute__((noinline)) void LockUnlock() {
    pthread_mutex_lock(&g_mutex);
    pthread_mutex_unlock(&g_mutex);
}
__attribute__((noinline)) void AtomicAdd() { g_atomic.fetch_add(1); }

void CallCosts() {
    const struct {
        const char* name;
        void (*call)();
    } calls[] = {
        {"empty call", Nothing},
        {"global variable +1", BumpGlobal},
        {"thread_local +1", BumpThreadLocal},
        {"steady_clock::now (runtime's clock)", ReadClock},
        {"rdtsc", ReadTsc},
        {"kernel's clock_gettime (not the runtime's)", ReadKernelClock},
        {"pthread mutex lock+unlock, uncontended", LockUnlock},
        {"atomic fetch_add", AtomicAdd},
    };
    constexpr int kCalls = 100000;
    for (const auto& each : calls) {
        void (*volatile call)() = each.call;
        const Result result = Measure(kCalls, [&] {
            for (int i = 0; i < kCalls; ++i) call();
        });
        say("3 %-44s ns/call %7.2f/%7.2f", each.name, result.median, result.min);
    }
}

/* ------------------------------------------------------------------ 4: cores and L3 */

void SpinUntil(const std::atomic<uint32_t>& word, uint32_t value) {
    for (uint32_t spins = 0; word.load(std::memory_order_acquire) != value; ++spins) {
        _mm_pause();
        if (spins > 1u << 20) sched_yield();  // both on one CPU: pinning failed
    }
}

// ns for one cache line to go from CPU `a` to CPU `b` and back
Result PingPong(int a, int b) {
    constexpr uint32_t kTrips = 10000;
    alignas(128) std::atomic<uint32_t> word{0};
    Result result{};
    std::thread answer([&] {
        Pin(1ull << b);
        for (uint32_t i = 0; i < 8 * kTrips; ++i) {  // Measure's warm-up and 7 repetitions
            SpinUntil(word, 2 * i + 1);
            word.store(2 * i + 2, std::memory_order_release);
        }
    });
    std::thread ask([&] {
        Pin(1ull << a);
        uint32_t i = 0;
        result = Measure(kTrips, [&] {
            for (uint32_t done = 0; done < kTrips; ++done, ++i) {
                word.store(2 * i + 1, std::memory_order_release);
                SpinUntil(word, 2 * i + 2);
            }
        });
    });
    ask.join();
    answer.join();
    return result;
}

// Four independent chains of arithmetic and L1 loads: enough to fill a core's ports, so that a neighbour on the same
// core shows
__attribute__((noinline)) uint64_t Busy(const uint32_t* table, uint32_t rounds) {
    uint64_t a = 1, b = 2, c = 3, d = 4;
    for (uint32_t i = 0; i < rounds; ++i) {
        a = (a + table[(i + 0) & 4095]) * 0x9e3779b1u;
        b = (b ^ table[(i + 1024) & 4095]) * 0x85ebca6bu;
        c = (c + table[(i + 2048) & 4095]) ^ (c >> 7);
        d = (d ^ table[(i + 3072) & 4095]) + (d << 3);
    }
    return a ^ b ^ c ^ d;
}

void Topology(const std::vector<int>& cpus) {
    say("4 ping-pong: round trip of one cache line, ns median/min. Lowest: same core; middle: same L3; high: other L3");
    for (size_t i = 0; i < cpus.size(); ++i) {
        std::string line;
        for (size_t j = i + 1; j < cpus.size(); ++j) {
            const Result result = PingPong(cpus[i], cpus[j]);
            char text[48];
            std::snprintf(text, sizeof(text), "  %d:%.0f/%.0f", cpus[j], result.median, result.min);
            line += text;
        }
        if (!line.empty()) say("4 cpu %2d with%s", cpus[i], line.c_str());
    }

    static uint32_t table[4096];
    for (uint32_t& each : table) each = static_cast<uint32_t>(Random());
    const int self = cpus.size() > 2 ? cpus[2] : cpus[0];
    Pin(1ull << self);
    constexpr uint32_t kRounds = 10000000;
    const auto work = [&] { g_sink = Busy(table, kRounds); };
    const Result alone = Measure(kRounds, work);
    say("4 neighbour: work on cpu %d alone, ns/round %.3f/%.3f; then with the same work on one other cpu", self,
        alone.median, alone.min);
    for (int other : cpus) {
        if (other == self) continue;
        std::atomic<bool> stop{false}, running{false};
        std::thread neighbour([&] {
            Pin(1ull << other);
            running = true;
            static std::atomic<uint64_t> sink;
            while (!stop.load(std::memory_order_relaxed))
                sink.store(Busy(table, 10000), std::memory_order_relaxed);
        });
        while (!running) sched_yield();
        const Result shared = Measure(kRounds, work);
        stop = true;
        neighbour.join();
        say("4 neighbour: cpu %2d busy, ns/round %.3f/%.3f, x%.2f", other, shared.median, shared.min,
            shared.median / alone.median);
    }
}

std::vector<int> Cpus() {
    const uint64_t all = Mask();
    say("cpus: mask at start 0x%llx, sysconf %ld, hardware_concurrency %u, now on cpu %d",
        static_cast<unsigned long long>(all), sysconf(_SC_NPROCESSORS_ONLN), std::thread::hardware_concurrency(),
        CurrentCpu());
    std::vector<int> usable;
    for (int cpu = 0; cpu < 64; ++cpu) {
        // The console's sysconf says 16: ask for each of those, and for every one the mask names
        if (cpu >= 16 && !(all >> cpu & 1)) continue;
        const bool pinned = Pin(1ull << cpu);
        const uint64_t back = Mask();
        sched_yield();
        const int on = CurrentCpu();
        const bool works = pinned && back == 1ull << cpu && on == cpu;
        say("cpus: pin to %2d: %s, mask read back 0x%llx, running on %d", cpu, pinned ? "accepted" : "refused",
            static_cast<unsigned long long>(back), on);
        if (works) usable.push_back(cpu);
        Pin(all);
    }
    say("cpus: %zu pinnable", usable.size());
    return usable;
}

/* ------------------------------------------------------------------ 5: writable and executable */

#ifdef MKW_PLATFORM_PS5
sigjmp_buf g_guard;

void OnFault(int number) { siglongjmp(g_guard, number); }

void Try(const char* name, void (*attempt)()) {
    say("5 try %s", name);
    if (const int number = sigsetjmp(g_guard, 1))
        say("5 %s: signal %d", name, number);
    else
        attempt();
}

// `mov eax, value; ret`
void WriteStub(void* at, uint32_t value) {
    uint8_t code[6] = {0xb8, 0, 0, 0, 0, 0xc3};
    std::memcpy(code + 1, &value, 4);
    std::memcpy(at, code, sizeof(code));
    asm volatile("" ::: "memory");
}

void CallStub(const char* name, void* run_at, uint32_t value) {
    const uint32_t got = reinterpret_cast<uint32_t (*)()>(run_at)();
    say("5 %s: code returned %u, wanted %u: %s", name, got, value, got == value ? "RUNS" : "WRONG");
}

void RunWritten(const char* name, void* write_at, void* run_at, uint32_t value) {
    WriteStub(write_at, value);
    CallStub(name, run_at, value);
}

void TryExec(unsigned flags, const char* name) {
    ps5_exec_request request{};
    request.bytes = 0x10000;
    request.flags = flags;
    ps5_exec_region region{};
    const int code = ps5_exec_alloc(&request, &region);
    if (code != 0) {
        say("5 %s: ps5_exec_alloc 0x%08x", name, static_cast<unsigned>(code));
        return;
    }
    for (uint32_t value : {42u, 43u}) {  // the second rewrites code that has run
        if (flags & PS5_EXEC_TOGGLED) {
            if (value != 42u)
                say("5 %s: protect to write 0x%08x", name,
                    static_cast<unsigned>(ps5_exec_protect(&region, 0, 0x4000, true)));
            WriteStub(region.base, value);
            say("5 %s: protect to execute 0x%08x", name,
                static_cast<unsigned>(ps5_exec_protect(&region, 0, 0x4000, false)));
            CallStub(name, region.base, value);
        } else {
            RunWritten(name, region.write_view, region.base, value);
        }
    }
    ps5_exec_free(&region);
}

// Maps direct memory with execute asked for at once
void TryExecAtMap() {
    int64_t start = -1;
    void* at = nullptr;
    int code = sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), 0x10000, 0x10000,
                                             PS5_KERNEL_DIRECT_TYPE_CPU, &start);
    if (code == 0) code = ps5_vrange_reserve(0x10000, nullptr, 0, &at);
    if (code == 0)
        code = sceKernelMapDirectMemory(
            &at, 0x10000, PS5_KERNEL_PROT_CPU_READ | PS5_KERNEL_PROT_CPU_WRITE | PS5_KERNEL_PROT_CPU_EXEC,
            PS5_KERNEL_MAP_FIXED, start, 0x10000);
    say("5 direct memory, execute at map time: 0x%08x", static_cast<unsigned>(code));
    if (code == 0) RunWritten("direct memory, execute at map time", at, at, 42);
}

void TryMmapRwx() {
    void* at = mmap(nullptr, 0x10000, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON, -1, 0);
    say("5 mmap RWX: %p errno %d", at, at == MAP_FAILED ? errno : 0);
    if (at != MAP_FAILED) RunWritten("mmap RWX", at, at, 42);
}

void TryMmapThenProtect() {
    void* at = mmap(nullptr, 0x10000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (at == MAP_FAILED) {
        say("5 mmap RW: errno %d", errno);
        return;
    }
    WriteStub(at, 42);
    const int result = mprotect(at, 0x10000, PROT_READ | PROT_EXEC);
    say("5 mmap RW then mprotect RX: %d errno %d", result, result ? errno : 0);
    if (result == 0) CallStub("mmap RW then mprotect RX", at, 42);
}

void TryProtectInPlace(const char* name, void* page) {
    const int code = sceKernelMprotect(
        page, 0x4000, PS5_KERNEL_PROT_CPU_READ | PS5_KERNEL_PROT_CPU_WRITE | PS5_KERNEL_PROT_CPU_EXEC);
    say("5 %s: sceKernelMprotect RWX 0x%08x", name, static_cast<unsigned>(code));
    if (code == 0) RunWritten(name, page, page, 42);
}

void TryHeap() {
    void* page = nullptr;
    if (posix_memalign(&page, 0x4000, 0x4000) == 0) TryProtectInPlace("heap page", page);
}

alignas(0x4000) uint8_t g_image_page[0x4000];
void TryImage() { TryProtectInPlace("image data page", g_image_page); }

void TryJitSharedMemory() {
    constexpr int kRead = 1, kWrite = 2, kExec = 4;  // FreeBSD's PROT_*
    int fd = -1, alias = -1;
    int code = sceKernelJitCreateSharedMemory("probe", 0x10000, kRead | kWrite | kExec, &fd);
    say("5 JIT shared memory: create 0x%08x", static_cast<unsigned>(code));
    if (code != 0) return;
    code = sceKernelJitCreateAliasOfSharedMemory(fd, kRead | kWrite, &alias);
    say("5 JIT shared memory: writable alias 0x%08x", static_cast<unsigned>(code));
    if (code != 0) return;
    void* run_at = nullptr;
    void* write_at = nullptr;
    code = sceKernelJitMapSharedMemory(fd, kRead | kExec, &run_at);
    say("5 JIT shared memory: map RX 0x%08x at %p", static_cast<unsigned>(code), run_at);
    if (code != 0) return;
    code = sceKernelJitMapSharedMemory(alias, kRead | kWrite, &write_at);
    say("5 JIT shared memory: map RW 0x%08x at %p", static_cast<unsigned>(code), write_at);
    if (code == 0) RunWritten("JIT shared memory", write_at, run_at, 42);
}

// The stubs of part 1 again, in 2 MiB aligned executable direct memory: what moving the text there would give
void TryLargeCode() {
    const size_t dense = kStubs * kDenseStride;
    const size_t bytes = (dense + kStubs * kSparseStride + kLarge - 1) & ~(kLarge - 1);
    uint8_t* const at = MapLarge(bytes);
    if (!at) return;
    std::memset(at, 0, bytes);
    for (size_t i = 0; i < kStubs; ++i) at[i * kDenseStride] = at[dense + i * kSparseStride] = 0xc3;
    const int code = sceKernelMprotect(
        at, bytes, PS5_KERNEL_PROT_CPU_READ | PS5_KERNEL_PROT_CPU_WRITE | PS5_KERNEL_PROT_CPU_EXEC);
    say("5 large-aligned code: sceKernelMprotect RWX of %zu MiB 0x%08x", bytes >> 20, static_cast<unsigned>(code));
    if (code != 0) return;
    AskOs("large-aligned code", at);
    CodeTable("large-aligned", at, at + dense);
}

void Executable() {
    struct sigaction action {};
    action.sa_handler = OnFault;
    for (int number : {SIGSEGV, SIGBUS, SIGILL, SIGSYS, SIGTRAP}) sigaction(number, &action, nullptr);
    Try("direct memory RWX (ps5_exec_alloc)", [] { TryExec(0, "direct memory RWX (ps5_exec_alloc)"); });
    Try("direct memory, two views", [] { TryExec(PS5_EXEC_DUAL_VIEW, "direct memory, two views"); });
    Try("direct memory, RW then RX", [] { TryExec(PS5_EXEC_TOGGLED, "direct memory, RW then RX"); });
    Try("heap page", TryHeap);
    Try("image data page", TryImage);
    Try("mmap RW then mprotect RX", TryMmapThenProtect);
    Try("large-aligned code", TryLargeCode);
    // The likeliest to be refused by ending the title: after the rest
    Try("mincore", Mincore);
    Try("direct memory, execute at map time", TryExecAtMap);
    Try("mmap RWX", TryMmapRwx);
    Try("JIT shared memory", TryJitSharedMemory);
}
#endif

}  // namespace

int main(int argc, char** argv) {
#ifdef MKW_PLATFORM_PS5
    const char* const path = "/app0/userdata/machine_probe.log";
    (void)argc;
    (void)argv;
#else
    const char* const path = argc > 1 ? argv[1] : "machine_probe.log";
#endif
    g_log = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    say("machine probe: log %s%s", path, g_log < 0 ? " NOT OPENED" : "");
#ifdef MKW_PLATFORM_PS5
    say("tsc frequency %llu Hz", static_cast<unsigned long long>(sceKernelGetTscFrequency()));
#endif
    // The title leaves by itself even if a step hangs
    std::thread([] {
        sleep(110);
        say("watchdog: 110 s, leaving");
        _exit(2);
    }).detach();

    const std::vector<int> cpus = Cpus();
    const uint64_t all = Mask();
    if (cpus.size() > 2) say("parts 1 to 3 pinned to cpu %d: %s", cpus[2], Pin(1ull << cpus[2]) ? "yes" : "no");

    say("reading: ns, median/min of 7 repetitions after a warm-up. Penalty: sparse minus dense, the cost of pages");
    say("== 1: page size and code spread over pages (t %.1f s)", Seconds());
    AskOs("text", probe_sparse);
    CodeTable("text", probe_dense, probe_sparse);
    uint8_t* const heap = static_cast<uint8_t*>(std::malloc(kBuffer));
    uint8_t* const window = GuestWindow(kRegion);
    uint8_t* const large = MapLarge(kBuffer);
    void* const flexible = mmap(nullptr, kRegion, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    // Touched whole before anything is asked about them
    for (auto [at, bytes] : {std::pair{heap, kBuffer}, {window, kRegion}, {large, kBuffer},
                             {flexible == MAP_FAILED ? nullptr : static_cast<uint8_t*>(flexible), kRegion}})
        if (at) std::memset(at, 0, bytes);
#ifndef MKW_PLATFORM_PS5
    // The fault gives only what was free in one piece; this gives the PC a real large-page reference
    if (large && madvise(large, kBuffer, 25 /* MADV_COLLAPSE, Linux 6.1 */) != 0) say("large-aligned: MADV_COLLAPSE errno %d", errno);
#endif
    if (heap) PageTable("heap", heap);
    if (window) PageTable("guest window", window);
    if (large) PageTable("large-aligned", large);
    if (flexible != MAP_FAILED) PageTable("flexible mmap", static_cast<uint8_t*>(flexible));

    say("== 2: data latency by working set, random pointer chase, one node per line (t %.1f s)", Seconds());
    for (size_t kib = 16; kib <= kBuffer >> 10; kib *= 2) {
        const Result on_heap = heap ? Chase(heap, kib * 1024 / 64, 64) : Result{};
        const Result on_large = large ? Chase(large, kib * 1024 / 64, 64) : Result{};
        say("2 set %7zu KiB  heap %7.2f/%7.2f  large-aligned %7.2f/%7.2f", kib, on_heap.median, on_heap.min,
            on_large.median, on_large.min);
    }

    say("== 3: per-call costs; subtract the empty call (t %.1f s)", Seconds());
    CallCosts();

    say("== 4: which CPUs share a core and an L3 (t %.1f s)", Seconds());
    Pin(all);
    if (!cpus.empty()) Topology(cpus);
    Pin(all);

#ifdef MKW_PLATFORM_PS5
    say("== 5: writable and executable memory (t %.1f s)", Seconds());
    Executable();
#endif
    say("DONE in %.1f s", Seconds());
    return 0;
}
