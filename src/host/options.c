// SPDX-License-Identifier: GPL-3.0-or-later
/* options.c - see options.h. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "input.h"
#include "options.h"

const char *const crt_name[CRT_COUNT] = {"Off", "Scanlines", "Full tube"};

const char *zoom_name(int zoom)
{
    static char t[32];
    snprintf(t, sizeof t, "%.0f%%", 100 * pow(2, -zoom / 6.0));
    return t;
}

void options_load(const char *path, Options *o)
{
    char key[32];
    int v;
    FILE *f = fopen(path, "r");
    if (!f) return;
    while (fscanf(f, " %31[^=]=%d", key, &v) == 2) {
        if (input_load(key, v)) continue;
        if (!strcmp(key, "crt")) o->video.crt = v < 0 || v >= CRT_COUNT ? 0 : v;
        else if (!strcmp(key, "tv_shape")) o->video.tv_shape = v != 0;
        else if (!strcmp(key, "integer")) o->video.integer = v != 0;
        else if (!strcmp(key, "wide")) o->view.wide = v != 0;
        else if (!strcmp(key, "smooth")) o->view.smooth = v != 0;
        else if (!strcmp(key, "zoom")) o->view.zoom = SDL_clamp(v, VIEW_ZOOM_IN, VIEW_ZOOM_OUT);
        else if (!strcmp(key, "full")) o->full = v != 0;
        else if (!strcmp(key, "canvas")) o->canvas = SDL_clamp(v, 0, 2);
        else if (!strcmp(key, "slow")) o->slow = v != 0;
        else if (!strcmp(key, "mech")) o->mech = SDL_clamp(v, 0, 6);
        else if (!strcmp(key, "voices")) o->voices = v != 0;
        else if (!strcmp(key, "far")) o->far_on = v != 0;
        else if (!strcmp(key, "slot")) o->slot = SDL_clamp(v, 1, SLOTS);
        else if (!strcmp(key, "scale")) o->scale = SDL_clamp(v, SCALE_MIN, SCALE_MAX);
    }
    fclose(f);
}

bool options_save(const char *path, const Options *o)
{
    FILE *f = fopen(path, "w");
    if (!f) return false;
    fprintf(f, "crt=%d\ntv_shape=%d\ninteger=%d\nwide=%d\nsmooth=%d\nzoom=%d\nfull=%d\ncanvas=%d\nslow=%d\nmech=%d\nvoices=%d\nfar=%d\nslot=%d\nscale=%d\n", o->video.crt, o->video.tv_shape,
            o->video.integer, o->view.wide, o->view.smooth, o->view.zoom, o->full, o->canvas, o->slow, o->mech, o->voices, o->far_on, o->slot, o->scale);
    input_save(f);
    return fclose(f) == 0;
}
