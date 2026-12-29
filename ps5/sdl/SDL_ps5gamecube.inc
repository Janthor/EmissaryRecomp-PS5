/*
 * The controllers on Nintendo's GameCube adapter (WUP-028, 057e:0337), part of SDL3's joystick driver for the
 * PlayStation 5: SDL_ps5joystick.c includes this file and lists them after the DualSenses. They are joysticks as the
 * PC's patched SDL makes them (aurora-main/cmake/AuroraSDL3Patches.cmake, "GameCube adapter: raw axes"), so the
 * runtime tells no difference. Port N of the adapter asks for player N.
 *
 * The USB is FreeBSD's nodes, /dev/ugenB.D, without libSceUsbd (docs/ps5/planos/4.12-adaptador-gamecube.md), by the
 * USB_FS_* ioctls in the order of FreeBSD's libusb20 (lib/libusb/libusb20_ugen20.c, Copyright (c) 2008 Hans Petter
 * Selasky, BSD 2-clause). Of another device, the descriptor and nothing else.
 *
 * One thread of its own does all of it. SDL takes the last report under a lock that is never held across a call to
 * the console.
 *
 * SPDX-License-Identifier: Zlib
 */
#include <sys/types.h>
#include <sys/ioctl.h>

#include <dev/usb/usb.h>
#include <dev/usb/usb_ioctl.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

#include "ps5_gc_adapter.h"

/* libps5platform's: the console refuses opendir to a title */
DIR *ps5_opendir(const char *path);
struct dirent *ps5_readdir(DIR *directory);
int ps5_closedir(DIR *directory);

#define PS5_GC_NAME       "Nintendo GameCube Controller" // the PC's: aurora names the .controller file after it
#define PS5_GC_STACK      (256 << 10)
#define PS5_GC_SCAN_MS    2000 // between looks for an adapter
#define PS5_GC_SILENCE_MS 1000 // the adapter reports every 4 ms: this long without one, it is gone
#define PS5_GC_TRIES      3    // attempts that fail in a row and are logged
#define PS5_GC_IN         0    // our endpoint indexes: 0x81, the reports
#define PS5_GC_OUT        1    // 0x02, the commands

static struct
{
    SDL_Thread *thread;
    SDL_Mutex *lock;                  // for adapter
    ps5_gc_adapter adapter;
    SDL_AtomicInt quit, done;
    SDL_JoystickID id[PS5_GC_PORTS];  // the rest is SDL's side, under its joystick lock. 0: no joystick
    Uint32 serial[PS5_GC_PORTS];      // the controller id was made for
} ps5_gc;

/* The thread's alone. Static: the kernel keeps the pointers from USB_FS_INIT to USB_FS_UNINIT. */
static struct
{
    int fd;
    struct usb_fs_endpoint endpoint[2];
    void *buffer[2];
    uint32_t length[2];
    Uint8 data[2][64];
    bool open[2], pending[2], loud;
    Uint32 reports, errors, writes;
} ps5_gc_usb;

static void PS5_GcFailed(const char *step)
{
    if (ps5_gc_usb.loud) {
        const int error = errno;
        SDL_Log("ps5 gc: %s: errno %d (%s)", step, error, strerror(error));
    }
}

/* The adapter's node, after reading the device descriptor of each one there is */
static bool PS5_GcFind(char *path, size_t size)
{
    static bool refused;
    DIR *directory = ps5_opendir("/dev");
    bool found = false;

    if (!directory) {
        if (!refused) {
            refused = true;
            SDL_Log("ps5 gc: listing /dev: errno %d (%s)", errno, strerror(errno));
        }
        return false;
    }
    for (struct dirent *entry; !found && (entry = ps5_readdir(directory)) != NULL;) {
        struct usb_device_descriptor descriptor;
        if (SDL_strncmp(entry->d_name, "ugen", 4) != 0) {
            continue;
        }
        SDL_snprintf(path, size, "/dev/%s", entry->d_name);
        const int fd = open(path, O_RDONLY);
        if (fd < 0) {
            continue;
        }
        SDL_zero(descriptor);
        found = ioctl(fd, USB_GET_DEVICE_DESC, &descriptor) == 0 && UGETW(descriptor.idVendor) == 0x057e &&
                UGETW(descriptor.idProduct) == 0x0337;
        close(fd);
    }
    ps5_closedir(directory);
    return found;
}

static bool PS5_GcStart(int index, uint32_t length)
{
    struct usb_fs_start start;

    SDL_zero(start);
    start.ep_index = (uint8_t)index;
    ps5_gc_usb.length[index] = length;
    ps5_gc_usb.endpoint[index].nFrames = 1;
    ps5_gc_usb.endpoint[index].flags = USB_FS_FLAG_SINGLE_SHORT_OK | USB_FS_FLAG_MULTI_SHORT_OK;
    ps5_gc_usb.endpoint[index].timeout = 100;
    ps5_gc_usb.pending[index] = ioctl(ps5_gc_usb.fd, USB_FS_START, &start) == 0;
    return ps5_gc_usb.pending[index];
}

/* A transfer that has ended: its index; -1 for none yet, -2 when the node no longer answers. Never waits. */
static int PS5_GcComplete(void)
{
    struct usb_fs_complete done;

    SDL_zero(done);
    if (ioctl(ps5_gc_usb.fd, USB_FS_COMPLETE, &done) != 0) {
        return errno == EBUSY ? -1 : -2;
    }
    ps5_gc_usb.pending[done.ep_index & 1] = false;
    return done.ep_index & 1;
}

/* Up to 100 ms for the command on its way */
static void PS5_GcDrainOut(void)
{
    for (int waited = 0; ps5_gc_usb.pending[PS5_GC_OUT] && waited < 100 && PS5_GcComplete() != -2; waited++) {
        SDL_Delay(1);
    }
}

/* STOP_MOTORS: the adapter is there to be told. Each step undoes what of the opening was done. */
static void PS5_GcClose(bool stop_motors)
{
    int interface = 0;

    if (stop_motors && ps5_gc_usb.open[PS5_GC_OUT]) {
        static const Uint8 still[PS5_GC_COMMAND] = { 0x11 };
        PS5_GcDrainOut();
        if (!ps5_gc_usb.pending[PS5_GC_OUT]) {
            SDL_memcpy(ps5_gc_usb.data[PS5_GC_OUT], still, sizeof still);
            if (PS5_GcStart(PS5_GC_OUT, sizeof still)) {
                PS5_GcDrainOut();
            } else {
                PS5_GcFailed("stopping the motors");
            }
        }
    }
    for (int i = 0; i < 2; i++) {
        if (ps5_gc_usb.pending[i]) {
            struct usb_fs_stop stop;
            SDL_zero(stop);
            stop.ep_index = (uint8_t)i;
            if (ioctl(ps5_gc_usb.fd, USB_FS_STOP, &stop) != 0) {
                PS5_GcFailed("USB_FS_STOP");
            }
        }
    }
    for (int i = 0; i < 2; i++) {
        if (ps5_gc_usb.open[i]) {
            struct usb_fs_close closing;
            SDL_zero(closing);
            closing.ep_index = (uint8_t)i;
            if (ioctl(ps5_gc_usb.fd, USB_FS_CLOSE, &closing) != 0) {
                PS5_GcFailed("USB_FS_CLOSE");
            }
        }
        ps5_gc_usb.open[i] = ps5_gc_usb.pending[i] = false;
    }
    struct usb_fs_uninit uninit;
    SDL_zero(uninit);
    if (ioctl(ps5_gc_usb.fd, USB_FS_UNINIT, &uninit) != 0) {
        PS5_GcFailed("USB_FS_UNINIT");
    }
    if (ioctl(ps5_gc_usb.fd, USB_RELEASE_INTERFACE, &interface) != 0) {
        PS5_GcFailed("USB_RELEASE_INTERFACE");
    }
    close(ps5_gc_usb.fd);
    ps5_gc_usb.fd = -1;
}

static bool PS5_GcOpen(const char *path)
{
    struct usb_fs_init init;
    int interface = 0;

    ps5_gc_usb.reports = ps5_gc_usb.errors = ps5_gc_usb.writes = 0;
    ps5_gc_usb.fd = open(path, O_RDWR);
    if (ps5_gc_usb.fd < 0) {
        PS5_GcFailed("open");
        return false;
    }
    /* Neither is fatal: after a run that detached it, the system's driver does not take the adapter back until it is
     * plugged in again, so there is nothing to detach */
    if (ioctl(ps5_gc_usb.fd, USB_IFACE_DRIVER_DETACH, &interface) != 0) {
        PS5_GcFailed("USB_IFACE_DRIVER_DETACH");
    }
    if (ioctl(ps5_gc_usb.fd, USB_CLAIM_INTERFACE, &interface) != 0) {
        PS5_GcFailed("USB_CLAIM_INTERFACE");
    }
    for (int i = 0; i < 2; i++) {
        ps5_gc_usb.buffer[i] = ps5_gc_usb.data[i];
        ps5_gc_usb.endpoint[i].ppBuffer = &ps5_gc_usb.buffer[i];
        ps5_gc_usb.endpoint[i].pLength = &ps5_gc_usb.length[i];
    }
    SDL_zero(init);
    init.pEndpoints = ps5_gc_usb.endpoint;
    init.ep_index_max = 2;
    if (ioctl(ps5_gc_usb.fd, USB_FS_INIT, &init) != 0) {
        PS5_GcFailed("USB_FS_INIT");
        PS5_GcClose(false);
        return false;
    }
    for (int i = 0; i < 2; i++) {
        struct usb_fs_open endpoint;
        SDL_zero(endpoint);
        endpoint.max_bufsize = sizeof ps5_gc_usb.data[i];
        endpoint.max_frames = 1;
        endpoint.ep_index = (uint8_t)i;
        endpoint.ep_no = i == PS5_GC_IN ? 0x81 : 0x02;
        if (ioctl(ps5_gc_usb.fd, USB_FS_OPEN, &endpoint) != 0) {
            PS5_GcFailed(i == PS5_GC_IN ? "USB_FS_OPEN(0x81)" : "USB_FS_OPEN(0x02)");
            PS5_GcClose(false);
            return false;
        }
        ps5_gc_usb.open[i] = true;
    }
    return true;
}

/* Reads until asked to quit (true) or until the adapter stops answering (false) */
static bool PS5_GcRun(void)
{
    Uint8 told[PS5_GC_COMMAND] = { 0 }; // nothing yet: the first command stops what another run left running
    Uint8 state[PS5_GC_PORTS] = { 0 };
    Uint64 last = SDL_GetTicks();

    ps5_gc_usb.data[PS5_GC_OUT][0] = 0x13; // start reporting
    if (!PS5_GcStart(PS5_GC_OUT, 1)) {
        PS5_GcFailed("USB_FS_START(0x13)");
        return false;
    }
    while (!SDL_GetAtomicInt(&ps5_gc.quit)) {
        if (!ps5_gc_usb.pending[PS5_GC_IN] && !PS5_GcStart(PS5_GC_IN, PS5_GC_REPORT)) {
            PS5_GcFailed("USB_FS_START(0x81)");
            return false;
        }
        if (!ps5_gc_usb.pending[PS5_GC_OUT]) {
            Uint8 command[PS5_GC_COMMAND];
            SDL_LockMutex(ps5_gc.lock);
            ps5_gc_command(&ps5_gc.adapter, command);
            SDL_UnlockMutex(ps5_gc.lock);
            if (SDL_memcmp(command, told, sizeof told) != 0) {
                SDL_memcpy(ps5_gc_usb.data[PS5_GC_OUT], command, sizeof command);
                if (!PS5_GcStart(PS5_GC_OUT, sizeof command)) {
                    PS5_GcFailed("USB_FS_START(0x02)");
                    return false;
                }
                SDL_memcpy(told, command, sizeof told);
                ps5_gc_usb.writes++;
            }
        }
        const int index = PS5_GcComplete();
        if (index == -2) {
            PS5_GcFailed("USB_FS_COMPLETE");
            return false;
        }
        if (index < 0) {
            SDL_Delay(1);
        } else if (ps5_gc_usb.endpoint[index].status != 0) { // a usb_error_t
            if (!ps5_gc_usb.errors++ && ps5_gc_usb.loud) {
                SDL_Log("ps5 gc: endpoint %s: status %d", index == PS5_GC_IN ? "0x81" : "0x02",
                        ps5_gc_usb.endpoint[index].status);
            }
            if (index == PS5_GC_OUT) {
                told[0] = 0; // send it again: a motor must not be left running
            }
            SDL_Delay(1);
        } else if (index == PS5_GC_IN) {
            SDL_LockMutex(ps5_gc.lock);
            const bool report = ps5_gc_feed(&ps5_gc.adapter, ps5_gc_usb.data[PS5_GC_IN], (int)ps5_gc_usb.length[PS5_GC_IN]);
            SDL_UnlockMutex(ps5_gc.lock);
            if (report) {
                ps5_gc_usb.reports++;
                last = SDL_GetTicks();
                for (int i = 0; i < PS5_GC_PORTS; i++) {
                    const Uint8 now = ps5_gc_usb.data[PS5_GC_IN][1 + 9 * i];
                    if (now != state[i]) {
                        state[i] = now;
                        SDL_Log("ps5 gc: port %d: state 0x%02x", i + 1, now);
                    }
                }
            }
        }
        if (SDL_GetTicks() - last > PS5_GC_SILENCE_MS) {
            if (ps5_gc_usb.loud || ps5_gc_usb.reports) {
                SDL_Log("ps5 gc: no report for %d ms", PS5_GC_SILENCE_MS);
            }
            return false;
        }
    }
    return true;
}

static int SDLCALL PS5_GcThread(void *unused)
{
    char path[32];
    int failed = 0;

    while (!SDL_GetAtomicInt(&ps5_gc.quit)) {
        if (PS5_GcFind(path, sizeof path)) {
            ps5_gc_usb.loud = failed < PS5_GC_TRIES;
            if (ps5_gc_usb.loud) {
                SDL_Log("ps5 gc: adapter at %s", path);
            }
            if (PS5_GcOpen(path)) {
                const Uint64 start = SDL_GetTicks();
                const bool quitting = PS5_GcRun();
                PS5_GcClose(quitting);
                SDL_LockMutex(ps5_gc.lock);
                ps5_gc_lost(&ps5_gc.adapter);
                SDL_UnlockMutex(ps5_gc.lock);
                if (ps5_gc_usb.reports || ps5_gc_usb.loud) {
                    const double seconds = (double)(SDL_GetTicks() - start) / 1000.0;
                    SDL_Log("ps5 gc: adapter closed%s: %u reports in %.1f s (%.1f per s), %u transfer errors, %u motor commands",
                            quitting ? "" : " (lost)", (unsigned)ps5_gc_usb.reports, seconds,
                            seconds > 0 ? ps5_gc_usb.reports / seconds : 0.0, (unsigned)ps5_gc_usb.errors,
                            (unsigned)ps5_gc_usb.writes);
                }
            }
            failed = ps5_gc_usb.reports ? 0 : failed + 1;
        }
        for (int waited = 0; waited < PS5_GC_SCAN_MS && !SDL_GetAtomicInt(&ps5_gc.quit); waited += 50) {
            SDL_Delay(50);
        }
    }
    SDL_SetAtomicInt(&ps5_gc.done, 1);
    return 0;
}

static void PS5_GcInit(void)
{
    if (ps5_gc.thread) {
        return; // one that did not end at the last quit
    }
    SDL_zero(ps5_gc);
    ps5_gc_usb.fd = -1;
    ps5_gc.lock = SDL_CreateMutex();
    const SDL_PropertiesID properties = SDL_CreateProperties();
    SDL_SetPointerProperty(properties, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER, (void *)PS5_GcThread);
    SDL_SetStringProperty(properties, SDL_PROP_THREAD_CREATE_NAME_STRING, "ps5 gc");
    SDL_SetNumberProperty(properties, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, PS5_GC_STACK);
    ps5_gc.thread = ps5_gc.lock ? SDL_CreateThreadWithProperties(properties) : NULL;
    SDL_DestroyProperties(properties);
    if (!ps5_gc.thread) {
        SDL_Log("ps5 gc: no thread: %s", SDL_GetError());
    }
}

static void PS5_GcQuit(void)
{
    SDL_zeroa(ps5_gc.id); // SDL has closed its joysticks
    if (!ps5_gc.thread) {
        return;
    }
    SDL_SetAtomicInt(&ps5_gc.quit, 1);
    for (int waited = 0; waited < 1000 && !SDL_GetAtomicInt(&ps5_gc.done); waited += 10) {
        SDL_Delay(10);
    }
    if (!SDL_GetAtomicInt(&ps5_gc.done)) {
        /* stuck in the console: the title must still end. The thread keeps the lock, and no other one starts. */
        SDL_Log("ps5 gc: the thread did not end");
        return;
    }
    SDL_WaitThread(ps5_gc.thread, NULL);
    SDL_DestroyMutex(ps5_gc.lock);
    ps5_gc.thread = NULL;
}

/* Adds and removes joysticks as the thread's ports change */
static void PS5_GcDetect(void)
{
    Uint32 serial[PS5_GC_PORTS];
    Uint8 state[PS5_GC_PORTS];

    if (!ps5_gc.thread) {
        return;
    }
    SDL_LockMutex(ps5_gc.lock);
    for (int i = 0; i < PS5_GC_PORTS; i++) {
        serial[i] = ps5_gc.adapter.port[i].serial;
        state[i] = ps5_gc.adapter.port[i].state;
    }
    SDL_UnlockMutex(ps5_gc.lock);
    for (int i = 0; i < PS5_GC_PORTS; i++) {
        if (ps5_gc.id[i] && serial[i] != ps5_gc.serial[i]) {
            const SDL_JoystickID id = ps5_gc.id[i];
            ps5_gc.id[i] = 0;
            SDL_Log("ps5 gc: port %d: controller gone", i + 1);
            SDL_PrivateJoystickRemoved(id);
        }
        if (!ps5_gc.id[i] && serial[i]) {
            ps5_gc.serial[i] = serial[i];
            ps5_gc.id[i] = SDL_GetNextObjectID();
            SDL_Log("ps5 gc: port %d: %s controller%s", i + 1, state[i] & PS5_GC_WIRELESS ? "wireless" : "wired",
                    state[i] & PS5_GC_POWER ? ", motor powered" : "");
            SDL_PrivateJoystickAdded(ps5_gc.id[i]);
        }
    }
}

static int PS5_GcCount(void)
{
    int count = 0;
    for (int i = 0; i < PS5_GC_PORTS; i++) {
        count += ps5_gc.id[i] != 0;
    }
    return count;
}

/* The port of the INDEXth controller of the adapter's, -1 for none */
static int PS5_GcPortOfDevice(int index)
{
    for (int i = 0; i < PS5_GC_PORTS && index >= 0; i++) {
        if (ps5_gc.id[i] && index-- == 0) {
            return i;
        }
    }
    return -1;
}

/* The joystick's port, -1 for a joystick that is not the adapter's: its hwdata is its entry in id */
static int PS5_GcPortOfJoystick(const SDL_Joystick *joystick)
{
    for (int i = 0; i < PS5_GC_PORTS; i++) {
        if ((const void *)joystick->hwdata == (const void *)&ps5_gc.id[i]) {
            return i;
        }
    }
    return -1;
}

static bool PS5_GcHoldsPlayer(int player)
{
    for (int i = 0; i < PS5_GC_PORTS; i++) {
        if (ps5_gc.id[i] && SDL_GetJoystickPlayerIndexForID(ps5_gc.id[i]) == player) {
            return true;
        }
    }
    return false;
}

static void PS5_GcOpenJoystick(SDL_Joystick *joystick, int port)
{
    SDL_LockMutex(ps5_gc.lock);
    const Uint8 state = ps5_gc.adapter.port[port].state;
    const bool rumble = ps5_gc_can_rumble(&ps5_gc.adapter.port[port]);
    SDL_UnlockMutex(ps5_gc.lock);
    joystick->hwdata = (struct joystick_hwdata *)&ps5_gc.id[port];
    joystick->nbuttons = PS5_GC_BUTTONS;
    joystick->naxes = PS5_GC_AXES;
    joystick->connection_state =
        state & PS5_GC_WIRELESS ? SDL_JOYSTICK_CONNECTION_WIRELESS : SDL_JOYSTICK_CONNECTION_WIRED;
    /* where aurora's PADRead looks before it takes the bytes back (pad.cpp) */
    SDL_SetBooleanProperty(SDL_GetJoystickProperties(joystick), "WiiCompiled.gamecube.raw_axes", true);
    SDL_SetBooleanProperty(SDL_GetJoystickProperties(joystick), SDL_PROP_JOYSTICK_CAP_RUMBLE_BOOLEAN, rumble);
}

static bool PS5_GcRumble(const SDL_Joystick *joystick, int port, Uint16 low, Uint16 high)
{
    const bool brake = SDL_GetHintBoolean(SDL_HINT_JOYSTICK_HIDAPI_GAMECUBE_RUMBLE_BRAKE, false);

    if (ps5_gc.id[port] != joystick->instance_id) {
        return SDL_SetError("the controller is gone");
    }
    SDL_LockMutex(ps5_gc.lock);
    const bool can = ps5_gc_can_rumble(&ps5_gc.adapter.port[port]);
    if (can) {
        ps5_gc.adapter.motor[port] = ps5_gc_motor(low, high, brake);
    }
    SDL_UnlockMutex(ps5_gc.lock);
    return can || SDL_SetError("no motor power: a WaveBird, or the adapter's second plug is out");
}

static void PS5_GcUpdate(SDL_Joystick *joystick, int port)
{
    const Uint64 timestamp = SDL_GetTicksNS();

    if (ps5_gc.id[port] != joystick->instance_id) {
        return;
    }
    SDL_LockMutex(ps5_gc.lock);
    const ps5_gc_port read = ps5_gc.adapter.port[port];
    SDL_UnlockMutex(ps5_gc.lock);
    if (read.serial != ps5_gc.serial[port]) {
        return; // gone or another one: Detect says so
    }
    for (int i = 0; i < PS5_GC_BUTTONS; i++) {
        SDL_SendJoystickButton(timestamp, joystick, (Uint8)i, (read.buttons >> i) & 1);
    }
    for (int i = 0; i < PS5_GC_AXES; i++) {
        SDL_SendJoystickAxis(timestamp, joystick, (Uint8)i, ps5_gc_axis(read.axes[i]));
    }
}

static void PS5_GcCloseJoystick(const SDL_Joystick *joystick, int port)
{
    if (ps5_gc.id[port] == joystick->instance_id) {
        SDL_LockMutex(ps5_gc.lock);
        ps5_gc.adapter.motor[port] = 0;
        SDL_UnlockMutex(ps5_gc.lock);
    }
}

/* 'h', the signature of SDL's HIDAPI joysticks: SDL then maps a GameCube controller of 057e:0337 as on the PC */
static SDL_GUID PS5_GcGUID(void)
{
    return SDL_CreateJoystickGUID(SDL_HARDWARE_BUS_USB, 0x057e, 0x0337, 0, NULL, PS5_GC_NAME, 'h', 0);
}
