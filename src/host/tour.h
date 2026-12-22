// SPDX-License-Identifier: GPL-3.0-or-later
/* tour.h - for the tests: moves the player over the whole map, line by line, and notes which parts of it were in the
 * game's own picture. Used by both headless programs. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct {
    int speed, row, first;                               /* pixels a step, pixels between two lines, the line to begin with */
    bool inside;                                         /* the camera must not reach the map's edge: there it would stay */
    int w, h, leg, held, rows, line, x, y;               /* the map's size, once it is known; the line it is in */
    bool done;
    unsigned char seen[512][512];                        /* blocks of 16 pixels */
} tour;

/* px, py: the player; cx, cy: the camera, whose picture is pw by ph; lead: how far the player may be from its middle */
static void tour_step(int *px, int *py, int cx, int cy, int pw, int ph, int w, int h, int lead_x, int lead_y)
{
    const int v = tour.speed, x = *px, y = *py;
    const int mx = tour.inside ? pw / 2 + 8 : 48, my = tour.inside ? ph / 2 + 8 : 48;
    int tx, ty, i, j;
    bool there;
    if (tour.done) return;
    if (tour.w != w || tour.h != h) {
        memset(tour.seen, 0, sizeof tour.seen);
        tour.w = w; tour.h = h; tour.leg = tour.held = 0;
        tour.rows = (h - 2 * my + tour.row - 1) / tour.row + 1;
    }
    for (j = (cy + 15) / 16; (j + 1) * 16 <= cy + ph && j < 512; j++)
        for (i = (cx + 15) / 16; (i + 1) * 16 <= cx + pw && i < 512; i++) if (i >= 0 && j >= 0) tour.seen[j][i] = 1;
    tour.line = tour.first + tour.leg / 2;
    if (tour.line >= tour.rows) { tour.done = true; return; }
    tx = (tour.leg + 1) >> 1 & 1 ? w - mx : mx;
    ty = my + tour.line * tour.row;
    if (ty > h - my) ty = h - my;
    /* there, or the game lets the player go no further */
    tour.held = x == tour.x && y == tour.y ? tour.held + 1 : 0;
    tour.x = x; tour.y = y;
    there = x == tx && y == ty && (!tour.inside || (abs(x - (cx + pw / 2)) < 40 && abs(y - (cy + ph / 2)) < 40));
    if (there || tour.held > (tour.inside ? 240 : 60)) { tour.leg++; tour.held = 0; }
    /* the camera comes after the player only so fast, and stops before some maps' edges */
    if (abs(x - (cx + pw / 2)) > lead_x && (x < cx + pw / 2) == (tx < x)) tx = x;
    if (abs(y - (cy + ph / 2)) > lead_y && (y < cy + ph / 2) == (ty < y)) ty = y;
    *px = tx > x + v ? x + v : tx < x - v ? x - v : tx;
    *py = ty > y + v ? y + v : ty < y - v ? y - v : ty;
}

static void tour_report(FILE *f)
{
    int i, j, n = 0;
    if (!tour.w) return;
    for (j = 0; j < tour.h / 16; j++) for (i = 0; i < tour.w / 16; i++) n += tour.seen[j][i];
    fprintf(f, "tour of %d x %d: %s, lines %d to %d of %d, %.1f%% of the map was in the picture\n", tour.w, tour.h,
            tour.done ? "complete" : "NOT complete", tour.first, tour.line, tour.rows, 100.0 * n / ((tour.w / 16) * (tour.h / 16)));
}
