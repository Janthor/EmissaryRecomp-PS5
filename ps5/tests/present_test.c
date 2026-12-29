/* src/videoout.c and include/ps5_present.h on the PC, with the console's VideoOut faked: the vblank's
 * phase, the refused periods, a VRR display, the queue of flips at 59.94 and 119.88 Hz and their timing.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/videoout.c"

static uint64_t shown[PS5_VIDEO_OUT_FLIP_STATUS_WORDS];

static long vblank_wait_ns; /* what a wait takes; 0: for ever */
static uint64_t monotonic_ns(void);
int sceVideoOutWaitVblank(int32_t handle)
{
   (void)handle;
   if (!vblank_wait_ns)
      pause();
   static uint64_t next; /* spun to, on a fixed grid: a sleep's lateness would move the measure */
   const uint64_t now = monotonic_ns();
   next = (next + (uint64_t)vblank_wait_ns > now ? next : now) + (uint64_t)vblank_wait_ns;
   while (monotonic_ns() < next) {
   }
   return 0;
}
int sceVideoOutGetFlipStatus(int32_t handle, uint64_t status[PS5_VIDEO_OUT_FLIP_STATUS_WORDS])
{
   (void)handle;
   memcpy(status, shown, sizeof shown);
   return 0;
}
int __real_sceVideoOutSubmitFlip(int32_t h, int32_t b, uint32_t m, int64_t a) { (void)h; (void)b; (void)m; (void)a; return 0; }
uint64_t sceKernelGetTscFrequency(void) { return 0; } /* no rate: the flip is timed by the vblank wake */

#define CHECK(c) do { if (!(c)) { printf("present_test: line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

/* The presenter and the display at 59.94 Hz: a game frame presented in the middle of each interval between
 * vblanks, its flip submitted `gpu` later, shown at the first vblank after that and after the flip before it.
 * The frame after a present that says so is dropped, as aurora's presenter does. */
#define P PS5_PERIOD_5994_NS
static struct {
   int64_t argument;
   uint64_t at; /* when it shows */
} queue[8];
static uint64_t sim_now = UINT64_C(1000000000);
static int64_t sim_argument = 1000;

static void show(uint64_t now)
{
   for (int i = 0; i < 8; i++)
      if (queue[i].argument && queue[i].at <= now &&
          queue[i].argument > (int64_t)shown[PS5_VIDEO_OUT_FLIP_STATUS_SHOWN_ARGUMENT])
         shown[PS5_VIDEO_OUT_FLIP_STATUS_SHOWN_ARGUMENT] = queue[i].argument;
}

/* Returns the drops; *behind the flips of the last 60 submitted behind one still to show. `behind_by` flips
 * are queued ahead at the start; `stuck`: the display never catches up, whatever is dropped. */
static int run(int frames, uint64_t gpu, int behind_by, int stuck, int *behind)
{
   sim_now = (sim_now / P + 100) * P;
   uint64_t last_at = sim_now;
   memset(queue, 0, sizeof queue);
   shown[PS5_VIDEO_OUT_FLIP_STATUS_SHOWN_ARGUMENT] = sim_argument;
   for (int i = 0; i < behind_by; i++) {
      __wrap_sceVideoOutSubmitFlip(1, 0, PS5_VIDEO_OUT_FLIP_VSYNC, ++sim_argument);
      last_at += P;
      queue[sim_argument % 8].argument = sim_argument;
      queue[sim_argument % 8].at = last_at;
   }
   int drops = 0, skip = 0;
   *behind = 0;
   for (int i = 0; i < frames; i++, sim_now += P) {
      if (skip) {
         skip = 0;
         drops++;
         continue;
      }
      show(sim_now + P / 2);
      skip = ps5_present(sim_now);
      show(sim_now + P / 2 + gpu);
      if (stuck)
         shown[PS5_VIDEO_OUT_FLIP_STATUS_SHOWN_ARGUMENT] = sim_argument - 1;
      if (i >= frames - 60 && (int64_t)shown[PS5_VIDEO_OUT_FLIP_STATUS_SHOWN_ARGUMENT] < sim_argument)
         ++*behind;
      __wrap_sceVideoOutSubmitFlip(1, 0, PS5_VIDEO_OUT_FLIP_VSYNC, ++sim_argument);
      const uint64_t next = ((sim_now + P / 2 + gpu) / P + 1) * P;
      last_at = next > last_at + P ? next : last_at + P;
      queue[sim_argument % 8].argument = sim_argument;
      queue[sim_argument % 8].at = last_at;
   }
   return drops;
}

/* The same at 119.88 Hz: a game frame every other refresh, presented mid-interval, and with `inserted` a second
 * picture a refresh later, as at Frame rate 120. Each flip is submitted its GPU time after its present (0 ns: 2 to 8
 * ms, drawn anew for each) and after the flip before it. */
#define H PS5_PERIOD_11988_NS
static int run_high(int frames, int inserted, uint64_t gpu_game, uint64_t gpu_inserted, int behind_by, int *behind)
{
   sim_now = (sim_now / H + 100) * H;
   uint64_t last_at = sim_now, submitted = sim_now;
   uint32_t random = 1;
   memset(queue, 0, sizeof queue);
   shown[PS5_VIDEO_OUT_FLIP_STATUS_SHOWN_ARGUMENT] = sim_argument;
   for (int i = 0; i < behind_by; i++) {
      __wrap_sceVideoOutSubmitFlip(1, 0, PS5_VIDEO_OUT_FLIP_VSYNC, ++sim_argument);
      last_at += H;
      queue[sim_argument % 8].argument = sim_argument;
      queue[sim_argument % 8].at = last_at;
   }
   int drops = 0, skip = 0;
   *behind = 0;
   for (int i = 0; i < 2 * frames; i++) {
      const int game = i % 2 == 0;
      if (!game && !inserted)
         continue;
      if (game && skip) {
         skip = 0;
         drops++;
         continue;
      }
      const uint64_t present = sim_now + (uint64_t)i * H + H / 2;
      uint64_t gpu = game ? gpu_game : gpu_inserted;
      if (!gpu) {
         random = random * 1103515245u + 12345u;
         gpu = 2000000 + (random >> 8) % 6000001;
      }
      submitted = present + gpu > submitted ? present + gpu : submitted;
      if (ps5_present(game ? present : 0))
         skip = 1;
      show(submitted);
      if (i >= 2 * frames - 120 && (int64_t)shown[PS5_VIDEO_OUT_FLIP_STATUS_SHOWN_ARGUMENT] < sim_argument)
         ++*behind;
      __wrap_sceVideoOutSubmitFlip(1, 0, PS5_VIDEO_OUT_FLIP_VSYNC, ++sim_argument);
      const uint64_t next = (submitted / H + 1) * H;
      last_at = next > last_at + H ? next : last_at + H;
      queue[sim_argument % 8].argument = sim_argument;
      queue[sim_argument % 8].at = last_at;
   }
   sim_now += 2 * (uint64_t)frames * H;
   return drops;
}

/* 64 vblanks `period` apart up to now, as the thread would have added them */
static void wakes(uint64_t period)
{
   const uint64_t now = monotonic_ns();
   for (int i = 63; i >= 0; i--)
      ps5_vblank_add(&vblanks, now - (uint64_t)i * period);
}

/* What the clock is given: nothing to lock to on a VRR display, caught at rest before the first flip or, on a
 * 119.88 Hz output, by its vblank slowing to 59.94 Hz afterwards */
static void vrr(void)
{
   uint64_t period = 0, at = 0;
   const struct {
      long rest_ns;    /* before the first flip */
      uint64_t then;   /* the vblank's period afterwards */
      int locked;
   } cases[] = {
      {8341667, PS5_PERIOD_11988_NS, 1},   /* 119.88 Hz, no VRR */
      {16683333, PS5_PERIOD_5994_NS, 1},   /* 59.94 Hz, no VRR */
      {20873000, PS5_PERIOD_5994_NS, 0},   /* VRR at rest, the game at 60: its own pace, not the display's */
      {13888000, PS5_PERIOD_11988_NS, 0},  /* VRR, the game at 120 */
      {20873000, PS5_PERIOD_11988_NS, 0},
      {8341667, PS5_PERIOD_5994_NS, 0},    /* VRR not caught at rest: a 119.88 Hz output slowed */
   };
   for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
      output_fast = follows_frames = 0;
      vblanks.count = 0;
      vblank_wait_ns = cases[i].rest_ns;
      look_before_first_flip(1);
      wakes(cases[i].then);
      CHECK(ps5_vblank_read(&period, &at) == cases[i].locked);
      /* the flip report still says what the display does */
      struct ps5_flip_stats taken;
      ps5_flip_take(&taken);
      CHECK(taken.period_ns == cases[i].then);
   }
   vblank_wait_ns = 0;
   output_fast = follows_frames = 0;
   vblanks.count = 0;
}

/* 64 wakes of a display of `period`, the latest at `end`, each late by up to 300 us, one of them by 5 ms */
static int estimate(uint64_t period, uint64_t end, uint64_t *out_period, uint64_t *out_vblank)
{
   struct ps5_vblank v = {0};
   for (int i = 99; i >= 0; i--) {
      uint64_t late = (uint64_t)(i * 7919) % 300000;
      if (i == 10)
         late = 5000000;
      ps5_vblank_add(&v, end - (uint64_t)i * period + late);
   }
   return ps5_vblank_estimate(&v, out_period, out_vblank);
}

int main(void)
{
   const uint64_t end = UINT64_C(1000000000000);
   uint64_t period = 0, at = 0;
   const uint64_t accepted[] = {PS5_PERIOD_5994_NS, PS5_PERIOD_11988_NS, 16666667 /* 60.00 Hz */};
   for (int i = 0; i < 3; i++) {
      CHECK(estimate(accepted[i], end, &period, &at));
      CHECK(llabs((long long)(period - accepted[i])) < 20000);
      /* the phase, to within 1 ms of the true grid, whatever the wakes' lateness */
      const long long off = (long long)(at - end);
      CHECK(llabs(off) < 1000000);
   }
   /* 72, 75, 48 Hz, and a display following a slower game: not the game's clock */
   CHECK(!estimate(13888889, end, &period, &at));
   CHECK(!estimate(13333333, end, &period, &at));
   CHECK(!estimate(20833333, end, &period, &at));
   CHECK(!estimate(16850000, end, &period, &at));
   struct ps5_vblank few = {0};
   ps5_vblank_add(&few, 1);
   CHECK(!ps5_vblank_estimate(&few, &period, &at));

   /* A flip timed from its frame's being ready to the vblank that shows it */
   struct ps5_flip_stats taken;
   const uint64_t ready_at = monotonic_ns();
   video_handle = 1; /* no thread: the vblanks are called by hand */
   CHECK(!ps5_present(ready_at));
   CHECK(__wrap_sceVideoOutSubmitFlip(1, 0, PS5_VIDEO_OUT_FLIP_VSYNC, 7) == 0);
   shown[PS5_VIDEO_OUT_FLIP_STATUS_SHOWN_ARGUMENT] = 6;
   vblank(ready_at + 5000000); /* the previous flip still on screen */
   CHECK(stats.flips == 0);
   shown[PS5_VIDEO_OUT_FLIP_STATUS_SHOWN_ARGUMENT] = 7;
   vblank(ready_at + 21000000);
   vblank(ready_at + 38000000); /* counted once */
   ps5_flip_take(&taken);
   CHECK(taken.flips == 1 && taken.stamped == 0 && taken.total_ns == 21000000 && taken.max_ns == 21000000);
   ps5_flip_take(&taken);
   CHECK(taken.flips == 0);

   /* Two flips waiting, as three images allow: each is timed from its own frame */
   ps5_flip_take(&taken);
   ready_count = 0;
   CHECK(!ps5_present(ready_at));
   __wrap_sceVideoOutSubmitFlip(1, 0, PS5_VIDEO_OUT_FLIP_VSYNC, 100);
   ps5_present(ready_at + 16000000);
   __wrap_sceVideoOutSubmitFlip(1, 1, PS5_VIDEO_OUT_FLIP_VSYNC, 101);
   shown[PS5_VIDEO_OUT_FLIP_STATUS_SHOWN_ARGUMENT] = 100;
   vblank(ready_at + 20000000);
   shown[PS5_VIDEO_OUT_FLIP_STATUS_SHOWN_ARGUMENT] = 101;
   vblank(ready_at + 37000000);
   ps5_flip_take(&taken);
   CHECK(taken.flips == 2 && taken.total_ns == 41000000 && taken.max_ns == 21000000);

   /* A slow GPU is not a queue, though each present finds the flip before it still to show */
   int behind = 0;
   for (uint64_t gpu = 2000000; gpu <= 16000000; gpu += 2000000)
      CHECK(run(200, gpu, 0, 0, &behind) == 0 && behind == 0);
   /* A real one: one drop and it is gone */
   CHECK(run(200, 2000000, 1, 0, &behind) == 1 && behind == 0);
   /* Two deep, as after a long pause: gone within 2 s */
   CHECK(run(120, 2000000, 2, 0, &behind) <= 3 && behind == 0);
   /* One that drops do not cure: they get rarer, not one in seven for ever */
   const int drops = run(3600, 2000000, 0, 1, &behind);
   CHECK(drops > 0 && drops <= 10);

   /* At 119.88 Hz a flip pending at a submit is no queue when others find none: no drop in steady state, at 60 or
    * 120 pictures a second, whatever each takes on the GPU */
   for (int inserted = 0; inserted <= 1; inserted++) {
      for (uint64_t game = 2000000; game <= 8000000; game += 1000000)
         for (uint64_t other = 2000000; other <= 8000000; other += 1000000)
            CHECK(run_high(300, inserted, game, other, 0, &behind) == 0);
      CHECK(run_high(3600, inserted, 0, 0, 0, &behind) == 0);
   }
   /* A real queue of 120 pictures a second still goes with one drop */
   CHECK(run_high(300, 1, 2000000, 2000000, 1, &behind) == 1 && behind == 0);

   vrr();
   puts("present_test: ok");
   return 0;
}
