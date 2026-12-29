/*
 * What tls_probe_native.cpp, the one file built with native TLS, gives tls_probe.cpp. Every native access is in that
 * file, and part 1 is the first to call into it (part 2 for the cost): a loader that does not set PT_TLS up costs no
 * result before them.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <atomic>
#include <cstdint>

// Bits of native_initial() and native_holds(): 0 is all right
enum : unsigned { kTlsValue = 1, kTlsZero = 2, kTlsAligned = 4, kTlsAlignment = 8, kTlsPointer = 16 };

extern "C" {
unsigned native_initial(void);                      // the calling thread's copy, before anything wrote it
void native_write(uint64_t tag);
unsigned native_holds(uint64_t tag);                // what native_write(tag) left is still there
void native_addresses(uintptr_t (&out)[4]);         // value, zeroed, aligned, pointer
void native_bump(void);                             // one access, for the cost
void native_at_exit(std::atomic<int>* result);      // a thread_local whose destructor reads native TLS: 1 right, -1 not
}
