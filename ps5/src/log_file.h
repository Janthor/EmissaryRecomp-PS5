/*
 * A run's log, to the log file and to klog, written by a thread of its own once the game is up.
 *
 * On the console a write() costs 0.75 ms whatever its size and a klog record 3.5 ms for 80 bytes
 * (task 2.8's probe), and Brawl prints 28,000 lines creating its save. So a caller only copies its
 * line into memory, and never waits for the thread: a full buffer drops the line and counts it. Twice
 * a second the thread writes the whole batch to the file with one write, then gives klog its first
 * LOG_KLOG_CAP bytes. The file has everything.
 *
 * Until log_batch() (the constructors, the start of main) the caller writes its line at once, so a
 * crash at boot shows. At the end the file comes first, then the last lines to klog: through exit
 * (atexit), abort, _Exit (std::terminate, the abort handler) and raise (the fault handler). A process
 * the kernel ends without any of them loses up to half a second.
 *
 * _Exit and _exit end in LOG_EXIT: a title must not make the exit system call.
 *
 * The includer defines LOG_WRITE (write() itself, unwrapped), LOG_KLOG(text) and LOG_EXIT(status)
 * (which does not return), and links with --wrap for abort, _Exit, _exit and raise. console.c is that;
 * tests/log_test.c runs it on the PC.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* shortcut: a run's file stops here, far under the 1.3 GiB after which writes to /app0 slow to
 * 2 MiB/s; rotate within a run when the game prints this much and its end is needed */
#define LOG_LIMIT (64u << 20)
#ifndef LOG_BUFFER
#define LOG_BUFFER (4u << 20) /* one batch; the save's 28,000 lines are 2 MiB */
#endif
#define LOG_KLOG_CAP 4096u /* of one batch: about 175 ms of klog */
#define LOG_RECORD 1000    /* one klog record at most */

static int log_file = -1;
/* Two batches from the heap, in direct memory: callers fill pending (log_lock), the writer works on
 * spare (log_out_lock, which also keeps the batches in order) */
static char *log_pending, *log_spare;
static size_t log_length;
static unsigned log_lost;
static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t log_out_lock = PTHREAD_MUTEX_INITIALIZER;
static atomic_int log_batched;

/* Waits two seconds at most: a thread that faulted holding a lock never gives it back, and a garbled
 * log is better than a title that hangs on its way out */
static int
log_take(pthread_mutex_t *lock)
{
   struct timespec deadline;
   clock_gettime(CLOCK_REALTIME, &deadline);
   deadline.tv_sec += 2;
   return pthread_mutex_timedlock(lock, &deadline) == 0;
}

static void
log_leave(pthread_mutex_t *lock, int taken)
{
   if (taken)
      pthread_mutex_unlock(lock);
}

static void
log_append(const char *text, size_t length)
{
   while (length) {
      const ssize_t written = LOG_WRITE(log_file, text, length);
      if (written <= 0)
         return;
      text += written;
      length -= (size_t)written;
   }
}

static void
log_file_write(const char *text, size_t length)
{
   static _Atomic size_t log_bytes;
   if (log_file < 0 || !length)
      return;
   const size_t before = atomic_fetch_add(&log_bytes, length);
   if (before >= LOG_LIMIT)
      return;
   log_append(text, length);
   if (before + length >= LOG_LIMIT) {
      static const char full[] = "[emissary] the log file is full: the rest is in klog only\n";
      LOG_KLOG(full);
      log_append(full, sizeof(full) - 1);
   }
}

/* TEXT to klog, in records of whole lines (a longer line is cut) */
static void
log_klog(const char *text, size_t length)
{
   while (length) {
      char record[LOG_RECORD + 1];
      size_t part = length;
      if (part > LOG_RECORD) {
         part = LOG_RECORD;
         while (part && text[part - 1] != '\n')
            --part;
         if (!part)
            part = LOG_RECORD;
      }
      memcpy(record, text, part);
      record[part] = 0;
      LOG_KLOG(record);
      text += part;
      length -= part;
   }
}

static unsigned
log_lines(const char *text, size_t length)
{
   unsigned lines = 0;
   for (size_t i = 0; i < length; ++i)
      lines += text[i] == '\n';
   return lines;
}

/* The batch, now. klog gets the first lines of it, or at the end of the run the last ones. */
static void
log_flush(int ending)
{
   const int out = log_take(&log_out_lock);
   const int taken = log_take(&log_lock);
   char *const text = log_pending;
   const size_t length = log_length;
   const unsigned lost = log_lost;
   log_pending = log_spare;
   log_spare = text;
   log_length = 0;
   log_lost = 0;
   log_leave(&log_lock, taken);

   char note[96] = "";
   log_file_write(text, length);
   if (lost) {
      snprintf(note, sizeof(note), "[emissary] log: %u lines lost, the buffer was full\n", lost);
      log_file_write(note, strlen(note));
   }

   size_t start = 0, end = length;
   if (length > LOG_KLOG_CAP) {
      if (ending) {
         start = length - LOG_KLOG_CAP;
         while (start < length && text[start - 1] != '\n')
            ++start;
      } else {
         end = LOG_KLOG_CAP;
         while (end && text[end - 1] != '\n')
            --end;
      }
   }
   const unsigned left = log_lines(text, start) + log_lines(text + end, length - end);
   char only[96] = "";
   if (left)
      snprintf(only, sizeof(only), "[emissary] log: %u %s lines only in the file\n", left,
               ending ? "earlier" : "more");
   if (ending && left)
      LOG_KLOG(only);
   if (length)
      log_klog(text + start, end - start);
   if (!ending && left)
      LOG_KLOG(only);
   if (lost)
      LOG_KLOG(note);
   log_leave(&log_out_lock, out);
}

/* One line, or the part of a line a caller wrote */
static void
log_record(const char *record)
{
   const size_t length = strlen(record);
   if (!atomic_load(&log_batched)) {
      LOG_KLOG(record);
      log_file_write(record, length);
      return;
   }
   const int taken = log_take(&log_lock);
   if (length <= LOG_BUFFER - log_length) {
      memcpy(log_pending + log_length, record, length);
      log_length += length;
   } else {
      ++log_lost;
   }
   log_leave(&log_lock, taken);
}

static void *
log_writer(void *unused)
{
   (void)unused;
   for (;;) {
      usleep(500000);
      log_flush(0);
   }
   return NULL;
}

/* Lines written from here on go at once again, after what was pending */
static void
log_finish(void)
{
   atomic_store(&log_batched, 0);
   log_flush(1);
}

/* From here on the thread writes; without memory or a thread the callers keep doing it */
static void
log_batch(void)
{
   pthread_attr_t attributes;
   pthread_t thread;
   log_pending = malloc(LOG_BUFFER);
   log_spare = malloc(LOG_BUFFER);
   if (!log_pending || !log_spare || pthread_attr_init(&attributes) != 0)
      return;
   /* a thread's default stack is 64 KiB outside the platform layer */
   pthread_attr_setstacksize(&attributes, 256 << 10);
   atomic_store(&log_batched, 1);
   if (pthread_create(&thread, &attributes, log_writer, NULL) != 0)
      atomic_store(&log_batched, 0);
   pthread_attr_destroy(&attributes);
   atexit(log_finish);
}

_Noreturn void __real_abort(void);
int __real_raise(int signal_number);

_Noreturn void
__wrap_abort(void)
{
   log_finish();
   __real_abort();
}

_Noreturn void
__wrap__Exit(int status)
{
   log_finish();
   LOG_EXIT(status);
}

_Noreturn void
__wrap__exit(int status)
{
   log_finish();
   LOG_EXIT(status);
}

/* The runtime's fault handler reports, then raises the signal again to die of it */
int
__wrap_raise(int signal_number)
{
   log_flush(1);
   return __real_raise(signal_number);
}
