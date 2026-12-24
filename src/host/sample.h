// SPDX-License-Identifier: GPL-3.0-or-later
/* sample.h - tests on Linux and under qemu-arm: SAMPLE=FILE writes where the program is, a thousand times a second of
 * processor time, from frame SAMPLE_FROM on (tools/samples.py names the functions). */
#ifndef SAMPLE_H
#define SAMPLE_H
#if defined __linux__
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/time.h>
#include <ucontext.h>
static unsigned long sample_pc[1 << 20];
static unsigned sample_n;
static void sample_tick(int s, siginfo_t *i, void *u)
{
    const ucontext_t *c = u;
    (void)s; (void)i;
#ifdef __arm__
    if (sample_n < 1 << 20) sample_pc[sample_n++] = c->uc_mcontext.arm_pc;
#else
    if (sample_n < 1 << 20) sample_pc[sample_n++] = (unsigned long)c->uc_mcontext.gregs[REG_RIP];
#endif
}
static void sample_frame(unsigned frame)
{
    static const struct itimerval every = {{0, 1000}, {0, 1000}};
    struct sigaction a = {0};
    if (!getenv("SAMPLE") || frame != (unsigned)atoi(getenv("SAMPLE_FROM") ? getenv("SAMPLE_FROM") : "0")) return;
    a.sa_sigaction = sample_tick;
    a.sa_flags = SA_SIGINFO | SA_RESTART;
    sigaction(SIGPROF, &a, NULL);
    setitimer(ITIMER_PROF, &every, NULL);
}
static void sample_end(void)
{
    static const struct itimerval never;
    const char *p = getenv("SAMPLE");
    FILE *f = p ? fopen(p, "w") : NULL;
    unsigned i;
    setitimer(ITIMER_PROF, &never, NULL);
    for (i = 0; f && i < sample_n; i++) fprintf(f, "%lx\n", sample_pc[i]);
    if (f) fclose(f);
}
#else
static void sample_frame(unsigned frame) { (void)frame; }
static void sample_end(void) { }
#endif
#endif
