// SPDX-License-Identifier: GPL-3.0-or-later
/* fm_fast.cpp - the YM2612 by ymfm (third_party/ymfm, Aaron Giles, BSD 3-clause) for sound.c on the PS Vita: a sample at a
 * time and not a clock at a time as Nuked-OPN2, which a core of the console cannot do in time. */
#include "ymfm_opn.h"
#include "fm_fast.h"

namespace {
ymfm::ymfm_interface none;               // its timers and busy flag are not used: opn2_split.c has them
ymfm::ym2612 chip(none);
}

void fm_reset(void) { chip.reset(); chip.write(0, 0x2b); chip.write(1, 0); }
void fm_write(unsigned port, unsigned v) { chip.write(port, (uint8_t)v); }
void fm_sample(int out[2])
{
    ymfm::ym2612::output_data o;
    chip.generate(&o);
    out[0] = o.data[0];
    out[1] = o.data[1];
}
