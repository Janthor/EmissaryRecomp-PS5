// ps5_mods.h - what the title screen's mod manager (ps5_title.inc) decides and writes, without drawing:
// ps5/tests/mods_test.cpp checks it on the PC.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace Ps5Mods {

// The card build that will load, as gecko.cpp's FindCodes picks it: `chosen` is [mods] sd_codes ("vanilla": none,
// empty or gone from the card: the first one), `builds` the card's, sorted. Empty: none.
inline std::string Playing(const std::string& chosen, const std::vector<std::string>& builds) {
    if (chosen == "vanilla" || builds.empty()) return {};
    return std::find(builds.begin(), builds.end(), chosen) != builds.end() ? chosen : builds.front();
}

// Each game keeps its own switched-on cheats in userdata/Cheats. `pack` is the card folder whose codes load; empty is
// Brawl itself, which keeps the PC's file.
inline std::string CheatFileName(const std::string& pack) {
    return pack.empty() ? "RSBE01.ini" : "RSBE01-" + pack + ".ini";
}

// The card folder `codes` (what gecko.cpp loads) is in; empty when they are no pack's (userdata/Codes, or none).
inline std::string CardPack(const std::filesystem::path& codes, const std::filesystem::path& card) {
    const auto folder = codes.parent_path();
    return folder.parent_path() == card ? folder.filename().string() : std::string();
}

// The game a cheat file belongs to, as the menu names it: CheatFileName backwards.
inline std::string CheatGame(const std::string& file) {
    const std::string stem = std::filesystem::path(file).stem().string();
    return stem.size() > 7 ? stem.substr(7) : "Brawl";
}

struct FileMod {
    std::filesystem::path folder;
    std::string name;
    bool on;
};

// The folders of userdata/mods with files to replace, by name; off when one holds "disabled" (riivolution.cpp).
inline std::vector<FileMod> FileMods(const std::filesystem::path& mods) {
    std::vector<FileMod> found;
    std::error_code ec;
    for (std::filesystem::directory_iterator entry(mods, ec), end; !ec && entry != end; entry.increment(ec)) {
        std::error_code type;
        if (!std::filesystem::is_directory(entry->path() / "files", type)) continue;
        found.push_back({entry->path(), entry->path().filename().string(),
                         !std::filesystem::exists(entry->path() / "disabled", type)});
    }
    std::sort(found.begin(), found.end(), [](const FileMod& a, const FileMod& b) { return a.name < b.name; });
    return found;
}

// False when the disk did not take the change.
inline bool SetFileMod(const std::filesystem::path& folder, bool on) {
    const auto marker = folder / "disabled";
    std::error_code ec;
    if (on) std::filesystem::remove(marker, ec);
    else std::ofstream(marker, std::ios::app).close();
    const bool disabled = std::filesystem::exists(marker, ec);
    return !ec && disabled != on;
}

}  // namespace Ps5Mods
