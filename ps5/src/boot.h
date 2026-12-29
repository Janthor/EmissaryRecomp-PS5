/*
 * The parts of a title's start-up that any POSIX system runs, apart from console.c so that
 * tests/glue_test.cpp runs them on the PC: the log file, with the last run's kept, and env.txt.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* A descriptor on DIRECTORY/emissary.log for this run, the last run's in emissary.previous.log;
 * -1 with errno when it cannot be opened. */
static inline int
boot_log_open(const char *directory)
{
   char current[256], previous[256];
   snprintf(current, sizeof(current), "%s/emissary.log", directory);
   snprintf(previous, sizeof(previous), "%s/emissary.previous.log", directory);
   /* a last run that cannot be moved aside is appended to, not emptied */
   const int moved = rename(current, previous) == 0 || errno == ENOENT;
   return open(current, O_WRONLY | O_CREAT | O_APPEND | (moved ? O_TRUNC : 0), 0666);
}

/* The NAME=value lines of the file, if there is one, into the environment, each one said.
 * A line that starts with '#' is a comment; nothing is trimmed around '='. */
static inline void
boot_env_load(const char *path)
{
   FILE *const file = fopen(path, "r");
   if (!file) {
      if (errno != ENOENT)
         printf("env.txt: %s: %s\n", path, strerror(errno));
      return;
   }
   char line[1024];
   int in_long_line = 0;
   while (fgets(line, sizeof(line), file)) {
      const int ends = strchr(line, '\n') != NULL || feof(file);
      if (in_long_line || !ends) {
         if (!in_long_line)
            printf("env.txt: a line longer than %d bytes was ignored\n", (int)sizeof(line) - 2);
         in_long_line = !ends;
         continue;
      }
      line[strcspn(line, "\r\n")] = 0;
      /* Windows editors start a file with a byte order mark */
      char *const name = strncmp(line, "\xEF\xBB\xBF", 3) == 0 ? line + 3 : line;
      if (!name[0] || name[0] == '#')
         continue;
      char *const equals = strchr(name, '=');
      if (!equals || equals == name) {
         printf("env.txt: not NAME=value: %s\n", name);
         continue;
      }
      *equals = 0;
      if (setenv(name, equals + 1, 1) == 0)
         printf("env.txt: %s=%s\n", name, equals + 1);
      else
         printf("env.txt: setenv %s: %s\n", name, strerror(errno));
   }
   fclose(file);
}
