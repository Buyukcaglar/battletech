// SPDX-License-Identifier: GPL-3.0-or-later
/* m68k_check.c - the runner of m68k_check.py. */
#include <stdio.h>
#include <stdlib.h>
#include "genesis.h"

typedef struct { void (*fn)(void); const char *text; int n; uint16_t w[5]; } Case;
extern const Case cases[];
extern const int ncases;

M68K M;
uint8_t g_rom[ROM_SPACE + 4], g_ram[0x10000 + 4];
static int exc;
uint32_t io_read(uint32_t a, int size) { (void)a; (void)size; return 0; }
void io_write(uint32_t a, uint32_t v, int size) { (void)a; (void)v; (void)size; }
void irq_recheck(void) {}
void SET_SR(uint32_t v) { SET_CCR(v); }
void RTE(void) {}
void rt_bad_pc(void) {}
void rt_exception(int v) { (void)v; exc = 1; }

static uint32_t seed = 12345;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }

int main(int argc, char **argv)
{
    static uint8_t before[0x10004], mine[0x10004];
    int rounds = argc > 1 ? atoi(argv[1]) : 100, n, r, bad = 0, i, skipped = 0;
    interp_init();
    for (i = 0; i < 0x10000; i++) g_ram[i] = (uint8_t)rnd();
    for (i = 0x2000; i < (int)ROM_SPACE; i++) g_rom[i] = (uint8_t)rnd();
    memcpy(before, g_ram, sizeof before);
    for (n = 0; n < ncases; n++) {
        for (r = 0; r < rounds; r++) {
            M68K s, a, b;
            const char *why = NULL;
            memset(&s, 0, sizeof s);
            for (i = 0; i < 8; i++) {
                uint32_t k = rnd();
                s.d[i] = k & 3 ? rnd() : k & 4 ? rnd() & 0xff : k & 8 ? 0x80008000u : (k & 16) ? 0 : 0xffffffffu;
                s.a[i] = 0xff0000u + ((rnd() & 0x7ffe) + 0x4000);
            }
            SET_CCR(rnd());
            s.x = M.x; s.n = M.n; s.z = M.z; s.v = M.v; s.c = M.c;
            s.s = 1; s.ipl = 7; s.pc = 0x1000; s.osp = 0xff3000;
            for (i = 0; i < cases[n].n; i++) put16(g_rom + 0x1000 + 2 * i, cases[n].w[i]);
            M = s;
            exc = 0;
            cases[n].fn();
            a = M;
            if (exc) { skipped++; memcpy(g_ram, before, sizeof before); continue; }
            memcpy(mine, g_ram, sizeof mine);
            memcpy(g_ram, before, sizeof before);
            M = s;
            interp_step();
            b = M;
            for (i = 0; i < 8; i++) if (a.d[i] != b.d[i] || a.a[i] != b.a[i]) why = "registers";
            if ((a.pc ^ b.pc) & 0xffffff) why = "pc";
            /* a division that overflows: N and Z are undefined, C is documented as cleared; Musashi keeps all three */
            if (!strncmp(cases[n].text, "div", 3) && a.v && b.v && !a.c) { b.n = a.n; b.z = a.z; b.c = 0; }
            if (a.x != b.x || a.n != b.n || a.z != b.z || a.v != b.v || a.c != b.c) why = why ? why : "flags";
            if (memcmp(mine, g_ram, sizeof mine)) why = why ? why : "memory";
            memcpy(g_ram, before, sizeof before);
            if (why) {
                printf("DIFFERENT %s: %s\n", why, cases[n].text);
                printf("  mine xnzvc %d%d%d%d%d pc %x  musashi %d%d%d%d%d pc %x\n", a.x, a.n, a.z, a.v, a.c, a.pc,
                       b.x, b.n, b.z, b.v, b.c, b.pc);
                for (i = 0; i < 8; i++)
                    if (a.d[i] != b.d[i] || a.a[i] != b.a[i])
                        printf("  d%d %08x: %08x / %08x   a%d %08x: %08x / %08x\n", i, s.d[i], a.d[i], b.d[i], i,
                               s.a[i], a.a[i], b.a[i]);
                if (++bad >= 40) return 1;
                break;
            }
        }
    }
    printf("%d cases, %d different, %d rounds skipped (exceptions)\n", ncases, bad, skipped);
    return bad != 0;
}
