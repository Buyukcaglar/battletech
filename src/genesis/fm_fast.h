// SPDX-License-Identifier: GPL-3.0-or-later
/* fm_fast.h - see fm_fast.cpp. */
#ifndef FM_FAST_H
#define FM_FAST_H
#include "state.h"
#ifdef __cplusplus
extern "C" {
#endif
void fm_reset(void);
void fm_write(unsigned port, unsigned v);
void fm_sample(int out[2]);              /* one sample: 24 clocks of the chip */
void fm_state(State *s);
#ifdef __cplusplus
}
#endif
#endif
