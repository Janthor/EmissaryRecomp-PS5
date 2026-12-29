/*
 * SDL3's joystick driver for the PlayStation 5: a DualSense for each signed-in user, with a gamepad
 * mapping of the driver's own, reporting itself as a DualSense so that titles show its glyphs. After
 * them, the controllers on Nintendo's GameCube adapter (SDL_ps5gamecube.inc).
 *
 * From PS5_Dusklight's ps5/sdl/SDL_ps5joystick.c, "Dusklight for the PlayStation 5 - SDL3's joystick
 * driver for the console" (Zlib), and "the pad" of its ps5/src/platform.c, "PS5 Vulkan Template - the
 * console", Copyright (C) 2026 Mihawk (MIT, http://opensource.org/licenses/MIT), changed for this
 * port: no dead zone, the state read where SDL asks for it, rest while the shell has the pad, the
 * first player kept for who started the title, no joystick during a scripted run, and the adaptive
 * triggers clicking near the end of their travel, as a GameCube controller's L and R do.
 *
 * SPDX-License-Identifier: Zlib AND MIT
 */
#include "SDL_internal.h"

#ifdef SDL_JOYSTICK_PS5

#include "joystick/SDL_joystick_c.h"
#include "joystick/SDL_sysjoystick.h"

/* No SDK header declares these */
int sceUserServiceInitialize(const void *params);
int sceUserServiceGetInitialUser(int32_t *user);
int sceUserServiceGetLoginUserIdList(int32_t users[4]); // unused entries are -1
int scePadInit(void);
int scePadOpen(int32_t user, int32_t type, int32_t index, const void *params);
int scePadGetHandle(int32_t user, int32_t type, int32_t index);
int scePadReadState(int32_t handle, void *sample);
int scePadClose(int32_t handle);
int scePadSetVibrationMode(int32_t handle, int32_t mode);
int scePadSetVibration(int32_t handle, const void *motors);
int scePadSetTriggerEffect(int32_t handle, const void *param);

#define PS5_PADS                 4
#define PS5_INTERCEPTED          0x80000000u // the shell has the pad (home screen, a dialog): not input
#define PS5_VIBRATION_COMPATIBLE 2           // two-motor rumble; the other mode is the DualSense's haptics

typedef struct
{
    Uint32 buttons;
    Uint8 left_x, left_y, right_x, right_y, l2, r2; // sticks: 128 at rest, y down-positive
    Uint8 reserved[66];
    Sint32 connected;
    Uint64 timestamp_us;
    Uint8 rest[32];
} PS5_Sample;
SDL_COMPILE_TIME_ASSERT(ps5_sample_size, sizeof(PS5_Sample) == 120);
SDL_COMPILE_TIME_ASSERT(ps5_sample_connected, offsetof(PS5_Sample, connected) == 0x4c);

/* What scePadSetTriggerEffect takes: the layout public projects describe, not from a Sony header */
typedef struct
{
    Uint32 mode;
    Uint8 reserved[4];
    Uint8 data[48];
} PS5_TriggerSide;

typedef struct
{
    Uint8 mask; // 1: L2, 2: R2
    Uint8 reserved[7];
    PS5_TriggerSide side[2]; // L2, R2
} PS5_TriggerParam;
SDL_COMPILE_TIME_ASSERT(ps5_trigger_side, sizeof(PS5_TriggerSide) == 56 && offsetof(PS5_TriggerSide, data) == 8);
SDL_COMPILE_TIME_ASSERT(ps5_trigger_param, sizeof(PS5_TriggerParam) == 120 && offsetof(PS5_TriggerParam, side) == 8);

/* A trigger effect in this driver's own format, which SDL_SendGamepadEffect takes too: 4 bytes {mode, a, b, c},
 * for both triggers. The travel is ten zones, 0 to 9.
 *   mode 0, off
 *   mode 1, Feedback: resistance from position a (0..9) on, of strength b (0..8)
 *   mode 2, Weapon: resistance from a (2..7) to b (a+1..8), of strength c (0..8), then it gives way */
#define PS5_EFFECT_SIZE 4
static const Uint8 ps5_effect_off[PS5_EFFECT_SIZE] = { 0 };
/* The click has to come just before the runtime counts L or R. The 6 was chosen on the controller, on the console, on 2026-12-29; it replaces 7, which was about 95% of the travel */
static const Uint8 ps5_effect_gamecube[PS5_EFFECT_SIZE] = { 2, 6, 8, 8 };

typedef struct
{
    int32_t user, handle;            // -1: a free player
    SDL_JoystickID id;               // 0: SDL has no joystick for it
    Uint8 effect[PS5_EFFECT_SIZE];   // what the triggers were last given
    bool intercepted;                // the shell had the pad at the last update
} PS5_Pad;

/* The buttons' bits, in the order of the joystick's buttons */
static const Uint32 ps5_buttons[] = {
    0x4000, 0x2000, 0x8000, 0x1000,  // cross, circle, square, triangle
    0x0400, 0x0800, 0x0002, 0x0004,  // L1, R1, L3, R3
    0x0008, 0x100000,                // options, the touch pad's click
    0x0010, 0x0040, 0x0080, 0x0020,  // up, down, left, right
};

static PS5_Pad ps5_pads[PS5_PADS]; // the index is the player
static int32_t ps5_initial_user;   // who started the title: player 0, and no one else's
static bool ps5_service;
static bool ps5_scripted;          // BRAWL_PAD_SCRIPT drives port 1: a real pad's input would mix into it
static Uint64 ps5_next_scan;

#include "SDL_ps5gamecube.inc"

static bool PS5_OpenPad(int player, int32_t user, int attempts)
{
    static int32_t unopened = -1;
    int handle = -1;

    /* A title can start before the pad service has published the device */
    for (int attempt = 0; attempt < attempts && handle < 0; attempt++) {
        if (attempt) {
            SDL_Delay(100);
        }
        handle = scePadOpen(user, 0, 0, NULL);
    }
    if (handle < 0) {
        const int held = scePadGetHandle(user, 0, 0); // one this process already holds
        if (held < 0) {
            if (user != unopened) { // said once, not at every scan
                SDL_Log("ps5 pad: scePadOpen for user %d (player %d): 0x%08x", (int)user, player + 1, (unsigned)handle);
                unopened = user;
            }
            return false;
        }
        handle = held;
    }
    ps5_pads[player].user = user;
    ps5_pads[player].handle = handle;
    SDL_Log("ps5 pad: player %d opened for user %d, rumble mode 0x%08x%s", player + 1, (int)user,
            (unsigned)scePadSetVibrationMode(handle, PS5_VIBRATION_COMPATIBLE),
            ps5_scripted ? " (withheld: BRAWL_PAD_SCRIPT is set)" : "");
    return true;
}

static void PS5_ClosePad(int player)
{
    PS5_Pad *pad = &ps5_pads[player];
    const SDL_JoystickID id = pad->id;

    if (pad->handle >= 0) {
        SDL_Log("ps5 pad: player %d closed: 0x%08x", player + 1, (unsigned)scePadClose(pad->handle));
    }
    pad->user = pad->handle = -1;
    pad->id = 0;
    if (id) {
        SDL_PrivateJoystickRemoved(id);
    }
}

/* The signed-in users again: those who left give up their player, new ones take a free one */
static void PS5_Scan(void)
{
    static int slow;
    const Uint64 start = SDL_GetTicksNS();
    int32_t users[4] = { -1, -1, -1, -1 };

    if (sceUserServiceGetLoginUserIdList(users) < 0) {
        return;
    }
    for (int player = 0; player < PS5_PADS; player++) {
        bool signed_in = false;
        for (int i = 0; i < 4; i++) {
            signed_in |= users[i] >= 0 && users[i] == ps5_pads[player].user;
        }
        if (ps5_pads[player].handle >= 0 && !signed_in) {
            PS5_ClosePad(player);
        }
    }
    for (int i = 0; i < 4; i++) {
        bool held = users[i] < 0;
        for (int player = 0; player < PS5_PADS; player++) {
            held |= ps5_pads[player].handle >= 0 && ps5_pads[player].user == users[i];
        }
        if (held) {
            continue;
        }
        if (users[i] == ps5_initial_user) {
            PS5_OpenPad(0, users[i], 1);
            continue;
        }
        for (int player = ps5_initial_user < 0 ? 0 : 1; player < PS5_PADS; player++) {
            if (ps5_pads[player].handle < 0) {
                PS5_OpenPad(player, users[i], 1);
                break;
            }
        }
    }
    /* This runs on the thread that pumps the events: the log says if it costs it a frame's worth */
    const Uint64 spent = SDL_GetTicksNS() - start;
    if (spent > 2 * SDL_NS_PER_MS && slow < 8) {
        slow++;
        SDL_Log("ps5 pad: scanning the users took %.1f ms", (double)spent / SDL_NS_PER_MS);
    }
}

static bool PS5_Read(const PS5_Pad *pad, PS5_Sample *sample)
{
    return pad->handle >= 0 && scePadReadState(pad->handle, sample) >= 0;
}

/* A console that refuses is said once; the controller goes on without the effect */
static bool PS5_SetTriggers(PS5_Pad *pad, const Uint8 *effect)
{
    static bool refused;
    const int player = (int)(pad - ps5_pads) + 1;
    PS5_TriggerParam param;

    /* kept even if the call fails, to be given again when the shell lets the pad go */
    SDL_memmove(pad->effect, effect, PS5_EFFECT_SIZE);
    SDL_zero(param);
    param.mask = 3;
    for (int i = 0; i < 2; i++) {
        param.side[i].mode = effect[0];
        SDL_memcpy(param.side[i].data, effect + 1, PS5_EFFECT_SIZE - 1);
    }
    const int result = pad->handle < 0 ? -1 : scePadSetTriggerEffect(pad->handle, &param);
    if (result < 0) {
        if (!refused) {
            refused = true;
            SDL_Log("ps5 pad: scePadSetTriggerEffect (player %d): 0x%08x", player, (unsigned)result);
        }
        return SDL_SetError("scePadSetTriggerEffect: 0x%08x", (unsigned)result);
    }
    SDL_Log("ps5 pad: player %d triggers: mode %u (%u %u %u)", player, effect[0], effect[1], effect[2], effect[3]);
    return true;
}

static void PS5_JoystickDetect(void)
{
    PS5_GcDetect();
    if (!ps5_service) {
        return;
    }
    if (SDL_GetTicksNS() >= ps5_next_scan) {
        PS5_Scan();
        ps5_next_scan = SDL_GetTicksNS() + SDL_NS_PER_SECOND;
    }
    for (int player = 0; player < PS5_PADS && !ps5_scripted; player++) {
        PS5_Pad *pad = &ps5_pads[player];
        PS5_Sample sample;
        const bool read = PS5_Read(pad, &sample);

        if (read && (sample.buttons & PS5_INTERCEPTED)) {
            continue; // says nothing about the controller
        }
        const bool connected = read && sample.connected;
        if (connected && !pad->id) {
            pad->id = SDL_GetNextObjectID();
            SDL_PrivateJoystickAdded(pad->id);
        } else if (!connected && pad->id) {
            const SDL_JoystickID id = pad->id;
            pad->id = 0;
            SDL_PrivateJoystickRemoved(id);
        }
    }
}

static bool PS5_JoystickInit(void)
{
    int user_service, pad_service, user = -1;

    for (int player = 0; player < PS5_PADS; player++) {
        ps5_pads[player].user = ps5_pads[player].handle = -1;
        ps5_pads[player].id = 0;
    }
    ps5_scripted = getenv("BRAWL_PAD_SCRIPT") != NULL;
    if (!ps5_scripted) {
        PS5_GcInit();
    }
    user_service = sceUserServiceInitialize(NULL); // an error too when already initialized
    pad_service = scePadInit();
    ps5_service = pad_service >= 0;
    if (!ps5_service) {
        SDL_Log("ps5 pad: scePadInit: 0x%08x (sceUserServiceInitialize: 0x%08x): no controllers",
                (unsigned)pad_service, (unsigned)user_service);
        return true; // the title runs without
    }
    const int initial = sceUserServiceGetInitialUser(&user);
    ps5_initial_user = initial < 0 ? -1 : user;
    SDL_Log("ps5 pad: driver ps5, initial user %d (0x%08x)", (int)ps5_initial_user, (unsigned)initial);
    if (ps5_initial_user >= 0) {
        PS5_OpenPad(0, ps5_initial_user, 10);
    }
    ps5_next_scan = 0;
    PS5_JoystickDetect();
    return true;
}

static PS5_Pad *PS5_PadOfDevice(int device_index)
{
    for (int player = 0; player < PS5_PADS; player++) {
        if (ps5_pads[player].id && device_index-- == 0) {
            return &ps5_pads[player];
        }
    }
    return NULL;
}

static int PS5_PadCount(void)
{
    int count = 0;
    for (int player = 0; player < PS5_PADS; player++) {
        count += ps5_pads[player].id != 0;
    }
    return count;
}

/* The DualSenses come first, then the adapter's controllers: the port of a device index, or -1 */
static int PS5_GcPort(int device_index)
{
    return PS5_GcPortOfDevice(device_index - PS5_PadCount());
}

static int PS5_JoystickGetCount(void)
{
    return PS5_PadCount() + PS5_GcCount();
}

static bool PS5_JoystickIsDevicePresent(Uint16 vendor_id, Uint16 product_id, Uint16 version, const char *name)
{
    return false;
}

static const char *PS5_JoystickGetDeviceName(int device_index)
{
    return PS5_GcPort(device_index) >= 0 ? PS5_GC_NAME : "DualSense Wireless Controller";
}

static const char *PS5_JoystickGetDevicePath(int device_index)
{
    return NULL;
}

static int PS5_JoystickGetDeviceSteamVirtualGamepadSlot(int device_index)
{
    return -1;
}

static int PS5_JoystickGetDevicePlayerIndex(int device_index)
{
    const PS5_Pad *pad = PS5_PadOfDevice(device_index);
    if (!pad) {
        return PS5_GcPort(device_index);
    }
    /* a DualSense that comes back does not take the player of a GameCube controller: SDL gives it a free one */
    const int player = (int)(pad - ps5_pads);
    return PS5_GcHoldsPlayer(player) ? -1 : player;
}

static void PS5_JoystickSetDevicePlayerIndex(int device_index, int player_index)
{
}

static SDL_GUID PS5_JoystickGetDeviceGUID(int device_index)
{
    if (PS5_GcPort(device_index) >= 0) {
        return PS5_GcGUID();
    }
    /* Sony's DualSense, with a driver signature no mapping database entry has: the mapping is this driver's */
    return SDL_CreateJoystickGUID(SDL_HARDWARE_BUS_BLUETOOTH, 0x054c, 0x0ce6, 0, NULL,
                                  PS5_JoystickGetDeviceName(device_index), 'p', 0);
}

static SDL_JoystickID PS5_JoystickGetDeviceInstanceID(int device_index)
{
    const PS5_Pad *pad = PS5_PadOfDevice(device_index);
    const int port = PS5_GcPort(device_index);
    return pad ? pad->id : port >= 0 ? ps5_gc.id[port] : 0;
}

static bool PS5_JoystickOpen(SDL_Joystick *joystick, int device_index)
{
    PS5_Pad *pad = PS5_PadOfDevice(device_index);
    const int port = PS5_GcPort(device_index);
    if (port >= 0) {
        PS5_GcOpenJoystick(joystick, port);
        return true;
    }
    if (!pad) {
        return SDL_SetError("no such controller");
    }
    joystick->hwdata = (struct joystick_hwdata *)pad;
    joystick->nbuttons = SDL_arraysize(ps5_buttons);
    joystick->naxes = 6; // left x, left y, right x, right y, L2, R2
    SDL_SetBooleanProperty(SDL_GetJoystickProperties(joystick), SDL_PROP_JOYSTICK_CAP_RUMBLE_BOOLEAN, true);
    pad->intercepted = false;
    PS5_SetTriggers(pad, ps5_effect_gamecube); // a reconnection opens a new joystick, so it comes through here
    return true;
}

static bool PS5_JoystickRumble(SDL_Joystick *joystick, Uint16 low_frequency_rumble, Uint16 high_frequency_rumble)
{
    const int port = PS5_GcPortOfJoystick(joystick);
    if (port >= 0) {
        return PS5_GcRumble(joystick, port, low_frequency_rumble, high_frequency_rumble);
    }
    const PS5_Pad *pad = (const PS5_Pad *)joystick->hwdata;
    const Uint8 motors[2] = { (Uint8)(low_frequency_rumble >> 8), (Uint8)(high_frequency_rumble >> 8) }; // large, small
    const int result = pad->handle < 0 ? -1 : scePadSetVibration(pad->handle, motors);
    return result >= 0 || SDL_SetError("scePadSetVibration: 0x%08x", (unsigned)result);
}

static bool PS5_JoystickRumbleTriggers(SDL_Joystick *joystick, Uint16 left, Uint16 right)
{
    return SDL_Unsupported();
}

static bool PS5_JoystickSetLED(SDL_Joystick *joystick, Uint8 red, Uint8 green, Uint8 blue)
{
    return SDL_Unsupported(); // the light bar stays the console's: the user's colour
}

static bool PS5_JoystickSendEffect(SDL_Joystick *joystick, const void *data, int size)
{
    if (PS5_GcPortOfJoystick(joystick) >= 0) {
        return SDL_Unsupported(); // no trigger motors on a GameCube controller
    }
    if (size != PS5_EFFECT_SIZE) {
        return SDL_SetError("a trigger effect is %d bytes here", PS5_EFFECT_SIZE);
    }
    return PS5_SetTriggers((PS5_Pad *)joystick->hwdata, (const Uint8 *)data);
}

static bool PS5_JoystickSetSensorsEnabled(SDL_Joystick *joystick, bool enabled)
{
    return SDL_Unsupported();
}

/* The whole travel, as read: dead zones are the title's. -32767, so that the value can be negated */
static Sint16 PS5_Stick(Uint8 value)
{
    return (Sint16)SDL_max((value - 128) * 32767 / 127, -32767);
}

static void PS5_JoystickUpdate(SDL_Joystick *joystick)
{
    const Uint64 timestamp = SDL_GetTicksNS();
    PS5_Pad *pad = (PS5_Pad *)joystick->hwdata;
    PS5_Sample sample;
    const int port = PS5_GcPortOfJoystick(joystick);

    if (port >= 0) {
        PS5_GcUpdate(joystick, port);
        return;
    }
    if (!PS5_Read(pad, &sample)) {
        return;
    }
    if (sample.buttons & PS5_INTERCEPTED) {
        pad->intercepted = true;
        /* Everything let go: what was held when the shell took the pad must not stay held */
        sample.buttons = 0;
        sample.left_x = sample.left_y = sample.right_x = sample.right_y = 128;
        sample.l2 = sample.r2 = 0;
    } else if (!sample.connected) {
        return;
    } else if (pad->intercepted) {
        pad->intercepted = false;
        PS5_SetTriggers(pad, pad->effect); // the shell had the pad: what it did to the triggers is unknown
    }
    for (int i = 0; i < (int)SDL_arraysize(ps5_buttons); i++) {
        SDL_SendJoystickButton(timestamp, joystick, (Uint8)i, (sample.buttons & ps5_buttons[i]) != 0);
    }
    SDL_SendJoystickAxis(timestamp, joystick, 0, PS5_Stick(sample.left_x));
    SDL_SendJoystickAxis(timestamp, joystick, 1, PS5_Stick(sample.left_y));
    SDL_SendJoystickAxis(timestamp, joystick, 2, PS5_Stick(sample.right_x));
    SDL_SendJoystickAxis(timestamp, joystick, 3, PS5_Stick(sample.right_y));
    SDL_SendJoystickAxis(timestamp, joystick, 4, (Sint16)(sample.l2 * 257 - 32768));
    SDL_SendJoystickAxis(timestamp, joystick, 5, (Sint16)(sample.r2 * 257 - 32768));
}

static void PS5_JoystickClose(SDL_Joystick *joystick)
{
    PS5_Pad *pad = (PS5_Pad *)joystick->hwdata;
    const int port = PS5_GcPortOfJoystick(joystick);

    if (port >= 0) {
        PS5_GcCloseJoystick(joystick, port);
        return;
    }
    PS5_JoystickRumble(joystick, 0, 0);
    /* Not for a controller that has gone: its player may already be another joystick's */
    if (pad->id == joystick->instance_id) {
        PS5_SetTriggers(pad, ps5_effect_off);
    }
}

static void PS5_JoystickQuit(void)
{
    PS5_GcQuit();
    for (int player = 0; player < PS5_PADS; player++) {
        ps5_pads[player].id = 0; // SDL has closed its joysticks
        PS5_ClosePad(player);
    }
    ps5_service = false;
}

static bool PS5_JoystickGetGamepadMapping(int device_index, SDL_GamepadMapping *out)
{
    if (PS5_GcPort(device_index) >= 0) {
        return false; // SDL's own (PS5_GcGUID)
    }
    *out = (SDL_GamepadMapping){
        .a = { EMappingKind_Button, 0 },
        .b = { EMappingKind_Button, 1 },
        .x = { EMappingKind_Button, 2 },
        .y = { EMappingKind_Button, 3 },
        .leftshoulder = { EMappingKind_Button, 4 },
        .rightshoulder = { EMappingKind_Button, 5 },
        .leftstick = { EMappingKind_Button, 6 },
        .rightstick = { EMappingKind_Button, 7 },
        .start = { EMappingKind_Button, 8 },
        /* the pad's CREATE button is the shell's: the touch pad's click is "back" */
        .back = { EMappingKind_Button, 9 },
        .dpup = { EMappingKind_Button, 10 },
        .dpdown = { EMappingKind_Button, 11 },
        .dpleft = { EMappingKind_Button, 12 },
        .dpright = { EMappingKind_Button, 13 },
        .leftx = { EMappingKind_Axis, 0 },
        .lefty = { EMappingKind_Axis, 1 },
        .rightx = { EMappingKind_Axis, 2 },
        .righty = { EMappingKind_Axis, 3 },
        .lefttrigger = { EMappingKind_Axis, 4 },
        .righttrigger = { EMappingKind_Axis, 5 },
    };
    return true;
}

SDL_JoystickDriver SDL_PS5_JoystickDriver = {
    PS5_JoystickInit,
    PS5_JoystickGetCount,
    PS5_JoystickDetect,
    PS5_JoystickIsDevicePresent,
    PS5_JoystickGetDeviceName,
    PS5_JoystickGetDevicePath,
    PS5_JoystickGetDeviceSteamVirtualGamepadSlot,
    PS5_JoystickGetDevicePlayerIndex,
    PS5_JoystickSetDevicePlayerIndex,
    PS5_JoystickGetDeviceGUID,
    PS5_JoystickGetDeviceInstanceID,
    PS5_JoystickOpen,
    PS5_JoystickRumble,
    PS5_JoystickRumbleTriggers,
    PS5_JoystickSetLED,
    PS5_JoystickSendEffect,
    PS5_JoystickSetSensorsEnabled,
    PS5_JoystickUpdate,
    PS5_JoystickClose,
    PS5_JoystickQuit,
    PS5_JoystickGetGamepadMapping,
};

#endif // SDL_JOYSTICK_PS5
