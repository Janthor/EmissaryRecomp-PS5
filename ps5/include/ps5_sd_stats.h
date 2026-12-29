// ps5_sd_stats.h - where a build of the mods' SD card spends its time: FatFs's reads, writes and syncs, and the
// build's steps, in one log line (wiicompiled/runtime/src/hle/storage/sd_card.cpp). The console took 64 s for what
// a PC does in under 1 s.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>

namespace Ps5SdStats {

using Clock = std::chrono::steady_clock;

struct Count {
    uint64_t calls = 0;
    Clock::duration time{};
};
inline Count g_read, g_write, g_sync;  // under sd_card.cpp's lock

struct Timed {
    Count& count;
    Clock::time_point start = Clock::now();
    ~Timed() {
        ++count.calls;
        count.time += Clock::now() - start;
    }
};

inline double Seconds(Clock::duration time) { return std::chrono::duration<double>(time).count(); }

// The steps follow one another from `start`: the image sized, the volume formatted, the files put on it, it closed.
inline std::string Line(Clock::time_point start, Clock::time_point sized, Clock::time_point formatted,
                        Clock::time_point filled) {
    char line[256];
    std::snprintf(line, sizeof(line),
                  "size %.1f s, format %.1f s, files %.1f s, close %.1f s; %llu reads %.1f s, %llu writes %.1f s, "
                  "%llu syncs %.1f s",
                  Seconds(sized - start), Seconds(formatted - sized), Seconds(filled - formatted),
                  Seconds(Clock::now() - filled), static_cast<unsigned long long>(g_read.calls), Seconds(g_read.time),
                  static_cast<unsigned long long>(g_write.calls), Seconds(g_write.time),
                  static_cast<unsigned long long>(g_sync.calls), Seconds(g_sync.time));
    return line;
}

}  // namespace Ps5SdStats
