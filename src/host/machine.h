// SPDX-License-Identifier: GPL-3.0-or-later
/* machine.h - what the window program (main.c) needs of a machine: genesis_host.c and dos_host.c. */
#ifndef MACHINE_H
#define MACHINE_H
#include <stdbool.h>
#include <stdint.h>

extern const char game_title[], game_id[], game_sha1[];      /* made by tools/build.py */

typedef struct Machine {
    int w, h;                                   /* the game's own picture */
    double rate;                                /* sound: samples a second */
    const char *screen;                         /* whose proportions "Television" are */
    const char *notes[2];                       /* more about the keys, for the panel; "" if nothing */
    const char *file;                           /* what to ask the player for, when the game's file is not there */
    bool roland;                                /* it can play as a Sound Canvas: Options.canvas counts */
} Machine;
extern const Machine mach;

extern int mach_canvas;                         /* Options.canvas, set before the start */
extern bool mach_slow;                          /* Options.slow */
bool mach_slows(void);                          /* the console was too slow for the game at times: Options.slow counts */
extern int mach_mech;                           /* Options.mech */
extern bool mach_voices;                        /* Options.voices */
extern bool mach_far;                           /* Options.far */
bool mach_restart(bool now);                    /* can the game be started anew without leaving the program? now: do it, between two frames */
extern bool mach_twin;                          /* pad 0 has PAD_TORSO bits */
int mach_mechs(void);                           /* how many other mechs there are; 0: not this game, and no torso either */
const char *mach_start(const char *path, const char *base);     /* path: the user's (NULL: none), base: beside the program;
                                                                   returns what is wrong, NULL: it runs */
bool mach_accepts(const char *path);             /* is this the file, or for a DOS game the folder, the program was made from? */
double mach_hz(void);                           /* pictures a second, now */
bool mach_frame(uint16_t pad0, uint16_t pad1);  /* until the next picture; PAD_*. False: the game has ended */
const char *mach_save(const char *path);        /* a quicksave, between two frames; returns what is wrong, NULL: done */
const char *mach_load(const char *path);        /* what is wrong: the game goes on as it was */
uint32_t mach_frame_no(void);                   /* a load may take it back */
int mach_audio(int16_t *out, int max);          /* stereo samples made since the last call */
const uint32_t *mach_picture(int *pitch, int *w, int *h);       /* 0xffRRGGBB */
extern const bool mach_overlay_stays;            /* its pixels are left alone until the call after the next */
unsigned mach_overlay_no(void);                 /* after mach_overlay: another number if it is not the same picture as before */
const uint32_t *mach_overlay(int *h);           /* what lies in front of the world, 320 wide, 0: clear; NULL: nothing */
void mach_key(int scancode, bool down);         /* every other key of the keyboard (SDL_Scancode) */
bool mach_menu(void);                           /* the game shows a menu of its own that is worked by F keys: they are its now */
void mach_poke(unsigned addr, unsigned word);   /* for tests */
#endif
