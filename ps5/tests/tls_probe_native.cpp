/*
 * The native-TLS half of tls_probe.cpp (tls_probe.h), built with -fno-emulated-tls -ftls-model=local-exec.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "tls_probe.h"

namespace {
constexpr uint64_t kValue = 0x1122334455667788ull, kAligned = 0xa11a11a11a11a100ull;
constexpr int kZeros = 512;
uint64_t g_anchor;  // what the thread's pointer starts with: a relocation inside the TLS template
}  // namespace

// External linkage, so that the compiler cannot assume what they hold
__thread uint64_t tls_value = kValue;
__thread uint64_t* tls_pointer = &g_anchor;
// Aligned to 64, which clang refuses for a thread_local on the console's target (its maximum is 32): the assembler
// takes it, and the question is what the loader does with it. The values are kAligned + 0 to 7.
extern __thread uint64_t tls_aligned[8];
asm(".pushsection .tdata,\"awT\",@progbits\n"
    ".balign 64\n"
    ".globl tls_aligned\n"
    ".type tls_aligned,@tls_object\n"
    ".size tls_aligned,64\n"
    "tls_aligned:\n"
    ".set i,0\n"
    ".rept 8\n"
    ".quad 0xa11a11a11a11a100+i\n"
    ".set i,i+1\n"
    ".endr\n"
    ".popsection\n");
__thread uint64_t tls_zero[kZeros];
__thread volatile uint64_t tls_count;

extern "C" unsigned native_initial(void) {
    unsigned bad = 0;
    if (tls_value != kValue) bad |= kTlsValue;
    for (int i = 0; i < kZeros; ++i)
        if (tls_zero[i]) bad |= kTlsZero;
    for (int i = 0; i < 8; ++i)
        if (tls_aligned[i] != kAligned + i) bad |= kTlsAligned;
    uintptr_t at = reinterpret_cast<uintptr_t>(tls_aligned);
    asm volatile("" : "+r"(at));  // the compiler knows the alignment it asked for, and would answer for the loader
    if (at % 64) bad |= kTlsAlignment;
    if (tls_pointer != &g_anchor) bad |= kTlsPointer;
    return bad;
}

extern "C" void native_write(uint64_t tag) {
    tls_value = tag;
    tls_zero[0] = tag + 1;
    tls_zero[kZeros - 1] = tag + 2;
    tls_aligned[0] = tag + 3;
    tls_pointer = reinterpret_cast<uint64_t*>(tag);
}

extern "C" unsigned native_holds(uint64_t tag) {
    asm volatile("" ::: "memory");
    return (tls_value != tag ? kTlsValue : 0) | (tls_zero[0] != tag + 1 || tls_zero[kZeros - 1] != tag + 2 ? kTlsZero : 0) |
           (tls_aligned[0] != tag + 3 ? kTlsAligned : 0) |
           (tls_pointer != reinterpret_cast<uint64_t*>(tag) ? kTlsPointer : 0);
}

extern "C" void native_addresses(uintptr_t (&out)[4]) {
    out[0] = reinterpret_cast<uintptr_t>(&tls_value);
    out[1] = reinterpret_cast<uintptr_t>(tls_zero);
    out[2] = reinterpret_cast<uintptr_t>(tls_aligned);
    out[3] = reinterpret_cast<uintptr_t>(&tls_pointer);
}

extern "C" void native_bump(void) { tls_count = tls_count + 1; }

extern "C" void native_at_exit(std::atomic<int>* result) {
    struct Witness {
        std::atomic<int>* result = nullptr;
        // tls_aligned[1] is never written: it holds its initial value until the block is freed
        ~Witness() {
            if (result) result->store(tls_aligned[1] == kAligned + 1 ? 1 : -1);
        }
    };
    thread_local Witness witness;
    witness.result = result;
}
