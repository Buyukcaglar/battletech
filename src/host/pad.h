// SPDX-License-Identifier: GPL-3.0-or-later
/* pad.h - the bits of a controller's state, named after the Genesis' buttons; input.c says what they do in each game. */
#ifndef PAD_H
#define PAD_H
enum { PAD_UP = 1, PAD_DOWN = 2, PAD_LEFT = 4, PAD_RIGHT = 8, PAD_B = 0x10, PAD_C = 0x20, PAD_A = 0x40,
       PAD_START = 0x80, PAD_Z = 0x100, PAD_Y = 0x200, PAD_X = 0x400, PAD_MODE = 0x800,
       PAD_TORSO = 12 };                     /* the four bits from here: the directions of the right stick, when both have their own */
#endif
