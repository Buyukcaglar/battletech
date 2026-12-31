// SPDX-License-Identifier: GPL-3.0-or-later
/* view.h - what of the game's world is shown: widescreen, zoom and the motion between two ticks. Uses scene.h. */
#ifndef VIEW_H
#define VIEW_H

#include <stdbool.h>
#include <stdint.h>

#define VIEW_ZOOM_IN (-6)                /* steps of 2^(1/6): twice as large */
#define VIEW_ZOOM_OUT 8                  /* two and a half times as much */
#ifdef __vita__
#define VIEW_MAX_W 1152                  /* of view_draw's picture: enough for the farthest zoom on 960x544 */
#define VIEW_MAX_H 640
#else
#define VIEW_MAX_W 4096
#define VIEW_MAX_H 2048
#endif

/* A pixel of the world's picture: its colour, or (PS Vita, where memory is the narrow place) the number of its colour, which
 * the GPU looks up in view_colors. */
#ifdef __vita__
#define VIEW_INDEXED
typedef uint8_t ViewPixel;
extern uint32_t view_colors[256];        /* 0xffRRGGBB, set by view_draw */
#else
typedef uint32_t ViewPixel;
#endif

typedef struct ViewOptions {
    bool wide;                           /* as wide as the window */
    bool smooth;                         /* motion between ticks; shows everything up to one tick late */
    int zoom;                            /* VIEW_ZOOM_IN..VIEW_ZOOM_OUT, 0: as the game */
} ViewOptions;

extern ViewOptions view_opt;
extern const bool scene_exists;          /* false: only the game's own picture is there */

void view_init(void);
/* for scene.c, which follows the game: takes the world as the game has it now (NULL: not wanted); that one is on the
 * screen from now on; the screen shows something else; the one shown, if any; since which frame */
struct Scene;
struct SceneWhere;
struct Scene *view_take(const struct SceneWhere *at);
void view_show(struct Scene *s);
void view_lost(void);
struct Scene *view_scene(void);
unsigned view_frame(void);
/* The window's shape in game pixels (width by height), known before the next tick. */
void view_shape(double pixels_wide_by_high);
bool view_place(int *x, int *y, int *w, int *h);         /* the part of the world that is shown; false: only the game's own picture */
#ifdef __vita__
extern unsigned view_clock;              /* the frame `ahead` counts from: the game's own number runs on meanwhile */
#endif
/* Draws the world as it is `ahead` frames (0..1) after the last frame, at most max_h lines high, and gives its size
 * and how many of its pixels a game pixel has. False: the game's own picture  is the one to show. */
bool view_draw(double ahead, int max_h, ViewPixel *out, int pitch, int *w, int *h, int *k);

#endif
