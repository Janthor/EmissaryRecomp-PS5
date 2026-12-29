// ps5_pad_settings.h and ps5_video_settings.h on the PC: ranges, what reaches aurora and the drivers, and a round
// trip through Config.toml.
// Run from the repository's root; it writes under a new folder in $TMPDIR only.
//
//   clang++ -std=c++20 -Ips5/include -Iwiicompiled/runtime/include -isystem wiicompiled/runtime/third_party/toml11
//       ps5/tests/pad_settings_test.cpp wiicompiled/runtime/src/platform/host_platform.cpp -o pad_settings_test
//
// SPDX-License-Identifier: GPL-3.0-or-later
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstdlib>

#include "ps5_video_settings.h"

static Ps5Pad::Settings parse(const char* text) {
    std::istringstream input(text);
    return Ps5Pad::Parse(toml::parse(input, "test.toml"));
}

int main() {
    std::string folder = std::string(std::getenv("TMPDIR") ? std::getenv("TMPDIR") : "/tmp") + "/pad-settings-XXXXXX";
    const char* home = mkdtemp(folder.data());
    assert(home);
    setenv("XDG_DATA_HOME", home, 1);

    // Defaults: the click the person chose, aurora's press point and dead zone
    const Ps5Pad::Settings defaults = parse("");
    assert(defaults.click && defaults.strength == 8 && defaults.press == 95 && defaults.deadZone == 8000);
    assert(Ps5Pad::PressThreshold(defaults.press) == 31150);
    assert((Ps5Pad::TriggerEffect(defaults) == std::array<uint8_t, 4>{2, 6, 8, 8}));

    // Out of range is brought in, a wrong type is the default
    const Ps5Pad::Settings high = parse("[controller]\ntrigger_click_strength = 900\ntrigger_press_percent = 100\n"
                                        "stick_dead_zone = 9000000000\n");
    assert(high.strength == 8 && high.press == 95 && high.deadZone == 16000);
    const Ps5Pad::Settings low = parse("[controller]\ntrigger_click_strength = 0\ntrigger_press_percent = -5\n"
                                       "stick_dead_zone = -1\n");
    assert(low.strength == 1 && low.press == 30 && low.deadZone == 0);
    const Ps5Pad::Settings wrong = parse("[controller]\ntrigger_click = 1\ntrigger_click_strength = \"3\"\n"
                                         "trigger_press_percent = 50.0\n");
    assert(wrong.click && wrong.strength == 8 && wrong.press == 95);
    assert((Ps5Pad::TriggerEffect(parse("[controller]\ntrigger_click = false\n")) == std::array<uint8_t, 4>{0, 0, 0, 0}));
    assert(Ps5Pad::PressThreshold(30) < Ps5Pad::PressThreshold(90) && Ps5Pad::PressThreshold(90) < 31150);

    // What the menu writes is what the next start reads, beside what the file already had
    RuntimeConfigFile::EnsureConfigFile();
    RuntimeConfigFile::WriteSetting("controller", "trigger_click", "false");
    RuntimeConfigFile::WriteSetting("controller", "trigger_click_strength", "3");
    RuntimeConfigFile::WriteSetting("controller", "trigger_press_percent", "70");
    RuntimeConfigFile::WriteSetting("controller", "stick_dead_zone", "5000");
    const Ps5Pad::Settings saved = Ps5Pad::Load();
    assert(!saved.click && saved.strength == 3 && saved.press == 70 && saved.deadZone == 5000);

    // The screen: 1080p at 120 Hz unless the menu says otherwise; what is not one of its values is the default
    assert(Ps5Video::DisplayMode(Ps5Video::Load()) == "1920x1080@120");
    const auto screen = [](const char* text) {
        std::istringstream input(text);
        return Ps5Video::DisplayMode(Ps5Video::Parse(toml::parse(input, "test.toml")));
    };
    assert(screen("[video]\noutput_height = 720\noutput_refresh_hz = 144\n") == "1920x1080@120");
    assert(screen("[video]\noutput_height = \"2160\"\n") == "1920x1080@120");
    RuntimeConfigFile::WriteSetting("video", "output_height", "1440");
    RuntimeConfigFile::WriteSetting("video", "output_refresh_hz", "60");
    assert(Ps5Video::DisplayMode(Ps5Video::Load()) == "2560x1440@60");
    RuntimeConfigFile::WriteSetting("video", "output_height", "2160");
    assert(Ps5Video::DisplayMode(Ps5Video::Load()) == "3840x2160@60");

    // A broken file is the defaults, not a crash
    std::ofstream(RuntimeConfigFile::ResolveConfigPath(), std::ios::trunc) << "[controller\nstick_dead_zone = ";
    assert(Ps5Pad::Load().deadZone == 8000);

    std::filesystem::remove_all(home);
    std::puts("pad_settings_test: ok");
    return 0;
}
