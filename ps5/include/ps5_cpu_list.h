/*
 * "2", "2,3" or "0,6-12" as a CPU mask, for BRAWL_AFFINITY_* (src/affinity.c; tools/test-profile.py runs it).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <stdint.h>
#include <stdlib.h>

/* The mask, or 0 when the text is not a list of CPUs from 0 to 63. */
static inline uint64_t
ps5_cpu_list(const char *text)
{
   uint64_t mask = 0;
   for (;;) {
      char *end;
      const unsigned long first = strtoul(text, &end, 10);
      if (end == text)
         return 0;
      unsigned long last = first;
      if (*end == '-') {
         text = end + 1;
         last = strtoul(text, &end, 10);
         if (end == text)
            return 0;
      }
      if (first > last || last > 63)
         return 0;
      for (unsigned long cpu = first; cpu <= last; cpu++)
         mask |= 1ull << cpu;
      if (!*end)
         return mask;
      if (*end != ',')
         return 0;
      text = end + 1;
   }
}
