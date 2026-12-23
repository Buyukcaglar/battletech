// SPDX-License-Identifier: GPL-3.0-or-later
/* dialog.h - message windows in the light or dark colours that Windows is set to (its own task dialogs are always light). */
#ifndef DIALOG_H
#define DIALOG_H
#include <windows.h>
#include <stdbool.h>

typedef struct {
    int id;
    const wchar_t *text, *note;     /* with a note, or "" for none: a large choice; NULL: a button in the bottom row */
} DialogButton;

typedef struct {
    const wchar_t *title, *head, *body, *foot;      /* foot: small text in the bottom row, or NULL */
    const DialogButton *button;
    int buttons;
    int cancel;                     /* the answer for Esc and the closing cross */
    const wchar_t *icon;            /* IDI_ERROR and so on; NULL: the program's own (resource 1) */
    const wchar_t *link;            /* a web address below the body, or NULL */
    const wchar_t *terms_head, *terms;      /* a long text to scroll through, and the line above it; or NULL */
    HWND owner;                     /* cannot be used meanwhile; or NULL */
    /* for work that goes on: called ten times a second, sets the bar (0 to 100) and the body; true: close now */
    bool (*poll)(int *percent, wchar_t *body, int size);
    bool (*leave)(HWND);            /* a button was pressed during such work: true closes, false goes on */
} Dialog;

int dialog(const Dialog *d);        /* the pressed button's id, or d->cancel */
#endif
