// SPDX-License-Identifier: GPL-3.0-or-later
/* input.h - which key and which controller button does what; each game has its own table, kept in its GAME.ini. */
#ifndef INPUT_H
#define INPUT_H
#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

enum { ACT_UP, ACT_DOWN, ACT_LEFT, ACT_RIGHT, ACT_A, ACT_B, ACT_C, ACT_X, ACT_Y, ACT_Z, ACT_MODE, ACT_START,
       ACT_PANEL,                                /* opens the settings; by key that is always F1 */
       ACT_COUNT };
enum { STICK_OFF, STICK_LEFT, STICK_RIGHT,       /* the stick that is a direction pad too */
       STICK_BOTH, STICK_COUNT };                /* only with input_both: the left one is, and the right one goes to PAD_TORSO */
extern bool input_both;                          /* this game can use both; set before the settings are loaded */
extern int input_stick;

void input_init(const char *game);               /* the game's defaults */
void input_defaults(void);
void input_save(FILE *f);
bool input_load(const char *name, int value);    /* false: not a name of ours */

const char *input_label(int act);                /* what it does in this game; NULL: the game does not read it */
const char *input_about(int act);
void input_names(int act, SDL_Gamepad *g, char *key, char *pad, size_t size);   /* for the caps; blanks are no-break ones */

/* Waits for the new input of an action; input_catch: 0 not for us, 1 taken, -1 refused, 2 given up */
void input_wait(int act, SDL_Gamepad *const *pads, int count);
int input_waiting(void);                         /* the action, or -1 */
int input_catch(const SDL_Event *e);

uint16_t input_read(int player, SDL_Gamepad *g); /* PAD_*, and PAD_TORSO; player 0 has the keyboard too */
bool input_panel(const SDL_Event *e);            /* a controller's button for the panel went down */
bool input_reserved(int scancode);               /* the keys this program has for itself */
bool input_uses_axis(int axis);                  /* an action or the direction stick has it */
void input_rest(void);                           /* what is held now counts only after it was let go */
#endif
