/*
 * What every title of this port does around main: standard output and error in klog, the shell's
 * splash dismissed, and a clean end.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <ps5platform/klog.h>

#include <stdio.h>

int sceSystemServiceHideSplashScreen(void);
int sceSystemServiceLoadExec(const char *path, const char *const *argv);
int sceKernelUsleep(unsigned microseconds);

/* First of the constructors, so that the others' messages arrive */
__attribute__((constructor(101))) static void
console_start(void)
{
   ps5_klog_capture_stderr("[emissary] ");
   stdout = stderr;
   sceSystemServiceHideSplashScreen();
}

/* The CRT calls this after main. exit() would be reported as a crash, so the shell is asked to
 * close the title; it does so later, and this must not return. */
void
catchReturnFromMain(int status)
{
   fprintf(stderr, "main returned %d\n", status);
   fflush(NULL);
   sceKernelUsleep(200000); /* the klog thread's last lines */
   sceSystemServiceLoadExec("exit", NULL);
   for (;;)
      sceKernelUsleep(100000);
}
