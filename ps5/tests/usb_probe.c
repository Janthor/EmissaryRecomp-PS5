/*
 * Probe (task 4.12, step a): can a title talk to Nintendo's GameCube adapter (WUP-028, 057e:0337)?
 * No game, no driver: it says what each step answered and leaves. Built by usb_probe.sh.
 *
 *   /app0/userdata/usb_probe.log   one line per step, on disk before the next step runs
 *   /app0/env.txt                  USB_PROBE_SECONDS=n reads for n seconds instead of 15
 *
 * libSceUsbd follows libusb 1.0 without the context argument. Signatures: OpenOrbis's
 * include/orbis/Usbd.h and CTurt's PS4-SDK libPS4/source/usb.c; those of KernelDriverActive and of
 * Detach/AttachKernelDriver, which OpenOrbis leaves empty, are libusb's (not verified). The adapter's
 * protocol is the one in SDL's SDL_hidapi_gamecube.c.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <stdint.h>

/* Every libSceUsbd function the probe imports, weak: one that is not bound is null, not a crash */
#define USBD(X)                                                                                     \
    X(int32_t, Init, (void))                                                                        \
    X(void, Exit, (void))                                                                           \
    X(int64_t, GetDeviceList, (void ***list))                                                       \
    X(void, FreeDeviceList, (void **list, int32_t unref))                                           \
    X(int32_t, GetDeviceDescriptor, (void *device, uint8_t *descriptor))                            \
    X(uint8_t, GetBusNumber, (void *device))                                                        \
    X(uint8_t, GetDeviceAddress, (void *device))                                                    \
    X(int32_t, Open, (void *device, void **handle))                                                 \
    X(void *, OpenDeviceWithVidPid, (uint16_t vendor, uint16_t product))                            \
    X(void, Close, (void *handle))                                                                  \
    X(int32_t, KernelDriverActive, (void *handle, int32_t interface))                               \
    X(int32_t, DetachKernelDriver, (void *handle, int32_t interface))                               \
    X(int32_t, AttachKernelDriver, (void *handle, int32_t interface))                               \
    X(int32_t, ClaimInterface, (void *handle, int32_t interface))                                   \
    X(int32_t, ReleaseInterface, (void *handle, int32_t interface))                                 \
    X(int32_t, GetDescriptor,                                                                       \
      (void *handle, uint8_t type, uint8_t index, unsigned char *data, int32_t length))             \
    X(int32_t, ControlTransfer,                                                                     \
      (void *handle, uint8_t request_type, uint8_t request, uint16_t value, uint16_t index,         \
       unsigned char *data, uint16_t length, uint32_t timeout_ms))                                  \
    X(int32_t, InterruptTransfer,                                                                   \
      (void *handle, uint8_t endpoint, unsigned char *data, int32_t length, int32_t *transferred,   \
       uint32_t timeout_ms))

#ifdef USBD_STUB
/* The link-time stub the SDK does not have: only the names are used (usb_probe.sh) */
#define STUB(result, name, parameters) void sceUsbd##name(void) {}
USBD(STUB)
#else

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include <dev/usb/usb_ioctl.h>
#include <ps5platform/libc.h>

#define DECLARE(result, name, parameters) extern result sceUsbd##name parameters __attribute__((weak));
USBD(DECLARE)
#define MEMBER(result, name, parameters) result(*name) parameters;
static struct { USBD(MEMBER) } usbd;

int sceSysmoduleLoadModule(uint16_t id);
int sceSysmoduleIsLoaded(uint16_t id);
int sceKernelLoadStartModule(const char *path, size_t args, const void *argp, uint32_t flags,
                             const void *option, int *result);
int sceKernelDlsym(int handle, const char *symbol, void **address);
const char *sceKernelGetFsSandboxRandomWord(void);
int sceKernelSendNotificationRequest(int device, void *request, size_t size, int blocking);

#define SYSMODULE_USBD 0x00B7 /* OpenOrbis, include/orbis/_types/sysmodule.h */

static int log_fd = -1;
static const char *volatile current_step = "start";

__attribute__((format(printf, 1, 2))) static void say(const char *format, ...)
{
    char line[512];
    va_list arguments;
    va_start(arguments, format);
    int length = vsnprintf(line, sizeof line - 1, format, arguments);
    va_end(arguments);
    if (length > (int)sizeof line - 2)
        length = sizeof line - 2;
    line[length] = '\n';
    line[length + 1] = 0;
    if (log_fd >= 0) {
        (void)!write(log_fd, line, length + 1);
        fsync(log_fd);
    }
    printf("usb_probe: %s", line);
}

/* One step: its name is on disk before it runs, so a hang or a crash names it */
#define STEP(name) (current_step = (name), say("step %s", (name)), errno = 0)
static int result(const char *name, int code)
{
    const int error = errno;
    say("%s -> %d (0x%08x), errno %d (%s)", name, code, (unsigned)code, error, strerror(error));
    return code;
}

static void hex(const char *label, const unsigned char *data, int length)
{
    char text[3 * 64 + 1] = "";
    for (int i = 0; i < length && i < 64; ++i)
        snprintf(text + 3 * i, 4, "%02x ", data[i]);
    say("%s (%d bytes): %s", label, length, text);
}

static void notify(const char *message)
{
    static struct {
        char unused[45];
        char message[3075];
    } request;
    snprintf(request.message, sizeof request.message, "%s", message);
    sceKernelSendNotificationRequest(0, &request, sizeof request, 0);
}

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

/* ---------------------------------------------------------------- guards */

static sigjmp_buf guard;
static pthread_t main_thread;

static void on_fault(int number)
{
    if (!pthread_equal(pthread_self(), main_thread)) {
        signal(number, SIG_DFL);
        return;
    }
    siglongjmp(guard, number);
}

static void run(const char *name, void (*part)(void))
{
    const int number = sigsetjmp(guard, 1);
    if (number)
        say("%s: signal %d in step %s", name, number, current_step);
    else
        part();
}

static void *watchdog(void *seconds)
{
    sleep((unsigned)(uintptr_t)seconds);
    say("watchdog: still in step %s: leaving", current_step);
    notify("USB probe: travou, fechando");
    _exit(2);
}

/* ---------------------------------------------------------------- loading */

__attribute__((noinline)) static int bound(const char *when) /* noinline: the GOT is read again each time */
{
    int count = 0, total = 0;
    char missing[400] = "";
#define TAKE(result, name, parameters)                                                              \
    ++total;                                                                                        \
    if (!usbd.name)                                                                                 \
        usbd.name = &sceUsbd##name;                                                                 \
    if (usbd.name)                                                                                  \
        ++count;                                                                                    \
    else                                                                                            \
        strlcat(missing, " " #name, sizeof missing);
    USBD(TAKE)
    say("symbols %s: %d of %d%s%s", when, count, total, count < total ? ", missing:" : "", missing);
    return count;
}

/* Whatever the linked imports left null, asked for by name */
static void look_up(const char *how, int handle, void *library)
{
    int found = 0, asked = 0, last = 0;
#define LOOK(result_type, name, parameters)                                                         \
    if (!usbd.name) {                                                                               \
        void *address = NULL;                                                                       \
        ++asked;                                                                                    \
        if (library)                                                                                \
            address = dlsym(library, "sceUsbd" #name);                                              \
        else                                                                                        \
            last = sceKernelDlsym(handle, "sceUsbd" #name, &address);                               \
        if (address) {                                                                              \
            *(void **)&usbd.name = address;                                                         \
            ++found;                                                                                \
        }                                                                                           \
    }
    USBD(LOOK)
    if (asked)
        say("%s: found %d of %d, last answer 0x%08x", how, found, asked, (unsigned)last);
}

static void load_library(void)
{
    char sandbox_path[256] = "";
    bound("at start");

    STEP("sceSysmoduleIsLoaded(0x00B7)");
    result(current_step, sceSysmoduleIsLoaded(SYSMODULE_USBD));
    STEP("sceSysmoduleLoadModule(0x00B7)");
    result(current_step, sceSysmoduleLoadModule(SYSMODULE_USBD));
    bound("after sysmodule");

    STEP("sceKernelGetFsSandboxRandomWord");
    const char *word = sceKernelGetFsSandboxRandomWord();
    say("sandbox word: %s", word ? word : "(null)");
    if (word)
        snprintf(sandbox_path, sizeof sandbox_path, "/%s/common/lib/libSceUsbd.sprx", word);
    const char *const paths[] = {"libSceUsbd.sprx", sandbox_path, "/system/common/lib/libSceUsbd.sprx"};
    for (size_t i = 0; i < sizeof paths / sizeof *paths; ++i) {
        if (!*paths[i])
            continue;
        STEP("sceKernelLoadStartModule");
        say("path %s", paths[i]);
        int status = 0;
        const int handle = result(current_step, sceKernelLoadStartModule(paths[i], 0, NULL, 0, NULL, &status));
        bound("after that load");
        if (handle >= 0) {
            STEP("sceKernelDlsym");
            look_up(current_step, handle, NULL);
        }
    }
    STEP("dlopen(libSceUsbd.sprx)");
    void *library = dlopen("libSceUsbd.sprx", RTLD_LAZY);
    say("dlopen -> %s", library ? "handle" : "null");
    if (library)
        look_up("dlsym", 0, library);
}

/* ---------------------------------------------------------------- the adapter */

static void read_adapter(void *handle)
{
    unsigned char packet[64], last[4][3] = {{0}};
    unsigned char low[4][6], high[4][6];
    int packets = 0, others = 0, timeouts = 0, errors = 0, lines = 0, transferred = 0;
    const char *setting = getenv("USB_PROBE_SECONDS");
    const int seconds = setting && atoi(setting) > 0 ? atoi(setting) : 15;
    memset(low, 0xff, sizeof low);
    memset(high, 0, sizeof high);

    say("GET READY: in 5 s, press buttons and move sticks and triggers for %d s", seconds);
    notify("USB probe: em 5 s, aperte os botoes e mexa os analogicos do controle de GameCube");
    sleep(5);
    notify("USB probe: LENDO AGORA, mexa no controle");

    STEP("interrupt out 0x02: 0x13");
    unsigned char start = 0x13;
    result(current_step, usbd.InterruptTransfer(handle, 0x02, &start, 1, &transferred, 1000));
    say("wrote %d byte", transferred);

    STEP("interrupt in 0x81");
    const double begin = now();
    double elapsed = 0;
    while (elapsed < seconds && errors < 200) {
        transferred = 0;
        const int code = usbd.InterruptTransfer(handle, 0x81, packet, 37, &transferred, 100);
        elapsed = now() - begin;
        if (code != 0) {
            /* libusb's -7, or Sony's 0x802400xx form of it */
            if (code == -7 || (uint32_t)code == 0x80240007u)
                ++timeouts;
            else if (errors++ < 5)
                say("read error at %.2f s: %d (0x%08x), %d bytes", elapsed, code, (unsigned)code, transferred);
            if (code != -7 && (uint32_t)code != 0x80240007u)
                usleep(10000);
            continue;
        }
        if (transferred != 37 || packet[0] != 0x21) {
            if (others++ < 5)
                hex("unexpected packet", packet, transferred);
            continue;
        }
        if (!packets++)
            hex("first packet", packet, transferred);
        for (int port = 0; port < 4; ++port) {
            const unsigned char *slot = packet + 1 + 9 * port; /* state, 2 of buttons, 6 axes */
            const int first = packets == 1, state = slot[0] != last[port][0];
            const int buttons = slot[1] != last[port][1] || slot[2] != last[port][2];
            if ((first || state || buttons) && lines < 200) {
                ++lines;
                say("t=%.2f port %d: state 0x%02x buttons 0x%02x 0x%02x axes %d %d %d %d %d %d", elapsed,
                    port + 1, slot[0], slot[1], slot[2], slot[3], slot[4], slot[5], slot[6], slot[7], slot[8]);
            }
            memcpy(last[port], slot, 3);
            if (slot[0] & 0x30)
                for (int axis = 0; axis < 6; ++axis) {
                    if (slot[3 + axis] < low[port][axis])
                        low[port][axis] = slot[3 + axis];
                    if (slot[3 + axis] > high[port][axis])
                        high[port][axis] = slot[3 + axis];
                }
        }
    }
    say("read %.2f s: %d packets (%.1f per s), %d other, %d timeouts, %d errors", elapsed, packets,
        elapsed > 0 ? packets / elapsed : 0, others, timeouts, errors);
    static const char *const axes[] = {"stick x", "stick y", "c x", "c y", "L", "R"};
    for (int port = 0; port < 4; ++port) {
        const int present = last[port][0] & 0x30;
        say("port %d: last state 0x%02x (%s)", port + 1, last[port][0],
            present == 0x10 ? "wired controller" : present == 0x20 ? "wireless controller" : "empty");
        for (int axis = 0; axis < 6 && high[port][axis] >= low[port][axis]; ++axis)
            say("port %d %s: %d to %d", port + 1, axes[axis], low[port][axis], high[port][axis]);
    }
    say("RESULT: %s", packets ? "the adapter answers a title" : "open, but no packet of 37 bytes");
}

static void use_adapter(void *handle)
{
    int detached = 0, code;
    if (usbd.GetDescriptor) {
        unsigned char config[64];
        STEP("sceUsbdGetDescriptor(config)");
        code = result(current_step, usbd.GetDescriptor(handle, 2, 0, config, sizeof config));
        if (code > 0)
            hex("config descriptor", config, code);
    }
    if (usbd.KernelDriverActive) {
        STEP("sceUsbdKernelDriverActive(0)");
        if (result(current_step, usbd.KernelDriverActive(handle, 0)) == 1 && usbd.DetachKernelDriver) {
            STEP("sceUsbdDetachKernelDriver(0)");
            detached = result(current_step, usbd.DetachKernelDriver(handle, 0)) == 0;
        }
    }
    STEP("sceUsbdClaimInterface(0)");
    code = result(current_step, usbd.ClaimInterface(handle, 0));
    if (code != 0 && !detached && usbd.DetachKernelDriver) {
        STEP("sceUsbdDetachKernelDriver(0)");
        detached = result(current_step, usbd.DetachKernelDriver(handle, 0)) == 0;
        STEP("sceUsbdClaimInterface(0), again");
        code = result(current_step, usbd.ClaimInterface(handle, 0));
    }
    /* The read is tried even when the claim is refused: its own error is worth having */
    if (usbd.ControlTransfer) {
        /* What SDL sends first, for the adapters of other makers */
        STEP("control 0x21 11 (as SDL)");
        result(current_step, usbd.ControlTransfer(handle, 0x21, 11, 0x0001, 0, NULL, 0, 1000));
    }
    read_adapter(handle);
    if (code == 0 && usbd.ReleaseInterface) {
        STEP("sceUsbdReleaseInterface(0)");
        result(current_step, usbd.ReleaseInterface(handle, 0));
    }
    if (detached && usbd.AttachKernelDriver) {
        STEP("sceUsbdAttachKernelDriver(0)");
        result(current_step, usbd.AttachKernelDriver(handle, 0));
    }
}

static void probe_usbd(void)
{
    load_library();
    if (!usbd.Init || !usbd.Close || !usbd.ClaimInterface || !usbd.InterruptTransfer
        || !(usbd.OpenDeviceWithVidPid || (usbd.Open && usbd.GetDeviceList && usbd.GetDeviceDescriptor))) {
        say("RESULT: libSceUsbd is not usable: the functions needed are not there");
        return;
    }
    STEP("sceUsbdInit");
    if (result(current_step, usbd.Init()) != 0) {
        say("RESULT: sceUsbdInit failed");
        return;
    }
    void **list = NULL, *handle = NULL, *adapter = NULL;
    if (usbd.GetDeviceList && usbd.GetDeviceDescriptor) {
        STEP("sceUsbdGetDeviceList");
        const int count = result(current_step, (int)usbd.GetDeviceList(&list));
        for (int i = 0; list && i < count; ++i) {
            uint8_t descriptor[32] = {0}; /* the 18 bytes of the USB device descriptor */
            STEP("sceUsbdGetDeviceDescriptor");
            const int code = usbd.GetDeviceDescriptor(list[i], descriptor);
            const unsigned vendor = descriptor[8] | descriptor[9] << 8;
            const unsigned product = descriptor[10] | descriptor[11] << 8;
            say("device %d: code %d, %04x:%04x class %u/%u/%u, bus %d address %d%s", i, code, vendor, product,
                descriptor[4], descriptor[5], descriptor[6], usbd.GetBusNumber ? usbd.GetBusNumber(list[i]) : -1,
                usbd.GetDeviceAddress ? usbd.GetDeviceAddress(list[i]) : -1,
                vendor == 0x057e && product == 0x0337 ? " <- the GameCube adapter"
                : vendor == 0x0079                    ? " <- an adapter in PC mode?"
                                                      : "");
            if (code == 0 && vendor == 0x057e && product == 0x0337)
                adapter = list[i];
        }
    }
    if (adapter && usbd.Open) {
        STEP("sceUsbdOpen");
        if (result(current_step, usbd.Open(adapter, &handle)) != 0)
            handle = NULL;
    }
    if (!handle && usbd.OpenDeviceWithVidPid) {
        STEP("sceUsbdOpenDeviceWithVidPid(057e:0337)");
        handle = usbd.OpenDeviceWithVidPid(0x057e, 0x0337);
        say("-> %s, errno %d", handle ? "handle" : "null", errno);
    }
    if (handle) {
        use_adapter(handle);
        STEP("sceUsbdClose");
        usbd.Close(handle);
    } else {
        say("RESULT: %s", adapter ? "the adapter is listed but does not open" : "no 057e:0337 to open");
    }
    if (list && usbd.FreeDeviceList) {
        STEP("sceUsbdFreeDeviceList");
        usbd.FreeDeviceList(list, 1);
    }
    if (usbd.Exit) {
        STEP("sceUsbdExit");
        usbd.Exit();
    }
}

/* ---------------------------------------------------------------- FreeBSD's nodes */

static void try_node(const char *path)
{
    STEP("open");
    say("node %s", path);
    int fd = open(path, O_RDWR);
    result("open read-write", fd);
    if (fd < 0) {
        errno = 0;
        fd = open(path, O_RDONLY);
        result("open read-only", fd);
    }
    if (fd < 0)
        return;
    struct usb_device_info info;
    memset(&info, 0, sizeof info);
    errno = 0;
    if (result("ioctl USB_GET_DEVICEINFO", ioctl(fd, USB_GET_DEVICEINFO, &info)) == 0)
        say("%s is %04x:%04x class %u", path, info.udi_vendorNo, info.udi_productNo, info.udi_class);
    close(fd);
}

/* Lists a folder; with TRY, opens what looks like USB */
static void list_folder(const char *folder, int try)
{
    STEP("ps5_opendir");
    say("folder %s", folder);
    DIR *directory = ps5_opendir(folder);
    if (!directory) {
        result("ps5_opendir", -1);
        return;
    }
    int entries = 0, tried = 0;
    for (struct dirent *entry; (entry = ps5_readdir(directory)); ++entries) {
        const char *name = entry->d_name;
        if (*name == '.' || (!strstr(name, "usb") && !strstr(name, "Usb") && !strstr(name, "ugen")
                             && !strstr(name, "hid") && !strstr(name, "Hid")))
            continue;
        say("%s/%s", folder, name);
        char path[512];
        snprintf(path, sizeof path, "%s/%s", folder, name);
        /* a folder opens read-only and refuses the ioctl: harmless */
        if (try && tried++ < 20)
            try_node(path);
    }
    ps5_closedir(directory);
    say("folder %s: %d entries", folder, entries);
}

static void probe_nodes(void)
{
    list_folder("/dev", 1);
    list_folder("/dev/usb", 1);
    try_node("/dev/usbctl");
    try_node("/dev/ugen0.1");
    const char *word = sceKernelGetFsSandboxRandomWord();
    if (word) {
        char folder[256];
        snprintf(folder, sizeof folder, "/%s/common/lib", word);
        list_folder(folder, 0);
    }
}

int main(void)
{
    log_fd = open("/app0/userdata/usb_probe.log", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    say("usb probe, task 4.12; log %s", log_fd >= 0 ? "open" : strerror(errno));
    main_thread = pthread_self();
    struct sigaction action;
    memset(&action, 0, sizeof action);
    action.sa_handler = on_fault;
    static const int faults[] = {SIGSEGV, SIGBUS, SIGILL, SIGSYS, SIGTRAP, SIGFPE, SIGABRT};
    for (size_t i = 0; i < sizeof faults / sizeof *faults; ++i)
        sigaction(faults[i], &action, NULL);
    pthread_t thread;
    const char *setting = getenv("USB_PROBE_SECONDS");
    const int limit = 90 + (setting ? atoi(setting) : 0);
    pthread_create(&thread, NULL, watchdog, (void *)(uintptr_t)limit);

    run("libSceUsbd", probe_usbd);
    run("usb nodes", probe_nodes);

    say("done");
    notify("USB probe: terminou");
    if (log_fd >= 0)
        close(log_fd);
    return 0;
}
#endif
