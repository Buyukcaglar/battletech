// SPDX-License-Identifier: GPL-3.0-or-later
/* scene.h - the game's world beyond the screen's edges, for widescreen, zoom and interpolation.
 *
 * scene_GAME.c lets the game draw its own map and objects around other places than the camera's (gen_borrow), and hands
 * the result here as map pixels and loose sprites in world coordinates. The game itself runs exactly as without it. */
#ifndef SCENE_H
#define SCENE_H

#include <stdbool.h>
#include <stdint.h>
#include "genesis.h"
#include "view.h"

/* for view.c */
#define SCENE_PIC_W vdp_pic_w
#define SCENE_PIC_H vdp_pic_h
#define SCENE_FRAME gen_frame_no
enum { SCENE_JUMP = 12 };                /* the camera's way in a tick that is still a movement */
enum { SCENE_SLOW = 4 };                 /* frames: the longest tick that is drawn in steps */

#define SCENE_VIEW 512                   /* a view's side */
#define SCENE_VIEWS 30
#define SCENE_GRID 256                   /* views lie on multiples of this, so that their maps can be kept */
#define SCENE_SPRITES 160                /* in a view */

typedef struct SceneSprite {
    int x, y;                            /* world */
    uint8_t w, h;                        /* pixels */
    uint32_t obj;                        /* what it belongs to (0: not known); kept while that lives */
    int ax, ay;                          /* where that is: all its sprites move with it */
    int dx, dy;                          /* from here to where that was a tick ago (0, 0: not known, or it jumped) */
} SceneSprite;

typedef struct SceneView {
    int x, y;                            /* world coordinates of map[0] */
    int x0, y0, x1, y1;                  /* the part of the world this view shows */
    const uint8_t *map;                  /* SCENE_VIEW squared; bits 0-5 colour, 0x80: before sprites without priority */
    int sprites;                         /* the first is in front */
    SceneSprite spr[SCENE_SPRITES];
    uint8_t pix[SCENE_SPRITES][32 * 32]; /* as vdp_tile */
} SceneView;

typedef struct SceneWhere {
    int cam_x, cam_y;                    /* the game's camera: the top left corner of its own 320x224 picture */
    int world_w, world_h;
    int focus_x, focus_y;                /* the player */
    int less;                            /* so many of a view's last pixels (right, bottom) are not drawn */
} SceneWhere;

typedef struct Scene {
    bool valid;                          /* the game is showing its world */
    uint32_t tick;                       /* counts the scenes taken */
    SceneWhere at;
    int x, y, w, h;                      /* what is covered */
    int views;
    uint32_t rgb[64];
    uint32_t dark[64], light[64];        /* below a sprite's colours 0x3f and 0x3e, when the hardware's shadows are on */
    bool shadows;
    SceneView v[SCENE_VIEWS];
} Scene;

/* a map kept from tick to tick; key stands for everything in it that can change */
typedef struct SceneMap {
    int x, y;
    uint32_t key, used;
    uint8_t pix[SCENE_VIEW * SCENE_VIEW];
    uint8_t extra[0x3000];               /* what else the game's drawing leaves behind */
} SceneMap;

/* ---- scene_GAME.c */
extern const bool scene_exists;
bool scene_now(SceneWhere *w);           /* true: the world is shown and the game has finished a tick */
extern const bool scene_slows;           /* the console was too slow for this game, and scene_working helps */
bool scene_working(void);                /* the game computes a tick now, and more processor time would make it ready sooner */
extern unsigned scene_ticks, scene_late; /* ticks ready in time; frames in which one was not */
bool scene_busy(void);                   /* when scene_now is false: the game is still at a tick (not at a screen) */
bool scene_view(SceneView *v);           /* between gen_borrow and gen_return: fills v (x, y set, multiples of 8) */

/* what a game allows beyond its own menus. Both are called before every frame. */
extern const int scene_mechs;            /* how many mechs the player can choose from; 0: this game has none */
void scene_mech(int n);                  /* 0: the player's own. Counts from the next mission */
bool scene_twin(bool on);                /* legs and torso by two pads; true: now, the second pad is for the legs */

/* The part of the world that is shown, set before every frame (w 0: only the game's own picture): there, things have to live. */
void scene_reach(int x, int y, int w, int h);
enum { SCENE_HOOKS = 8 };
extern const uint32_t scene_hooks[SCENE_HOOKS];  /* places in the game's code: scene_hook is called when one is reached by a call or a return (odd: none) */
void scene_hook(uint32_t pc);
extern bool scene_voices;                /* BattleTech: a voice no longer silences the other sounds (with snd_tails of sound.c) */
extern bool scene_standby;               /* enemies beyond the game's own screen are there, but do nothing until the player comes near */

void scene_frame(void);                  /* after every frame, before anything is shown: the game's defaults we change */

void scene_state(State *s);              /* what the scene knows of the game's run, for gen_state */

/* ---- scene.c */
extern uint32_t scene_age;               /* belongs to the key of all that is kept: another state was loaded when it is another */
void scene_start(void);                  /* from now on every tick is taken (view.c) */
/* The kept map for this place, or one to fill (*found false). */
SceneMap *scene_map(int x, int y, uint32_t key, bool *found);
/* Finds where the things of s were in prev. */
void scene_link(Scene *s, const Scene *prev);
/* Takes the scene, for the w x h pixels at x, y; s->at comes from scene_now. */
bool scene_take(Scene *s, int x, int y, int w, int h);
/* The colours as they are now (they cycle and fade after the scene was taken). */
void scene_colors(Scene *s);
/* Draws w x h pixels that are 1/k of the game's, from x, y (in these small pixels, too). Things are shown the part t
 * (0..1) of their way from where they were a tick ago. */
void scene_draw(const Scene *s, double t, int k, int x, int y, int w, int h, ViewPixel *out, int pitch);

#endif
