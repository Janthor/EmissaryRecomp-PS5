/*
 * The display's timing, from the VideoOut handle the Vulkan driver opens and keeps to itself:
 * link-title.sh puts __wrap_sceVideoOutSubmitFlip in front of the driver's flips, the first one gives the
 * handle, and a thread of ours waits for each vblank on it. Neither the game nor the presenter ever waits.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <pthread.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

#include <ps5_present.h>
#include <ps5platform/videoout.h>

uint64_t sceKernelGetTscFrequency(void);
int __real_sceVideoOutSubmitFlip(int32_t handle, int32_t buffer_index, uint32_t mode, int64_t argument);

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct ps5_vblank vblanks;
static struct ps5_flip_stats stats;
static int video_handle = -1;
/* The swapchain has three images (the driver's least), so two flips can wait to show: four slots of each
 * are room enough */
#define SLOTS 4
static uint64_t ready[SLOTS];               /* presented, its flip still to be submitted: oldest first */
static unsigned ready_first, ready_count;
static struct {
   int64_t argument;
   uint64_t ready_ns;                       /* 0: nothing to time */
} flips[SLOTS];                             /* submitted, by argument % SLOTS */
static int64_t last_argument;               /* the latest submitted */
/* The output has been seen refreshing at 119.88 Hz; the display follows the frames (VRR) */
static int output_fast, follows_frames;
#define REST_WAITS 5
/* The standing queue. A drop that is not followed by CLEAN flips did not help: the next one then has to wait
 * twice as long, up to DROP_WAIT_MAX. */
#define DROP_WAIT 6
#define DROP_WAIT_MAX (DROP_WAIT << 8)      /* 1536 flips, 26 s */
#define CLEAN 30
static struct {
   unsigned wait, queued, clean;
   int unproven, due;
} drop = {.wait = DROP_WAIT};

static uint64_t
monotonic_ns(void)
{
   struct timespec t;
   clock_gettime(CLOCK_MONOTONIC, &t);
   return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}

/* The argument of the latest flip shown, -1 when the status fails */
static int64_t
shown_argument(uint64_t status[PS5_VIDEO_OUT_FLIP_STATUS_WORDS])
{
   if (sceVideoOutGetFlipStatus(video_handle, status) != 0)
      return -1;
   return (int64_t)status[PS5_VIDEO_OUT_FLIP_STATUS_SHOWN_ARGUMENT];
}

/* A game frame's flip being submitted, behind one still to show or not. Behind one, it shows a refresh later
 * than it could, and with the game's clock on the display's so does every flip after it. Under lock. */
static void
count_queued(int queued)
{
   if (!queued) {
      drop.queued = 0;
      if (++drop.clean >= CLEAN) {
         drop.wait = DROP_WAIT;
         drop.unproven = 0;
      }
      return;
   }
   drop.clean = 0;
   if (++drop.queued < drop.wait)
      return;
   drop.queued = 0;
   drop.due = 1;
   if (drop.unproven && drop.wait < DROP_WAIT_MAX)
      drop.wait *= 2;
   drop.unproven = 1;
}

/* A measured period, against one of the two */
static int
within_2_percent(uint64_t period, uint64_t nominal)
{
   return period >= nominal - nominal / 50 && period <= nominal + nominal / 50;
}

/* The display's period with nothing flipped yet, the median of a few vblank intervals. A VRR display then
 * refreshes at a rate of its own, neither of the output's two: from then on it follows the frames, so its
 * vblanks say when we flipped and not when it will refresh, and no clock is locked to them. */
static void
look_before_first_flip(int handle)
{
   uint64_t intervals[REST_WAITS], last;
   if (sceVideoOutWaitVblank(handle) != 0)
      return;
   last = monotonic_ns();
   for (unsigned i = 0; i < REST_WAITS; i++) {
      if (sceVideoOutWaitVblank(handle) != 0)
         return;
      const uint64_t now = monotonic_ns();
      ps5_sorted_add(intervals, i, now - last);
      last = now;
   }
   const uint64_t period = intervals[REST_WAITS / 2];
   pthread_mutex_lock(&lock);
   output_fast = within_2_percent(period, PS5_PERIOD_11988_NS);
   follows_frames = !output_fast && !within_2_percent(period, PS5_PERIOD_5994_NS);
   pthread_mutex_unlock(&lock);
   printf("ps5: vblank %.3f ms before the first flip%s\n", period / 1e6,
          follows_frames ? ": a VRR display, the game's clock stays at 59.94 Hz" : "");
}

/* A vblank woke us at now */
static void
vblank(uint64_t now)
{
   pthread_mutex_lock(&lock);
   ps5_vblank_add(&vblanks, now);
   uint64_t status[PS5_VIDEO_OUT_FLIP_STATUS_WORDS] = {0};
   const int64_t argument = shown_argument(status);
   for (unsigned i = 0; i < SLOTS; i++) {
      if (!flips[i].ready_ns || flips[i].argument > argument)
         continue;
      if (flips[i].argument == argument) {
         /* Word 2 is the counter's value at the flip on the PS4, not measured here: taken only when it
          * names a moment of the last three refreshes */
         uint64_t shown = now;
         const uint64_t age = __builtin_ia32_rdtsc() - status[2];
         const uint64_t hz = sceKernelGetTscFrequency();
         const uint64_t age_ns = hz && age < hz ? age * 1000000000u / hz : UINT64_MAX;
         if (age_ns <= 3 * PS5_PERIOD_5994_NS) {
            shown = now - age_ns;
            stats.stamped++;
         }
         const uint64_t taken = shown > flips[i].ready_ns ? shown - flips[i].ready_ns : 0;
         stats.flips++;
         stats.total_ns += taken;
         if (taken > stats.max_ns)
            stats.max_ns = taken;
      }
      flips[i].ready_ns = 0; /* one passed over while we did not wake goes untimed */
   }
   pthread_mutex_unlock(&lock);
}

static void *
vblank_thread(void *unused)
{
   (void)unused;
   for (;;) {
      if (sceVideoOutWaitVblank(video_handle) != 0) {
         usleep(100000);
         continue;
      }
      vblank(monotonic_ns());
   }
   return NULL;
}

/* Called under lock */
static void
start_vblank_thread(int handle)
{
   pthread_attr_t attributes;
   pthread_t thread;
   video_handle = handle;
   if (pthread_attr_init(&attributes) != 0)
      return;
   /* a thread's default stack is 64 KiB outside the platform layer */
   pthread_attr_setstacksize(&attributes, 256 << 10);
   pthread_create(&thread, &attributes, vblank_thread, NULL);
   pthread_attr_destroy(&attributes);
}

int
__wrap_sceVideoOutSubmitFlip(int32_t handle, int32_t buffer_index, uint32_t mode, int64_t argument)
{
   /* Here and not at sceVideoOutOpen: the driver has finished choosing the output's mode by now, and
    * measures it with vblank waits of its own. Only the driver's flip thread comes here. */
   if (video_handle < 0)
      look_before_first_flip(handle);
   pthread_mutex_lock(&lock);
   if (video_handle < 0)
      start_vblank_thread(handle);
   uint64_t ready_ns = 0;
   if (ready_count) {
      ready_ns = ready[ready_first];
      ready_first = (ready_first + 1) % SLOTS;
      ready_count--;
   }
   /* Seen here and not at the present: with the GPU taking over half a refresh, a present finds the flip before
    * it still to show and yet its own flip, submitted later, does not. Only game frames count, but any flip that
    * finds nothing waiting shows that no queue stands: at 119.88 Hz an inserted frame slower than the game's
    * own makes the game's next flip wait, and no other. */
   uint64_t status[PS5_VIDEO_OUT_FLIP_STATUS_WORDS] = {0};
   const int64_t shown = shown_argument(status);
   const int queued = shown >= 0 && shown < last_argument;
   if (ready_ns)
      count_queued(queued);
   else if (!queued)
      drop.queued = 0;
   last_argument = argument;
   flips[argument % SLOTS].argument = argument;
   flips[argument % SLOTS].ready_ns = ready_ns;
   pthread_mutex_unlock(&lock);
   return __real_sceVideoOutSubmitFlip(handle, buffer_index, mode, argument);
}

int
ps5_present(uint64_t ready_ns)
{
   pthread_mutex_lock(&lock);
   if (ready_count < SLOTS) {
      ready[(ready_first + ready_count) % SLOTS] = ready_ns;
      ready_count++;
   }
   const int due = drop.due;
   drop.due = 0;
   pthread_mutex_unlock(&lock);
   return due;
}

/* The vblank measured now, whether or not the display follows the frames */
static int
measured_vblank(uint64_t *period_ns, uint64_t *vblank_ns)
{
   pthread_mutex_lock(&lock);
   const int known = ps5_vblank_estimate(&vblanks, period_ns, vblank_ns);
   if (known) {
      /* A VRR display that was not caught at rest: a 119.88 Hz output never slows to 59.94 Hz by itself */
      if (within_2_percent(*period_ns, PS5_PERIOD_11988_NS))
         output_fast = 1;
      else if (output_fast && !follows_frames) {
         follows_frames = 1;
         printf("ps5: vblank %.3f ms on a 119.88 Hz output: a VRR display, the game's clock stays at 59.94 Hz\n",
                *period_ns / 1e6);
      }
   }
   pthread_mutex_unlock(&lock);
   /* The waits stopped coming */
   return known && monotonic_ns() - *vblank_ns < 500000000u;
}

int
ps5_vblank_read(uint64_t *period_ns, uint64_t *vblank_ns)
{
   const int measured = measured_vblank(period_ns, vblank_ns);
   return measured && !follows_frames;
}

void
ps5_flip_take(struct ps5_flip_stats *out)
{
   uint64_t period = 0, at = 0;
   if (!measured_vblank(&period, &at))
      period = 0;
   pthread_mutex_lock(&lock);
   *out = stats;
   stats = (struct ps5_flip_stats){0};
   pthread_mutex_unlock(&lock);
   out->period_ns = period;
}
