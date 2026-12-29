/*
 * The console's display, for the runtime's clock and Aurora's presenter (docs/ps5/planos/4.9-atraso.md):
 * the vblank's period and phase, the flips waiting to show and the time from a frame ready to its flip on
 * screen (src/videoout.c; tests/present_test.c runs it on the PC).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef PS5_PRESENT_H
#define PS5_PRESENT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The console's two refresh periods: 59.94 and 119.88 Hz. */
#define PS5_PERIOD_5994_NS UINT64_C(16683333)
#define PS5_PERIOD_11988_NS UINT64_C(8341667)

/* 1 and the period and the latest vblank (CLOCK_MONOTONIC, as std::chrono::steady_clock), or 0: no flip yet,
 * too few vblanks, a period that is neither of the two above, or a display that follows the frames (VRR). */
int ps5_vblank_read(uint64_t *period_ns, uint64_t *vblank_ns);

/* Right before each present: when its frame was ready, 0 for a picture that is not a game frame's own.
 * 1: flips have been queueing up behind one another, drop the next frame. */
int ps5_present(uint64_t ready_ns);

/* The flips since the last call. */
struct ps5_flip_stats {
   uint32_t flips;       /* game frames seen reaching the screen */
   uint32_t stamped;     /* of those, timed by the flip status's own counter (the rest: by the vblank wake) */
   uint64_t total_ns;    /* ready to screen, summed */
   uint64_t max_ns;
   uint64_t period_ns;   /* the vblank's, VRR's too; 0: not measured */
};
void ps5_flip_take(struct ps5_flip_stats *stats);

/* --- The vblank's period and phase, from the times a thread woke at each --------------------------------- */

#define PS5_VBLANK_SAMPLES 64
struct ps5_vblank {
   uint64_t at[PS5_VBLANK_SAMPLES];
   uint32_t count; /* all ever added */
};

static inline void
ps5_vblank_add(struct ps5_vblank *v, uint64_t ns)
{
   v->at[v->count++ % PS5_VBLANK_SAMPLES] = ns;
}

/* Sorts value into the first n of sorted */
static inline void
ps5_sorted_add(uint64_t *sorted, unsigned n, uint64_t value)
{
   for (; n > 0 && sorted[n - 1] > value; n--)
      sorted[n] = sorted[n - 1];
   sorted[n] = value;
}

/* The period is the median interval (a late or missed wake does not move it). The vblank is where the wakes
 * folded onto the latest one begin: a wake is only ever late, but one late by over half a period folds to
 * look early, so the earliest few are passed over. 0 as ps5_vblank_read's. */
static inline int
ps5_vblank_estimate(const struct ps5_vblank *v, uint64_t *period_ns, uint64_t *vblank_ns)
{
   if (v->count < PS5_VBLANK_SAMPLES)
      return 0;
   uint64_t sorted[PS5_VBLANK_SAMPLES];
   for (unsigned i = 0; i < PS5_VBLANK_SAMPLES - 1; i++)
      ps5_sorted_add(sorted, i, v->at[(v->count + i + 1) % PS5_VBLANK_SAMPLES] - v->at[(v->count + i) % PS5_VBLANK_SAMPLES]);
   const uint64_t period = sorted[(PS5_VBLANK_SAMPLES - 1) / 2];
   const uint64_t nominal = period < (PS5_PERIOD_5994_NS + PS5_PERIOD_11988_NS) / 2 ? PS5_PERIOD_11988_NS
                                                                                    : PS5_PERIOD_5994_NS;
   if (period < nominal - nominal / 200 || period > nominal + nominal / 200)
      return 0;
   const uint64_t newest = v->at[(v->count - 1) % PS5_VBLANK_SAMPLES];
   for (unsigned i = 0; i < PS5_VBLANK_SAMPLES; i++)
      ps5_sorted_add(sorted, i, v->at[i] + (newest - v->at[i] + period / 2) / period * period);
   *period_ns = period;
   *vblank_ns = sorted[PS5_VBLANK_SAMPLES / 8];
   return 1;
}

#ifdef __cplusplus
}
#endif

#endif /* PS5_PRESENT_H */
