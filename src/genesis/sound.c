// SPDX-License-Identifier: GPL-3.0-or-later
/* sound.c - the sound side: the Z80 with its 8 KB, the YM2612 (Nuked-OPN2) and the PSG.
 *
 * Everything here runs behind the 68000 and catches up when the 68000 touches it and once a line. The output has the
 * YM2612's own rate, 53,267 samples a second; the front end converts it.
 *
 * With SOUND_THREAD (PS Vita) the chips' sound is made by a thread on another core: what is written to them goes there
 * through a queue with its time, and this side keeps only the timers, which the games read (opn2_split.c). The samples are
 * the same, they only come a little later. */
#include "genesis.h"
#include "ym3438.h"
#ifdef SOUND_THREAD
#include <pthread.h>
#include <semaphore.h>
#include <stdatomic.h>
#include "opn2_split.h"
#ifdef FM_FAST
#include "fm_fast.h"
#endif
#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#endif
#endif
#include "z80.h"
#include <stddef.h>

static uint8_t zram[0x2000];
static z80 Z;
static uint32_t bank;
static bool busreq, zreset = true;
static double ztime;                     /* 68000 clocks the Z80 has been run to */

static ym3438_t ym;
static int64_t ym_pos;                   /* YM2612 clocks done; one is six of the 68000's */
static int32_t acc[2];
static int acc_n;

#define OUT_MAX 8192
#define FM_LEVEL (3 * 6 * 65 / (128.0 * 64))     /* ymfm's samples in the measure of the sum of Nuked-OPN2's 24 */
static int16_t out[OUT_MAX][2];
#ifdef SOUND_THREAD
static atomic_uint out_r, out_w;
#else
static unsigned out_r, out_w;
#endif

/* ------------------------------------------------------------------ PSG */
static uint16_t psg_tone[4];
static int psg_cnt[4], psg_latch;
static uint8_t psg_vol[4], psg_out[4];
static uint16_t psg_lfsr = 0x8000;
static int psg_frac;
static const int16_t psg_level[16] = {2800, 2224, 1767, 1403, 1115, 886, 703, 559, 444, 353, 280, 222, 177, 140, 111, 0};

static void psg_set(uint32_t v)
{
    int ch;
    if (v & 0x80) psg_latch = (v >> 4) & 7;
    ch = psg_latch >> 1;
    if (psg_latch & 1) psg_vol[ch] = v & 15;
    else if (ch == 3) { psg_tone[3] = v & 7; psg_lfsr = 0x8000; }
    else if (v & 0x80) psg_tone[ch] = (uint16_t)((psg_tone[ch] & 0x3f0) | (v & 15));
    else psg_tone[ch] = (uint16_t)((psg_tone[ch] & 15) | (v & 0x3f) << 4);
}

static int psg_sample(void)              /* one YM2612 sample: 144 of the 68000's clocks, 67.2 of the Z80's */
{
    int ticks, t, c, sum = 0;
    psg_frac += 42;                      /* a PSG tick is 16 Z80 clocks: 4.2 a sample */
    ticks = psg_frac / 10;
    psg_frac %= 10;
    for (t = 0; t < ticks; t++) {
        for (c = 0; c < 3; c++)
            if (--psg_cnt[c] <= 0) { psg_cnt[c] = psg_tone[c] ? psg_tone[c] : 1; psg_out[c] ^= 1; }
        if (--psg_cnt[3] <= 0) {
            int n = psg_tone[3] & 3;
            psg_cnt[3] = n == 3 ? (psg_tone[2] ? psg_tone[2] : 1) : 16 << n;
            psg_out[3] ^= 1;
            if (psg_out[3]) {
                int fb = (psg_tone[3] & 4) ? (psg_lfsr ^ psg_lfsr >> 3) & 1 : psg_lfsr & 1;
                psg_lfsr = (uint16_t)(psg_lfsr >> 1 | fb << 15);
            }
        }
        for (c = 0; c < 3; c++) if (psg_tone[c] < 6 || psg_out[c]) sum += psg_level[psg_vol[c]];
        if (psg_lfsr & 1) sum += psg_level[psg_vol[3]];
    }
    return ticks ? sum / ticks : 0;
}

/* ------------------------------------------------------------------ YM2612 */
/* ------------------------------------------------------------------ samples that were cut play on
 * A driver like GEMS plays all samples through the chip's one sample channel: a new one ends the one before. With snd_bank set,
 * the rest of a sample that was cut is played here beside the chip, as the chip would have: the newest stays the chip's, bit for
 * bit. A sample's start is seen by the Z80 reading its 12 bytes in the bank (rate, 3 bytes where, 2 each: skipped, length, loop,
 * end), how far it is by the bytes written to the chip since, and its rate by their times. */
uint32_t snd_bank;                       /* the samples' table in the cartridge; 0: nothing of this */
int snd_bank_count;
bool snd_tails;                          /* the front end's wish */
enum { TAILS = 6, TAIL_MIN = 200, TAIL_LEVEL = 6 };     /* a byte in the measure of acc: 9 bits, times 3, in one of the 24 clocks */
typedef struct Tail { uint32_t at, end, frac, step; int gain; uint8_t pan; } Tail;
static Tail tails[TAILS];
static int tails_on;

static void tail_begin(const Tail *t)
{
    int i, at = 0;
    for (i = 0; i < TAILS; i++) {
        if (tails[i].at >= tails[i].end) { at = i; break; }
        if (tails[i].end - tails[i].at < tails[at].end - tails[at].at) at = i;   /* all busy: the one with the least left */
    }
    tails[at] = *t;
    tails_on = 1;
}

static void tails_mix(void)
{
    int i, on = 0;
    for (i = 0; i < TAILS; i++) {
        Tail *const t = &tails[i];
        int v;
        if (t->at >= t->end) continue;
        v = ((int)g_rom[t->at] - 128) * t->gain;
        if (t->pan & 0x80) acc[0] += v;
        if (t->pan & 0x40) acc[1] += v;
        t->frac += t->step;
        t->at += t->frac >> 16;
        t->frac &= 0xffff;
        on = 1;
    }
    tails_on = on;
}

static int16_t clip(int v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }

static double dc[2];                     /* the console's output capacitors take the constant part away (5 Hz) */
static void sound_clock(void)
{
#ifdef FM_FAST                           /* the whole sample when its last clock comes */
    if (acc_n == 23) {
        int s[2];
        fm_sample(s);
        acc[0] = (int32_t)(s[0] * FM_LEVEL);
        acc[1] = (int32_t)(s[1] * FM_LEVEL);
    }
#else
    Bit16s b[2];
    OPN2_Clock(&ym, b);
    acc[0] += b[0];
    acc[1] += b[1];
#endif
    if (++acc_n == 24) {
        int p = psg_sample();
        if (tails_on) tails_mix();
        if (out_w - out_r < OUT_MAX) {
            int c;
            for (c = 0; c < 2; c++) {
                double v = (acc[c] * 11 + p) * 0.75;
                dc[c] += (v - dc[c]) * 0.0006;
                out[out_w % OUT_MAX][c] = clip((int)(v - dc[c]));
            }
            out_w++;
        }
        acc[0] = acc[1] = acc_n = 0;
    }
}

#ifdef SOUND_THREAD
enum { TO_PSG = 4, TO_RESET = 5, TO_TAIL = 6, QUEUE = 1 << 14 };
static Tail tail_sent[256];              /* by the number in the queue */
static uint8_t tail_no;
static struct { uint32_t at; uint8_t to, v; } queue[QUEUE];
static atomic_uint q_in, q_out;
static atomic_uint goal, reached;        /* YM2612 clocks, low 32 bits: the sound may be made up to goal */
static uint32_t told;
static sem_t work;
static pthread_mutex_t at_work = PTHREAD_MUTEX_INITIALIZER;   /* held while the chips' sound is made */
static bool started;
static ym3438_t timers;
bool gen_sound_wait;

static void sound_to(uint32_t at)
{
    uint32_t n = atomic_load_explicit(&reached, memory_order_relaxed);
#ifdef FM_FAST
    while (n != at) {                    /* nothing happens before a sample's last clock */
        const uint32_t k = at - n < (uint32_t)(23 - acc_n) ? at - n : (uint32_t)(23 - acc_n);
        acc_n += (int)k;
        n += k;
        if (n != at) { sound_clock(); n++; }
    }
#else
    for (; n != at; n++) sound_clock();
#endif
    atomic_store_explicit(&reached, n, memory_order_release);
}

/* all that is wanted up to goal */
static void sound_work(void)
{
    uint32_t to, r;
    to = atomic_load_explicit(&goal, memory_order_acquire);
    while ((r = atomic_load_explicit(&q_out, memory_order_relaxed)) != atomic_load_explicit(&q_in, memory_order_acquire)) {
        const uint32_t at = queue[r % QUEUE].at;
        const uint8_t where = queue[r % QUEUE].to, v = queue[r % QUEUE].v;
        if ((int32_t)(at - to) > 0) break;
        sound_to(at);
        if (where == TO_PSG) psg_set(v);
        else if (where == TO_TAIL) tail_begin(&tail_sent[v]);
#ifdef FM_FAST
        else if (where == TO_RESET) fm_reset();
        else fm_write(where, v);
#else
        else if (where == TO_RESET) OPN2_Reset(&ym);
        else OPN2_Write(&ym, where, v);
#endif
        atomic_store_explicit(&q_out, r + 1, memory_order_release);
    }
    sound_to(to);
}

static void *sound_thread(void *arg)
{
    (void)arg;
#ifdef __vita__
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_1);
    sceKernelChangeThreadPriority(sceKernelGetThreadId(), 0x10000100 - 31);       /* before the drawing there */
#endif
    for (;;) {
        sem_wait(&work);
        pthread_mutex_lock(&at_work);
        sound_work();
        pthread_mutex_unlock(&at_work);
    }
    return NULL;
}

static void tell(void)
{
    told = (uint32_t)ym_pos;
    atomic_store_explicit(&goal, told, memory_order_release);
    sem_post(&work);
}

static void send(uint8_t to, uint32_t v)
{
    const uint32_t w = atomic_load_explicit(&q_in, memory_order_relaxed);
    while (w - atomic_load_explicit(&q_out, memory_order_acquire) >= QUEUE) { tell(); sched_yield(); }
    queue[w % QUEUE].at = (uint32_t)ym_pos;
    queue[w % QUEUE].to = to;
    queue[w % QUEUE].v = (uint8_t)v;
    atomic_store_explicit(&q_in, w + 1, memory_order_release);
}

static void ym_to(double cyc)
{
    const int64_t n = (int64_t)(cyc / 6);
    if (ym_pos >= n) return;
    OPN2_ClockTimers(&timers, (unsigned)(n - ym_pos));
    ym_pos = n;
    if ((uint32_t)ym_pos - told >= 4096) tell();                 /* 3 ms */
}

static void ym_write(uint32_t port, uint32_t v, double cyc)
{
    ym_to(cyc);
    send((uint8_t)(port & 3), v);
    OPN2_Write(&timers, port & 3, (Bit8u)v);
    OPN2_ClockTimers(&timers, 2);        /* two clocks, so that the next write does not replace this one */
    ym_pos += 2;
}

static uint8_t ym_read(uint32_t port) { return OPN2_Read(&timers, port); }
static void ym_reset(void) { send(TO_RESET, 0); OPN2_Reset(&timers); }
static void psg_send(uint32_t v) { send(TO_PSG, v); }
static void tail_send(const Tail *t) { tail_sent[tail_no] = *t; send(TO_TAIL, tail_no++); }

static void sound_start(void)
{
    pthread_t t;
    if (started) return;
    started = true;
    sem_init(&work, 0, 0);
    pthread_create(&t, NULL, sound_thread, NULL);
}
#else
static void ym_to(double cyc) { int64_t n = (int64_t)(cyc / 6); while (ym_pos < n) { sound_clock(); ym_pos++; } }

static void ym_write(uint32_t port, uint32_t v, double cyc)
{
    ym_to(cyc);
    OPN2_Write(&ym, port & 3, (Bit8u)v);
    sound_clock();                       /* two clocks, so that the next write does not replace this one */
    sound_clock();
    ym_pos += 2;
}

static uint8_t ym_read(uint32_t port) { return OPN2_Read(&ym, port); }
static void ym_reset(void) { OPN2_Reset(&ym); }
static void psg_send(uint32_t v) { psg_set(v); }
static void tail_send(const Tail *t) { tail_begin(t); }
static void sound_start(void) { }
#endif

int gen_audio(int16_t *o, int max)
{
    int n = 0;
#ifdef SOUND_THREAD
    if (gen_sound_wait) {                /* the tests want every sample of the frame */
        if (told != (uint32_t)ym_pos) tell();
        while (atomic_load(&reached) != (uint32_t)ym_pos) sched_yield();
    }
#endif
    while (n < max && out_r != out_w) {
        o[2 * n] = out[out_r % OUT_MAX][0];
        o[2 * n + 1] = out[out_r % OUT_MAX][1];
        out_r++;
        n++;
    }
    return n;
}

/* ------------------------------------------------------------------ Z80 */
static struct { uint32_t data, len, played; double first, last; uint8_t rate; } cur;      /* the chip's sample */
static uint8_t ym_reg[2], dac_pan = 0xc0;
static double znow(void);
static void ym_to(double cyc);

/* how fast the chip's sample runs: one byte in as many of the output's samples as its rate says, and slower when the Z80 is busy,
   which is measured once enough was played */
static uint32_t cur_step(void)
{
    if (cur.played >= TAIL_MIN && cur.last > cur.first) return (uint32_t)((cur.played - 1) * 144.0 * 65536 / (cur.last - cur.first));
    return cur.rate ? 65536u / cur.rate : 0;
}

/* the Z80 has read the last byte of sample n's entry */
static void sample_begins(int n)
{
    const uint8_t *const h = g_rom + snd_bank + (uint32_t)n * 12;
    const uint32_t step = cur_step();
    if (snd_tails && cur.played + 64 < cur.len && step) {
        const Tail t = {cur.data + cur.played, cur.data + cur.len, 0, step, TAIL_LEVEL, dac_pan};
        ym_to(znow());
        tail_send(&t);
    }
    cur.data = snd_bank + (h[1] | (uint32_t)h[2] << 8 | (uint32_t)h[3] << 16) + (h[4] | (uint32_t)h[5] << 8);
    cur.len = h[6] | (uint32_t)h[7] << 8;
    cur.rate = h[0] & 15;
    cur.played = 0;
}

static void ym_seen(uint16_t a, uint8_t v)
{
    if (!(a & 1)) { ym_reg[(a >> 1) & 1] = v; return; }
    if (a & 2) { if (ym_reg[1] == 0xb6) dac_pan = v; return; }
    if (ym_reg[0] != 0x2a || cur.played >= cur.len) return;
    cur.last = znow();
    if (!cur.played++) cur.first = cur.last;
}

static double zat(unsigned long n) { return ztime + (double)n * 15 / 7; }
static double znow(void) { return zat(Z.cyc); }
/* the first of its clocks that is not before this time */
static unsigned long zclock(double cyc)
{
    const double d = (cyc - ztime) * 7 / 15;
    unsigned long n = d > 0 ? (unsigned long)d : 0;
    while (zat(n) < cyc) n++;
    while (n && zat(n - 1) >= cyc) n--;
    return n;
}

static uint8_t zread(void *u, uint16_t a)
{
    (void)u;
    if (a < 0x4000) return zram[a & 0x1fff];
    if (a < 0x6000) { ym_to(znow()); return ym_read(a & 3); }
    if (a >= 0x8000) {
        const uint32_t at = bank | (a & 0x7fff);
        if (snd_bank && at - snd_bank < (uint32_t)snd_bank_count * 12 && (at - snd_bank) % 12 == 11) sample_begins((int)((at - snd_bank) / 12));
        return (uint8_t)RB(at);
    }
    return 0xff;
}

static void zwrite(void *u, uint16_t a, uint8_t v)
{
    (void)u;
    if (a < 0x4000) zram[a & 0x1fff] = v;
    else if (a < 0x6000) { if (snd_bank) ym_seen(a, v); ym_write(a, v, znow()); }
    else if (a < 0x6100) bank = ((bank >> 1) | (uint32_t)(v & 1) << 23) & 0xff8000;
    else if (a >= 0x7f00 && a < 0x7f20) { if ((a & 0x1f) >= 0x10) { ym_to(znow()); psg_send(v); } }
    else if (a >= 0x8000) WB(bank | (a & 0x7fff), v);
}

static uint8_t zin(z80 *z, uint8_t p) { (void)z; (void)p; return 0xff; }
static void zout(z80 *z, uint8_t p, uint8_t v) { (void)z; (void)p; (void)v; }

static void zinit(void)
{
    z80_init(&Z);
    Z.read_byte = zread;
    Z.write_byte = zwrite;
    Z.port_in = zin;
    Z.port_out = zout;
}

void snd_reset(void)
{
    zinit();
    OPN2_SetChipType(ym3438_mode_ym2612 | ym3438_mode_readmode);
    OPN2_Reset(&ym);
#ifdef SOUND_THREAD
    OPN2_Reset(&timers);
#endif
#ifdef FM_FAST
    fm_reset();
#endif
    sound_start();
    memset(psg_vol, 15, sizeof psg_vol);
}

bool snd_bus_granted(void) { return busreq || zreset; }

void snd_sync(int64_t cyc)
{
    if (!busreq && !zreset) {
        Z.cyc = 0;
        const unsigned long to = zclock((double)cyc);
        while (Z.cyc < to) z80_step(&Z);
        ztime = znow();
        Z.cyc = 0;
    } else if (ztime < (double)cyc) ztime = (double)cyc;
    ym_to((double)cyc);
}

void snd_bus(bool request, bool reset)
{
    if (reset && !zreset) { zinit(); ym_reset(); }
    busreq = request;
    zreset = reset;
}

void snd_z80_int(bool on)
{
    if (zreset) return;
    if (on) z80_gen_int(&Z, 0xff);
    else Z.int_pending = false;
}

uint32_t snd_z80_space_read(uint32_t a) { snd_sync(gen_now()); Z.cyc = 0; return zread(NULL, (uint16_t)a); }

void snd_z80_space_write(uint32_t a, uint32_t v)
{
    if (a >= 0x4000) snd_sync(gen_now());
    Z.cyc = 0;
    zwrite(NULL, (uint16_t)a, (uint8_t)v);
}

/* What the player has not heard yet of the state before is dropped. */
void snd_state(State *s)
{
#ifdef SOUND_THREAD
    pthread_mutex_lock(&at_work);        /* the thread has nothing to do then: this side does the rest */
    told = (uint32_t)ym_pos;
    atomic_store(&goal, told);
    sound_work();
#endif
    state_mem(s, zram, sizeof zram);
    state_io(s, (uint8_t *)&Z + offsetof(z80, pc), sizeof Z - offsetof(z80, pc));
    STATE(s, bank); STATE(s, busreq); STATE(s, zreset); STATE(s, ztime);
    STATE(s, ym_pos); STATE(s, acc); STATE(s, acc_n); STATE(s, dc);
    STATE(s, psg_tone); STATE(s, psg_cnt); STATE(s, psg_latch); STATE(s, psg_vol); STATE(s, psg_out); STATE(s, psg_lfsr); STATE(s, psg_frac);
#ifdef SOUND_THREAD
    STATE(s, timers);
#endif
#ifdef FM_FAST
    fm_state(s);
#else
    STATE(s, ym);
#endif
    if (!state_saving(s)) { out_r = out_w; memset(tails, 0, sizeof tails); memset(&cur, 0, sizeof cur); }
#ifdef SOUND_THREAD
    told = (uint32_t)ym_pos;
    atomic_store(&goal, told);
    atomic_store(&reached, told);
    pthread_mutex_unlock(&at_work);
#endif
}

void psg_write(uint32_t v, int64_t cyc) { snd_sync(cyc); psg_send(v); }
