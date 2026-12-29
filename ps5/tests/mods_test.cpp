// ps5_mods.h on the PC: what the title screen marks and says will open, a file mod switched off and on as
// riivolution.cpp reads it, and the build's choice round trip through Config.toml.
// Run from the repository's root; it writes under a new folder in $TMPDIR only.
//
//   clang++ -std=c++20 -Ips5/include -Iwiicompiled/runtime/include -isystem wiicompiled/runtime/third_party/toml11
//       ps5/tests/mods_test.cpp wiicompiled/runtime/src/platform/host_platform.cpp -o mods_test
//
// SPDX-License-Identifier: GPL-3.0-or-later
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>

#include "ps5_mods.h"
#include "runtime_config.h"

int main() {
    namespace fs = std::filesystem;
    std::string folder = std::string(std::getenv("TMPDIR") ? std::getenv("TMPDIR") : "/tmp") + "/mods-XXXXXX";
    const char* home = mkdtemp(folder.data());
    assert(home);
    setenv("XDG_DATA_HOME", home, 1);

    // The first on the card unless another is chosen; a build gone from the card is not what opens
    const std::vector<std::string> builds{"P+Ex", "Project+"};
    assert(Ps5Mods::Playing("", builds) == "P+Ex");
    assert(Ps5Mods::Playing("Project+", builds) == "Project+");
    assert(Ps5Mods::Playing("Minus", builds) == "P+Ex");
    assert(Ps5Mods::Playing("vanilla", builds).empty());
    assert(Ps5Mods::Playing("Project+", {}).empty());

    RuntimeConfigFile::EnsureConfigFile();
    assert(RuntimeConfigFile::SetModsSdCodes("Project+") && RuntimeConfigFile::ModsSdCodes() == "Project+");
    assert(!RuntimeConfigFile::ModsVanilla());
    assert(RuntimeConfigFile::SetModsSdCodes("vanilla") && RuntimeConfigFile::ModsVanilla());

    const fs::path mods = fs::path(home) / "mods";
    assert(Ps5Mods::FileMods(mods).empty());
    fs::create_directories(mods / "b-music" / "files");
    fs::create_directories(mods / "a-skin" / "files");
    fs::create_directories(mods / "not-a-mod");
    auto found = Ps5Mods::FileMods(mods);
    assert(found.size() == 2 && found[0].name == "a-skin" && found[0].on && found[1].name == "b-music" && found[1].on);

    assert(Ps5Mods::SetFileMod(found[0].folder, false) && fs::exists(mods / "a-skin" / "disabled"));
    assert(!Ps5Mods::FileMods(mods)[0].on && Ps5Mods::FileMods(mods)[1].on);
    assert(Ps5Mods::SetFileMod(found[0].folder, false));  // already off
    assert(Ps5Mods::SetFileMod(found[0].folder, true) && !fs::exists(mods / "a-skin" / "disabled"));
    assert(Ps5Mods::FileMods(mods)[0].on);

    // A folder that can't be written says so (root can write anyway)
    if (geteuid() != 0) {
        fs::permissions(mods / "a-skin", fs::perms::owner_read | fs::perms::owner_exec);
        assert(!Ps5Mods::SetFileMod(found[0].folder, false));
        assert(Ps5Mods::FileMods(mods)[0].on);
        fs::permissions(mods / "a-skin", fs::perms::owner_all);
    }

    fs::remove_all(home);
    std::puts("mods_test: ok");
    return 0;
}
