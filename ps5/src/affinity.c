/*
 * Which CPUs each thread of the title runs on, chosen in /app0/env.txt so that one build tries them all:
 *
 *   BRAWL_AFFINITY_GAME=2        the game thread (the main one, which runs the recompiled code and its fibers)
 *   BRAWL_AFFINITY_GX=4          Aurora's GX thread
 *   BRAWL_AFFINITY_OTHER=6-12    every other thread the title creates
 *
 * A value is a list of CPUs ("2", "2,3", "0,6-12"); the title has CPUs 0 to 12. A thread without a variable of its
 * own takes OTHER's, and without OTHER the CPUs the title started with. Each change is logged with the mask asked for
 * and the mask read back from the system. With none of the three set, nothing here runs.
 *
 * The idea of placing a title's threads is PS5_WindWakerHD's ps5/src/threads_ps5.cpp (Mihawk, MIT).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <ps5platform/kernel.h>

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "../include/ps5_cpu_list.h"
#include "../include/ps5_profile.h"

/* The platform's thread wrap (2 MiB stacks in direct memory), renamed by tools/link-title.sh so that this file
 * stands in front of it. */
int ps5_platform_pthread_create(pthread_t *thread, const pthread_attr_t *attributes, void *(*start)(void *),
                                void *argument);

static uint64_t game_cpus, gx_cpus, other_cpus; /* all 0 until affinity_start finds a variable */

static void
place(const char *who, uint64_t cpus)
{
   const int32_t set = scePthreadSetaffinity(pthread_self(), cpus);
   uint64_t has = 0;
   const int32_t get = scePthreadGetaffinity(pthread_self(), &has);
   printf("affinity: %s: asked 0x%llx, has 0x%llx%s (set %#x, get %#x)\n", who, (unsigned long long)cpus, (unsigned long long)has, set == 0 && has == cpus ? "" : " NOT AS ASKED",
          (unsigned)set, (unsigned)get);
}

static uint64_t
variable(const char *name)
{
   const char *const text = getenv(name);
   if (!text || !*text)
      return 0;
   const uint64_t mask = ps5_cpu_list(text);
   if (!mask)
      printf("affinity: %s=%s is not a list of CPUs: ignored\n", name, text);
   return mask;
}

/* console.c calls it on the main thread, as soon as env.txt is in the environment */
void
ps5_affinity_start(void)
{
   const uint64_t game = variable("BRAWL_AFFINITY_GAME");
   const uint64_t gx = variable("BRAWL_AFFINITY_GX");
   uint64_t other = variable("BRAWL_AFFINITY_OTHER");
   if (!game && !gx && !other)
      return;
   /* The platform counts the title's CPUs from the first asking thread's mask and keeps the answer: ask before the
    * main thread is narrowed, or hardware_concurrency would answer the game thread's one. */
   const long cpus = sysconf(_SC_NPROCESSORS_ONLN);
   uint64_t all = 0;
   if (scePthreadGetaffinity(pthread_self(), &all) != 0 || !all) {
      printf("affinity: the title's mask cannot be read: nothing is placed\n");
      return;
   }
   if (!other)
      other = all;
   printf("affinity: ps5_affinity_start at %p; %ld CPUs (0x%llx); asked game 0x%llx, gx 0x%llx, others 0x%llx\n",
          (void *)ps5_affinity_start, cpus, (unsigned long long)all, (unsigned long long)game, (unsigned long long)gx, (unsigned long long)other);
   game_cpus = game;
   gx_cpus = gx;
   other_cpus = other;
   if (game)
      place("game thread", game);
}

void
ps5_affinity_gx(void)
{
   if (gx_cpus)
      place("GX thread", gx_cpus);
}

struct start {
   void *(*routine)(void *);
   void *argument;
};

static void *
placed_start(void *opaque)
{
   const struct start start = *(struct start *)opaque;
   free(opaque);
   /* the start routine names the thread: its address, moved by what ps5_affinity_start's line says, in title.elf */
   char who[40];
   snprintf(who, sizeof who, "thread %p", (void *)start.routine);
   place(who, other_cpus);
   return start.routine(start.argument);
}

int
__wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attributes, void *(*routine)(void *), void *argument)
{
   struct start *start;
   if (!other_cpus || !(start = malloc(sizeof *start)))
      return ps5_platform_pthread_create(thread, attributes, routine, argument);
   start->routine = routine;
   start->argument = argument;
   const int result = ps5_platform_pthread_create(thread, attributes, placed_start, start);
   if (result != 0)
      free(start);
   return result;
}
