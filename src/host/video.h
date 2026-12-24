// SPDX-License-Identifier: GPL-3.0-or-later
/* video.h - the picture on the window, by Direct3D 11. */
#ifndef VIDEO_H
#define VIDEO_H
#include <stdbool.h>
#include <stdint.h>

enum { CRT_OFF, CRT_SCANLINES, CRT_TUBE, CRT_COUNT };    /* plain; scanlines; scanlines, mask, glow and curve */
typedef struct {
    int crt;                 /* CRT_* */
    bool tv_shape;           /* the picture 4:3 as on a television, else square pixels */
    bool integer;            /* whole multiples of the picture's lines only */
} VideoOptions;

bool video_init(void *hwnd, int game_lines);             /* game_lines: how many the game's own picture has */
void video_resize(int w, int h);
/* 0xffRRGGBB, pitch in pixels; k: how many of its pixels, each way, make one of the game's. world: the picture has
 * pixels of a television's shape however wide it is (else it is a whole screen, 4:3). */
void video_picture(const uint32_t *px, int pitch, int w, int h, int k, bool world);
/* A 320 x h layer in front, as large as on the game's own screen whatever the picture shows; NULL: none. 0: clear. */
void video_overlay(const uint32_t *px, int pitch, int h);
/* Text over everything, in window pixels near the top left corner, 0xAARRGGBB; NULL: none. At most VIDEO_NOTE squared. */
#ifdef __vita__
#define VIDEO_NOTE 960
#else
#define VIDEO_NOTE 2048
#endif
#define VIDEO_NOTE_AT(win_h) ((win_h) / 60)              /* its distance from the corner */
void video_note(const uint32_t *px, int w, int h);
void video_draw(const VideoOptions *o, bool vsync);
bool video_save(const char *path);                                   /* what the window shows, as .ppm */
void video_quit(void);
#endif
