// HostContext under load: a million switches between fibers that each keep registers, floating-point state, deep
// stacks and exceptions of their own. SPDX-License-Identifier: GPL-3.0-or-later
#include "host_context.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <xmmintrin.h>

namespace {
constexpr int kFibers = 4, kRounds = 125000;  // two switches a round and fiber: 1,000,000
constexpr std::size_t kStack = 8 * 1024 * 1024;  // fiber_manager.cpp's
HostContext::Handle g_scheduler;
int g_finished = 0, g_failures = 0;

void Fail(const char* what, long fiber) {
    if (g_failures++ < 10) std::fprintf(stderr, "FAIL: %s (fiber %ld)\n", what, fiber);
}

// Touches most of the stack, and yields at the bottom.
[[gnu::noinline]] uint32_t Descend(int depth, uint32_t seed) {
    volatile uint8_t frame[64 * 1024];
    for (std::size_t i = 0; i < sizeof(frame); i += 4096) frame[i] = static_cast<uint8_t>(seed + depth);
    uint32_t below = 0;
    if (depth > 0) below = Descend(depth - 1, seed);
    else HostContext::Switch(g_scheduler);
    for (std::size_t i = 0; i < sizeof(frame); i += 4096)
        if (frame[i] != static_cast<uint8_t>(seed + depth)) return 1;
    return below;
}

void Fiber(void* argument) {
    const long id = reinterpret_cast<long>(argument);
    if (Descend(110, static_cast<uint32_t>(id) * 37) != 0) Fail("7 MiB of stack kept its contents", id);

    // Six live values across every switch, so the callee-saved registers carry some of them
    uint64_t a = id, b = id * 3, c = id * 5, d = id * 7, e = id * 11, f = id * 13;
    const uint64_t sum = a + b + c + d + e + f;
    for (int i = 0; i < kRounds; ++i) {
        ++a, ++b, ++c, ++d, ++e, ++f;
        HostContext::Switch(g_scheduler);
        if (a + b + c + d + e + f != sum + 6u * static_cast<uint64_t>(i + 1)) return Fail("live values", id);
        if (i % 1000 == 0) {
            try {
                throw std::runtime_error("x");
            } catch (const std::exception&) {
                continue;
            }
            Fail("an exception on a fiber's stack", id);
        }
    }
    ++g_finished;
    for (;;) HostContext::Switch(g_scheduler);
}
}  // namespace

int FiberStressTests() {
    // The low six bits are the exceptions that have happened so far, not settings
    const unsigned mxcsr = _mm_getcsr();
    std::printf("fibers: MXCSR 0x%04x at the start\n", mxcsr);
    if ((mxcsr & ~0x3fu) != 0x1f80) Fail("MXCSR has its default settings at the start", -1);
    if (!HostContext::InitializeScheduler(&g_scheduler)) return 1;
    using Clock = std::chrono::steady_clock;
    const auto microseconds = [](Clock::duration d) {
        return static_cast<long>(std::chrono::duration_cast<std::chrono::microseconds>(d).count());
    };
    HostContext::Handle fibers[kFibers];
    std::printf("fibers: creating %d\n", kFibers);
    auto start = Clock::now();
    for (long i = 0; i < kFibers; ++i) {
        fibers[i] = HostContext::Create(kStack, Fiber, reinterpret_cast<void*>(i));
        if (!fibers[i]) return Fail("create a fiber", i), 1;
    }
    std::printf("fibers: %ld us to create one\n", microseconds(Clock::now() - start) / kFibers);
    for (int i = 0; i < kFibers; ++i) HostContext::Switch(fibers[i]);  // to the bottom of Descend

    std::printf("fibers: %d switches\n", 2 * kFibers * kRounds);
    start = Clock::now();
    for (int round = 0; round <= kRounds; ++round)
        for (int i = 0; i < kFibers; ++i) HostContext::Switch(fibers[i]);
    std::printf("fibers: %d switches in %ld us\n", 2 * kFibers * kRounds, microseconds(Clock::now() - start));
    if (g_finished != kFibers) Fail("every fiber finished", g_finished);

    // Stacks go back: more of them than would fit at once
    for (HostContext::Handle fiber : fibers) HostContext::Destroy(fiber);
    std::printf("fibers: 2000 creates and destroys\n");
    for (int i = 0; i < 2000; ++i) {
        const HostContext::Handle fiber = HostContext::Create(kStack, Fiber, nullptr);
        if (!fiber) return Fail("create after 2000 destroys", i), 1;
        HostContext::Destroy(fiber);
    }
    HostContext::ShutdownScheduler(g_scheduler);
    std::printf("fibers: done, %d failures\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
