// ps5_title.inc - the PS5's title card, which waits before the game starts, and its mod manager. The codes and the
// files of a mod are read once, before the game's first instruction (Gecko::Install, riivolution.cpp), so the choice
// is made before both. wiicompiled/runtime/src/settings_overlay.cpp includes this inside its anonymous namespace,
// after settings_menu.inc, whose rows and drawing it uses.
//
// SPDX-License-Identifier: GPL-3.0-or-later

void ApplyInputBlockState();  // defined further down in settings_overlay.cpp

struct Ps5TitleState {
    bool waiting = false;   // the card waits for the player; the game has not started
    bool starting = false;  // Cross pressed: the card says what starts, until it lifts over the game
    bool mods = false;      // the manager is open
    bool triangle = true;   // held last frame
    int row = -1, first = 0;  // the manager's focused row (-1: just opened) and top row
    uint32_t frames = 0;
    std::vector<std::string> builds;
    std::vector<Ps5Mods::FileMod> files;
} g_ps5Title;

std::string Ps5Chosen() { return RuntimeConfigFile::ModsVanilla() ? "vanilla" : RuntimeConfigFile::ModsSdCodes(); }

void Ps5ScanMods() {
    g_ps5Title.builds = SdBuilds();
    g_ps5Title.files = Ps5Mods::FileMods(RuntimeConfigFile::ApplicationDataDirectory() / "mods");
}

std::string Ps5PlayingName() {
    std::string name = Ps5Mods::Playing(Ps5Chosen(), g_ps5Title.builds);
    if (name.empty()) {
        std::error_code ec;  // with no build on the card, gecko.cpp also loads userdata/Codes
        const bool loose = Ps5Chosen() != "vanilla" &&
                           std::filesystem::exists(RuntimeConfigFile::ApplicationDataDirectory() / "Codes" / "RSBE01.gct", ec);
        name = loose ? "Brawl with userdata/Codes" : "Brawl";
    }
    const auto on = std::count_if(g_ps5Title.files.begin(), g_ps5Title.files.end(), [](const auto& m) { return m.on; });
    if (on > 0) name += ", " + std::to_string(on) + (on == 1 ? " file mod" : " file mods");
    return name;
}

bool Ps5Held(SDL_GamepadButton button) {
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    bool held = false;
    for (int i = 0; ids != nullptr && i < count; ++i)
        if (SDL_Gamepad* pad = SDL_GetGamepadFromID(ids[i])) held = held || SDL_GetGamepadButton(pad, button);
    SDL_free(ids);
    return held;
}

bool Ps5TitleWaiting() { return g_ps5Title.waiting; }

// Drawn on the title card where "Press Cross to start!" was; false leaves that text (a scripted run).
bool Ps5TitlePrompt(ImDrawList* list, const GameLayout::View& view, const GameLayout::Font& font, float cardY, float t) {
    if (!g_ps5Title.waiting && !g_ps5Title.starting) return false;
    const auto line = [&](const std::string& text, float y, float size, uint32_t color) {
        const auto u = GameLayout::Utf16(text);
        const float width = GameLayout::MeasureText(font, u, size);
        if (width > 490.0f) size *= 490.0f / width;
        for (int j = 0; j < 12; ++j) {
            const float a = j * 0.5236f;
            GameLayout::DrawText(list, view, font, u, std::cos(a) * 2.0f, y + std::sin(a) * 2.0f, size, MK::kInk, MK::kInk,
                                 1.0f, 1, 1);
        }
        GameLayout::DrawText(list, view, font, u, 0.0f, y, size, color, color, 1.0f, 1, 1);
    };
    if (g_ps5Title.starting) {
        line("Starting " + Ps5PlayingName() + "...", cardY - 72.0f, 24.0f, 0xFFFFFFFFu);
        return true;
    }
    line("Playing: " + Ps5PlayingName(), cardY - 58.0f, 24.0f, 0xFFF3B0FFu);
#if defined(MKW_PLATFORM_PS5)
    const std::string confirm = Ps5ConfirmIsCircle() ? "Circle" : "Cross";
#else
    const std::string confirm = "Cross";
#endif
    line(confirm + ": start      Triangle: mods", cardY - 90.0f, 22.0f * (1.0f + 0.04f * std::sin(t * 5.0f)), 0xFFFFFFFFu);
    return true;
}

// The manager: the card's builds (one plays) and the file mods (any number). Rows without `change` are headings.
void Ps5DrawMods(const MK::Nav& nav, bool triangle) {
    Ps5TitleState& s = g_ps5Title;
    std::vector<MenuRow> rows;
    const auto heading = [&rows](const char* text) { rows.push_back({text, "", "", nullptr}); };
    const std::string playing = Ps5Mods::Playing(Ps5Chosen(), s.builds);
    const auto build = [&](const std::string& label, const std::string& folder) {
        const bool chosen = folder == (playing.empty() ? "vanilla" : playing);
        MenuRow row{label, chosen ? "PLAYING" : "CHOOSE",
                    folder == "vanilla" ? "The game without a mod pack from the card. File mods still apply."
                                        : "The mod pack in userdata/SD/" + folder + ". Choosing it turns the others off.",
                    [folder, chosen](int step) {
                        if (step != 0 || chosen) return;
                        if (!RuntimeConfigFile::SetModsSdCodes(folder))
                            Flash("Couldn't save to Config.toml: this choice lasts only until you close the game.");
                    }};
        row.action = true;
        rows.push_back(std::move(row));
    };
    heading("MOD PACK: only one plays at a time");
    build("Brawl, no mod pack", "vanilla");
    for (const std::string& folder : s.builds) build(folder, folder);
    if (!s.files.empty()) heading("FILE MODS: any number");
    for (const Ps5Mods::FileMod& mod : s.files) {
        rows.push_back({mod.name, OnOff(mod.on), "The files in userdata/mods/" + mod.name + " replace the disc's.",
                        [folder = mod.folder, name = mod.name, on = mod.on](int) {
                            if (!Ps5Mods::SetFileMod(folder, !on))
                                Flash("Couldn't change " + name + ": its folder can't be written.");
                        }});
    }
    if (s.builds.empty() && s.files.empty()) heading("No mods yet: copy them to userdata/SD or userdata/mods.");

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::SetNextWindowBgAlpha(0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    if (ImGui::Begin("##ps5-mods", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                                ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
                                                ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::SetWindowFocus();
        // The options menu's layout, its row column in the middle of the screen
        MK::Canvas c{ImGui::GetWindowDrawList(), GameLayout::GameView(), static_cast<float>(ImGui::GetTime())};
        c.view.scale = std::min(vp->Size.y / 480.0f, vp->Size.x / 1000.0f);
        c.view.centerY = std::round(vp->Pos.y + vp->Size.y * 0.5f);
        c.view.centerX = std::round(vp->Pos.x + vp->Size.x * 0.5f);
        const MK::Canvas screen = c;
        c.view.centerX = std::round(c.view.centerX - (kRowX0 + kRowX1) * 0.5f * c.view.scale);
        FitMenuToWindow(vp->Size.y / c.view.scale);
        MK::Backdrop(screen);
        MK::Plate(c, kRowX0 - 7, 178 + g_menuRise, kRowX1 + 7, 224 + g_menuRise, 0x14182AFFu, 14.0f);
        MK::Text(c, *MK::TitleFont(), "MODS", kRowX0 + 22, 201 + g_menuRise, 40, 0xFFF3B0FFu, MK::kOrange, 0, 0, true);
        MK::SmashBall(c, kRowX1 - 30, 200 + g_menuRise, 52, c.t * 0.35f);

        const int count = static_cast<int>(rows.size());
        if (s.row < 0)  // opens on the build that plays
            for (int i = 0; i < count && s.row < 0; ++i)
                if (rows[static_cast<size_t>(i)].value == "PLAYING") s.row = i;
        s.row = std::clamp(s.row, 0, count - 1);
        const auto move = [&](int step) {
            do s.row = (s.row + step + count) % count;
            while (!rows[static_cast<size_t>(s.row)].change);
        };
        if (!rows[static_cast<size_t>(s.row)].change) move(1);
        if (nav.up) move(-1);
        if (nav.down) move(1);
        // The focused row in view, with the headings above the first one
        s.first = std::clamp(s.first, std::max(0, s.row - g_visibleRows + 1), s.row);
        if (s.row <= 1) s.first = 0;
        s.first = std::clamp(s.first, 0, std::max(0, count - g_visibleRows));
        g_menu.scroll = g_menu.scrollTarget = static_cast<float>(s.first);
        ScrollBarDraw(c, ListTop() - 4, ListBottom() + 4, count, static_cast<float>(std::max(0, count - g_visibleRows)), false);
        for (int i = s.first; i < std::min(count, s.first + g_visibleRows); ++i) {
            const MenuRow& row = rows[static_cast<size_t>(i)];
            const float y = RowTop() - (i - s.first) * kRowStep;
            if (row.change) MenuRowDraw(c, row, y, i == s.row, false);
            else MK::Body(c, row.label, kRowX0 + 8, y - 4, 15, MK::kGold, 0, kRowX1 - kRowX0 - 16);
        }

        MenuRow& focused = rows[static_cast<size_t>(s.row)];
        const bool flashing = ImGui::GetTime() < g_menu.flashUntil && !g_menu.flash.empty();
        HintDraw(c, flashing ? g_menu.flash : focused.hint, flashing ? MK::kGold : MK::kDim);
        FooterDraw(screen);
        if (nav.back || nav.start || triangle) {
            s.mods = false;
            g_menu.scroll = g_menu.scrollTarget = 0;
        } else if (nav.confirm) {
            focused.change(0);
            Ps5ScanMods();
        } else if ((nav.left || nav.right) && !focused.action) {
            focused.change(nav.left ? -1 : 1);
            Ps5ScanMods();
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}

// One frame of the wait. BRAWL_TITLE_SCRIPT="t,d,x,o,x" presses for a test with nobody at the controller, one every
// half second: t Triangle, u/d up and down, x confirm, o back, . nothing.
void Ps5TitleStep() {
    Ps5TitleState& s = g_ps5Title;
    ++s.frames;
    MK::Nav nav = MK::ReadNav();
    const bool held = Ps5Held(SDL_GAMEPAD_BUTTON_NORTH);
    bool triangle = held && !s.triangle;
    s.triangle = held;
    static const char* script = std::getenv("BRAWL_TITLE_SCRIPT");
    if (script != nullptr && s.frames > 30 && s.frames % 30 == 0 && g_bootShadersReady.load(std::memory_order_acquire)) {
        while (*script == ',') ++script;
        if (*script != '\0') {
            const char key = *script++;
            triangle = key == 't';
            nav.up = key == 'u';
            nav.down = key == 'd';
            nav.confirm = key == 'x';
            nav.back = key == 'o';
        }
    }
    // Half a second on screen first: a button still down from the console's home screen is not a choice
    const bool ready = s.frames > 30;
    bool start = false;
    if (ready && !s.mods && !s.starting) {
        if (triangle) {
            s.mods = true;
            s.row = -1;
            s.first = 0;
            Ps5ScanMods();
            triangle = false;
        } else if (nav.confirm && g_bootShadersReady.load(std::memory_order_acquire)) {
            start = true;
        }
    }
    if (start) s.starting = true;
    // The press that starts the game must be over before the game reads a controller
    if (s.starting && !Ps5Held(SDL_GAMEPAD_BUTTON_SOUTH) && !Ps5Held(SDL_GAMEPAD_BUTTON_EAST) &&
        !Ps5Held(SDL_GAMEPAD_BUTTON_START)) {
        settings_overlay::NotifyStrapInputAccepted();
        s.waiting = false;
        RT_LOGF(RT_TAG_MOD, "[title] starting: %s\n", Ps5PlayingName().c_str());
    }
    DrawStartupScreen();
    if (s.mods && ready) Ps5DrawMods(nav, triangle);
}

// Before Gecko::Install: the card and the manager on screen, frames presented, no game running. Scripted runs do not
// wait, as before.
void Ps5TitleLoop() {
    std::error_code ec;
    if (std::getenv("BRAWL_TITLE_SCRIPT") == nullptr &&
        (std::getenv("BRAWL_PAD_SCRIPT") != nullptr || std::getenv("NSMBW_INPUT_SCRIPT") != nullptr ||
         std::filesystem::exists("input_script.txt", ec)))
        return;
    g_ps5Title.waiting = true;
    Ps5ScanMods();
    while (g_ps5Title.waiting) {
        const auto next = Clock::now() + std::chrono::milliseconds(16);
        UpdateAuroraAndProcessEvents();
        if (!g_auroraFrameActive.load(std::memory_order_acquire) && BeginAuroraFrame())
            g_auroraFrameActive.store(true, std::memory_order_release);
        if (g_auroraFrameActive.load(std::memory_order_acquire)) {
            aurora_wait_for_frame_worker();
            ApplyConfiguredMappings();  // the button layout, for a controller that comes up during the wait
#if defined(MKW_PLATFORM_PS5)
            Ps5ApplyPadSettings();
#endif
            UpdateBootShaderState();
            ApplyInputBlockState();
            Ps5TitleStep();
            VI_HLE_PresentFrame(/*presentedXfb=*/false, /*paceToRetrace=*/false, /*atDisplayCopy=*/false);
        }
        std::this_thread::sleep_until(next);
    }
}
