// SPDX-License-Identifier: GPL-3.0-or-later
/* opn2_split.c - Nuked-OPN2 (third_party/nuked-opn2, LGPL) and, beside it, the part of the chip that the games can read:
 * its timers and its busy flag, clock for clock as in the whole chip, for sound.c when the whole one runs on another
 * processor core. */
#include "../../third_party/nuked-opn2/ym3438.c"
#include "opn2_split.h"

static void one(ym3438_t *c)
{
    OPN2_DoIO(c);
    OPN2_DoTimerA(c);
    OPN2_DoTimerB(c);
    if (c->write_a_en || c->write_d_en) OPN2_DoRegWrite(c);
    c->cycles = (c->cycles + 1) % 24;
    c->channel = c->cycles % 6;
}

void OPN2_ClockTimers(ym3438_t *c, unsigned n)
{
    while (n) {
        /* From the seventh clock of a sample to its end the timers rest, unless a write is on its way. */
        if (c->cycles >= 6 && !(c->write_a | c->write_d | c->write_a_en | c->write_d_en | c->write_busy | c->busy | c->timer_a_reset | c->timer_b_reset |
                                c->timer_a_overflow | c->timer_b_overflow | c->timer_a_load_latch | c->timer_b_load_latch | c->mode_test_21[2])) {
            unsigned k = 24 - c->cycles;
            if (k > n) k = n;
            c->cycles = (c->cycles + k) % 24;
            c->channel = c->cycles % 6;
            n -= k;
            continue;
        }
        one(c);
        n--;
    }
}
