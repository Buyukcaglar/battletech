// SPDX-License-Identifier: GPL-3.0-or-later
/* options.h - a game's settings, GAME.ini: read and written by the window program. */
#ifndef OPTIONS_H
#define OPTIONS_H
#include "video.h"
#include "view.h"

typedef struct Options {
    VideoOptions video;
    ViewOptions view;
    bool full;                               /* starts as full screen */
    int canvas;                              /* DOS: what plays as the Roland Sound Canvas, CANVAS_* of synth.h */
    bool slow;                               /* BattleTech: slower with many enemies, as on the console */
    int mech;                                /* BattleTech: whose mech the player has; 0: the own */
    bool voices;                             /* BattleTech: a voice does not silence the other sounds, and a sound that is cut off plays on */
    bool far_on;                             /* BattleTech: enemies beyond the console's screen attack, in a wider picture */
    int slot;                                /* of the quicksaves, from 1 */
    int scale;                               /* the window's first size: times the game's lines */
} Options;
enum { SCALE_MIN = 1, SCALE_MAX = 8, SLOTS = 5 };
#define OPTIONS_DEFAULT {{CRT_OFF, true, false}, {true, true, 0}, false, 0, false, 0, true, false, 1, 3}

/* the keys and buttons of input.c, too, after its input_init. What the file does not have stays as it is. */
void options_load(const char *path, Options *o);
bool options_save(const char *path, const Options *o);

extern const char *const crt_name[CRT_COUNT];
const char *zoom_name(int zoom);             /* "100%"; the same buffer at every call */
#endif
