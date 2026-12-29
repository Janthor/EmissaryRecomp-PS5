// ps5_menu.inc - what the PS5 port adds to the options menu. wiicompiled/runtime/src/settings_menu.inc includes it
// inside settings_overlay's anonymous namespace, so it works on the menu's own types.
//
// SPDX-License-Identifier: GPL-3.0-or-later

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
        if (row.label == "Mute") {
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
