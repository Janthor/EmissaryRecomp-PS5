/*
 * What the runtime tells the port's profiling instruments (src/sampler.c, src/affinity.c). Both are off unless
 * /app0/env.txt asks for them, and then these calls do nothing.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* The game thread: a re-run (rolled back) advance starts (1) or ends (0). BRAWL_SAMPLE samples only inside one. */
void ps5_sampler_resim(int resimulating);

/* Reads BRAWL_AFFINITY_* and places the calling (main) thread; once, before the title creates any thread. */
void ps5_affinity_start(void);

/* The calling thread is the GX thread: BRAWL_AFFINITY_GX is its set of CPUs. */
void ps5_affinity_gx(void);

#ifdef __cplusplus
}
#endif
