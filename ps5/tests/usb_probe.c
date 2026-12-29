/*
 * Probe (task 4.12, step a): can a title talk to Nintendo's GameCube adapter (WUP-028, 057e:0337)?
 * No game, no driver: it says what each step answered and leaves. Built by usb_probe.sh.
 *
 *   /app0/userdata/usb_probe.log   one line per step, on disk before the next step runs
 *   /app0/env.txt                  USB_PROBE_SECONDS=n reads for n seconds instead of 15
 *
 * Two ways in, one after the other:
 *   B  FreeBSD's USB nodes, without libSceUsbd: the endpoint nodes (/dev/usb/B.D.E), then the
 *      USB_FS_* ioctls in the order of FreeBSD's libusb20 (lib/libusb/libusb20_ugen20.c,
 *      Copyright (c) 2008 Hans Petter Selasky, BSD 2-clause).
 *   A  libSceUsbd: linked imports (NO_IMPORT leaves them out, for a console that will not start a
 *      title with them), and the loaded module's symbol table in memory, matched by NID.
 * Only 057e:0337 is claimed, written to or read from: of another device, the descriptor at most.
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

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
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

#include "nids.h" /* the NIDs of USBD's names, in its order (usb_probe.sh) */

#ifndef NO_IMPORT
/* Strong: the console's loader left the same names null when they were weak */
#define DECLARE(result, name, parameters) extern result sceUsbd##name parameters;
USBD(DECLARE)
#endif
#define MEMBER(result, name, parameters) result(*name) parameters;
static struct { USBD(MEMBER) } usbd;

/* The console's, as OpenOrbis declares them (include/orbis/libkernel.h, _types/kernel.h) */
struct module_info {
    size_t size;
    char name[256];
    struct {
        uint8_t *address;
        uint32_t size;
        int32_t protection;
    } segments[4];
    uint32_t segment_count;
    uint8_t fingerprint[20];
};
struct region {
    uint8_t *start, *end;
    int64_t offset;
    int32_t protection, memory_type;
    uint8_t flags;
    char name[32];
};
int sceSysmoduleLoadModule(uint16_t id);
int sceKernelLoadStartModule(const char *path, size_t args, const void *argp, uint32_t flags,
                             const void *option, int *result);
int sceKernelGetModuleList(int *handles, size_t max, size_t *count);
int sceKernelGetModuleInfo(int handle, struct module_info *info);
int sceKernelVirtualQuery(const void *address, int flags, struct region *info, size_t size);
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

/* run(), for a part inside another: its faults end it, not the outer one */
static void run_part(const char *name, void (*part)(int), int argument)
{
    static sigjmp_buf outer;
    memcpy(outer, guard, sizeof guard);
    const int number = sigsetjmp(guard, 1);
    if (number)
        say("%s: signal %d in step %s", name, number, current_step);
    else
        part(argument);
    memcpy(guard, outer, sizeof guard);
}

static void *watchdog(void *seconds)
{
    sleep((unsigned)(uintptr_t)seconds);
    say("watchdog: still in step %s: leaving", current_step);
    notify("USB probe: travou, fechando");
    _exit(2);
}

/* ---------------------------------------------------------------- the adapter's reports */

static int read_seconds(void)
{
    const char *setting = getenv("USB_PROBE_SECONDS");
    return setting && atoi(setting) > 0 ? atoi(setting) : 15;
}

static void get_ready(const char *how)
{
    char message[160];
    say("GET READY (%s): in 5 s, press buttons and move sticks and triggers for %d s", how, read_seconds());
    snprintf(message, sizeof message,
             "USB probe (%s): em 5 s, aperte os botoes e mexa os analogicos do controle de GameCube", how);
    notify(message);
    sleep(5);
    snprintf(message, sizeof message, "USB probe (%s): LENDO AGORA, mexa no controle", how);
    notify(message);
}

/* Reads reports for the set time through READ_ONE: bytes, 0 for nothing yet, -1 for an error it said */
static int read_reports(const char *how, int (*read_one)(void *, unsigned char *), void *context)
{
    unsigned char packet[64], last[4][3] = {{0}};
    unsigned char low[4][6], high[4][6];
    int packets = 0, others = 0, errors = 0, lines = 0;
    const int seconds = read_seconds();
    memset(low, 0xff, sizeof low);
    memset(high, 0, sizeof high);

    STEP("read reports");
    const double begin = now();
    double elapsed = 0;
    while (elapsed < seconds && errors < 200) {
        const int transferred = read_one(context, packet);
        elapsed = now() - begin;
        if (transferred < 0) {
            ++errors;
            usleep(10000);
        }
        if (transferred <= 0)
            continue;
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
    say("read %.2f s: %d packets (%.1f per s), %d other, %d errors", elapsed, packets,
        elapsed > 0 ? packets / elapsed : 0, others, errors);
    static const char *const axes[] = {"stick x", "stick y", "c x", "c y", "L", "R"};
    for (int port = 0; port < 4 && packets; ++port) {
        const int present = last[port][0] & 0x30;
        say("port %d: last state 0x%02x (%s)", port + 1, last[port][0],
            present == 0x10 ? "wired controller" : present == 0x20 ? "wireless controller" : "empty");
        for (int axis = 0; axis < 6 && high[port][axis] >= low[port][axis]; ++axis)
            say("port %d %s: %d to %d", port + 1, axes[axis], low[port][axis], high[port][axis]);
    }
    say("RESULT (%s): %s", how, packets ? "the adapter answers a title" : "no packet of 37 bytes");
    return packets;
}

/* ---------------------------------------------------------------- B: FreeBSD's nodes */

/* An ioctl whose failure is a line in the log */
static int control(const char *name, int fd, unsigned long command, void *argument)
{
    STEP(name);
    return result(name, ioctl(fd, command, argument));
}

static int node_read(void *context, unsigned char *packet)
{
    static int said;
    struct pollfd wait = {.fd = *(int *)context, .events = POLLIN};
    int code = poll(&wait, 1, 100);
    if (code == 0)
        return 0;
    if (code > 0)
        code = (int)read(wait.fd, packet, 37);
    if (code >= 0 || errno == EAGAIN)
        return code > 0 ? code : 0;
    if (said++ < 5)
        result("read", code);
    return -1;
}

static int read_by_endpoint_nodes(int bus, int device)
{
    char path[64];
    int packets = 0;
    snprintf(path, sizeof path, "/dev/usb/%d.%d.2", bus, device);
    STEP("open OUT endpoint node");
    say("node %s", path);
    const int out = result("open write-only", open(path, O_WRONLY | O_NONBLOCK));
    snprintf(path, sizeof path, "/dev/usb/%d.%d.1", bus, device);
    STEP("open IN endpoint node");
    say("node %s", path);
    int in = result("open read-only", open(path, O_RDONLY | O_NONBLOCK));
    if (in >= 0) {
        int one = 1;
        control("ioctl USB_SET_RX_SHORT_XFER", in, USB_SET_RX_SHORT_XFER, &one);
        get_ready("endpoint nodes");
        if (out >= 0) {
            const unsigned char start = 0x13;
            STEP("write 0x13");
            result("write", (int)write(out, &start, 1));
        }
        packets = read_reports("endpoint nodes", node_read, &in);
        close(in);
    }
    if (out >= 0)
        close(out);
    return packets;
}

/* USB_FS_*: endpoint 0 of ours is IN 0x81, endpoint 1 is OUT 0x02 */
static struct {
    int fd;
    struct usb_fs_endpoint endpoint[2];
    void *buffer[2];
    uint32_t length[2];
    unsigned char data[2][64];
    int pending[2];
} fs;

static int fs_start(int index, uint32_t length, uint16_t timeout_ms)
{
    struct usb_fs_start start = {.ep_index = index};
    fs.length[index] = length;
    fs.endpoint[index].nFrames = 1;
    fs.endpoint[index].flags = USB_FS_FLAG_SINGLE_SHORT_OK | USB_FS_FLAG_MULTI_SHORT_OK;
    fs.endpoint[index].timeout = timeout_ms;
    const int code = ioctl(fs.fd, USB_FS_START, &start);
    fs.pending[index] = code == 0;
    return code;
}

/* Waits up to TIMEOUT_MS for a transfer to end: its index, -1 for none, -2 for a refused ioctl */
static int fs_complete(int timeout_ms)
{
    for (int waited = 0;; ++waited) {
        struct usb_fs_complete done = {0};
        if (ioctl(fs.fd, USB_FS_COMPLETE, &done) == 0) {
            fs.pending[done.ep_index & 1] = 0;
            return done.ep_index & 1;
        }
        if (errno != EBUSY)
            return -2;
        if (waited >= timeout_ms)
            return -1;
        usleep(1000);
    }
}

static int fs_read(void *context, unsigned char *packet)
{
    static int said;
    (void)context;
    if (!fs.pending[0] && fs_start(0, 37, 100) != 0) {
        if (said++ < 5)
            result("ioctl USB_FS_START", -1);
        return -1;
    }
    const int index = fs_complete(200);
    if (index == -2) {
        if (said++ < 5)
            result("ioctl USB_FS_COMPLETE", -1);
        return -1;
    }
    if (index != 0)
        return 0;
    if (fs.endpoint[0].status != 0) {
        /* usb_error_t; a transfer that only timed out ends up here too */
        if (said++ < 5)
            say("IN transfer: status %d", fs.endpoint[0].status);
        return -1;
    }
    const uint32_t length = fs.length[0] > 37 ? 37 : fs.length[0];
    memcpy(packet, fs.data[0], length);
    return (int)length;
}

static void read_by_usb_fs(int fd)
{
    memset(&fs, 0, sizeof fs);
    fs.fd = fd;
    for (int i = 0; i < 2; ++i) {
        fs.buffer[i] = fs.data[i];
        fs.endpoint[i].ppBuffer = &fs.buffer[i];
        fs.endpoint[i].pLength = &fs.length[i];
    }
    struct usb_fs_init init = {.pEndpoints = fs.endpoint, .ep_index_max = 2};
    if (control("ioctl USB_FS_INIT", fd, USB_FS_INIT, &init) != 0)
        return;
    int opened = 0;
    for (int i = 0; i < 2; ++i) {
        struct usb_fs_open open_it = {.max_bufsize = 64, .max_frames = 1, .ep_index = i, .ep_no = i ? 0x02 : 0x81};
        if (control(i ? "ioctl USB_FS_OPEN(0x02)" : "ioctl USB_FS_OPEN(0x81)", fd, USB_FS_OPEN, &open_it) == 0) {
            say("max packet %u", open_it.max_packet_length);
            opened |= 1 << i;
        }
    }
    if (opened & 1) {
        get_ready("USB_FS");
        if (opened & 2) {
            fs.data[1][0] = 0x13;
            STEP("USB_FS_START 0x13");
            result("ioctl USB_FS_START", fs_start(1, 1, 1000));
            const int index = fs_complete(1500);
            say("OUT transfer: completed %d, status %d, %u bytes", index, fs.endpoint[1].status, fs.length[1]);
        }
        read_reports("USB_FS", fs_read, NULL);
    }
    for (int i = 0; i < 2; ++i)
        if (fs.pending[i]) {
            struct usb_fs_stop stop = {.ep_index = i};
            ioctl(fd, USB_FS_STOP, &stop);
        }
    for (int i = 0; i < 2; ++i)
        if (opened & (1 << i)) {
            struct usb_fs_close closing = {.ep_index = i};
            control("ioctl USB_FS_CLOSE", fd, USB_FS_CLOSE, &closing);
        }
    struct usb_fs_uninit uninit = {0};
    control("ioctl USB_FS_UNINIT", fd, USB_FS_UNINIT, &uninit);
}

/* The size of usb_device_info is part of USB_GET_DEVICEINFO's number: 368 bytes in FreeBSD 9 to 12.
 * The console refused that one, so every size is asked until one is not ENOTTY. A read. */
static int find_device_info(int fd, unsigned *vendor, unsigned *product)
{
    static unsigned char info[2048];
    STEP("USB_GET_DEVICEINFO of every size");
    int answers = 0, filled = 0;
    for (unsigned size = 16; size <= 1024 && answers < 4; size += 2) {
        errno = 0;
        const int code = ioctl(fd, _IOC(IOC_OUT, 'U', 112, size), info);
        if (code == 0 || errno != ENOTTY) {
            ++answers;
            say("size %u: %d, errno %d, %04x:%04x", size, code, errno, info[2] | info[3] << 8,
                info[0] | info[1] << 8);
        }
        if (code == 0 && !filled++) {
            *product = info[0] | info[1] << 8;
            *vendor = info[2] | info[3] << 8;
        }
    }
    say("sizes answered: %d", answers);
    return filled != 0;
}

/* A device's ids, by the descriptor ioctl, a GET_DESCRIPTOR request or the device info: all reads */
static int identify(int fd, unsigned *vendor, unsigned *product)
{
    struct usb_device_descriptor descriptor;
    memset(&descriptor, 0, sizeof descriptor);
    int code = control("ioctl USB_GET_DEVICE_DESC", fd, USB_GET_DEVICE_DESC, &descriptor);
    if (code != 0) {
        struct usb_ctl_request request;
        memset(&request, 0, sizeof request);
        request.ucr_data = &descriptor;
        request.ucr_request.bmRequestType = UT_READ_DEVICE;
        request.ucr_request.bRequest = UR_GET_DESCRIPTOR;
        USETW2(request.ucr_request.wValue, UDESC_DEVICE, 0);
        USETW(request.ucr_request.wLength, sizeof descriptor);
        code = control("ioctl USB_DO_REQUEST(GET_DESCRIPTOR)", fd, USB_DO_REQUEST, &request);
    }
    if (code != 0)
        return find_device_info(fd, vendor, product);
    *vendor = UGETW(descriptor.idVendor);
    *product = UGETW(descriptor.idProduct);
    say("class %u/%u/%u", descriptor.bDeviceClass, descriptor.bDeviceSubClass, descriptor.bDeviceProtocol);
    return 1;
}

static void talk_to_adapter(const char *path, int bus, int device)
{
    STEP("open the adapter");
    say("node %s", path);
    const int fd = result("open read-write", open(path, O_RDWR));
    if (fd < 0)
        return;
    unsigned vendor, product;
    find_device_info(fd, &vendor, &product);

    unsigned char data[64] = {0};
    struct usb_gen_descriptor descriptor = {.ugd_data = data, .ugd_maxlen = sizeof data};
    if (control("ioctl USB_GET_FULL_DESC", fd, USB_GET_FULL_DESC, &descriptor) == 0)
        hex("config descriptor", data, descriptor.ugd_actlen);
    int number = 0;
    if (control("ioctl USB_GET_CONFIG", fd, USB_GET_CONFIG, &number) == 0)
        say("current configuration index %d", number);
    memset(data, 0, sizeof data);
    descriptor.ugd_maxlen = sizeof data - 1;
    descriptor.ugd_iface_index = 0;
    if (control("ioctl USB_GET_IFACE_DRIVER(0)", fd, USB_GET_IFACE_DRIVER, &descriptor) == 0)
        say("interface 0 driver: %s", (const char *)data);
    int interface = 0;
    control("ioctl USB_IFACE_DRIVER_ACTIVE(0)", fd, USB_IFACE_DRIVER_ACTIVE, &interface);
    control("ioctl USB_IFACE_DRIVER_DETACH(0)", fd, USB_IFACE_DRIVER_DETACH, &interface);
    const int claimed = control("ioctl USB_CLAIM_INTERFACE(0)", fd, USB_CLAIM_INTERFACE, &interface) == 0;

    if (!read_by_endpoint_nodes(bus, device))
        read_by_usb_fs(fd);

    if (claimed)
        control("ioctl USB_RELEASE_INTERFACE(0)", fd, USB_RELEASE_INTERFACE, &interface);
    close(fd);
}

static void probe_nodes(void)
{
    char adapter[64] = "", names[64][32];
    int adapter_bus = 0, adapter_device = 0, count = 0;

    for (int pass = 0; pass < 2; ++pass) {
        const char *folder = pass ? "/dev" : "/dev/usb";
        STEP("ps5_opendir");
        say("folder %s", folder);
        DIR *directory = ps5_opendir(folder);
        if (!directory) {
            result("ps5_opendir", -1);
            continue;
        }
        char line[400] = "";
        for (struct dirent *entry; (entry = ps5_readdir(directory));) {
            if (*entry->d_name == '.' || (pass && strncmp(entry->d_name, "ugen", 4)))
                continue;
            strlcat(line, " ", sizeof line);
            strlcat(line, entry->d_name, sizeof line);
            if (pass && count < 64)
                strlcpy(names[count++], entry->d_name, sizeof names[0]);
        }
        ps5_closedir(directory);
        say("%s:%s", folder, line);
    }

    for (int i = 0; i < count; ++i) {
        char path[64];
        int bus = 0, device = 0;
        if (sscanf(names[i], "ugen%d.%d", &bus, &device) != 2)
            continue;
        snprintf(path, sizeof path, "/dev/%s", names[i]);
        STEP("read a descriptor");
        say("node %s", path);
        const int fd = result("open read-only", open(path, O_RDONLY));
        if (fd < 0)
            continue;
        uint32_t plugtime = 0;
        control("ioctl USB_GET_PLUGTIME", fd, USB_GET_PLUGTIME, &plugtime);
        unsigned vendor = 0, product = 0;
        if (identify(fd, &vendor, &product)) {
            say("%s is %04x:%04x%s", path, vendor, product,
                vendor == 0x057e && product == 0x0337 ? " <- the GameCube adapter"
                : vendor == 0x0079                    ? " <- an adapter in PC mode?"
                                                      : "");
            if (vendor == 0x057e && product == 0x0337) {
                strlcpy(adapter, path, sizeof adapter);
                adapter_bus = bus;
                adapter_device = device;
            }
        }
        close(fd);
    }
    if (*adapter)
        talk_to_adapter(adapter, adapter_bus, adapter_device);
    else
        say("RESULT (nodes): no 057e:0337 among the nodes");
}

/* ---------------------------------------------------------------- A: libSceUsbd */

#define COUNT(result, name, parameters) +1
enum { USBD_COUNT = 0 USBD(COUNT) };
_Static_assert(sizeof usbd_nids / sizeof *usbd_nids == USBD_COUNT, "nids.h does not match USBD");

static void **const usbd_slot[] = {
#define SLOT(result, name, parameters) (void **)&usbd.name,
    USBD(SLOT)};
static const char *const usbd_name[] = {
#define NAME(result, name, parameters) #name,
    USBD(NAME)};

static int bound(const char *when)
{
    int count = 0;
    char missing[400] = "";
    for (int i = 0; i < USBD_COUNT; ++i)
        if (*usbd_slot[i])
            ++count;
        else {
            strlcat(missing, " ", sizeof missing);
            strlcat(missing, usbd_name[i], sizeof missing);
        }
    say("symbols %s: %d of %d%s%s", when, count, USBD_COUNT, count < USBD_COUNT ? ", missing:" : "", missing);
    return count;
}

/* What the loader has put in the GOT by now */
__attribute__((noinline)) static void take_imports(const char *when)
{
#ifndef NO_IMPORT
    /* volatile: the compiler takes a strong symbol's address for never null */
#define TAKE(result, name, parameters)                                                              \
    {                                                                                               \
        void *volatile address = (void *)&sceUsbd##name;                                            \
        if (address)                                                                                \
            *(void **)&usbd.name = address;                                                         \
    }
    USBD(TAKE)
#endif
    bound(when);
}

enum { PAGE = 0x4000, IMAGE_LIMIT = 8 << 20 };

/* A page at a time: execute-only and unmapped pages fault, and stay zero in the copy */
static int copy_readable(uint8_t *image, const uint8_t *base, size_t size)
{
    static sigjmp_buf outer;
    volatile int copied = 0;
    memcpy(outer, guard, sizeof guard);
    for (volatile size_t at = 0; at < size; at += PAGE)
        if (!sigsetjmp(guard, 1)) {
            memcpy(image + at, base + at, PAGE);
            ++copied;
        }
    memcpy(guard, outer, sizeof guard);
    return copied;
}

struct symbol {
    uint32_t name;
    uint8_t info, other;
    uint16_t section;
    uint64_t value, size;
};

static size_t find_nid(const uint8_t *image, size_t size, const char *nid)
{
    for (size_t at = 0; at + 12 < size; ++at)
        if (image[at] == (uint8_t)nid[0] && !memcmp(image + at, nid, 11) && (image[at + 11] == '#' || !image[at + 11]))
            return at;
    return 0;
}

static int exported_function(const struct symbol *symbol)
{
    const int binding = symbol->info >> 4;
    return (symbol->info & 15) == 2 && (binding == 1 || binding == 2) && symbol->section && symbol->value;
}

/* The symbol table, wherever it is in the copy: an entry that names one NID's string gives the
 * string table's start, which must then make its neighbours name the others. */
static void match_symbols(const uint8_t *image, size_t size, uint8_t *base)
{
    size_t text[USBD_COUNT];
    int strings = 0, first = -1;
    STEP("look for NID strings");
    for (int i = 0; i < USBD_COUNT; ++i)
        if ((text[i] = find_nid(image, size, usbd_nids[i]))) {
            ++strings;
            if (first < 0)
                first = i;
        }
    say("NID strings in memory: %d of %d", strings, USBD_COUNT);
    if (strings < 2)
        return;

    STEP("look for the symbol table");
    size_t best_table = 0, best_at = 0;
    int best = 1;
    for (size_t at = 0; at + sizeof(struct symbol) <= size; at += 8) {
        struct symbol candidate;
        memcpy(&candidate, image + at, sizeof candidate);
        if (!exported_function(&candidate) || candidate.name > text[first])
            continue;
        const size_t table = text[first] - candidate.name;
        const size_t window = 512 * sizeof candidate;
        int matches = 0;
        for (size_t other = at >= window ? at - window : at % sizeof candidate;
             other + sizeof candidate <= size && other < at + window; other += sizeof candidate) {
            struct symbol symbol;
            memcpy(&symbol, image + other, sizeof symbol);
            if (!exported_function(&symbol))
                continue;
            for (int i = 0; i < USBD_COUNT; ++i)
                matches += text[i] && text[i] == table + symbol.name;
        }
        if (matches > best) {
            best = matches;
            best_table = table;
            best_at = at;
        }
    }
    if (!best_table && best == 1) {
        say("no symbol table found");
        return;
    }
    say("symbol table near +0x%zx, strings at +0x%zx: %d names", best_at, best_table, best);
    const size_t window = 512 * sizeof(struct symbol);
    for (size_t at = best_at >= window ? best_at - window : best_at % sizeof(struct symbol);
         at + sizeof(struct symbol) <= size && at < best_at + window; at += sizeof(struct symbol)) {
        struct symbol symbol;
        memcpy(&symbol, image + at, sizeof symbol);
        for (int i = 0; exported_function(&symbol) && i < USBD_COUNT; ++i)
            if (text[i] && text[i] == best_table + symbol.name && symbol.value < size && !*usbd_slot[i]) {
                *usbd_slot[i] = base + symbol.value;
                say("sceUsbd%s at +0x%llx", usbd_name[i], (unsigned long long)symbol.value);
            }
    }
    bound("after the symbol table");
}

static void search_module(int handle)
{
    static int handles[512];
    static struct module_info info;
    size_t count = 0;
    STEP("sceKernelGetModuleList");
    result(current_step, sceKernelGetModuleList(handles, 512, &count));
    say("%zu modules", count);
    for (size_t i = 0; i < count && i < 512; ++i) {
        memset(&info, 0, sizeof info);
        info.size = sizeof info;
        if (sceKernelGetModuleInfo(handles[i], &info) == 0 && strstr(info.name, "Usbd"))
            handle = handles[i];
    }
    memset(&info, 0, sizeof info);
    info.size = sizeof info;
    STEP("sceKernelGetModuleInfo");
    if (handle < 0 || result(current_step, sceKernelGetModuleInfo(handle, &info)) != 0)
        return;
    say("module %d is %.64s, %u segments", handle, info.name, info.segment_count);
    uint8_t *base = NULL;
    size_t end = 0;
    for (unsigned i = 0; i < info.segment_count && i < 4; ++i) {
        say("segment %u: %p size 0x%x protection %d", i, (void *)info.segments[i].address,
            info.segments[i].size, info.segments[i].protection);
        if (!base || info.segments[i].address < base)
            base = info.segments[i].address;
    }
    if (!base)
        return;
    for (unsigned i = 0; i < info.segment_count && i < 4; ++i) {
        const size_t top = (size_t)(info.segments[i].address - base) + info.segments[i].size;
        if (top > end)
            end = top;
    }
    /* The dynamic tables may sit in a mapping of their own after the segments: list what is there */
    STEP("sceKernelVirtualQuery");
    const uint8_t *at = base;
    for (int i = 0; i < 12; ++i) {
        struct region region;
        memset(&region, 0, sizeof region);
        const int code = sceKernelVirtualQuery(at, 1, &region, sizeof region);
        if (code != 0) {
            say("query %p -> 0x%08x", (const void *)at, (unsigned)code);
            break;
        }
        if (region.start >= base + IMAGE_LIMIT || region.end <= at)
            break;
        say("region %p to %p protection %d %.32s", (void *)region.start, (void *)region.end, region.protection,
            region.name);
        if (region.start < base + end + 4 * PAGE && (size_t)(region.end - base) > end)
            end = (size_t)(region.end - base);
        at = region.end;
    }
    if (end > IMAGE_LIMIT)
        end = IMAGE_LIMIT;
    end = (end + PAGE - 1) & ~(size_t)(PAGE - 1);
    uint8_t *image = calloc(1, end);
    if (!image)
        return;
    STEP("copy the module");
    say("%d of %zu pages readable from %p", copy_readable(image, base, end), end / PAGE, (void *)base);
    match_symbols(image, end, base);
    free(image);
}

static int usbd_read(void *context, unsigned char *packet)
{
    static int said;
    int32_t transferred = 0;
    const int code = usbd.InterruptTransfer(context, 0x81, packet, 37, &transferred, 100);
    if (code == 0)
        return transferred;
    /* libusb's -7 is a timeout, or Sony's 0x802400xx form of it */
    if (code == -7 || (uint32_t)code == 0x80240007u)
        return 0;
    if (said++ < 5)
        say("read error: %d (0x%08x), %d bytes", code, (unsigned)code, transferred);
    return -1;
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
    get_ready("libSceUsbd");
    unsigned char start = 0x13;
    int32_t transferred = 0;
    STEP("interrupt out 0x02: 0x13");
    result(current_step, usbd.InterruptTransfer(handle, 0x02, &start, 1, &transferred, 1000));
    say("wrote %d byte", transferred);
    read_reports("libSceUsbd", usbd_read, handle);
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
    take_imports("at start");
    STEP("sceSysmoduleLoadModule(0x00B7)");
    result(current_step, sceSysmoduleLoadModule(SYSMODULE_USBD));
    take_imports("after sysmodule");
    int status = 0;
    STEP("sceKernelLoadStartModule(libSceUsbd.sprx)");
    const int module = result(current_step, sceKernelLoadStartModule("libSceUsbd.sprx", 0, NULL, 0, NULL, &status));
    take_imports("after the load");
    /* run even when the imports are bound: what it finds is worth knowing for the next firmware */
    run_part("symbol table", search_module, module);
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

int main(void)
{
    log_fd = open("/app0/userdata/usb_probe.log", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    say("usb probe 2, task 4.12, %s; log %s",
#ifdef NO_IMPORT
        "without the libSceUsbd import",
#else
        "with the libSceUsbd import",
#endif
        log_fd >= 0 ? "open" : strerror(errno));
    main_thread = pthread_self();
    struct sigaction action;
    memset(&action, 0, sizeof action);
    action.sa_handler = on_fault;
    static const int faults[] = {SIGSEGV, SIGBUS, SIGILL, SIGSYS, SIGTRAP, SIGFPE, SIGABRT};
    for (size_t i = 0; i < sizeof faults / sizeof *faults; ++i)
        sigaction(faults[i], &action, NULL);
    pthread_t thread;
    pthread_create(&thread, NULL, watchdog, (void *)(uintptr_t)(90 + 3 * read_seconds()));

    run("usb nodes", probe_nodes);
    run("libSceUsbd", probe_usbd);

    say("done");
    notify("USB probe: terminou");
    if (log_fd >= 0)
        close(log_fd);
    return 0;
}
#endif
