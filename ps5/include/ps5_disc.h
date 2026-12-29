// The disc images in the title's folder. Shared by the runtime (game_folder.cpp), the proof title
// and tests/glue_test.cpp.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace Ps5 {

// The files of a folder with an extension dvd_root.h names, whatever their names, sorted.
// Empty when there is no folder. Whether one is the game is the caller's question.
inline std::vector<std::filesystem::path> DiscImages(const std::filesystem::path& folder = "/app0/disc") {
    static constexpr const char* kExtensions[] = {".iso", ".ciso", ".wbfs", ".gcz", ".wia", ".rvz"};
    std::vector<std::filesystem::path> images;
    std::error_code ec;
    for (std::filesystem::directory_iterator entry(folder, ec), end; !ec && entry != end; entry.increment(ec)) {
        std::string extension = entry->path().extension().string();
        for (char& c : extension) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        std::error_code type;
        if (std::find(std::begin(kExtensions), std::end(kExtensions), extension) != std::end(kExtensions) &&
            entry->is_regular_file(type)) {
            images.push_back(entry->path());
        }
    }
    std::sort(images.begin(), images.end());
    return images;
}

}  // namespace Ps5
