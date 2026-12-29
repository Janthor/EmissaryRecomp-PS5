// ps5_menu.inc - what the PS5 port adds to the options menu. wiicompiled/runtime/src/settings_menu.inc includes it
// inside settings_overlay's anonymous namespace, so it works on the menu's own types.
//
// SPDX-License-Identifier: GPL-3.0-or-later

Ps5Pad::Settings& Ps5Settings() {
    static Ps5Pad::Settings settings = Ps5Pad::Load();
    return settings;
}

void Ps5Save(const char* key, int value) { RuntimeConfigFile::WriteSetting("controller", key, std::to_string(value)); }

// The Graphics tab's rows for the screen, which the video driver opens once a run.
void Ps5ScreenRows(std::vector<MenuRow>& rows) {
    static Ps5Video::Settings s = Ps5Video::Load();
    const int size = static_cast<int>(std::find(Ps5Video::kHeights.begin(), Ps5Video::kHeights.end(), s.height) -
                                      Ps5Video::kHeights.begin());
    rows.push_back({"Output resolution", s.height == 2160 ? "4K" : std::to_string(s.height) + "P",
                    "The picture sent to the console, which scales it to its own video output. Higher than that output "
                    "gains nothing. Takes effect after you close the game and open it again.",
                    [size](int step) {
                        s.height = Ps5Video::kHeights[static_cast<size_t>(
                            Cycle(size, step, static_cast<int>(Ps5Video::kHeights.size())))];
                        RuntimeConfigFile::WriteSetting("video", "output_height", std::to_string(s.height));
                    }});
    rows.push_back({"Screen", std::to_string(s.hz) + " HZ",
                    "The screen's refresh rate. 120 Hz needs a screen and console settings that take it. Takes effect "
                    "after you close the game and open it again.",
                    [](int) {
                        s.hz = s.hz == 120 ? 60 : 120;
                        RuntimeConfigFile::WriteSetting("video", "output_refresh_hz", std::to_string(s.hz));
                    }});
}

// Whether the mode the console gave the game is a 60 Hz one (the driver puts it in SDL's display).
bool Ps5ScreenAt60Hz() {
    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetPrimaryDisplay());
    return mode != nullptr && mode->refresh_rate < 90.0f;
}

// Each frame: the stick dead zone and the L / R press point on every port (aurora keeps them per controller and may
// load its own again), and the trigger effect on a controller that has not had it: a new or reconnected one, or
// after a change in the menu.
void Ps5ApplyPadSettings() {
    static std::array<std::pair<SDL_JoystickID, std::array<uint8_t, 4>>, PAD_MAX_CONTROLLERS> given{};
    const Ps5Pad::Settings& s = Ps5Settings();
    const auto effect = Ps5Pad::TriggerEffect(s);
    for (uint32_t port = 0; port < PAD_MAX_CONTROLLERS; ++port) {
        if (PADDeadZones* zones = PADGetDeadZones(port)) {
            zones->useDeadzones = zones->emulateTriggers = true;
            zones->stickDeadZone = zones->substickDeadZone = static_cast<uint16_t>(s.deadZone);
            zones->leftTriggerActivationZone = zones->rightTriggerActivationZone = Ps5Pad::PressThreshold(s.press);
        }
        const int index = PADGetIndexForPort(port);
        SDL_Gamepad* pad = index >= 0 ? PADGetSDLGamepadForIndex(static_cast<uint32_t>(index)) : nullptr;
        if (pad == nullptr) continue;
        const std::pair wanted{SDL_GetGamepadID(pad), effect};
        if (given[port] == wanted) continue;
        given[port] = wanted;
        SDL_SendGamepadEffect(pad, effect.data(), static_cast<int>(effect.size()));  // the driver logs a refusal
    }
}

// The Controls tab's rows for the DualSense, where the PC has its keyboard.
void Ps5PadRows(std::vector<MenuRow>& rows) {
    Ps5Pad::Settings& s = Ps5Settings();
    rows.push_back({"GameCube trigger click", OnOff(s.click),
                    "L2 and R2 push back, then give way near the end of their travel. Needs the console's trigger effects on.",
                    [&s](int) {
                        s.click = !s.click;
                        RuntimeConfigFile::WriteSetting("controller", "trigger_click", s.click ? "true" : "false");
                    }});
    rows.push_back({"Click strength", std::to_string(s.strength) + " OF 8", "How hard the trigger click is to push through.",
                    [&s](int step) {
                        s.strength = Cycle(s.strength - 1, step, Ps5Pad::kStrengthMax) + 1;
                        Ps5Save("trigger_click_strength", s.strength);
                    },
                    s.click});
    rows.push_back({"L and R press at", std::to_string(s.press) + "%",
                    s.click && s.press < Ps5Pad::kPressMax
                        ? "Below 95%, L and R count before the trigger click gives way."
                        : "How far L2 and R2 travel before L and R count, while they are on the triggers.",
                    [&s](int step) {
                        if (step == 0) return;
                        s.press = std::clamp(s.press + step * Ps5Pad::kPressStep, Ps5Pad::kPressMin, Ps5Pad::kPressMax);
                        Ps5Save("trigger_press_percent", s.press);
                    },
                    true, (s.press - Ps5Pad::kPressMin) * 100 / (Ps5Pad::kPressMax - Ps5Pad::kPressMin)});
    rows.push_back({"Stick dead zone", std::to_string((s.deadZone * 100 + 16383) / 32767) + "%",
                    "How far a stick moves from the middle before the game sees it. Raise it if a stick drifts.",
                    [&s](int step) {
                        if (step == 0) return;
                        s.deadZone = std::clamp(s.deadZone + step * Ps5Pad::kDeadZoneStep, 0, Ps5Pad::kDeadZoneMax);
                        Ps5Save("stick_dead_zone", s.deadZone);
                    },
                    true, s.deadZone * 100 / Ps5Pad::kDeadZoneMax});
}

// The menu's A on port 1's layout: Cross, or Circle with the Nintendo button layout.
bool Ps5ConfirmIsCircle() {
    uint32_t count = 0;
    const PADButtonMapping* mappings = PADGetButtonMappings(0, &count);
    for (uint32_t i = 0; mappings != nullptr && i < count; ++i)
        if (mappings[i].padButton == PAD_BUTTON_A) return mappings[i].nativeButton == SDL_GAMEPAD_BUTTON_EAST;
    return false;
}

// The rows' texts that name a PC's keys, its restarts or another console, said with the DualSense's buttons.
void Ps5Texts(std::vector<MenuRow>& rows) {
    const std::string confirm = Ps5ConfirmIsCircle() ? "Circle" : "Cross";
    for (MenuRow& row : rows) {
        if (row.label == "Frame rate" && Ps5ScreenAt60Hz()) {
            row.hint = "The screen is at 60 Hz: frames above 60 do not show. For more, set Screen to 120 HZ and open the "
                       "game again. The game itself runs at 60.";
        } else if (row.label == "Mute") {
            row.hint = "Silences the game.";
        } else if (row.label == "Aspect ratio" && row.hint.rfind("Switching", 0) == 0) {
            row.hint = "Switching between 4:3 and widescreen takes effect after you close the game and open it again.";
        } else if (row.label == "Button layout") {
            row.hint = "By position: A is Cross and B is Circle, as on a GameCube pad. Nintendo: A is Circle and B is Cross.";
        } else if (row.label.rfind("Button: ", 0) == 0) {
            if (row.enabled)
                row.hint = confirm + ", then press the button to use for it. Press nothing for 10 seconds to leave it unbound.";
            // The touch pad's click is what the driver gives SDL as Back
            if (row.value == "BACK / SELECT / CREATE") row.value = "TOUCHPAD CLICK";
            // L and R on no button: the analog trigger itself, with the press point
            if (row.value == "DEFAULT" && row.label == "Button: L") row.value = "L2";
            if (row.value == "DEFAULT" && row.label == "Button: R") row.value = "R2";
        } else if (row.label == "Fast-forward") {
            row.hint = "Runs the game faster until you switch it off here.";
        } else if (row.label == "Save state" || row.label == "Load state") {
            row.value = row.label == "Save state" ? "SAVE" : "LOAD";  // the PC's are its keys, F5 and F7
            row.action = true;
        } else if (row.label == "Build to play") {
            row.hint = "Which mod's codes load (REX, Project+...). Takes effect after you close the game and open it again.";
        } else if (row.label == "Version") {
            row.hint = "The PlayStation 5 port. It does not update itself.";
        } else if (row.hint.rfind("A switches it.", 0) == 0) {
            row.hint = confirm + " switches it. Some cheats change the game's code: those stay on until you close the game.";
        }
    }
}
