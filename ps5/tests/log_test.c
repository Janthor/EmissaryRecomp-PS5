// src/log_file.h on the PC (build.sh --host): each case is a child that logs and dies in its own way;
// the parent reads what reached the file and "klog". SPDX-License-Identifier: GPL-3.0-or-later
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int klog_file = -1;
#define LOG_WRITE write
#define LOG_KLOG(text) ((void)!write(klog_file, text, strlen(text)))
_Noreturn void __real__Exit(int status);
#define LOG_EXIT(status) __real__Exit(status) /* a PC process may make the exit system call */
#define LOG_BUFFER (1u << 20)
#include "../src/log_file.h"

enum end { EXIT, ABORT, UNDERSCORE_EXIT, RAISE, KILLED_LATER, KILLED_AT_BOOT, LOCK_HELD, FLOOD };
#define THREADS 4
#define LINES 5000

static void
say(int thread, int number)
{
   char line[96];
   snprintf(line, sizeof(line), "thread %d line %06d ..............................\n", thread, number);
   log_record(line);
}

static void *
talk(void *argument)
{
   for (int i = 0; i < LINES; ++i)
      say((int)(long)argument, i);
   return NULL;
}

static int failures;
static void
check(int condition, const char *what, const char *name)
{
   if (!condition) {
      printf("log FAIL: %s: %s\n", name, what);
      ++failures;
   }
}

static char *
slurp(const char *path)
{
   static char text[2][8 << 20];
   static int which;
   char *const buffer = text[which ^= 1];
   const int fd = open(path, O_RDONLY);
   size_t length = 0;
   ssize_t got;
   while (fd >= 0 && (got = read(fd, buffer + length, sizeof(text[0]) - 1 - length)) > 0)
      length += (size_t)got;
   buffer[length] = 0;
   close(fd);
   return buffer;
}

static void
run(const char *name, enum end end)
{
   static const char *const file_path = "log_test.file", *const klog_path = "log_test.klog";
   const pid_t child = fork();
   if (!child) {
      alarm(20);
      log_file = open(file_path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
      klog_file = open(klog_path, O_WRONLY | O_CREAT | O_TRUNC | O_APPEND, 0666);
      if (end == KILLED_AT_BOOT) {
         log_record("the last line\n");
         kill(getpid(), SIGKILL);
      }
      log_batch();
      if (end == FLOOD) {
         for (int i = 0; i < 40000; ++i)
            say(0, i);
         exit(0);
      }
      pthread_t threads[THREADS];
      for (long i = 0; i < THREADS; ++i)
         pthread_create(&threads[i], NULL, talk, (void *)i);
      for (int i = 0; i < THREADS; ++i)
         pthread_join(threads[i], NULL);
      log_record("the last line\n");
      switch (end) {
      case ABORT:
         abort();
      case UNDERSCORE_EXIT:
         _Exit(3);
      case RAISE:
         raise(SIGKILL);
         break;
      case KILLED_LATER:
         usleep(1300000); /* the thread's own writes */
         kill(getpid(), SIGKILL);
         break;
      case LOCK_HELD:
         pthread_mutex_lock(&log_lock);
         _Exit(3);
      default:
         exit(0);
      }
      _exit(9);
   }
   int status = 0;
   waitpid(child, &status, 0);
   const int signalled = end == ABORT ? SIGABRT : end >= RAISE && end <= KILLED_AT_BOOT ? SIGKILL : 0;
   check(signalled ? WIFSIGNALED(status) && WTERMSIG(status) == signalled
                   : WIFEXITED(status) && WEXITSTATUS(status) == (end == EXIT || end == FLOOD ? 0 : 3),
         "how it ended", name);
   const char *const file = slurp(file_path), *const klog = slurp(klog_path);
   unsigned lines = 0, lost = 0;
   int next[THREADS] = {0}, ordered = 1;
   for (const char *line = file; *line; line = strchr(line, '\n') + 1) {
      int thread, number;
      unsigned count;
      if (sscanf(line, "thread %d line %d", &thread, &number) == 2) {
         ++lines;
         ordered &= end == FLOOD ? number >= next[thread] : number == next[thread];
         next[thread] = number + 1;
      } else if (sscanf(line, "[emissary] log: %u lines lost", &count) == 1) {
         lost += count;
      }
      if (!strchr(line, '\n'))
         break;
   }
   check(ordered, "each thread's lines in order", name);
   if (end == FLOOD) {
      check(lost && lines + lost == 40000, "what did not fit is counted", name);
      check(strstr(klog, "lines lost") != NULL, "and klog says so", name);
      return;
   }
   if (end != KILLED_AT_BOOT) {
      check(lines == THREADS * LINES && !lost, "no line lost", name);
      check(strstr(klog, "lines only in the file") != NULL, "klog has a cap", name);
      check(strlen(klog) < 8 * (LOG_KLOG_CAP + 200), "and keeps to it", name);
   }
   check(strstr(file, "the last line\n") != NULL, "the end is in the file", name);
   if (end != KILLED_LATER) /* there it may be past the batch's cap */
      check(strstr(klog, "the last line\n") != NULL, "the end is in klog", name);
}

int
main(void)
{
   char folder[] = "/tmp/emissary-log-XXXXXX";
   if (!mkdtemp(folder) || chdir(folder) != 0) {
      perror("mkdtemp");
      return 1;
   }
   run("exit", EXIT);
   run("abort", ABORT);
   run("_Exit", UNDERSCORE_EXIT);
   run("raise", RAISE);
   run("the thread's writes", KILLED_LATER);
   run("before the thread", KILLED_AT_BOOT);
   run("a lock held at the end", LOCK_HELD);
   run("a full buffer", FLOOD);
   unlink("log_test.file");
   unlink("log_test.klog");
   rmdir(folder);
   printf("log: %s\n", failures ? "FAILED" : "ok");
   return failures != 0;
}
