// SPDX-License-Identifier: GPL-3.0-or-later
/* opn2_split.h - see opn2_split.c. */
#ifndef OPN2_SPLIT_H
#define OPN2_SPLIT_H
#include "ym3438.h"
void OPN2_ClockTimers(ym3438_t *chip, unsigned clocks);     /* OPN2_Write and OPN2_Read work on it as on a whole chip */
#endif
