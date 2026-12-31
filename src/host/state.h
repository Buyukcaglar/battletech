// SPDX-License-Identifier: GPL-3.0-or-later
/* state.h - quicksaves: the whole state of a machine in one file.
 *
 * One function of each part of a machine names what it consists of, and both writes and reads it, so the two cannot differ.
 * A file is read to its end and its sum compared before anything is changed: a damaged one, or one of another game, does
 * nothing. The numbers are as this processor has them, so a file is for programs of the same kind (Windows, or PS Vita). */
#ifndef STATE_H
#define STATE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct State State;
bool state_saving(const State *s);
void state_io(State *s, void *p, size_t n);     /* writes or reads these bytes */
void state_mem(State *s, void *p, size_t n);    /* the same for much of it: pieces of zeros take one byte */
#define STATE(s, x) state_io(s, &(x), sizeof(x))

/* layout: another number whenever the parts change. NULL: done; else why not, for the player. */
const char *state_save(const char *path, const char *game, uint32_t layout, void (*parts)(State *s));
const char *state_load(const char *path, const char *game, uint32_t layout, void (*parts)(State *s));
int64_t state_time(const char *path);           /* when it was saved, in seconds since 1970; 0: there is none */

#ifdef __cplusplus
}
#endif
#endif
