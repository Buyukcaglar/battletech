// SPDX-License-Identifier: GPL-3.0-or-later
/* plat.c - see vita.h; and par.h for the worker threads.
 *
 * The program may use three of the console's four cores: the game has the first for itself, the sound chips are on the second
 * (sound.c of both machines, src/dos/synth.cpp), the main loop is on the third, and these two draw the pictures. */
#include <psp2/rtc.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/io/stat.h>
#include <psp2/power.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "par.h"
#include "vita.h"

int _newlib_heap_size_user = 192 * 1024 * 1024;
unsigned int sceUserMainThreadStackSize = 512 * 1024;

static FILE *log_file;
void vita_log(const char *fmt, ...)
{
    va_list a;
    if (!log_file) return;
    fprintf(log_file, "%8.3f ", (double)vita_us() / 1e6);
    va_start(a, fmt);
    vfprintf(log_file, fmt, a);
    va_end(a);
    fputc('\n', log_file);
    fflush(log_file);
}

void vita_date(int64_t unix_time, int out[5])
{
    SceRtcTick utc = {(SceUInt64)(unix_time + 62135596800) * 1000000}, local = utc;      /* microseconds since the year 1 */
    SceDateTime d;
    sceRtcConvertUtcToLocalTime(&utc, &local);
    memset(&d, 0, sizeof d);
    sceRtcSetTick(&d, &local);
    out[0] = d.year; out[1] = d.month; out[2] = d.day; out[3] = d.hour; out[4] = d.minute;
}
uint64_t vita_us(void) { return sceKernelGetProcessTimeWide(); }

/* ---- the drawing threads */
enum { HELPERS = 1 };
enum { PARTS = 16 };                                 /* more than threads: the core that has other work, too, takes fewer */
static struct { void (*fn)(void *, int, int); void *what; atomic_int next; } job;
static void share(void) { int i; while ((i = atomic_fetch_add(&job.next, 1)) < PARTS) job.fn(job.what, i, PARTS); }
static SceUID go[HELPERS], done[HELPERS];

static int helper(SceSize n, void *arg)
{
    const int i = *(const int *)arg;
    (void)n;
    for (;;) {
        sceKernelWaitSema(go[i], 1, NULL);
        share();
        sceKernelSignalSema(done[i], 1);
    }
    return 0;
}

static SceKernelLwMutexWork lock_work[LOCKS];
void par_lock(int which) { sceKernelLockLwMutex(&lock_work[which], 1, NULL); }
void par_unlock(int which) { sceKernelUnlockLwMutex(&lock_work[which], 1); }

void par_run(void (*fn)(void *, int, int), void *what)
{
    static atomic_flag busy = ATOMIC_FLAG_INIT;
    int i;
    if (atomic_flag_test_and_set(&busy)) { fn(what, 0, 1); return; }       /* the other thread has the helper */
    job.fn = fn;
    job.what = what;
    atomic_store(&job.next, 0);
    for (i = 0; i < HELPERS; i++) sceKernelSignalSema(go[i], 1);
    share();
    for (i = 0; i < HELPERS; i++) sceKernelWaitSema(done[i], 1, NULL);
    atomic_flag_clear(&busy);
}

void vita_start(const char *data)
{
    char p[256];
    int i;
    sceIoMkdir("ux0:data", 0777);
    snprintf(p, sizeof p, "%.*s", (int)strlen(data) - 1, data);
    sceIoMkdir(p, 0777);
    snprintf(p, sizeof p, "%slog.txt", data);
    log_file = fopen(p, "w");
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);
    vita_log("%s, processor %d MHz, GPU %d MHz", vita_title_id, scePowerGetArmClockFrequency(), scePowerGetGpuClockFrequency());
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_2);
    for (i = 0; i < LOCKS; i++) sceKernelCreateLwMutex(&lock_work[i], "strike", 0, 0, NULL);
    for (i = 0; i < HELPERS; i++) {
        SceUID t;
        go[i] = sceKernelCreateSema("go", 0, 0, 1, NULL);
        done[i] = sceKernelCreateSema("done", 0, 0, 1, NULL);
        t = sceKernelCreateThread("draw", helper, 0x10000100 - 20, 128 * 1024, 0, SCE_KERNEL_CPU_MASK_USER_1, NULL);
        sceKernelStartThread(t, sizeof i, &i);
    }
}

/* with the word "where" in args.txt: a look 5,000 times a second at what a DOS game's thread does, from WHERE_FROM seconds on */
extern volatile unsigned rec_now __attribute__((weak));
void rec_name(unsigned n, char *to, int size) __attribute__((weak));
static int looker(SceSize n, void *arg)
{
    static unsigned count[65536];
    const uint64_t from = vita_us() + 1000000ull * *(const unsigned *)arg;
    unsigned k, i, total;
    (void)n;
    for (;;) {
        while (vita_us() < from) sceKernelDelayThread(100000);
        for (total = 0; total < 40000; total++) { count[rec_now & 65535]++; sceKernelDelayThread(200); }
        for (k = 0; k < 60; k++) {
            unsigned best = 0;
            char name[32];
            for (i = 1; i < 65536; i++) if (count[i] > count[best]) best = i;
            rec_name(best, name, sizeof name);
            vita_log("where %5.2f%% %s", 100.0 * count[best] / total, name);
            count[best] = 0;
        }
        return 0;
    }
}

void vita_awake(void)
{
    static uint64_t last;
    const uint64_t t = vita_us();
    if (t - last < 1000000) return;
    last = t;
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
}

bool vita_stats;
void vita_count(int what, uint64_t us)
{
    static uint64_t sum[COUNT_KINDS], most[COUNT_KINDS], n[COUNT_KINDS], since;
    uint64_t t;
    if (!vita_stats) return;
    sum[what] += us;
    n[what]++;
    if (us > most[what]) most[what] = us;
    if (what != COUNT_PICTURES || (t = vita_us()) - since < 2000000) return;
    vita_log("in %.1f s: %u pictures, %u game frames; ms mean/worst: game %.2f/%.2f, view %.2f/%.2f, video %.2f/%.2f, scene %.2f/%.2f of a frame, picture worst %.2f", (double)(t - since) / 1e6,
             (unsigned)n[COUNT_PICTURES], (unsigned)n[COUNT_GAME], n[COUNT_GAME] ? (double)sum[COUNT_GAME] / 1e3 / (double)n[COUNT_GAME] : 0, (double)most[COUNT_GAME] / 1e3,
             n[COUNT_VIEW] ? (double)sum[COUNT_VIEW] / 1e3 / (double)n[COUNT_VIEW] : 0, (double)most[COUNT_VIEW] / 1e3,
             n[COUNT_VIDEO] ? (double)sum[COUNT_VIDEO] / 1e3 / (double)n[COUNT_VIDEO] : 0, (double)most[COUNT_VIDEO] / 1e3, n[COUNT_GAME] ? (double)sum[COUNT_MAP] / 1e3 / (double)n[COUNT_GAME] : 0, (double)most[COUNT_MAP] / 1e3, (double)most[COUNT_PICTURES] / 1e3);
    memset(sum, 0, sizeof sum); memset(most, 0, sizeof most); memset(n, 0, sizeof n);
    since = t;
}

int vita_args(char **argv, int max, const char *data)
{
    static char text[4096];
    char p[256], *t;
    size_t n;
    int argc = 1;
    FILE *f;
    argv[0] = "app";
    snprintf(p, sizeof p, "%sargs.txt", data);
    if (!(f = fopen(p, "r"))) return argc;
    n = fread(text, 1, sizeof text - 1, f);
    text[n] = 0;
    fclose(f);
    for (t = strtok(text, " \r\n\t"); t && argc < max; t = strtok(NULL, " \r\n\t")) {
        if (!strcmp(t, "stats")) vita_stats = true;
        else if (!strncmp(t, "where", 5) && &rec_now) {
            static unsigned from;
            from = (unsigned)atoi(t + 5);
            sceKernelStartThread(sceKernelCreateThread("looker", looker, 0x10000100 - 32, 16384, 0, SCE_KERNEL_CPU_MASK_USER_2, NULL), sizeof from, &from);
        }
        else argv[argc++] = t;
    }
    return argc;
}
