// ps5_pad_settings.h - the DualSense options of the PS5 port's menu (ps5_menu.inc): what Config.toml's [controller]
// keeps of them and what the numbers mean to aurora's pad and to the joystick driver. No console call here, so that
// ps5/tests/pad_settings_test.cpp checks it on the PC.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>

#include "runtime_config.h"

namespace Ps5Pad {

constexpr int kStrengthMax = 8;                                    // of the trigger effect; the least is 1
constexpr int kPressMin = 30, kPressMax = 95, kPressStep = 5;      // percent of the trigger's travel
constexpr int kDeadZoneMax = 16000, kDeadZoneStep = 1000;          // of a stick's 32767

struct Settings {
    bool click = true;    // L2 and R2 click as a GameCube pad's triggers (docs/ps5/planos/4.7-gatilhos.md)
    int strength = 8;
    int press = kPressMax;
    int deadZone = 8000;  // aurora's own default
};

// A number out of range is brought into it; a missing or mistyped one is the default.
inline int Read(const toml::value& document, std::string_view key, int fallback, int low, int high) {
    const auto value = RuntimeConfigFile::FindConfigValue<int64_t>(document, "controller", key);
    return value ? static_cast<int>(std::clamp<int64_t>(*value, low, high)) : fallback;
}

inline Settings Parse(const toml::value& document) {
    Settings s;
    s.click = RuntimeConfigFile::FindConfigValue<bool>(document, "controller", "trigger_click").value_or(s.click);
    s.strength = Read(document, "trigger_click_strength", s.strength, 1, kStrengthMax);
    s.press = Read(document, "trigger_press_percent", s.press, kPressMin, kPressMax);
    s.deadZone = Read(document, "stick_dead_zone", s.deadZone, 0, kDeadZoneMax);
    return s;
}

// The runtime's parsed Config.toml does not keep keys it does not know, so the file is read again here.
template <class T>
T LoadFromConfig(T (*parse)(const toml::value&)) {
    std::ifstream file(RuntimeConfigFile::ResolveConfigPath(), std::ios::binary);
    std::string text(std::istreambuf_iterator<char>(file), {});
    RuntimeConfigFile::RemoveNulBytes(text);
    if (text.starts_with("\xEF\xBB\xBF")) text.erase(0, 3);
    std::istringstream input(text);
    try {
        return parse(toml::parse(input, "Config.toml"));
    } catch (const std::exception&) {
        return {};  // the runtime has said what is wrong with the file
    }
}

inline Settings Load() { return LoadFromConfig(Parse); }

// Aurora counts L or R past this much of the axis. The top setting is aurora's own 31150.
inline uint16_t PressThreshold(int percent) {
    return static_cast<uint16_t>(percent >= kPressMax ? 31150 : percent * 32767 / 100);
}

// The 4 bytes SDL_SendGamepadEffect takes in ps5/sdl/SDL_ps5joystick.c: Weapon from position 6 to 8 (chosen on the
// controller, as the driver's own default), or off.
inline std::array<uint8_t, 4> TriggerEffect(const Settings& s) {
    if (!s.click) return {0, 0, 0, 0};
    return {2, 6, 8, static_cast<uint8_t>(s.strength)};
}

}  // namespace Ps5Pad
