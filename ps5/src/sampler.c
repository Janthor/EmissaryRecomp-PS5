/*
 * A sampling profiler for the game thread while it re-runs a rolled back frame. The console has no profiler a title
 * can use.
 *
 *     BRAWL_SAMPLE=1000        in /app0/env.txt: one sample every 1000 microseconds (below 100: 1000)
 *
 * The thread that calls ps5_sampler_resim is interrupted with SIGUSR2; each time, where it was (its instruction
 * pointer and up to seven return addresses, by frame pointer) is kept, and another thread appends them to
 * /app0/userdata/samples.txt twice a second, for tools/symbolise-samples.py and the title's title.elf. Without the
 * variable there is no signal, no thread and no file.
 *
 * The game thread runs on fiber stacks. The handler runs on a stack of its own, and follows frame pointers only
 * inside the mapping that holds the interrupted stack pointer.
 *
 * From PS5_WindWakerHD's ps5/src/sampler_ps5.cpp, changed for this port. Copyright (C) 2026 Mihawk
 * SPDX-License-Identifier: MIT
 */
#include <ps5platform/context.h>
#include <ps5platform/kernel.h>

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../include/ps5_profile.h"

#define DEPTH 8
#define CAPACITY (1u << 18) /* over four minutes of re-run frames at 1 ms */
#define SAMPLES_FILE "/app0/userdata/samples.txt"

struct sample {
   uintptr_t pc[DEPTH];
};

static struct sample *samples;
static atomic_uint taken;
static atomic_int resimulating;
static pthread_t sampled;
static unsigned period_us;
static FILE *out;

static void
on_sample(int signal_number, siginfo_t *info, void *context)
{
   (void)signal_number;
   (void)info;
   const unsigned at = atomic_load_explicit(&taken, memory_order_relaxed);
   /* a signal that arrives after the advance ended is not a sample of one */
   if (at >= CAPACITY || !atomic_load_explicit(&resimulating, memory_order_relaxed))
      return;
   const int error = errno;
   const ucontext_t *const machine = context;
   uintptr_t *const pc = samples[at].pc;
   uintptr_t frame = (uintptr_t)machine->uc_mcontext.mc_rbp;
   const uintptr_t stack = (uintptr_t)machine->uc_mcontext.mc_rsp;
   void *low = NULL, *high = NULL;
   uint32_t protection = 0;
   const uintptr_t top =
      sceKernelQueryMemoryProtection((void *)stack, &low, &high, &protection) == 0 ? (uintptr_t)high : 0;
   pc[0] = (uintptr_t)machine->uc_mcontext.mc_rip;
   for (int level = 1; level < DEPTH; level++) {
      /* a frame pointer is aligned and between the stack pointer and the stack's end: anything else belongs to code
       * that keeps none, and the walk stops rather than read a wild address */
      if (!frame || frame < stack || frame + 16 > top || (frame & 7)) {
         pc[level] = 0;
         frame = 0;
         continue;
      }
      pc[level] = ((const uintptr_t *)frame)[1];
      const uintptr_t next = ((const uintptr_t *)frame)[0];
      frame = next > frame ? next : 0;
   }
   atomic_store_explicit(&taken, at + 1, memory_order_release);
   errno = error;
}

static void *
writer(void *unused)
{
   (void)unused;
   unsigned written = 0, waited = 0, sent = 0;
   for (;;) {
      usleep(period_us);
      if (atomic_load_explicit(&resimulating, memory_order_relaxed) && pthread_kill(sampled, SIGUSR2) == 0)
         sent++;
      if ((waited += period_us) < 500000)
         continue;
      waited = 0;
      const unsigned have = atomic_load_explicit(&taken, memory_order_acquire);
      if (have == written)
         continue;
      for (; written < have; written++) {
         fputc('s', out);
         for (int level = 0; level < DEPTH && samples[written].pc[level]; level++)
            fprintf(out, " %lx", (unsigned long)samples[written].pc[level]);
         fputc('\n', out);
      }
      fprintf(out, "sent %u taken %u\n", sent, have);
      if (fflush(out) != 0) {
         printf("sampler: %s: %s\n", SAMPLES_FILE, strerror(errno));
         return NULL;
      }
   }
}

/* Where the console loaded what the title imports: the samples taken in a system module (libc, libkernel) are named
 * by the nearest of these below them in the same mapping. */
#define IMPORTS(X)                                                                                                   \
   X(memcpy) X(memmove) X(memset) X(memcmp) X(memchr) X(strlen) X(strcmp) X(strncmp) X(strchr) X(strncpy)            \
   X(snprintf) X(vsnprintf) X(strtoul) X(sin) X(cos) X(sinf) X(cosf) X(atan2f) X(powf) X(expf) X(logf) X(fmodf)      \
   X(pthread_self) X(pthread_getspecific) X(pthread_once) X(pthread_mutex_lock) X(pthread_mutex_unlock)              \
   X(pthread_mutex_trylock) X(pthread_cond_wait) X(pthread_cond_timedwait) X(pthread_cond_signal)                    \
   X(pthread_cond_broadcast) X(pthread_rwlock_rdlock) X(pthread_rwlock_unlock) X(_umtx_op) X(nanosleep) X(usleep)    \
   X(sched_yield) X(sceKernelUsleep) X(sceKernelClockGettime)

#define DECLARE(name) extern void import_##name(void) __asm__(#name);
IMPORTS(DECLARE)

static void
write_import(const char *name, void (*at)(void))
{
   void *low = NULL, *high = NULL;
   uint32_t protection = 0;
   if (sceKernelQueryMemoryProtection((void *)at, &low, &high, &protection) != 0)
      low = high = NULL;
   fprintf(out, "import %s %lx %lx %lx\n", name, (unsigned long)(uintptr_t)at, (unsigned long)(uintptr_t)low,
           (unsigned long)(uintptr_t)high);
}

/* On the game thread, at its first re-run advance. */
static int
start(void)
{
   const char *const text = getenv("BRAWL_SAMPLE");
   if (!text || !*text || strcmp(text, "0") == 0)
      return 0;
   const long asked = strtol(text, NULL, 10);
   period_us = asked >= 100 && asked <= 500000 ? (unsigned)asked : 1000;
   samples = calloc(CAPACITY, sizeof *samples);
   out = samples ? fopen(SAMPLES_FILE, "w") : NULL;
   if (!out) {
      printf("sampler: off: %s: %s\n", SAMPLES_FILE, strerror(errno));
      return 0;
   }
   /* the anchor: where this function is now, against where title.elf has it */
   fprintf(out, "anchor ps5_sampler_resim %lx\nperiod_us %u\n", (unsigned long)(uintptr_t)&ps5_sampler_resim,
           period_us);
#define WRITE(name) write_import(#name, import_##name);
   IMPORTS(WRITE)

   static char handler_stack[64 * 1024] __attribute__((aligned(16)));
   stack_t other;
   memset(&other, 0, sizeof other);
   other.ss_sp = handler_stack;
   other.ss_size = sizeof handler_stack;
   struct sigaction action;
   memset(&action, 0, sizeof action);
   action.sa_sigaction = on_sample;
   action.sa_flags = SA_SIGINFO | SA_RESTART;
   if (sigaltstack(&other, NULL) == 0)
      action.sa_flags |= SA_ONSTACK;
   else
      printf("sampler: sigaltstack: %s: the handler runs on the fiber's stack\n", strerror(errno));
   sigemptyset(&action.sa_mask);
   sampled = pthread_self();
   pthread_t thread;
   if (sigaction(SIGUSR2, &action, NULL) != 0 || pthread_create(&thread, NULL, writer, NULL) != 0) {
      printf("sampler: off: %s\n", strerror(errno));
      return 0;
   }
   pthread_detach(thread);
   printf("sampler: a sample every %u us of re-run advances, to %s\n", period_us, SAMPLES_FILE);
   return 1;
}

void
ps5_sampler_resim(int on)
{
   static int state; /* 0 not asked yet, 1 sampling, -1 off; only the game thread calls */
   if (!state) {
      if (!on)
         return;
      state = start() ? 1 : -1;
   }
   if (state > 0)
      atomic_store_explicit(&resimulating, on, memory_order_relaxed);
}
