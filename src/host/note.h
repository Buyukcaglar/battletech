// SPDX-License-Identifier: GPL-3.0-or-later
/* note.h - short messages and the panel of settings and keys over the picture. */
#ifndef NOTE_H
#define NOTE_H
#include <stdbool.h>

/* Shows a line of text for some seconds; 0: until the next one. NULL takes it away. */
void note_show(const char *text, double seconds);

enum { NOTE_SWITCH, NOTE_CHOICE, NOTE_BIND, NOTE_DO };
typedef struct {
    const char *keys;        /* the caps, separated by blanks (a no-break blank inside one); NULL: none */
    const char *label;
    const char *value;       /* NOTE_CHOICE: the present one */
    int kind;
    bool on;                 /* NOTE_SWITCH */
    bool dead;               /* not in this game */
    const char *pad;         /* NOTE_BIND: the controller's cap */
    bool wait;               /* NOTE_BIND: a new one is awaited */
} NoteRow;
/* The panel, with page 0 or 1 of two. row: the chosen one. hint: up to two lines about it. */
void note_panel(const char *title, int page, const NoteRow *rows, int count, int row, const char *hint);
void note_panel_close(void);
/* A text on the whole picture, from its line `first` on; it is broken into lines. foot: how to use it. Gives the first line
 * back, not further than the last page. head NULL: takes it away. Only for the consoles. */
int note_text(const char *head, const char *text, int first, const char *foot);
bool note_text_open(void);
int note_row_at(float x, float y);               /* the row at this window pixel, else -1 */
int note_page_at(float x, float y);              /* the page whose tab is there, else -1 */

void note_update(double now, int window_w, int window_h);   /* before every picture: draws what is new, ends an old message */
#endif
