/*
 * What every title of this port does around main: standard output and error in klog, the shell's
 * splash dismissed, and a clean end.
 *
 * printf, puts and putchar use the console libc's own stream, which goes nowhere, so reassigning
 * stdout does not reach them. link-title.sh wraps every writer instead: what goes to stdout or
 * stderr is written to klog at once, on the caller's thread, so a crash loses nothing. Not through
 * ps5_klog_capture_stderr, whose pipe and thread hold lines a crash would take with it.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <ps5platform/klog.h>

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int sceSystemServiceHideSplashScreen(void);
int sceSystemServiceLoadExec(const char *path, const char *const *argv);
int sceKernelUsleep(unsigned microseconds);

int __real_vfprintf(FILE *stream, const char *format, va_list arguments);
int __real_fputs(const char *text, FILE *stream);
int __real_fputc(int c, FILE *stream);
int __real_putc(int c, FILE *stream);
size_t __real_fwrite(const void *data, size_t size, size_t count, FILE *stream);
void __real_perror(const char *text);

static int
is_console(const FILE *stream)
{
   return stream == stdout || stream == stderr;
}

/* One klog record for each line, or for the part of a line a call wrote: nothing is held back.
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
      sceKernelDebugOutText(0, record);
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

/* First of the constructors, so that the splash does not wait for the others */
__attribute__((constructor(101))) static void
console_start(void)
{
   sceSystemServiceHideSplashScreen();
}

/* The CRT calls this after main. exit() would be reported as a crash, so the shell is asked to
 * close the title; it does so later, and this must not return. */
void
catchReturnFromMain(int status)
{
   fprintf(stderr, "main returned %d\n", status);
   fflush(NULL);
   sceSystemServiceLoadExec("exit", NULL);
   for (;;)
      sceKernelUsleep(100000);
}
