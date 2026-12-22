// SPDX-License-Identifier: GPL-3.0-or-later
/* sound.c - the sound side: the Z80 with its 8 KB, the YM2612 (Nuked-OPN2) and the PSG.
 *
 * Everything here runs behind the 68000 and catches up when the 68000 touches it and once a line. The output has the
 * YM2612's own rate, 53,267 samples a second; the front end converts it. */
#include "genesis.h"
#include "ym3438.h"
#include "z80.h"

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
static int16_t out[OUT_MAX][2];
static unsigned out_r, out_w;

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
static int16_t clip(int v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }

static void ym_clock(void)
{
    Bit16s b[2];
    OPN2_Clock(&ym, b);
    acc[0] += b[0];
    acc[1] += b[1];
    ym_pos++;
    if (++acc_n == 24) {
        int p = psg_sample();
        if (out_w - out_r < OUT_MAX) {
            static double dc[2];         /* the console's output capacitors take the constant part away (5 Hz) */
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

static void ym_to(double cyc) { int64_t n = (int64_t)(cyc / 6); while (ym_pos < n) ym_clock(); }

static void ym_write(uint32_t port, uint32_t v, double cyc)
{
    ym_to(cyc);
    OPN2_Write(&ym, port & 3, (Bit8u)v);
    ym_clock();                          /* two clocks, so that the next write does not replace this one */
    ym_clock();
}

int gen_audio(int16_t *o, int max)
{
    int n = 0;
    while (n < max && out_r != out_w) {
        o[2 * n] = out[out_r % OUT_MAX][0];
        o[2 * n + 1] = out[out_r % OUT_MAX][1];
        out_r++;
        n++;
    }
    return n;
}

/* ------------------------------------------------------------------ Z80 */
static double znow(void) { return ztime + (double)Z.cyc * 15 / 7; }

static uint8_t zread(void *u, uint16_t a)
{
    (void)u;
    if (a < 0x4000) return zram[a & 0x1fff];
    if (a < 0x6000) { ym_to(znow()); return OPN2_Read(&ym, a & 3); }
    if (a >= 0x8000) return (uint8_t)RB(bank | (a & 0x7fff));
    return 0xff;
}

static void zwrite(void *u, uint16_t a, uint8_t v)
{
    (void)u;
    if (a < 0x4000) zram[a & 0x1fff] = v;
    else if (a < 0x6000) ym_write(a, v, znow());
    else if (a < 0x6100) bank = ((bank >> 1) | (uint32_t)(v & 1) << 23) & 0xff8000;
    else if (a >= 0x7f00 && a < 0x7f20) { if ((a & 0x1f) >= 0x10) { ym_to(znow()); psg_set(v); } }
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
    memset(psg_vol, 15, sizeof psg_vol);
}

bool snd_bus_granted(void) { return busreq || zreset; }

void snd_sync(int64_t cyc)
{
    if (!busreq && !zreset) {
        Z.cyc = 0;
        while (znow() < (double)cyc) z80_step(&Z);
        ztime = znow();
        Z.cyc = 0;
    } else if (ztime < (double)cyc) ztime = (double)cyc;
    ym_to((double)cyc);
}

void snd_bus(bool request, bool reset)
{
    if (reset && !zreset) { zinit(); OPN2_Reset(&ym); }
    busreq = request;
    zreset = reset;
}

void snd_z80_int(bool on)
{
    if (zreset) return;
    if (on) z80_gen_int(&Z, 0xff);
    else Z.int_pending = false;
}

uint32_t snd_z80_space_read(uint32_t a) { snd_sync(M.cyc); Z.cyc = 0; return zread(NULL, (uint16_t)a); }

void snd_z80_space_write(uint32_t a, uint32_t v)
{
    if (a >= 0x4000) snd_sync(M.cyc);
    Z.cyc = 0;
    zwrite(NULL, (uint16_t)a, (uint8_t)v);
}

void psg_write(uint32_t v, int64_t cyc) { snd_sync(cyc); psg_set(v); }
