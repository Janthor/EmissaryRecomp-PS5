// Draws a triangle with SDL_GPU for 15 seconds, then reads the last frame back from the GPU,
// checks its colours and saves it. The same program runs on the console and on the PC.
// Meanwhile it plays a tone and logs the gamepads, their buttons (each with a short rumble) and how
// far the left stick went: the port's sound and pad drivers. Neither changes the result.
// Of each gamepad it logs what SDL says it is when it comes and, 1 s after the last one came, each
// one's player and axes. Of a GameCube controller (WiiCompiled.gamecube.raw_axes) also the axes as the
// controller's bytes, its button numbers down and up, the sticks and triggers that move, and one short
// rumble nobody has to press for, with what SDL answered.
//
// With GPU_TRIANGLE_TRIGGERS set (on the console, a line GPU_TRIANGLE_TRIGGERS=1 in /app0/env.txt),
// there is no tone, it lasts 90 s or until Options, and it is for choosing the trigger effect: Cross
// takes the next one, the pad says which with as many short rumbles, and L2 and R2 are logged.
//
// The screen's mode is the video driver's (ps5/sdl): a line SDL_PS5_DISPLAY=2560x1440@120 in env.txt,
// say. GPU_TRIANGLE_SECONDS=N there makes the run longer, and GPU_TRIANGLE_FPS=N presents at most N frames a
// second (below the screen's rate, a VRR display's vblank follows: 11.1 ms at 90 on 120 Hz). On the console it also logs the vblank's
// period, before the first flip and each second, and the flips shown each second.
//
//   gpu_triangle [SECONDS]
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <map>
#if defined(__PROSPERO__)
#include <ps5platform/videoout.h>
#endif

namespace {

constexpr Uint32 kWidth = 1920, kHeight = 1080;
#if defined(__PROSPERO__)
constexpr const char* kFramePath = "/app0/gpu_triangle.bmp";
#else
constexpr const char* kFramePath = "gpu_triangle.bmp";
#endif

const Uint32 kVertexCode[] =
#include "triangle.vert.inc"
    ;
const Uint32 kFragmentCode[] =
#include "triangle.frag.inc"
    ;

// Ends the title at the first SDL call that fails: the log names it
#define CHECK(expression)                                                                      \
    do {                                                                                       \
        if (!(expression)) {                                                                   \
            std::printf("gpu_triangle: FAILED line %d: %s: %s\n", __LINE__, #expression,       \
                        SDL_GetError());                                                       \
            std::exit(1);                                                                      \
        }                                                                                      \
    } while (0)

SDL_GPUShader* shader(SDL_GPUDevice* device, const Uint32* code, size_t size, SDL_GPUShaderStage stage) {
    SDL_GPUShaderCreateInfo info{};
    info.code = reinterpret_cast<const Uint8*>(code);
    info.code_size = size;
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    info.stage = stage;
    return SDL_CreateGPUShader(device, &info);
}

// The points are inside the triangle next to each corner, and outside it
// The driver's format (ps5/sdl/SDL_ps5joystick.c): {mode, a, b, c}
struct Effect {
    const char* name;
    Uint8 bytes[4];
};
const Effect kEffects[] = {
    {"Weapon 7-8 strength 4", {2, 7, 8, 4}}, {"Weapon 7-8 strength 6", {2, 7, 8, 6}},
    {"Weapon 7-8 strength 8", {2, 7, 8, 8}}, {"Weapon 6-8 strength 8", {2, 6, 8, 8}},
    {"Feedback at 8 strength 8", {1, 8, 8, 0}}, {"off", {0, 0, 0, 0}},
};
constexpr int kClick = 31150;  // above it the runtime counts L or R (aurora's pad.cpp)

bool raw_axes(SDL_Joystick* joystick) {
    return SDL_GetBooleanProperty(SDL_GetJoystickProperties(joystick), "WiiCompiled.gamecube.raw_axes", false);
}

void log_added(SDL_Gamepad* pad) {
    SDL_Joystick* joystick = SDL_GetGamepadJoystick(pad);
    std::printf("gpu_triangle: joystick %u: %s, %04x:%04x, type %s, %d axes, %d buttons, raw_axes %d, rumble %d\n",
                SDL_GetJoystickID(joystick), SDL_GetJoystickName(joystick), SDL_GetJoystickVendor(joystick),
                SDL_GetJoystickProduct(joystick), SDL_GetGamepadStringForType(SDL_GetGamepadType(pad)),
                SDL_GetNumJoystickAxes(joystick), SDL_GetNumJoystickButtons(joystick), raw_axes(joystick),
                SDL_GetBooleanProperty(SDL_GetGamepadProperties(pad), SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false));
}

// Every gamepad's player and axes now; with RUMBLE, a pulse on each GameCube controller
void log_pads(bool rumble) {
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    std::printf("gpu_triangle: %d gamepads\n", count);
    for (int i = 0; i < count; ++i) {
        SDL_Gamepad* pad = SDL_GetGamepadFromID(ids[i]);
        if (!pad) continue;
        SDL_Joystick* joystick = SDL_GetGamepadJoystick(pad);
        std::printf("gpu_triangle: joystick %u (%s): player %d, axes", ids[i], SDL_GetGamepadName(pad),
                    SDL_GetGamepadPlayerIndex(pad) + 1);
        for (int axis = 0; axis < SDL_GetNumJoystickAxes(joystick); ++axis) {
            const int value = SDL_GetJoystickAxis(joystick, axis);
            std::printf(" %d", raw_axes(joystick) ? value / 256 + 128 : value);
        }
        std::printf(raw_axes(joystick) ? " (bytes)\n" : "\n");
        if (rumble && raw_axes(joystick)) {
            const bool accepted = SDL_RumbleGamepad(pad, 0x8000, 0x8000, 300);
            std::printf("gpu_triangle: joystick %u: rumble %s\n", ids[i], accepted ? "accepted" : SDL_GetError());
        }
    }
    SDL_free(ids);
}

bool pixel_is(SDL_Surface* frame, int x, int y, int red, int green, int blue) {
    Uint8 r, g, b;
    CHECK(SDL_ReadSurfacePixel(frame, x, y, &r, &g, &b, nullptr));
    // 0 is "less than a quarter", 255 is "more than three quarters", the rest within 2
    const auto is = [](int got, int want) {
        return want == 255 ? got > 191 : want == 0 ? got < 64 : SDL_abs(got - want) <= 2;
    };
    const bool ok = is(r, red) && is(g, green) && is(b, blue);
    std::printf("gpu_triangle: pixel %d,%d = %d,%d,%d %s\n", x, y, r, g, b, ok ? "ok" : "WRONG");
    return ok;
}

#if defined(__PROSPERO__)
int video_handle = -1;  // RADV's, taken by __wrap_sceVideoOutOpen below
SDL_AtomicInt timing_done;

// Times COUNT vblanks, at most 256, and logs their median, shortest and longest; false when a wait fails
bool log_vblanks(const char* when, int count) {
    Uint64 intervals[256];
    if (sceVideoOutWaitVblank(video_handle) != 0) return false;
    Uint64 last = SDL_GetTicksNS();
    for (int i = 0; i < count; ++i) {
        if (sceVideoOutWaitVblank(video_handle) != 0) return false;
        const Uint64 now = SDL_GetTicksNS();
        intervals[i] = now - last;
        last = now;
    }
    SDL_qsort(intervals, count, sizeof intervals[0], [](const void* a, const void* b) {
        const Uint64 x = *static_cast<const Uint64*>(a), y = *static_cast<const Uint64*>(b);
        return x < y ? -1 : x > y ? 1 : 0;
    });
    std::printf("gpu_triangle: vblank %s: median %.3f ms, min %.3f, max %.3f (%d)\n", when,
                intervals[count / 2] / 1e6, intervals[0] / 1e6, intervals[count - 1] / 1e6, count);
    return true;
}

// Each 120 vblanks: their period, and the flips the display showed meanwhile
int SDLCALL timing(void*) {
    uint64_t status[PS5_VIDEO_OUT_FLIP_STATUS_WORDS] = {0};
    sceVideoOutGetFlipStatus(video_handle, status);
    Uint64 since = SDL_GetTicksNS();
    int64_t shown = static_cast<int64_t>(status[PS5_VIDEO_OUT_FLIP_STATUS_SHOWN_ARGUMENT]);
    while (!SDL_GetAtomicInt(&timing_done) && log_vblanks("during the run", 120)) {
        if (sceVideoOutGetFlipStatus(video_handle, status) != 0) break;
        const Uint64 now = SDL_GetTicksNS();
        const int64_t latest = static_cast<int64_t>(status[PS5_VIDEO_OUT_FLIP_STATUS_SHOWN_ARGUMENT]);
        std::printf("gpu_triangle: shown %.2f fps\n", (latest - shown) * 1e9 / (now - since));
        since = now;
        shown = latest;
    }
    return 0;
}
#endif

}  // namespace

#if defined(__PROSPERO__)
extern "C" int __real_sceVideoOutOpen(int32_t user, int32_t bus, int32_t index, const void* parameter);
extern "C" int __wrap_sceVideoOutOpen(int32_t user, int32_t bus, int32_t index, const void* parameter) {
    video_handle = __real_sceVideoOutOpen(user, bus, index, parameter);
    std::printf("gpu_triangle: sceVideoOutOpen returned 0x%08x\n", static_cast<unsigned>(video_handle));
    return video_handle;
}
#endif

int main(int argc, char** argv) {
    // Anything but a positive number, as a launcher's own arguments would be, keeps the default
    const int asked = argc > 1 ? std::atoi(argv[1]) : 0;
    const bool triggers = std::getenv("GPU_TRIANGLE_TRIGGERS") != nullptr;
    const char* const length = std::getenv("GPU_TRIANGLE_SECONDS");
    const int wanted = asked > 0 ? asked : length ? std::atoi(length) : 0;
    const int seconds = wanted > 0 ? wanted : triggers ? 90 : 15;
    SDL_SetLogPriorities(SDL_LOG_PRIORITY_INFO);
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_GAMECUBE_RUMBLE_BRAKE, "1");  // as aurora does (window.cpp)
#if defined(__PROSPERO__)
    CHECK(SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "ps5"));
#endif
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    std::printf("gpu_triangle: SDL %d, video driver %s\n", SDL_GetVersion(), SDL_GetCurrentVideoDriver());

    SDL_GPUDevice* device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, nullptr);
    CHECK(device);
    const SDL_PropertiesID properties = SDL_GetGPUDeviceProperties(device);
    std::printf("gpu_triangle: GPU driver %s, device %s, Vulkan driver %s %s\n", SDL_GetGPUDeviceDriver(device),
                SDL_GetStringProperty(properties, SDL_PROP_GPU_DEVICE_NAME_STRING, "?"),
                SDL_GetStringProperty(properties, SDL_PROP_GPU_DEVICE_DRIVER_NAME_STRING, "?"),
                SDL_GetStringProperty(properties, SDL_PROP_GPU_DEVICE_DRIVER_INFO_STRING, "?"));

    SDL_Window* window = SDL_CreateWindow("gpu_triangle", kWidth, kHeight, 0);
    CHECK(window);
    CHECK(SDL_ClaimWindowForGPUDevice(device, window));
    const SDL_GPUTextureFormat format = SDL_GetGPUSwapchainTextureFormat(device, window);
    int window_width = 0, window_height = 0;
    CHECK(SDL_GetWindowSizeInPixels(window, &window_width, &window_height));
    std::printf("gpu_triangle: window %dx%d, swapchain format %d (%s)\n", window_width, window_height, format,
                SDL_GetPixelFormatName(SDL_GetPixelFormatFromGPUTextureFormat(format)));

    SDL_GPUShader* vertex = shader(device, kVertexCode, sizeof kVertexCode, SDL_GPU_SHADERSTAGE_VERTEX);
    CHECK(vertex);
    SDL_GPUShader* fragment = shader(device, kFragmentCode, sizeof kFragmentCode, SDL_GPU_SHADERSTAGE_FRAGMENT);
    CHECK(fragment);
    SDL_GPUColorTargetDescription target_description{};
    target_description.format = format;
    SDL_GPUGraphicsPipelineCreateInfo pipeline_info{};
    pipeline_info.vertex_shader = vertex;
    pipeline_info.fragment_shader = fragment;
    pipeline_info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    pipeline_info.target_info.color_target_descriptions = &target_description;
    pipeline_info.target_info.num_color_targets = 1;
    SDL_GPUGraphicsPipeline* pipeline = SDL_CreateGPUGraphicsPipeline(device, &pipeline_info);
    CHECK(pipeline);

    // The frame is drawn here and blitted to the screen: a swapchain image cannot be read back
    SDL_GPUTextureCreateInfo texture_info{};
    texture_info.type = SDL_GPU_TEXTURETYPE_2D;
    texture_info.format = format;
    texture_info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    texture_info.width = kWidth;
    texture_info.height = kHeight;
    texture_info.layer_count_or_depth = 1;
    texture_info.num_levels = 1;
    SDL_GPUTexture* frame = SDL_CreateGPUTexture(device, &texture_info);
    CHECK(frame);

    SDL_AudioStream* tone = nullptr;
    const SDL_AudioSpec tone_spec{SDL_AUDIO_S16, 2, 32000};  // the game's rate, resampled to the device's
    if (!triggers && SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        tone = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &tone_spec, nullptr, nullptr);
    }
    if (tone && SDL_ResumeAudioStreamDevice(tone)) {
        std::printf("gpu_triangle: audio driver %s\n", SDL_GetCurrentAudioDriver());
    } else if (!triggers) {
        std::printf("gpu_triangle: no sound: %s\n", SDL_GetError());
    }
    int effect = 0, buzzes = 0;
    Uint64 next_buzz = 0;
    SDL_JoystickID buzzed = 0;
    int trigger_value[2] = {0, 0};
    // Gives a pad the effect in use and starts its count of rumbles
    const auto choose = [&](SDL_JoystickID which) {
        std::printf("gpu_triangle: effect %d: %s\n", effect + 1, kEffects[effect].name);
#if defined(__PROSPERO__)  // another driver would take the bytes for its own format
        if (!SDL_SendGamepadEffect(SDL_GetGamepadFromID(which), kEffects[effect].bytes, 4)) {
            std::printf("gpu_triangle: effect refused: %s\n", SDL_GetError());
        }
#endif
        buzzed = which;
        buzzes = effect + 1;
        next_buzz = SDL_GetTicksNS();
    };
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) std::printf("gpu_triangle: no gamepads: %s\n", SDL_GetError());
    Uint32 phase = 0;
    int stick_min = 0, stick_max = 0;
    Uint64 next_log = 0;
    std::map<SDL_JoystickID, std::array<int, 6>> moved;  // a GameCube controller's axes, as last logged

#if defined(__PROSPERO__)
    // The claim made the surface, so VideoOut is open and in its mode, and nothing was flipped yet
    log_vblanks("before the first flip", 30);
    SDL_Thread* timer = nullptr;
#endif

    const Uint64 start = SDL_GetTicksNS();
    Uint64 second_start = start, first_second_end = 0;
    Uint32 frames = 0, second_frames = 0, first_second_frames = 0, second = 0;
    Uint32 screen_width = 0, screen_height = 0;
    bool quit = false;
    const char* const limit = std::getenv("GPU_TRIANGLE_FPS");
    const Uint64 pace = limit && std::atoi(limit) > 0 ? SDL_NS_PER_SECOND / std::atoi(limit) : 0;
    Uint64 next_frame = 0;
    while (!quit && SDL_GetTicksNS() - start < static_cast<Uint64>(seconds) * SDL_NS_PER_SECOND) {
        for (SDL_Event event; SDL_PollEvent(&event);) {
            quit |= event.type == SDL_EVENT_QUIT;
            if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
                SDL_Gamepad* pad = SDL_OpenGamepad(event.gdevice.which);
                std::printf("gpu_triangle: gamepad %u added: %s, player %d\n", event.gdevice.which,
                            SDL_GetGamepadName(pad), SDL_GetGamepadPlayerIndex(pad) + 1);
                if (pad) log_added(pad);
                next_log = SDL_GetTicksNS() + SDL_NS_PER_SECOND;
                if (triggers) choose(event.gdevice.which);
            } else if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
                std::printf("gpu_triangle: gamepad %u removed\n", event.gdevice.which);
                SDL_CloseGamepad(SDL_GetGamepadFromID(event.gdevice.which));
                moved.erase(event.gdevice.which);
                next_log = SDL_GetTicksNS() + SDL_NS_PER_SECOND;
            } else if (event.type == SDL_EVENT_JOYSTICK_BUTTON_DOWN || event.type == SDL_EVENT_JOYSTICK_BUTTON_UP) {
                SDL_Joystick* joystick = SDL_GetJoystickFromID(event.jbutton.which);
                if (joystick && raw_axes(joystick)) {
                    std::printf("gpu_triangle: joystick %u button %d %s\n", event.jbutton.which, event.jbutton.button,
                                event.jbutton.down ? "down" : "up");
                }
            } else if (event.type == SDL_EVENT_JOYSTICK_AXIS_MOTION) {
                SDL_Joystick* joystick = SDL_GetJoystickFromID(event.jaxis.which);
                if (joystick && raw_axes(joystick) && event.jaxis.axis < 6) {
                    const int byte = event.jaxis.value / 256 + 128;
                    const auto [last, first] = moved.try_emplace(
                        event.jaxis.which, std::array<int, 6>{128, 128, 128, 128, 0, 0});
                    if (SDL_abs(byte - last->second[event.jaxis.axis]) >= 24) {
                        last->second[event.jaxis.axis] = byte;
                        std::printf("gpu_triangle: joystick %u axis %d byte %d\n", event.jaxis.which, event.jaxis.axis,
                                    byte);
                    }
                }
            } else if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
                std::printf("gpu_triangle: gamepad %u button %s\n", event.gbutton.which,
                            SDL_GetGamepadStringForButton(static_cast<SDL_GamepadButton>(event.gbutton.button)));
                if (!triggers) {
                    SDL_RumbleGamepad(SDL_GetGamepadFromID(event.gbutton.which), 0x8000, 0x8000, 200);
                } else if (event.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH) {
                    effect = (effect + 1) % static_cast<int>(SDL_arraysize(kEffects));
                    choose(event.gbutton.which);
                } else if (event.gbutton.button == SDL_GAMEPAD_BUTTON_START) {
                    quit = true;
                }
            } else if (triggers && event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION &&
                       (event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ||
                        event.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)) {
                const int side = event.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
                const int value = event.gaxis.value, last = trigger_value[side];
                // Every 2% of the travel, and each crossing of the click
                if (SDL_abs(value - last) >= 655 || (value > kClick) != (last > kClick) || (!value && last)) {
                    trigger_value[side] = value;
                    std::printf("gpu_triangle: %llu ms: effect %d: %s %d (%d%%)%s\n",
                                static_cast<unsigned long long>(SDL_GetTicks()), effect + 1, side ? "R2" : "L2", value,
                                value * 100 / 32767, value > kClick ? " click" : "");
                }
            } else if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX) {
                stick_min = SDL_min(stick_min, event.gaxis.value);
                stick_max = SDL_max(stick_max, event.gaxis.value);
            }
        }
        if (next_log && SDL_GetTicksNS() >= next_log) {
            next_log = 0;
            log_pads(!triggers);
        }
        // One short rumble for each step of the effect's number
        if (buzzes && SDL_GetTicksNS() >= next_buzz) {
            SDL_RumbleGamepad(SDL_GetGamepadFromID(buzzed), 0xc000, 0xc000, 120);
            next_buzz = SDL_GetTicksNS() + 350 * SDL_NS_PER_MS;
            --buzzes;
        }
        // A 400 Hz square wave, 100 ms of it kept ahead
        if (tone && SDL_GetAudioStreamQueued(tone) < 3200 * 4) {
            Sint16 samples[800 * 2];
            for (int i = 0; i < 800; ++i, ++phase) samples[2 * i] = samples[2 * i + 1] = phase % 80 < 40 ? 2000 : -2000;
            SDL_PutAudioStreamData(tone, samples, sizeof samples);
        }

        if (pace) {
            const Uint64 now = SDL_GetTicksNS();
            if (now < next_frame) SDL_DelayPrecise(next_frame - now);
            else next_frame = now;  // late: no catching up
            next_frame += pace;
        }
        SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(device);
        CHECK(commands);
        SDL_GPUTexture* screen = nullptr;
        Uint32 width = 0, height = 0;
        CHECK(SDL_WaitAndAcquireGPUSwapchainTexture(commands, window, &screen, &width, &height));
        if (screen && (width != screen_width || height != screen_height)) {
            screen_width = width;
            screen_height = height;
            std::printf("gpu_triangle: swapchain %ux%u\n", width, height);
        }

        SDL_GPUColorTargetInfo color{};
        color.texture = frame;
        color.clear_color = {0.1f, 0.1f, 0.2f, 1.0f};
        color.load_op = SDL_GPU_LOADOP_CLEAR;
        color.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, &color, 1, nullptr);
        CHECK(pass);
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
        if (screen) {
            SDL_GPUBlitInfo blit{};
            blit.source.texture = frame;
            blit.source.w = kWidth;
            blit.source.h = kHeight;
            blit.destination.texture = screen;
            blit.destination.w = width;
            blit.destination.h = height;
            blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
            blit.filter = SDL_GPU_FILTER_LINEAR;
            SDL_BlitGPUTexture(commands, &blit);
        }
        CHECK(SDL_SubmitGPUCommandBuffer(commands));
        if (!screen) continue;
#if defined(__PROSPERO__)
        if (!timer) CHECK(timer = SDL_CreateThread(timing, "timing", nullptr));
#endif

        ++frames;
        ++second_frames;
        const Uint64 now = SDL_GetTicksNS();
        if (now - second_start >= SDL_NS_PER_SECOND) {
            std::printf("gpu_triangle: second %u: %.2f fps\n", ++second,
                        second_frames * double(SDL_NS_PER_SECOND) / (now - second_start));
            if (!first_second_end) {
                first_second_end = now;
                first_second_frames = frames;
            }
            second_start = now;
            second_frames = 0;
        }
    }
    if (first_second_end) {
        std::printf("gpu_triangle: %u frames, %.2f fps after the first second\n", frames,
                    (frames - first_second_frames) * double(SDL_NS_PER_SECOND) /
                        (SDL_GetTicksNS() - first_second_end));
    }

#if defined(__PROSPERO__)
    SDL_SetAtomicInt(&timing_done, 1);
    SDL_WaitThread(timer, nullptr);
#endif
    std::printf("gpu_triangle: left stick x from %d to %d\n", stick_min, stick_max);
    log_pads(false);
    SDL_DestroyAudioStream(tone);

    SDL_GPUTransferBufferCreateInfo transfer_info{};
    transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    transfer_info.size = kWidth * kHeight * 4;
    SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(device, &transfer_info);
    CHECK(transfer);
    SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(device);
    CHECK(commands);
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commands);
    CHECK(copy);
    SDL_GPUTextureRegion region{};
    region.texture = frame;
    region.w = kWidth;
    region.h = kHeight;
    region.d = 1;
    SDL_GPUTextureTransferInfo destination{};
    destination.transfer_buffer = transfer;
    SDL_DownloadFromGPUTexture(copy, &region, &destination);
    SDL_EndGPUCopyPass(copy);
    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
    CHECK(fence);
    CHECK(SDL_WaitForGPUFences(device, true, &fence, 1));
    SDL_ReleaseGPUFence(device, fence);

    void* pixels = SDL_MapGPUTransferBuffer(device, transfer, false);
    CHECK(pixels);
    SDL_Surface* image = SDL_CreateSurfaceFrom(kWidth, kHeight, SDL_GetPixelFormatFromGPUTextureFormat(format),
                                               pixels, kWidth * 4);
    CHECK(image);
    bool ok = pixel_is(image, 960, 200, 255, 0, 0);
    ok &= pixel_is(image, 320, 920, 0, 255, 0);
    ok &= pixel_is(image, 1600, 920, 0, 0, 255);
    ok &= pixel_is(image, 20, 20, 26, 26, 51);
    CHECK(SDL_SaveBMP(image, kFramePath));
    std::printf("gpu_triangle: frame %s, saved to %s\n", ok ? "ok" : "WRONG", kFramePath);

    SDL_DestroySurface(image);
    SDL_UnmapGPUTransferBuffer(device, transfer);
    SDL_ReleaseGPUTransferBuffer(device, transfer);
    SDL_ReleaseGPUTexture(device, frame);
    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    SDL_ReleaseGPUShader(device, vertex);
    SDL_ReleaseGPUShader(device, fragment);
    SDL_ReleaseWindowFromGPUDevice(device, window);
    SDL_DestroyWindow(window);
    SDL_DestroyGPUDevice(device);
    SDL_Quit();
    std::printf("gpu_triangle: %s\n", ok ? "PASSED" : "FAILED");
    return ok ? 0 : 1;
}
