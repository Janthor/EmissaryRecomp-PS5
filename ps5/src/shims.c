/*
 * libc names no module a title loads exports, and libc functions that answer a title wrongly.
 *
 * The SDK's stubs let these link, but the import is null at run time and its
 * first call jumps to address 0. tools/link-title.sh binds each name to its
 * ps5dl_ answer here: every ps5dl_ function in this file is bound, and every __wrap_ function
 * stands in front of the libc function it names.
 *
 * From PS5_WindWakerHD's ps5/src/shims.c. Copyright (C) 2026 Mihawk
 * SPDX-License-Identifier: MIT
 */
#include <errno.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

/* Nothing a title writes to is a terminal: its output goes to klog. */
int
ps5dl_isatty(int fd)
{
   (void)fd;
   errno = ENOTTY;
   return 0;
}

/* One user, and no privilege to drop (SDL asks whether the process is setuid). */
int
ps5dl_getresuid(unsigned *real, unsigned *effective, unsigned *saved)
{
   *real = *effective = *saved = 0;
   return 0;
}

int
ps5dl_getresgid(unsigned *real, unsigned *effective, unsigned *saved)
{
   *real = *effective = *saved = 0;
   return 0;
}

/* No list of loaded modules to walk (Borealis's crash report names the module
 * of each frame with it): it reports addresses, which run-title.py symbolises. */
int
ps5dl_dl_iterate_phdr(int (*callback)(void *, unsigned long, void *), void *data)
{
   (void)callback;
   (void)data;
   return 0;
}

/* Files belong to no one in particular. */
int
ps5dl_fchown(int fd, unsigned owner, unsigned group)
{
   (void)fd;
   (void)owner;
   (void)group;
   return 0;
}

/* A title is one process: nothing can be started from it (SDL's process API,
 * Borealis's "restart" and "open a URL"). */
int
ps5dl_fork(void)
{
   errno = ENOSYS;
   return -1;
}

int
ps5dl_vfork(void)
{
   errno = ENOSYS;
   return -1;
}

int
ps5dl_setsid(void)
{
   errno = ENOSYS;
   return -1;
}

/* FreeBSD's _PC_NAME_MAX and _PC_PATH_MAX; no other limit is known. */
long
ps5dl_pathconf(const char *path, int name)
{
   (void)path;
   switch (name) {
   case 4:
      return 255;
   case 5:
      return 1024;
   default:
      errno = EINVAL;
      return -1;
   }
}

/* The network is not used: addresses have no names. */
int
ps5dl_getnameinfo(const void *address, unsigned length, char *host, unsigned host_size, char *service,
                  unsigned service_size, int flags)
{
   (void)address;
   (void)length;
   (void)host;
   (void)host_size;
   (void)service;
   (void)service_size;
   (void)flags;
   return 4; /* EAI_FAIL */
}

const char *
ps5dl_gai_strerror(int code)
{
   (void)code;
   return "name resolution is not available";
}

/* Not a null import: libc's getcwd calls a __getcwd that only libkernel_sys has, and jumps to a
 * bad address. The answer is the title's one folder, wherever the process really is. */
char *
ps5dl_getcwd(char *buffer, size_t size)
{
   static const char folder[] = "/app0";
   if (buffer && size < sizeof folder) {
      errno = size ? ERANGE : EINVAL;
      return NULL;
   }
   if (!buffer)
      buffer = malloc(size > sizeof folder ? size : sizeof folder);
   if (buffer)
      memcpy(buffer, folder, sizeof folder);
   return buffer;
}

/* The console's sysconf counts 16 CPUs and a title gets 13: hardware_concurrency (libc++) and SDL ask.
 * The platform's answer asks sysconf itself for what it does not know, so that call goes through. */
long ps5_sysconf(int name);
long __real_sysconf(int name);

long
__wrap_sysconf(int name)
{
   static _Thread_local char asking;
   if ((name != _SC_NPROCESSORS_CONF && name != _SC_NPROCESSORS_ONLN) || asking)
      return __real_sysconf(name);
   asking = 1;
   const long cpus = ps5_sysconf(name);
   asking = 0;
   return cpus;
}

/* Every title has an initialised thread_local, native (link-title.sh compiles this file so): PS5_Vulkan's converter
 * writes a broken PT_TLS for a title with .tbss alone, and tools/check-tls.py looks for this number where eboot.elf has
 * the initial values. The pointer is a relocation inside them, as Aurora's __gx is: console.c asks at main. */
static const char tls_target;
__thread struct {
   uint64_t magic;
   const void *pointer;
} ps5_tls_anchor = {0x505335544c530001ull, &tls_target};

int
ps5_tls_right(void)
{
   return ps5_tls_anchor.magic == 0x505335544c530001ull && ps5_tls_anchor.pointer == &tls_target;
}

/* lstat does not work for a title (anything but a missing file's ENOENT made
 * std::filesystem::symlink_status report an occupied path, so Aurora refused to
 * create the memory card's save, and SQLite refused to open its databases). A
 * title's folders hold no symbolic links: stat answers the same. */
struct stat;
int stat(const char *path, struct stat *out);

int
ps5dl_lstat(const char *path, struct stat *out)
{
   return stat(path, out);
}

/* No /tmp for a title: a scratch file in its own folder, gone when it is closed. */
#include <stdio.h>
#include <unistd.h>

FILE *
ps5dl_tmpfile(void)
{
   static int serial;
   char path[64];
   snprintf(path, sizeof path, "/app0/userdata/.tmp-%d", __atomic_fetch_add(&serial, 1, __ATOMIC_RELAXED));
   FILE *file = fopen(path, "w+");
   if (file)
      unlink(path);
   return file;
}

/* Process CPU times are not reported (Crypto++'s benchmark timers ask). */
struct tms;
long
ps5dl_times(struct tms *out)
{
   (void)out;
   errno = ENOSYS;
   return -1;
}

/* ------------------------------------------------------------------ the clock
 * clock_gettime is a system call on the console (about a microsecond: a sampled
 * render thread spent a fifth of its busy time in it, for the runtime's own
 * profiler, which timestamps every operation and is "cheap enough to stay on"
 * where the clock is read in user space). The monotonic clocks are served here
 * from the CPU's timestamp counter instead: anchored to the kernel's clock,
 * anchored again once a second (so a deadline computed from this clock and
 * handed to the kernel, as a timed wait is, stays within microseconds), with
 * the counter's rate measured between anchors, and never going backwards.
 * Every other clock is the kernel's.
 *
 * This belongs in the platform layer (PS5_PayloadSDK), for every title: it is
 * here until it is there. */
#include <stdatomic.h>
#include <stdint.h>
#include <time.h>

int sceKernelClockGettime(int clock, struct timespec *out);
uint64_t sceKernelGetTscFrequency(void);

#define PS5_CLOCK_MONOTONIC 4
#define PS5_CLOCK_MONOTONIC_PRECISE 11
#define PS5_CLOCK_MONOTONIC_FAST 12

static _Atomic uint32_t clock_sequence;      /* odd while an anchor is being written */
static atomic_flag clock_anchoring = ATOMIC_FLAG_INIT;
static uint64_t clock_anchor_tsc, clock_anchor_ns, clock_anchor_kernel_ns, clock_rate;
static _Atomic uint64_t clock_next_anchor;   /* in counter ticks; 0 before the first */
static _Atomic uint64_t clock_last_ns;

static uint64_t
clock_kernel_ns(void)
{
   struct timespec t;
   sceKernelClockGettime(PS5_CLOCK_MONOTONIC, &t);
   return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}

static void
clock_anchor(void)
{
   if (atomic_flag_test_and_set(&clock_anchoring))
      return; /* another thread is at it */
   const uint64_t kernel = clock_kernel_ns();
   const uint64_t tsc = __builtin_ia32_rdtsc();
   uint64_t rate = clock_rate ? clock_rate : sceKernelGetTscFrequency();
   uint64_t now = kernel;
   if (clock_anchor_tsc) {
      const uint64_t ticks = tsc - clock_anchor_tsc, ns = kernel - clock_anchor_kernel_ns;
      if (ns > 500000000ull) {
         /* the counter's rate as the kernel's clock saw it; a wild value (a counter that
          * differs between cores) is not taken */
         const uint64_t measured = (uint64_t)((unsigned __int128)ticks * 1000000000ull / ns);
         if (measured > rate - rate / 100 && measured < rate + rate / 100)
            rate = measured;
      }
      const uint64_t estimate = clock_anchor_ns + (uint64_t)((unsigned __int128)ticks * 1000000000ull / clock_rate);
      if (estimate > now)
         now = estimate; /* never backwards: the kernel's clock catches up */
   }
   atomic_fetch_add(&clock_sequence, 1);
   clock_anchor_tsc = tsc;
   clock_anchor_ns = now;
   clock_anchor_kernel_ns = kernel;
   clock_rate = rate;
   atomic_fetch_add(&clock_sequence, 1);
   atomic_store(&clock_next_anchor, tsc + rate);
   atomic_flag_clear(&clock_anchoring);
}

int
ps5dl_clock_gettime(int clock, struct timespec *out)
{
   if (clock != PS5_CLOCK_MONOTONIC && clock != PS5_CLOCK_MONOTONIC_PRECISE && clock != PS5_CLOCK_MONOTONIC_FAST)
      return sceKernelClockGettime(clock, out) == 0 ? 0 : -1;
   uint64_t ns;
   for (;;) {
      const uint64_t tsc = __builtin_ia32_rdtsc();
      if (tsc >= atomic_load_explicit(&clock_next_anchor, memory_order_relaxed))
         clock_anchor();
      const uint32_t sequence = atomic_load(&clock_sequence);
      if (sequence & 1)
         continue;
      const uint64_t anchor_tsc = clock_anchor_tsc, anchor_ns = clock_anchor_ns, rate = clock_rate;
      if (atomic_load(&clock_sequence) != sequence || !rate)
         continue;
      const uint64_t ticks = tsc >= anchor_tsc ? tsc - anchor_tsc : 0;
      ns = anchor_ns + (uint64_t)((unsigned __int128)ticks * 1000000000ull / rate);
      break;
   }
   uint64_t last = atomic_load_explicit(&clock_last_ns, memory_order_relaxed);
   while (ns > last && !atomic_compare_exchange_weak(&clock_last_ns, &last, ns)) {
   }
   if (ns < last)
      ns = last;
   out->tv_sec = (time_t)(ns / 1000000000ull);
   out->tv_nsec = (long)(ns % 1000000000ull);
   return 0;
}

/* ------------------------------------------------------------------ relative paths
 * A title's libc takes no relative path (stat answers EINVAL, so std::filesystem::exists throws,
 * and fopen does not open), yet getcwd above says /app0: every path handed to libc is read from
 * there. The platform's opendir, access, statvfs and *at functions end in these. chdir is not one
 * of them: nothing calls it, and it is untried on the console. */
#include <fcntl.h>
#include <stdarg.h>
#include <sys/types.h>

/* PATH, or /app0/PATH built in BUFFER when it is relative; NULL with ENAMETOOLONG when that does
 * not fit. An empty path stays empty, for libc's ENOENT. */
const char *
ps5_title_path(const char *path, char *buffer, size_t size)
{
   if (!path || !*path || *path == '/')
      return path;
   if ((size_t)snprintf(buffer, size, "/app0/%s", path) >= size) {
      errno = ENAMETOOLONG;
      return NULL;
   }
   return buffer;
}

/* FreeBSD's PATH_MAX */
#define TITLE_PATH(full, path, fail)                                                        \
   char full##_buffer[1024];                                                                \
   const char *const full = ps5_title_path(path, full##_buffer, sizeof full##_buffer);      \
   if (!full && (path))                                                                     \
   return fail

#define PATH_WRAP(result, fail, name, parameters, arguments) \
   result __real_##name parameters;                          \
   result __wrap_##name parameters                           \
   {                                                         \
      TITLE_PATH(full, path, fail);                          \
      return __real_##name arguments;                        \
   }

PATH_WRAP(int, -1, stat, (const char *path, struct stat *out), (full, out))
PATH_WRAP(FILE *, NULL, fopen, (const char *path, const char *mode), (full, mode))
PATH_WRAP(int, -1, mkdir, (const char *path, mode_t mode), (full, mode))
PATH_WRAP(int, -1, chmod, (const char *path, mode_t mode), (full, mode))
PATH_WRAP(int, -1, unlink, (const char *path), (full))
PATH_WRAP(int, -1, rmdir, (const char *path), (full))
PATH_WRAP(int, -1, remove, (const char *path), (full))
PATH_WRAP(int, -1, truncate, (const char *path, off_t length), (full, length))
PATH_WRAP(int, -1, utime, (const char *path, const void *times), (full, times))
PATH_WRAP(int, -1, utimes, (const char *path, const void *times), (full, times))
/* std::filesystem::canonical. The console refuses libc's realpath to a title (EPERM), and libc++'s
 * weakly_canonical then answers an empty path with no error: the platform's answer instead. */
char *ps5_realpath(const char *path, char *resolved);

char *
__wrap_realpath(const char *path, char *resolved)
{
   TITLE_PATH(full, path, NULL);
   return ps5_realpath(full, resolved);
}

int __real_rename(const char *from, const char *to);

int
__wrap_rename(const char *from, const char *to)
{
   TITLE_PATH(full_from, from, -1);
   TITLE_PATH(full_to, to, -1);
   return __real_rename(full_from, full_to);
}

int __real_open(const char *path, int flags, ...);

int
__wrap_open(const char *path, int flags, ...)
{
   int mode = 0;
   if (flags & O_CREAT) {
      va_list arguments;
      va_start(arguments, flags);
      mode = va_arg(arguments, int);
      va_end(arguments);
   }
   TITLE_PATH(full, path, -1);
   return __real_open(full, flags, mode);
}
