// ps5_sd_cache.h on the PC: what was written last wins, and the flush puts every dirty sector where it belongs.
//
//   clang++ -std=c++20 -Ips5/include ps5/tests/sd_cache_test.cpp -o sd_cache_test
//
// SPDX-License-Identifier: GPL-3.0-or-later
#undef NDEBUG
#include <cassert>
#include <vector>

#include "ps5_sd_cache.h"

int main() {
    using namespace Ps5SdCache;
    FILE* file = std::tmpfile();
    assert(file);
    std::vector<uint8_t> disk(8 * kSector, 0x11);
    assert(std::fwrite(disk.data(), 1, disk.size(), file) == disk.size());

    const std::vector<uint8_t> a(kSector, 0xAA), b(kSector, 0xBB), c(kSector, 0xCC);
    std::vector<uint8_t> out(3 * kSector, 0);
    assert(!Get(1, out.data()));
    Keep(1, a.data(), true);
    Keep(2, b.data(), true);
    Keep(5, c.data(), true);
    Keep(6, c.data(), false);  // read from the file: never written back
    assert(Get(2, out.data()) && out[0] == 0xBB);

    std::fill(out.begin(), out.end(), 0x11);
    Overlay(0, 3, out.data());
    assert(out[0] == 0x11 && out[kSector] == 0xAA && out[2 * kSector] == 0xBB);

    Drop(5, 1);  // a run written straight to the file
    assert(!Get(5, out.data()) && Get(6, out.data()));

    assert(Flush(file) && g_sectors.empty());
    assert(std::fseek(file, 0, SEEK_SET) == 0 && std::fread(disk.data(), 1, disk.size(), file) == disk.size());
    for (size_t sector = 0; sector < 8; ++sector)
        assert(disk[sector * kSector] == (sector == 1 ? 0xAA : sector == 2 ? 0xBB : 0x11));
    std::fclose(file);
    std::puts("sd_cache_test: ok");
    return 0;
}
