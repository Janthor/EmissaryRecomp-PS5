/*
 * What every title of this port does around main: standard output and error in klog and in a log
 * file, the shell's splash dismissed, the folders under /app0, env.txt into the environment, the
 * floating-point state and the free memory checked, and a clean end.
 *
 * A title sees its own folder, /app0, and nothing of /data:
 *
 *   /app0/disc/                 the disc image
 *   /app0/userdata/             the runtime's files (platform/host_platform.cpp)
 *   /app0/userdata/logs/        this run's output, and the last run's
 *   /app0/env.txt               optional NAME=value lines, read before any constructor asks
 *
 * printf, puts and putchar use the console libc's own stream, which goes nowhere, so reassigning
 * stdout does not reach them. link-title.sh wraps every writer instead: what goes to stdout or
 * stderr goes to klog and the log file. Before main reaches the game that happens at once, on the
 * caller's thread. From there on the caller only copies the line into memory, and log_file.h's
 * thread writes it within half a second; the ends of a run that it names flush what is left.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <ps5platform/klog.h>
#include <ps5platform/memory.h>

#include <errno.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../include/ps5_profile.h"
#include "boot.h"

int sceSystemServiceHideSplashScreen(void);
int sceSystemServiceLoadExec(const char *path, const char *const *argv);
int sceKernelUsleep(unsigned microseconds);
int ps5_tls_right(void); /* shims.c */

int __real_vfprintf(FILE *stream, const char *format, va_list arguments);
int __real_fputs(const char *text, FILE *stream);
int __real_fputc(int c, FILE *stream);
int __real_putc(int c, FILE *stream);
size_t __real_fwrite(const void *data, size_t size, size_t count, FILE *stream);
void __real_perror(const char *text);
ssize_t __real_write(int fd, const void *data, size_t size);
int __real_main(int argc, char **argv);

/* a log file on descriptor 1 or 2 would recurse through the wrapper below */
#define LOG_WRITE __real_write
#define LOG_KLOG(text) sceKernelDebugOutText(0, text)
#define LOG_EXIT(status) title_exit(status)
static _Noreturn void title_exit(int status);
#include "log_file.h"

/* How a title ends cleanly: the shell is asked to close it, does so later, and this must not return.
 * The exit system call is answered with SIGSYS, which the console reports as a crash. */
static _Noreturn void
title_exit(int status)
{
   /* a clean end keeps what the files hold: the NAND's are not flushed after each write */
   if (status == 0)
      fflush(NULL);
   printf("exit status %d\n", status);
   sceSystemServiceLoadExec("exit", NULL);
   for (;;)
      sceKernelUsleep(100000);
}

/* exit() ends in libc's own _exit, which no wrapper reaches: the first handler registered runs after
 * all the others and ends the title before it gets there */
static int exit_status = -1;

static void
end_of_exit(void)
{
   fflush(NULL);
   title_exit(exit_status);
}

_Noreturn void __real_exit(int status);

_Noreturn void
__wrap_exit(int status)
{
   exit_status = status;
   __real_exit(status);
}

static int
is_console(const FILE *stream)
{
   return stream == stdout || stream == stderr;
}

/* One record for each line, or for the part of a line a call wrote: no part waits for its newline.
 * shortcut: line_start is not locked, so two threads writing parts of lines can misplace a prefix */
static void
emit(const char *text, size_t length)
{
   static int line_start = 1;
   while (length) {
      const char *const newline = memchr(text, '\n', length);
      size_t part = newline ? (size_t)(newline - text) + 1 : length;
      if (part > 900)
         part = 900;
      char record[1024];
      snprintf(record, sizeof(record), "%s%.*s", line_start ? "[emissary] " : "", (int)part, text);
      log_record(record);
      line_start = text[part - 1] == '\n';
      text += part;
      length -= part;
   }
}

static int
console_vprintf(const char *format, va_list arguments)
{
   char small[1024], *text = small;
   va_list again;
   va_copy(again, arguments);
   int length = vsnprintf(small, sizeof(small), format, arguments);
   if (length >= (int)sizeof(small) && vasprintf(&text, format, again) < 0) {
      text = small;
      length = sizeof(small) - 1;
   }
   va_end(again);
   if (length > 0)
      emit(text, (size_t)length);
   if (text != small)
      free(text);
   return length;
}

static int
console_printf(const char *format, ...)
{
   va_list arguments;
   va_start(arguments, format);
   const int length = console_vprintf(format, arguments);
   va_end(arguments);
   return length;
}

int
__wrap_vfprintf(FILE *stream, const char *format, va_list arguments)
{
   return is_console(stream) ? console_vprintf(format, arguments)
                             : __real_vfprintf(stream, format, arguments);
}

int
__wrap_fprintf(FILE *stream, const char *format, ...)
{
   va_list arguments;
   va_start(arguments, format);
   const int length = __wrap_vfprintf(stream, format, arguments);
   va_end(arguments);
   return length;
}

int
__wrap_vprintf(const char *format, va_list arguments)
{
   return console_vprintf(format, arguments);
}

int
__wrap_printf(const char *format, ...)
{
   va_list arguments;
   va_start(arguments, format);
   const int length = console_vprintf(format, arguments);
   va_end(arguments);
   return length;
}

int
__wrap_puts(const char *text)
{
   return console_printf("%s\n", text);
}

int
__wrap_fputs(const char *text, FILE *stream)
{
   if (!is_console(stream))
      return __real_fputs(text, stream);
   emit(text, strlen(text));
   return 0;
}

static int
console_put(int c)
{
   const char byte = (char)c;
   emit(&byte, 1);
   return (unsigned char)c;
}

int
__wrap_putchar(int c)
{
   return console_put(c);
}

int
__wrap_fputc(int c, FILE *stream)
{
   return is_console(stream) ? console_put(c) : __real_fputc(c, stream);
}

int
__wrap_putc(int c, FILE *stream)
{
   return is_console(stream) ? console_put(c) : __real_putc(c, stream);
}

/* std::cout and std::cerr end here */
size_t
__wrap_fwrite(const void *data, size_t size, size_t count, FILE *stream)
{
   if (!is_console(stream))
      return __real_fwrite(data, size, count, stream);
   emit(data, size * count);
   return count;
}

void
__wrap_perror(const char *text)
{
   const int error = errno;
   if (text && *text)
      console_printf("%s: %s\n", text, strerror(error));
   else
      console_printf("%s\n", strerror(error));
}

/* The runtime's fatal reports and its fault handler write straight to descriptor 2 */
ssize_t
__wrap_write(int fd, const void *data, size_t size)
{
   if (fd != 1 && fd != 2)
      return __real_write(fd, data, size);
   emit(data, size);
   return (ssize_t)size;
}

/* The kernel applies no file mode mask, but a title's folders are not the FTP server's until chmod */
static void
make_folder(const char *path)
{
   if (mkdir(path, 0777) != 0 && errno != EEXIST)
      printf("boot: mkdir %s: %s\n", path, strerror(errno));
   chmod(path, 0777);
}

/* First of the constructors: the splash does not wait for the others, and those that read the
 * environment find env.txt in it */
__attribute__((constructor(101))) static void
console_start(void)
{
   sceSystemServiceHideSplashScreen();
   atexit(end_of_exit);
   make_folder("/app0/userdata");
   make_folder("/app0/userdata/logs");
   make_folder("/app0/disc");
   log_file = boot_log_open("/app0/userdata/logs");
   if (log_file < 0)
      printf("boot: no log file: %s\n", strerror(errno));
   else
      printf("boot: log /app0/userdata/logs/emissary.log\n");
   boot_env_load("/app0/env.txt");
   ps5_affinity_start();
}

/* link-title.sh wraps main */
int
__wrap_main(int argc, char **argv)
{
   /* The console's start arguments are not a command line, and the runtime refuses any */
   static char name[] = "/app0/eboot.bin";
   static char *arguments[] = {name, NULL};
   (void)argv;

   /* The six low bits only record exceptions that happened (ARQUITETURA.md 2.6) */
   const unsigned mxcsr = __builtin_ia32_stmxcsr();
   printf("boot: argc %d, MXCSR 0x%04x\n", argc, mxcsr);
   if ((mxcsr & ~0x3fu) != 0x1f80) {
      printf("boot: MXCSR is not 0x1f80: not starting\n");
      abort();
   }
   struct ps5_memory_stats memory;
   if (ps5_memory_query(&memory))
      printf("boot: direct memory %llu MiB free of %llu MiB (largest block %llu MiB), "
             "flexible %llu MiB free\n",
             (unsigned long long)(memory.free_bytes >> 20), (unsigned long long)(memory.total_bytes >> 20),
             (unsigned long long)(memory.largest_bytes >> 20),
             (unsigned long long)(memory.flexible_bytes >> 20));
   else
      printf("boot: memory query failed\n");
   printf("boot: native TLS initial values %s\n", ps5_tls_right() ? "right" : "WRONG");
   log_batch();
   return __real_main(1, arguments);
}

/* The CRT calls this after main */
void
catchReturnFromMain(int status)
{
   fprintf(stderr, "main returned %d\n", status);
   fflush(NULL);
   log_finish();
   title_exit(status);
}
