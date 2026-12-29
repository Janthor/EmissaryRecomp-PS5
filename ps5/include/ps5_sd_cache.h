// ps5_sd_cache.h - the card's FAT and directory sectors, held in memory while a new image is built. FatFs reads and
// writes them one at a time, the same ones over and over (the P+ card: 458629 reads and 32597 writes for 3901
// entries), and the console pays each one. The image is a temporary file renamed once it is whole, so writing them all
// at the end loses nothing.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <sys/types.h>

namespace Ps5SdCache {

constexpr uint64_t kSector = 512;

struct Sector {
    std::array<uint8_t, kSector> bytes;
    bool dirty;
};
inline std::map<uint64_t, Sector> g_sectors;  // under sd_card.cpp's lock
inline bool g_on = false;

inline bool Get(uint64_t sector, uint8_t* out) {
    const auto it = g_sectors.find(sector);
    if (it == g_sectors.end()) return false;
    std::memcpy(out, it->second.bytes.data(), kSector);
    return true;
}

// `dirty`: not yet in the file.
inline void Keep(uint64_t sector, const uint8_t* bytes, bool dirty) {
    Sector& kept = g_sectors[sector];
    std::memcpy(kept.bytes.data(), bytes, kSector);
    kept.dirty = dirty;
}

// A run of sectors read from the file: what the cache holds of it is newer.
inline void Overlay(uint64_t first, uint64_t count, uint8_t* out) {
    for (auto it = g_sectors.lower_bound(first); it != g_sectors.end() && it->first < first + count; ++it)
        std::memcpy(out + (it->first - first) * kSector, it->second.bytes.data(), kSector);
}

// A run of sectors written straight to the file: what the cache holds of it is old.
inline void Drop(uint64_t first, uint64_t count) {
    g_sectors.erase(g_sectors.lower_bound(first), g_sectors.lower_bound(first + count));
}

// The sectors not yet in the file go there, in order, and the cache empties. False when the disk did not take them.
inline bool Flush(FILE* file) {
    bool ok = true;
    uint64_t next = UINT64_MAX;  // where the file stands
    for (const auto& [sector, kept] : g_sectors) {
        if (!kept.dirty) continue;
        ok = ok && (sector == next || fseeko(file, static_cast<off_t>(sector * kSector), SEEK_SET) == 0) &&
             std::fwrite(kept.bytes.data(), 1, kSector, file) == kSector;
        next = sector + 1;
    }
    g_sectors.clear();
    return std::fflush(file) == 0 && ok;
}

}  // namespace Ps5SdCache
