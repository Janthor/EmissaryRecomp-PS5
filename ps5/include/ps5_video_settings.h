// ps5_video_settings.h - the screen options of the PS5 port's menu (ps5_menu.inc): what Config.toml's [video] keeps
// of them and what they say to the video driver (SDL_PS5_DISPLAY, ps5/sdl/SDL_ps5video.c). The output opens once
// a run, so a change waits for the next start. No console call here, so that ps5/tests/pad_settings_test.cpp checks
// it on the PC.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ps5_pad_settings.h"

namespace Ps5Video {

constexpr std::array<int, 3> kHeights = {1080, 1440, 2160};  // the sizes the console takes, all 16:9

struct Settings {
    int height = 1080;  // a console set to 1080p, as for VRR, only scales a larger picture down again
    int hz = 60;        // the default; 120 is the player's choice in the menu, where the console and the screen take it
};

// A value that is not one of the menu's is the default.
inline Settings Parse(const toml::value& document) {
    Settings s;
    const auto height = RuntimeConfigFile::FindConfigValue<int64_t>(document, "video", "output_height");
    if (height && std::find(kHeights.begin(), kHeights.end(), *height) != kHeights.end()) s.height = static_cast<int>(*height);
    const auto hz = RuntimeConfigFile::FindConfigValue<int64_t>(document, "video", "output_refresh_hz");
    if (hz && (*hz == 60 || *hz == 120)) s.hz = static_cast<int>(*hz);
    return s;
}

inline Settings Load() { return Ps5Pad::LoadFromConfig(Parse); }

inline std::string DisplayMode(const Settings& s) {
    return std::to_string(s.height * 16 / 9) + "x" + std::to_string(s.height) + "@" + std::to_string(s.hz);
}

}  // namespace Ps5Video
