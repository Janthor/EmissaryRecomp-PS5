/* src/videoout.c and include/ps5_present.h on the PC, with the console's VideoOut faked: the vblank's
 * phase, the refused periods, the queue of flips and their timing.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/videoout.c"

static uint64_t shown[PS5_VIDEO_OUT_FLIP_STATUS_WORDS];

int sceVideoOutWaitVblank(int32_t handle) { (void)handle; pause(); return 0; }
int sceVideoOutGetFlipStatus(int32_t handle, uint64_t status[PS5_VIDEO_OUT_FLIP_STATUS_WORDS])
{
   (void)handle;
   memcpy(status, shown, sizeof shown);
   return 0;
}
int __real_sceVideoOutSubmitFlip(int32_t h, int32_t b, uint32_t m, int64_t a) { (void)h; (void)b; (void)m; (void)a; return 0; }
uint64_t sceKernelGetTscFrequency(void) { return 0; } /* no rate: the flip is timed by the vblank wake */

#define CHECK(c) do { if (!(c)) { printf("present_test: line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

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

   /* The queue: every frame presented while the one before waits to show is one refresh late. The sixth in a
    * row says to drop; a present that finds the queue empty starts the count over, and pictures that are not
    * a game frame's do not count. */
   int64_t argument = 8;
   for (int i = 0; i < 5; i++, argument++) {
      __wrap_sceVideoOutSubmitFlip(1, 0, PS5_VIDEO_OUT_FLIP_VSYNC, argument);
      CHECK(!ps5_present(ready_at));
      CHECK(!ps5_present(0));
   }
   shown[PS5_VIDEO_OUT_FLIP_STATUS_SHOWN_ARGUMENT] = argument - 1;
   CHECK(!ps5_present(ready_at));
   shown[PS5_VIDEO_OUT_FLIP_STATUS_SHOWN_ARGUMENT] = argument - 2;
   for (int i = 0; i < 5; i++)
      CHECK(!ps5_present(ready_at));
   CHECK(ps5_present(ready_at));
   CHECK(!ps5_present(ready_at));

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
   puts("present_test: ok");
   return 0;
}
