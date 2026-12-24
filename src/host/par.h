// SPDX-License-Identifier: GPL-3.0-or-later
/* par.h - work on a picture shared by processor cores: fn(what, part, parts) for each part; returns when all are done. */
#ifndef PAR_H
#define PAR_H
#ifdef __vita__
/* There the game runs on a thread of its own and the pictures are drawn by another (main.c). LOCK_VIEW: which scenes are
 * shown; LOCK_DRAW: a picture is being drawn, or what it is drawn from may change. */
enum { LOCK_VIEW, LOCK_DRAW, LOCKS };
void par_lock(int which);
void par_unlock(int which);
void par_run(void (*fn)(void *what, int part, int parts), void *what);
#else
#define par_lock(which) ((void)0)
#define par_unlock(which) ((void)0)
static inline void par_run(void (*fn)(void *what, int part, int parts), void *what) { fn(what, 0, 1); }     /* one is fast enough */
#endif
#endif
