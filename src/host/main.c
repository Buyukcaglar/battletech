// SPDX-License-Identifier: GPL-3.0-or-later
/* main.c - a game in a window: picture, sound, keyboard and game controllers; the machine it runs on is behind machine.h.
 *
 * Usage: GAME.exe [FILE] [--fullscreen] [--crt 0|1|2] [--shape tv|square] [--integer] [--scale N] [--size WxH] [--mute]
 *                 [--wide 0|1] [--smooth 0|1] [--zoom STEPS]
 *                 [--input LIST --shot FRAME:FILE.. --exit FRAME --poke FRAME:ADDR:WORD --vpad --key FRAME:NAME,Alt+NAME,@X:Y,#BUTTON..]   (these are for tests)
 *        GAME.exe --check | --find PATH | --cover FILE   (no window, the answer is the exit code, 0 good)
 * FILE: the cartridge, or the folder of a DOS game. Without it: the path in GAME.rom beside the program, else what lies
 * there. Settings changed by key are kept in GAME.ini there.
 *
 * F5 and F11 save and load the game as it is, GAME-1.quick to GAME-5.quick there.
 *
 * Keys and controller buttons: input.c; F1 shows and changes them. */
#define SDL_MAIN_HANDLED
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0a00
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <stdatomic.h>
#include "par.h"
#include "../vita/vita.h"
extern const char game_version[], game_page[], game_terms[];     /* made by tools/build_vita.py, as vita_data, */
extern const char vita_data[];                                   /* the folder for the game's file, settings and saves */
#else
#include <windows.h>
#include "dialog.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include "input.h"
#include "machine.h"
#include "note.h"
#include "options.h"
#include "pad.h"
#include "state.h"
#include "video.h"
#include "view.h"

#define PIXEL_SHAPE ((4.0 / 3.0) / ((double)mach.w / mach.h))          /* width of a pixel by its height on the real screen */

static VideoOptions opt = {CRT_OFF, true, false};
static SDL_Gamepad *pads[2];
static char base[1024];

static void ini_path(char *p, size_t n, const char *ext) { snprintf(p, n, "%s%s%s", base, game_id, ext); }

int mach_canvas;
bool mach_slow, mach_twin, mach_far, mach_voices = true;
int mach_mech;
static bool start_full;
static int scale = 3, slot = 1;
static void settings(bool save)
{
    char p[1200];
    Options o = {opt, view_opt, start_full, mach_canvas, mach_slow, mach_mech, mach_voices, mach_far, slot, scale};
    ini_path(p, sizeof p, ".ini");
    mach_twin = input_stick == STICK_BOTH;
    if (save) { options_save(p, &o); return; }
    input_both = mach_mechs() > 0;
    options_load(p, &o);
    opt = o.video; view_opt = o.view; start_full = o.full; mach_canvas = o.canvas; mach_slow = o.slow; mach_mech = o.mech; mach_far = o.far_on; mach_voices = o.voices; slot = o.slot; scale = o.scale;
    mach_twin = input_stick == STICK_BOTH;
}

static bool helping;
static float screen_hz;
#ifdef __vita__
enum { mach_console = 1 };
#else
enum { mach_console = 0 };
#endif

static const char *zoom_text(void) { return zoom_name(view_opt.zoom); }

static SDL_Window *win;

enum { ROW_SAVE, ROW_LOAD, ROW_WIDE, ROW_SMOOTH, ROW_CRT, ROW_SHAPE, ROW_INTEGER, ROW_ZOOM, ROW_FULL, ROW_CANVAS, ROW_SLOW, ROW_VOICES, ROW_FAR, ROW_MECH, ROW_RESTART, ROW_ABOUT, ROW_COUNT };   /* the rows in the panel */
static int chosen, page;
static bool about_wanted;

/* the page of the controls: the actions the game reads, then the stick and the defaults */
static int bind_row[ACT_COUNT + 2], bind_rows;
enum { BIND_STICK = ACT_COUNT, BIND_RESET };

static bool full(void) { return (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN) != 0; }

static void help_controls(void)
{
    static const char *const stick[STICK_COUNT] = {"Off", "Left stick", "Right stick", "Both sticks"};
    static char caps[ACT_COUNT][2][48];
    NoteRow rows[ACT_COUNT + 2] = {0};
    const char *about;
    int i, wait = input_waiting();
    bind_rows = 0;
    for (i = 0; i < ACT_COUNT + 2; i++) if (i >= ACT_PANEL || input_label(i)) bind_row[bind_rows++] = i;
    if (chosen >= bind_rows) chosen = bind_rows - 1;
    for (i = 0; i < bind_rows; i++) {
        int a = bind_row[i];
        if (a == BIND_STICK) rows[i] = (NoteRow){.label = "Directions also by", .value = stick[input_stick], .kind = NOTE_CHOICE};
        else if (a == BIND_RESET) rows[i] = (NoteRow){.label = "Back to the defaults", .kind = NOTE_DO};
        else {
            input_names(a, pads[0], caps[a][0], caps[a][1], sizeof caps[a][0]);
            rows[i] = (NoteRow){.keys = caps[a][0], .label = input_label(a), .kind = NOTE_BIND, .pad = caps[a][1], .wait = a == wait};
        }
    }
    i = bind_row[chosen];
#ifdef __vita__
    if (wait >= 0) about = "A button in use elsewhere changes places.\nTouch the screen: leave it as it is.";
#else
    if (wait >= 0) about = wait == ACT_PANEL ? "Press a button of the controller.\nEsc: leave it as it is." :
                           "A key or button in use elsewhere changes places.\nEsc: leave it as it is.";
#endif
    else if (i == BIND_STICK && input_stick == STICK_BOTH)
#ifdef __vita__
        about = "Left: the legs. Right: the torso turns to where it\npoints. R and L fire weapons A and B, too.";
#else
        about = "Left: the legs. Right: the torso turns to where it\npoints. RT, LT and RB fire weapons A, B and C, too.";
#endif
    else if (i == BIND_STICK) about = input_both ? "This stick works as a second direction pad. Both:\none for the legs, one for the torso." : "This stick works as a second direction pad.";
    else if (i == BIND_RESET) about = "The buttons of this game as they were at first.";
    else if (*input_about(i)) about = input_about(i);
#ifdef __vita__
    else about = "";
#else
    else if (*mach.notes[0]) about = mach.notes[pads[0] ? 1 : 0];
    else about = pads[0] ? "" : "No controller is connected: the names here are\nthose of an Xbox controller.";
#endif
    note_panel(game_title, 1, rows, bind_rows, chosen, about);
}

/* ROW_CANVAS is only for games that know the Sound Canvas, ROW_SLOW, ROW_VOICES, ROW_FAR and ROW_MECH for BattleTech, ROW_RESTART for the console's games, and a console has no windows; the next rows move up */
static bool hidden(int row)
{
#ifdef __vita__
    if (row == ROW_FULL) return true;
#endif
    return (row == ROW_CANVAS && !mach.roland) || (row == ROW_SLOW && !mach_slows()) || ((row == ROW_MECH || row == ROW_FAR || row == ROW_VOICES) && !mach_mechs()) ||
           (row == ROW_RESTART && !mach_restart(false));
}
static int place_of(int row) { int i, n = 0; for (i = 0; i < row; i++) n += !hidden(i); return n; }
static int setting_rows(void) { return place_of(ROW_COUNT); }

/* ---- quicksaves. The machine must be between two frames: on the Vita its own thread does it. */
enum { QUICK_NONE, QUICK_SAVE, QUICK_LOAD };
static bool paused;
static const char *slot_name(void) { static char t[16]; snprintf(t, sizeof t, "Slot %d", slot); return t; }
static void slot_path(char *p, size_t n) { char x[16]; snprintf(x, sizeof x, "-%d.quick", slot); ini_path(p, n, x); }
static const char *slot_time(void)                          /* NULL: it is empty */
{
    static char t[40];
    char p[1200];
    int64_t at;
    int d[5];
    slot_path(p, sizeof p);
    if (!(at = state_time(p))) return NULL;
#ifdef __vita__
    vita_date(at, d);
#else
    {
        SDL_DateTime q;
        if (!SDL_TimeToDateTime(SDL_SECONDS_TO_NS(at), &q, true)) return NULL;
        d[0] = q.year; d[1] = q.month; d[2] = q.day; d[3] = q.hour; d[4] = q.minute;
    }
#endif
    snprintf(t, sizeof t, "%04d-%02d-%02d %02d:%02d", d[0], d[1], d[2], d[3], d[4]);
    return t;
}
static const char *quick_do(int what)
{
    char p[1200];
    slot_path(p, sizeof p);
    return what == QUICK_SAVE ? mach_save(p) : mach_load(p);
}
static void quick_done(int what, const char *wrong)
{
    char t[200];
    if (wrong) snprintf(t, sizeof t, "Slot %d was not %s.\n%s", slot, what == QUICK_SAVE ? "saved" : "loaded", wrong);
    else snprintf(t, sizeof t, "Slot %d: %s", slot, what == QUICK_SAVE ? "saved" : "loaded");
    note_show(t, wrong ? 5 : 2.5);
}
#ifdef __vita__
static atomic_int quick_want;                               /* for the game's thread; it answers with quick_is and quick_wrong */
static atomic_int quick_is;
static const char *quick_wrong;
#endif
static void panel(bool open);
static void quick(int what)
{
    if (helping) panel(false);
    paused = false;
#ifdef __vita__
    if (!atomic_load(&quick_want)) atomic_store(&quick_want, what);
#else
    quick_done(what, quick_do(what));
#endif
}

static int row_at(int place) { int i; for (i = 0; i < ROW_COUNT; i++) if (!hidden(i) && !place--) return i; return ROW_ABOUT; }

static bool restart_asked, restart_wanted;
static void help(void)
{
    static const char *const about[ROW_COUNT] = {
        "", "",
        "Shows more of the map at the sides,\ninstead of black bars.",
        "Draws steps between the game's pictures, so that\nflying and scrolling look smoother.",
#ifdef __vita__
        "Off, the lines of a television, or a full picture tube\nwith glow and curved glass.",
        "",
        "Enlarges by 2 only: all pixels are equally large,\nbut the picture does not fill the screen.",
        "Also the right stick, up and down. Below 100% more\nof the map is visible. Cross goes back to 100%.",
#else
        "Off, the lines of a television, or a full picture tube\nwith mask, glow and curved glass.",
        "",
        "Enlarges by 2, 3, 4... only: all pixels are equally\nlarge, but the picture may not fill the window.",
        "Also Ctrl with + and \xe2\x80\x93. Below 100% more of the map\nis visible. Enter here goes back to 100%.",
#endif
        "Borderless, at the size of the desktop.",
        "Who plays when the game's sound card is the Sound\nCanvas. Counts from the next start of the program.",
        "On, the game becomes slower with many enemies around,\nas on a real Genesis. Off, it keeps its speed.",
        "On, a voice no longer silences the other sounds, and a\nsound that a newer one cuts off plays to its end.",
        "In a wider picture you see enemies the console's screen\ndid not show. Stand by: they wait until you are near.",
        "",
        "Starts the game anew. What is not saved is lost.",
        "The version, the project's page and the licences."};
    /* by Options.mech: the number of the mission whose enemy it is, + 1; the last mission has two */
    static const char *const mech[] = {"Madcat", "Stormcrow", "Wasp", "Marauder", "Wolverine", "Uller", "Thunder"};
    static const char *const kind[] = {"Your own: the mech of the game. The others are\nthe enemies', with your weapons and armour.", "Of middle size, and fast.", "Small, a little slower than your own.",
        "The tallest and the fastest.", "Heavy, and the slowest.", "The smallest, and quick.", "The last enemy of the game: heavy."};
    static const char *const canvas[] = {"ROMs, else SoundFont", "SoundFont", "ROMs only"};
    const bool world = scene_exists;
    NoteRow rows[] = {
        {"F5", "Quick save", slot_name(), NOTE_CHOICE, false, false, NULL, false},
        {"F11", "Quick load", slot_name(), NOTE_CHOICE, false, false, NULL, false},
        {"F6", "Widescreen", NULL, NOTE_SWITCH, view_opt.wide, !world, NULL, false},
        {"F7", "Smooth motion", NULL, NOTE_SWITCH, view_opt.smooth, !world, NULL, false},
        {"F8", "CRT filter", crt_name[opt.crt], NOTE_CHOICE, false, false, NULL, false},
        {"F9", "Picture shape", opt.tv_shape ? "Television" : "Square pixels", NOTE_CHOICE, false, false, NULL, false},
        {"F10", "Integer scaling", NULL, NOTE_SWITCH, opt.integer, false, NULL, false},
        {"Mouse\xc2\xa0wheel", "Zoom", zoom_text(), NOTE_CHOICE, false, !world, NULL, false},
        {"Alt Enter", "Full screen", NULL, NOTE_SWITCH, full(), false, NULL, false},
        {NULL, "Sound Canvas by", canvas[mach_canvas], NOTE_CHOICE, false, false, NULL, false},
        {NULL, "Console slowdown", NULL, NOTE_SWITCH, mach_slow, false, NULL, false},
        {NULL, "Mixed sounds", NULL, NOTE_SWITCH, mach_voices, false, NULL, false},
        {NULL, "Far enemies", mach_far ? "Attack" : "Stand by", NOTE_CHOICE, false, false, NULL, false},
        {NULL, "Your mech", mech[mach_mech], NOTE_CHOICE, false, false, NULL, false},
        {NULL, "Restart the game", NULL, NOTE_DO, false, false, NULL, false},
        {NULL, "About", NULL, NOTE_DO, false, false, NULL, false}};
    char t[200];
    int i, on = row_at(chosen);
    if (page) { help_controls(); return; }
    for (i = 0; i < setting_rows(); i++) rows[i] = rows[row_at(i)];
    snprintf(t, sizeof t, "%s", about[on]);
    if (on == ROW_SAVE || on == ROW_LOAD) {
        const char *when = slot_time(), *key = mach_console ? "Cross" : "Enter";
        if (when) snprintf(t, sizeof t, "Saved on %s. Left and right: another slot.\n%s: %s", when, key, on == ROW_LOAD ? "go on from there." : "save the game here, in its place.");
        else snprintf(t, sizeof t, "Nothing is saved here yet. Left and right: another slot.%s%s%s", on == ROW_SAVE ? "\n" : "", on == ROW_SAVE ? key : "", on == ROW_SAVE ? ": save the game as it is now." : "");
    }
    if (on == ROW_MECH) snprintf(t, sizeof t, mach_mech ? "%s Weapons and armour stay yours.\nFor one player, from the next mission or a restart." : "%s", kind[mach_mech]);
    if (on == ROW_RESTART && restart_asked) snprintf(t, sizeof t, "%s once more: the game starts anew.\nWhat is not saved is lost.", mach_console ? "Cross" : "Enter");
    if (on == ROW_SHAPE) snprintf(t, sizeof t, "Television: the proportions of %s.\nSquare: every pixel as wide as it is high.", mach.screen);
#ifndef __vita__
    if (on == ROW_SMOOTH && world && screen_hz > 0 && screen_hz < 70)
        snprintf(t, sizeof t, "Draws steps between the game's pictures.\nHardly visible here: this screen has only %.0f Hz.", screen_hz);
#endif
    note_panel(game_title, 0, rows, setting_rows(), chosen, t);
}

/* tells what a key has done; with the panel open, that shows it */
static void announce(const char *what, const char *state)
{
    char t[200];
    if (helping) { help(); return; }
    snprintf(t, sizeof t, "%s: %s", what, state);
    note_show(t, 2.5);
}

/* changes a setting: dir 1 the next value, -1 the one before, 0 chosen by Enter or click */
static void change(int which, int dir)
{
    static const char *const none = "not in this game yet";
    char t[100];
    if (!page) chosen = place_of(which);
    if (which != ROW_RESTART) restart_asked = false;
    switch (which) {
    case ROW_SAVE:
    case ROW_LOAD:                                          /* an arrow: another slot */
        if (!dir) { quick(which == ROW_SAVE ? QUICK_SAVE : QUICK_LOAD); return; }
        slot = (slot - 1 + (dir < 0 ? SLOTS - 1 : 1)) % SLOTS + 1;
        help();
        break;
    case ROW_ABOUT:
        about_wanted = dir == 0;                            /* the main loop opens it */
        return;
    case ROW_WIDE:
        if (scene_exists) view_opt.wide = !view_opt.wide;
        announce("Widescreen", !scene_exists ? none : view_opt.wide ? "on" : "off");
        break;
    case ROW_SMOOTH:
        if (scene_exists) view_opt.smooth = !view_opt.smooth;
        snprintf(t, sizeof t, "on (hardly visible at this screen's %.0f Hz)", screen_hz);
        announce("Smooth motion", !scene_exists ? none : !view_opt.smooth ? "off" : mach_console ? "on" : screen_hz > 0 && screen_hz < 70 ? t : "on");
        break;
    case ROW_CRT:
        opt.crt = (opt.crt + (dir < 0 ? CRT_COUNT - 1 : 1)) % CRT_COUNT;
        announce("CRT filter", crt_name[opt.crt]);
        break;
    case ROW_SHAPE:
        opt.tv_shape = !opt.tv_shape;
        announce("Picture shape", opt.tv_shape ? "television" : "square pixels");
        break;
    case ROW_INTEGER:
        opt.integer = !opt.integer;
        announce("Integer scaling", opt.integer ? "on" : "off");
        break;
    case ROW_ZOOM:                                          /* 0: back to the game's own size */
        if (scene_exists) view_opt.zoom = dir ? SDL_clamp(view_opt.zoom - dir, VIEW_ZOOM_IN, VIEW_ZOOM_OUT) : 0;
        announce("Zoom", scene_exists ? zoom_text() : none);
        break;
    case ROW_FULL:                                          /* no mode is set: borderless, as large as the desktop */
        SDL_SetWindowFullscreenMode(win, NULL);
        start_full = !full();
        if (!SDL_SetWindowFullscreen(win, start_full)) announce("Full screen", SDL_GetError());
        break;                                              /* the panel follows by the window's event */
    case ROW_CANVAS:
        mach_canvas = (mach_canvas + (dir < 0 ? 2 : 1)) % 3;
        help();
        break;
    case ROW_MECH: {                                        /* in the order of the game's missions; Options.mech is the number in the cartridge */
        static const int order[] = {0, 2, 1, 4, 3, 5, 6};
        int i = 0, n = mach_mechs() + 1;
        while (i < n && order[i] != mach_mech) i++;
        mach_mech = order[(i + (dir < 0 ? n - 1 : 1)) % n];
        help();
        break;
    }
    case ROW_VOICES:
        mach_voices = !mach_voices;
        help();
        break;
    case ROW_FAR:
        mach_far = !mach_far;
        help();
        break;
    case ROW_RESTART:                                       /* asked once more: a wrong key must not cost the game */
        if (dir) return;
        if (!restart_asked) { restart_asked = true; help(); return; }
        restart_wanted = true;                              /* the main loop does it, between two frames */
        restart_asked = false;
        help();
        return;
    case ROW_SLOW:
        mach_slow = !mach_slow;
        help();
        break;
    }
    settings(true);
}

static void panel(bool open)
{
    helping = open;
    if (open) help();
    else { note_panel_close(); input_rest(); }
}

static void turn_page(int to)
{
    if (to == page) return;
    page = to;
    chosen = 0;
    help();
}

/* an arrow on the chosen row (dir), or Enter or a click (0) */
static void act(int dir)
{
    int i;
    if (!page) { change(row_at(chosen), dir); return; }
    i = bind_row[chosen];
    if (i == BIND_STICK) {
        const int n = input_both ? STICK_COUNT : STICK_BOTH;
        input_stick = (input_stick + (dir < 0 ? n - 1 : 1)) % n;
        settings(true);
    }
    else if (dir) return;
    else if (i == BIND_RESET) { input_defaults(); settings(true); }
    else input_wait(i, pads, 2);
    help();
}

static void step(int by)
{
    int n = page ? bind_rows : setting_rows();
    chosen = (chosen + n + by) % n;
    restart_asked = false;
    help();
}

/* A controller in the panel: direction pad or left stick, A (south) does, B (east) closes, the shoulders turn the page */
static void panel_pad(const SDL_Event *e)
{
    static int held;                                        /* the stick's last direction */
    if (e->type == SDL_EVENT_GAMEPAD_AXIS_MOTION && e->gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY) {
        int d = e->gaxis.value < -20000 ? -1 : e->gaxis.value > 20000 ? 1 : SDL_abs(e->gaxis.value) < 10000 ? 0 : held;
        if (d && d != held) step(d);
        held = d;
    }
    if (e->type != SDL_EVENT_GAMEPAD_BUTTON_DOWN) return;
    switch (e->gbutton.button) {
    case SDL_GAMEPAD_BUTTON_DPAD_UP: step(-1); break;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: step(1); break;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: act(-1); break;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: act(1); break;
    case SDL_GAMEPAD_BUTTON_SOUTH: act(0); break;
    case SDL_GAMEPAD_BUTTON_EAST: panel(false); break;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: turn_page(0); break;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: turn_page(1); break;
    default: break;
    }
}

#ifdef __vita__
/* ---- The game has a thread and a core for itself, so that a tick that takes long holds up no picture. It goes by its own
 * clock and leaves here what the main loop, which draws at every blank of the screen, cannot take from the scenes. */
static struct {
    uint32_t own[480][640], over[240][320];                 /* the game's own picture, where it shows no world; the texts in front */
    const uint32_t *over_px;                                /* over, or where the machine keeps it */
    int w, h, over_h;
    unsigned frame;                                         /* the last that is complete, and when it was due */
    double due;
} left_;
static atomic_bool game_stop, game_over, game_rests;
static atomic_uint game_pad[2];
static const char *game_input;                              /* tests */
static unsigned poke_at, poke_a, poke_v;

#endif

/* the world, or the game's own picture, `ahead` frames after the last one */
static void show(double ahead, int win_w, int win_h)
{
#ifdef __vita__
    ViewPixel *px = video_buffer();
    const uint64_t t0 = vita_us();
#else
    static uint32_t px[VIEW_MAX_W * VIEW_MAX_H];
#endif
    int w, h, k;
    const uint32_t *p;
    int pitch, h0;
    view_shape((double)win_w / win_h / (opt.tv_shape ? PIXEL_SHAPE : 1));
#ifdef __vita__
    par_lock(LOCK_DRAW);
    if (view_draw(ahead, win_h, px, VIEW_MAX_W, &w, &h, &k)) {
        (void)p; (void)pitch;
        par_lock(LOCK_VIEW);
        h0 = left_.over_h;
        video_overlay(h0 ? left_.over_px : NULL, 320, h0);
        par_unlock(LOCK_VIEW);
        video_world(view_colors, w, h, k);
        vita_count(COUNT_VIEW, vita_us() - t0);
    } else {
        par_lock(LOCK_VIEW);
        video_overlay(NULL, 0, 0);
        if (left_.w) video_picture(left_.own[0], 640, left_.w, left_.h, 1, false);
        par_unlock(LOCK_VIEW);
    }
    par_unlock(LOCK_DRAW);
    return;
#endif
    if (!view_draw(ahead, win_h, px, VIEW_MAX_W, &w, &h, &k)) {
        video_overlay(NULL, 0, 0);
        p = mach_picture(&pitch, &w, &h);
        video_picture(p, pitch, w, h, 1, false);
        return;
    }
    p = mach_overlay(&h0);
    video_overlay(p, 320, h0);
#ifndef __vita__
    video_picture(px, VIEW_MAX_W, w, h, k, true);
#endif
}

static SDL_AudioStream *audio;
static unsigned gaps, sound_frames;

#ifdef __vita__
/* A message on the whole screen. False: the player leaves. until: looked at twice a second, true ends it, too. */
static bool message(const char *head, const char *text, bool (*until)(void))
{
    Uint64 next = 0;
    note_text(head, text, 0, until ? "" : "Circle  close");
    for (;;) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT) return false;
            if (e.type == SDL_EVENT_GAMEPAD_ADDED && !pads[0]) pads[0] = SDL_OpenGamepad(e.gdevice.which);
            if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_EAST && !until) { note_text(NULL, NULL, 0, NULL); return true; }
        }
        if (until && SDL_GetTicks() >= next) {
            if (until()) { note_text(NULL, NULL, 0, NULL); return true; }
            next = SDL_GetTicks() + 500;
        }
        note_update((double)SDL_GetTicks() / 1000, VITA_W, VITA_H);
        video_draw(&opt, true);
        vita_awake();
    }
}

static int fail(const char *what)
{
    vita_log("cannot start: %s", what);
    message("The game cannot start", what, NULL);
    video_quit();
    sceKernelExitProcess(1);
    return 1;
}

/* the version, the address and the licences, to scroll through */
static void about(void)
{
    static char text[80000];
    int line = 0, held = 0;
    snprintf(text, sizeof text, "%s for PS Vita, version %s\nby Onur BUYUKCAGLAR with Anthropic Claude AI assistance\n%s\n\n%s", game_title, game_version, game_page, game_terms);
    if (audio) SDL_PauseAudioStreamDevice(audio);
    for (;;) {
        SDL_Event e;
        const int was = line;
        bool leave = false;
        while (SDL_PollEvent(&e)) if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
            if (e.gbutton.button == SDL_GAMEPAD_BUTTON_EAST) leave = true;
            if (e.gbutton.button == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) line -= 20;
            if (e.gbutton.button == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) line += 20;
        }
        if (pads[0]) {
            const int y = SDL_GetGamepadAxis(pads[0], SDL_GAMEPAD_AXIS_LEFTY);
            const int d = SDL_GetGamepadButton(pads[0], SDL_GAMEPAD_BUTTON_DPAD_DOWN) || y > 16000 ? 1 : SDL_GetGamepadButton(pads[0], SDL_GAMEPAD_BUTTON_DPAD_UP) || y < -16000 ? -1 : 0;
            if (d && held++ % 4 == 0) line += d * 2;
            if (!d) held = 0;
        }
        if (leave) break;
        if (line != was || !note_text_open()) line = note_text("About", text, line, "Up, down, L, R  read on     Circle  close");
        note_update((double)SDL_GetTicks() / 1000, VITA_W, VITA_H);
        video_draw(&opt, true);
        vita_awake();
    }
    note_text(NULL, NULL, 0, NULL);
    if (audio) SDL_ResumeAudioStreamDevice(audio);
    sound_frames = 0;                                       /* the silence is no gap */
    help();
    input_rest();
}
#else
static void dialog_text(wchar_t *to, int size, const char *utf8)
{
    if (!MultiByteToWideChar(CP_UTF8, 0, utf8, -1, to, size)) to[size - 1] = 0;
}

static int fail(const char *what)
{
    fprintf(stderr, "%s\n", what);
    {
        static const DialogButton close[] = {{IDCANCEL, L"Close", NULL}};
        wchar_t t[600], n[100];
        Dialog d = {.title = n, .head = L"The game cannot start", .body = t, .button = close, .buttons = 1, .cancel = IDCANCEL, .icon = (LPCWSTR)IDI_ERROR};
        dialog_text(t, 600, what);
        dialog_text(n, 100, game_title);
        dialog(&d);
    }
    return 1;
}

/* ---- the About box: from the window's menu (its icon, or Alt+Space) and from the panel */
enum { MENU_ABOUT = 0x1080 };                               /* the low four bits are Windows' own */
static WNDPROC sdl_proc;

static LRESULT CALLBACK menu_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_SYSCOMMAND && (w & 0xfff0) == MENU_ABOUT) { about_wanted = true; return 0; }
    return CallWindowProcW(sdl_proc, h, m, w, l);
}

static HWND handle(void) { return SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL); }

static void about_menu(void)
{
    HMENU menu = GetSystemMenu(handle(), FALSE);
    if (!menu) return;
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, MENU_ABOUT, L"About...");
    sdl_proc = (WNDPROC)SetWindowLongPtrW(handle(), GWLP_WNDPROC, (LONG_PTR)menu_proc);
}

/* the version, the address and the licences are resources that tools/build.py makes */
static void about(void)
{
    static const DialogButton ok[] = {{IDOK, L"OK", NULL}};
    wchar_t name[100], version[32] = L"", url[200] = L"", title[160], *terms = NULL;
    HRSRC r = FindResourceW(NULL, MAKEINTRESOURCEW(3), MAKEINTRESOURCEW(10));      /* RT_RCDATA */
    HGLOBAL g = r ? LoadResource(NULL, r) : NULL;
    const char *t = g ? LockResource(g) : NULL;
    const int size = t ? (int)SizeofResource(NULL, r) : 0;
    Dialog d = {.title = title, .head = name, .body = L"64bit version by Onur BUYUKCAGLAR\nwith Anthropic Claude AI assistance", .link = url,
                .terms_head = L"Licenses:", .button = ok, .buttons = 1, .cancel = IDOK, .owner = handle()};
    if (size) {
        int n = MultiByteToWideChar(CP_UTF8, 0, t, size, NULL, 0);
        terms = SDL_calloc((size_t)n + 1, sizeof *terms);
        if (terms) MultiByteToWideChar(CP_UTF8, 0, t, size, terms, n);
    }
    dialog_text(name, 90, game_title);
    wcscat(name, L" 64bit");
    LoadStringW(GetModuleHandleW(NULL), 1, version, 32);
    LoadStringW(GetModuleHandleW(NULL), 2, url, 200);
    _snwprintf(title, 159, L"About %ls v%ls", name, version);
    title[159] = 0;
    d.terms = terms ? terms : L"";
    if (audio) SDL_PauseAudioStreamDevice(audio);
    dialog(&d);
    if (audio) SDL_ResumeAudioStreamDevice(audio);
    sound_frames = 0;                                       /* the silence is no gap */
    input_rest();
    SDL_free(terms);
}
#endif

/* Sound goes to the device through a reserve, so that a late picture leaves no gap. Its size is kept by playing a
 * little (at most 0.5%) faster or slower; after a gap it grows. */
static double reserve = 0.06;                               /* seconds */

static void sound(void)
{
    static int16_t s[4096], none[16384];
    int n, have = audio ? SDL_GetAudioStreamQueued(audio) / 4 : 0, want = (int)(reserve * mach.rate);
    if (audio && have == 0) {
        if (sound_frames) { gaps++; if (reserve < 0.15) reserve += 0.02; want = (int)(reserve * mach.rate); }
        SDL_PutAudioStreamData(audio, none, SDL_min(want, (int)SDL_arraysize(none) / 2) * 4);
    }
    if (audio) SDL_SetAudioStreamFrequencyRatio(audio, (float)(1 + SDL_clamp((double)(have - want) / want, -1, 1) * 0.005));
    while ((n = mach_audio(s, 2048)) > 0) if (audio && have < want * 4) SDL_PutAudioStreamData(audio, s, n * 4);
    sound_frames++;
}

static uint16_t script(const char *s, uint32_t frame)       /* FRAME:BUTTONS[:HOLD],... as the headless runner's */
{
    static const char k[] = "UDLRBCASZYXMudlr";              /* the small ones: PAD_TORSO */
    uint16_t b = 0;
    while (s && *s) {
        char *e;
        uint32_t from = (uint32_t)strtoul(s, &e, 10), hold = 6;
        uint16_t v = 0;
        if (*e == ':') e++;
        for (; *e && *e != ':' && *e != ','; e++) { const char *q = strchr(k, *e); if (q) v |= (uint16_t)(1 << (q - k)); }
        if (*e == ':') hold = (uint32_t)strtoul(e + 1, &e, 10);
        if (frame >= from && frame < from + hold) b |= v;
        s = *e == ',' ? e + 1 : NULL;
    }
    return b;
}

#ifdef __vita__
static void leave_frame(double due)
{
    int w = 0, h = 0, pitch, y, oh = 0;
    const uint32_t *over = view_scene() ? mach_overlay(&oh) : NULL, *own = view_scene() ? NULL : mach_picture(&pitch, &w, &h);
    static unsigned had;
    const unsigned no = over ? mach_overlay_no() : 0;
    par_lock(LOCK_VIEW);
    if (own) for (y = 0; y < h && y < 480; y++) memcpy(left_.own[y], own + y * pitch, (size_t)SDL_min(w, 640) * 4);
    if (own) { left_.w = SDL_min(w, 640); left_.h = SDL_min(h, 480); }
    left_.over_h = over ? SDL_min(oh, 240) : 0;
    left_.over_px = mach_overlay_stays ? over : left_.over[0];
    if (over && !mach_overlay_stays && no != had) { had = no; memcpy(left_.over, over, (size_t)left_.over_h * 320 * 4); }
    left_.frame = mach_frame_no();
    left_.due = due;
    par_unlock(LOCK_VIEW);
}

/* where the game's time goes: src/dos/rec.h */
extern volatile unsigned rec_now __attribute__((weak));
enum { NOW_SOUND = 65006, NOW_LEAVE, NOW_REST };
#define MARK(what) do { if (&rec_now) rec_now = (what); } while (0)
static int game_thread(SceSize n, void *arg)
{
    double due = (double)vita_us();
    (void)n; (void)arg;
    while (!atomic_load(&game_over)) {
        const double now = (double)vita_us(), period = 1e6 / mach_hz();
        uint64_t t;
        if (atomic_load(&quick_want) && !atomic_load(&quick_is)) {      /* the main loop resets quick_want when it has told it */
            const int what = atomic_load(&quick_want);
            t = vita_us();
            quick_wrong = quick_do(what);
            vita_log("%s slot %d: %s, %u ms", what == QUICK_SAVE ? "save" : "load", slot, quick_wrong ? quick_wrong : "done", (unsigned)((vita_us() - t) / 1000));
            sound_frames = 0;                               /* the silence is no gap */
            due = (double)vita_us();
            atomic_store(&quick_is, 1);
            continue;
        }
        if (atomic_load(&game_stop)) { atomic_store(&game_rests, true); sound_frames = 0; due = now; sceKernelDelayThread(4000); continue; }
        atomic_store(&game_rests, false);
        if (now < due) { sceKernelDelayThread((unsigned)(due - now) + 1); continue; }
        if (now > due + 6 * period) due = now - 6 * period;     /* should a place of a game be too much for it, then slower */
        t = vita_us();
        if (poke_a && mach_frame_no() == poke_at) mach_poke(poke_a, poke_v);
        if (!mach_frame(game_input ? script(game_input, mach_frame_no()) : (uint16_t)atomic_load(&game_pad[0]), (uint16_t)atomic_load(&game_pad[1]))) {
            atomic_store(&game_over, true);
            break;
        }
        MARK(NOW_SOUND);
        sound();
        MARK(NOW_LEAVE);
        leave_frame(due);
        MARK(NOW_REST);
        vita_count(COUNT_GAME, vita_us() - t);
        due += period;
    }
    return sceKernelExitDeleteThread(0);
}
#endif

/* a key that is none of ours goes to the game, for games that read the whole keyboard */
static void game_key(const SDL_KeyboardEvent *k)
{
    SDL_Scancode c = k->scancode;
    bool shift = k->mod & SDL_KMOD_SHIFT;
    if (k->down) {
        if (helping || (k->mod & (SDL_KMOD_GUI | SDL_KMOD_CTRL)) || ((k->mod & SDL_KMOD_ALT) && c == SDL_SCANCODE_RETURN)) return;
        if (!shift && input_reserved(c) && !mach_menu()) return;
    }
    mach_key(c, k->down);
}

/* ---- for other programs, and the first start ---- */
typedef struct { char at[2048]; int depth; bool ok; } Search;
static SDL_EnumerationResult SDLCALL search(void *ud, const char *dir, const char *name)
{
    Search *q = ud;
    SDL_PathInfo pi;
    char p[2048];
    snprintf(p, sizeof p, "%s%s", dir, name);               /* dir ends with a separator */
    if (mach_accepts(p)) { snprintf(q->at, sizeof q->at, "%s", p); q->ok = true; }
    else if (q->depth > 0 && *name != '.' && *name != '$' && SDL_GetPathInfo(p, &pi) && pi.type == SDL_PATHTYPE_DIRECTORY) {
        q->depth--;
        SDL_EnumerateDirectory(p, search, q);
        q->depth++;
    }
    return q->ok ? SDL_ENUM_SUCCESS : SDL_ENUM_CONTINUE;
}
/* the game's file at path, or in that folder and those in it; found: its path is in `at` */
static bool find(const char *path, int depth, char *at, size_t size)
{
    static Search q;
    q.ok = mach_accepts(path);
    q.depth = depth;
    if (q.ok) snprintf(q.at, sizeof q.at, "%s", path);
    else SDL_EnumerateDirectory(path, search, &q);
    if (q.ok) snprintf(at, size, "%s", q.at);
    return q.ok;
}

#ifdef __vita__
/* the player copies the file into the data folder, or into the program's own */
static const char *saved_file(void)
{
    static char at[2048];
    char dir[256];
    snprintf(dir, sizeof dir, "%.*s", (int)strlen(base) - 1, base);
    if (mach_accepts(dir)) { snprintf(at, sizeof at, "%s", dir); return at; }
    return find(base, 1, at, sizeof at) || find("app0:", 1, at, sizeof at) ? at : NULL;
}
static bool file_there(void) { return saved_file() != NULL; }
static bool ask_for_file(void)
{
    static char t[900];
    snprintf(t, sizeof t, "%s needs your own copy of the game: %s\n\nCopy it to the memory card, into this folder:\n\n    %s\n\n(for example with VitaShell, by USB or FTP). "
             "The file may have any name, but it must be the very version this program was made for. The game starts by itself as soon as the file is there.", game_title, mach.file, base);
    return message("Where is your copy of the game?", t, file_there);
}
static int check(const char *rom) { return rom ? 0 : 1; }
static int find_file(const char *path) { (void)path; return 1; }

/* the right stick zooms, as the wheel of a mouse does, unless the player has given it other work */
static void stick_zoom(void)
{
    static Uint64 next;
    const int y = pads[0] ? SDL_GetGamepadAxis(pads[0], SDL_GAMEPAD_AXIS_RIGHTY) : 0;
    if (input_uses_axis(SDL_GAMEPAD_AXIS_RIGHTY) || SDL_abs(y) < 18000) { next = 0; return; }
    if (SDL_GetTicks() < next) return;
    next = SDL_GetTicks() + (next ? 110 : 280);
    change(ROW_ZOOM, y < 0 ? 1 : -1);
}
#else
static int check(const char *rom)
{
    char at[2048];
    return (rom && find(rom, 0, at, sizeof at)) || find(base, 0, at, sizeof at) ? 0 : 1;
}

static int find_file(const char *path)
{
    char at[2048], dir[2048], ini[1200], *end;
    FILE *f;
    snprintf(dir, sizeof dir, "%s", path);
    if (!find(dir, 4, at, sizeof at)) {                     /* a file of a DOS game's folder: the folder is meant */
        end = SDL_max(strrchr(dir, '/'), strrchr(dir, '\\'));
        if (!end || !SDL_strcasestr(end, ".dat")) return 1;
        *end = 0;
        if (!find(dir, 0, at, sizeof at)) return 1;
    }
    ini_path(ini, sizeof ini, ".rom");
    if (!(f = fopen(ini, "w"))) return 2;
    fprintf(f, "%s\n", at);
    return fclose(f) ? 2 : 0;
}

/* what GAME.rom says */
static const char *saved_file(void)
{
    static char line[2048];
    char path[1200];
    FILE *f;
    ini_path(path, sizeof path, ".rom");
    if (!(f = fopen(path, "r"))) return NULL;
    if (!fgets(line, sizeof line, f)) line[0] = 0;
    fclose(f);
    line[strcspn(line, "\r\n")] = 0;
    return line[0] ? line : NULL;
}

/* ---- the first start: the game's file is not there, so the player shows it */
static SDL_AtomicInt picked;                                /* 1: `pick` is a path, 2: none was chosen */
static char pick[2048];

static void SDLCALL on_pick(void *ud, const char *const *files, int filter)
{
    (void)ud; (void)filter;
    if (files && files[0]) snprintf(pick, sizeof pick, "%s", files[0]);
    SDL_SetAtomicInt(&picked, files && files[0] ? 1 : 2);
}

/* true: GAME.rom names the file now */
static bool ask_for_file(void)
{
    enum { QUIT, FOLDER, FILE_ };
    static const DialogButton buttons[] = {{FILE_, L"Choose my game file", L"If you know where it is"},
        {FOLDER, L"Search a folder for it", L"For example your Downloads folder"}, {QUIT, L"Quit", NULL}};
    static const SDL_DialogFileFilter kinds[] = {{"Game files", "bin;iso;img;md;gen;smd;dat"}, {"All files", "*"}};
    const char *first = "";
    char text[600];
    wchar_t body[600], title[100];
    if (!SDL_Init(SDL_INIT_VIDEO)) return false;
    for (;;) {
        Dialog box = {.title = title, .head = L"Where is your copy of the game?", .body = body, .button = buttons, .buttons = 3, .cancel = QUIT};
        int b, r;
        snprintf(text, sizeof text, "%s%s needs your own copy of the game: %s\n\nYou are asked only once.", first, game_title, mach.file);
        dialog_text(body, 600, text);
        dialog_text(title, 100, game_title);
        b = dialog(&box);
        if (b == QUIT) return false;
        SDL_SetAtomicInt(&picked, 0);
        if (b == FILE_) SDL_ShowOpenFileDialog(on_pick, NULL, NULL, kinds, 2, NULL, false);
        else SDL_ShowOpenFolderDialog(on_pick, NULL, NULL, NULL, false);
        while (!SDL_GetAtomicInt(&picked)) { SDL_PumpEvents(); SDL_Delay(20); }
        first = "";
        if (SDL_GetAtomicInt(&picked) == 2) continue;
        r = find_file(pick);
        if (!r) return true;
        first = r == 2 ? "The choice could not be saved: the program's folder must allow writing.\n\n" :
                b == FILE_ ? "That is not the version of the game this program was made from.\n\n" : "The game was not found in that folder.\n\n";
    }
}

#endif

/* the game's title picture, for its card: from the player's own copy, so it is made there */
static int cover(const char *to)
{
    static const struct { const char *id; uint32_t press, at; } title[] = {
        {"desert", 0, 2000}, {"jungle", 0, 2100}, {"urban", 0, 2700}, {"battletech", 1250, 1800}, {"desert-gen", 0, 1700}, {"jungle-gen", 0, 1900}};
    static int16_t s[4096];
    uint32_t press = 0, at = 1800;
    SDL_Surface *pic;
    size_t i;
    int w, h, pitch;
    const uint32_t *p;
    for (i = 0; i < SDL_arraysize(title); i++) if (!strcmp(title[i].id, game_id)) { press = title[i].press; at = title[i].at; }
    while (mach_frame_no() < at) {
        const uint32_t n = mach_frame_no();
        if (!mach_frame(press && n >= press && n < press + 6 ? PAD_START : 0, 0)) return 1;
        while (mach_audio(s, 2048) > 0) { }
    }
    p = mach_picture(&pitch, &w, &h);
    pic = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_XRGB8888, (void *)(uintptr_t)p, pitch * 4);
    return pic && SDL_SaveBMP(pic, to) ? 0 : 1;
}

/* is this frame here, or passed? Once. */
static bool reached(uint32_t *at)
{
    if (mach_frame_no() < *at) return false;
    *at = ~0u;
    return true;
}

int main(int argc, char **argv)
{
    const char *rom = NULL, *input = NULL, *shot[16], *cover_to = NULL;
    bool checking = false;
    uint32_t shot_at[16], shots = 0, exit_at = 0;
    uint32_t let_go_at = 0;                                 /* a test's key goes up again */
    SDL_Event let_go;
#ifndef __vita__
    unsigned poke_at = 0, poke_a = 0, poke_v = 0;
#endif
    int i, size_w = 0, size_h = 0;
    bool want_vpad = false, mute = false, run = true;
    const char *key[16];
    uint32_t key_at[16], keys = 0, j;
    SDL_Joystick *vpad = NULL;
    unsigned was_pad = 0;
    uint16_t p0, p1;
    int hold[SDL_GAMEPAD_BUTTON_COUNT] = {0}, pull = 0, aim = 0;
    const char *wrong;
    Uint64 t0;
    double owed = 0;
    float was_hz = 0;
#ifdef __vita__
    static char *args[64];
    vita_start(vita_data);
    argc = vita_args(args, 64, vita_data);
    argv = args;
    snprintf(base, sizeof base, "%s", vita_data);
    SDL_SetMainReady();
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "1");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) { vita_log("SDL: %s", SDL_GetError()); sceKernelExitProcess(1); }
    win = SDL_CreateWindow(game_title, VITA_W, VITA_H, 0);  /* for the touch screen; the picture is video.c's */
    if (!video_init(NULL, mach.h)) { vita_log("no picture"); sceKernelExitProcess(1); }
#else
    SDL_SetMainReady();
    snprintf(base, sizeof base, "%s", SDL_GetBasePath() ? SDL_GetBasePath() : "");
#endif
    input_init(game_id);
    settings(false);
    for (i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : "";
        if (a[0] != '-') rom = a;
        else if (!strcmp(a, "--fullscreen")) start_full = true;
        else if (!strcmp(a, "--check")) checking = true;
        else if (!strcmp(a, "--find")) return find_file(v);
        else if (!strcmp(a, "--cover")) { cover_to = v; i++; }
        else if (!strcmp(a, "--integer")) opt.integer = true;
        else if (!strcmp(a, "--mute")) mute = true;
        else if (!strcmp(a, "--crt")) { opt.crt = SDL_clamp(atoi(v), 0, CRT_COUNT - 1); i++; }
        else if (!strcmp(a, "--shape")) { opt.tv_shape = strcmp(v, "square") != 0; i++; }
        else if (!strcmp(a, "--scale")) { scale = SDL_clamp(atoi(v), SCALE_MIN, SCALE_MAX); i++; }
        else if (!strcmp(a, "--wide")) { view_opt.wide = atoi(v) != 0; i++; }
        else if (!strcmp(a, "--smooth")) { view_opt.smooth = atoi(v) != 0; i++; }
        else if (!strcmp(a, "--zoom")) { view_opt.zoom = SDL_clamp(atoi(v), VIEW_ZOOM_IN, VIEW_ZOOM_OUT); i++; }
        else if (!strcmp(a, "--size")) { if (sscanf(v, "%dx%d", &size_w, &size_h) != 2) return fail("--size WxH"); i++; }
        else if (!strcmp(a, "--input")) { input = v; i++; }
        else if (!strcmp(a, "--exit")) { exit_at = (uint32_t)atoi(v); i++; }
        else if (!strcmp(a, "--poke")) { if (sscanf(v, "%u:%x:%x", &poke_at, &poke_a, &poke_v) != 3) return fail("--poke FRAME:ADDR:WORD"); i++; }
        else if (!strcmp(a, "--key")) {
            if (keys < 16 && strchr(v, ':')) { key_at[keys] = (uint32_t)atoi(v); key[keys++] = strchr(v, ':') + 1; }
            i++;
        } else if (!strcmp(a, "--vpad")) want_vpad = true;
        else if (!strcmp(a, "--shot")) {
            if (shots < 16 && strchr(v, ':')) { shot_at[shots] = (uint32_t)atoi(v); shot[shots++] = strchr(v, ':') + 1; }
            i++;
        }
        else return fail("unknown option");
    }
    if (!rom) rom = saved_file();
    if (checking) return check(rom);
    /* tests must not wait for an answer */
    if (!cover_to && !exit_at && check(rom)) {
        if (!ask_for_file()) return 1;
        rom = saved_file();
    }
    wrong = mach_start(rom, base);
    if (cover_to) return wrong ? 1 : cover(cover_to);
    if (wrong) return fail(wrong);
    view_init();
#ifndef __vita__
    if (!size_w) { size_h = mach.h * scale; size_w = view_opt.wide && scene_exists ? size_h * 16 / 9 : opt.tv_shape ? size_h * 4 / 3 : mach.w * scale; }
    if (want_vpad) SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");     /* a test's window may be behind others */
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) return fail(SDL_GetError());
    win = SDL_CreateWindow(game_title, size_w, size_h,
                           SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | (start_full ? SDL_WINDOW_FULLSCREEN : 0));
    if (!win) return fail(SDL_GetError());
    about_menu();
    if (!video_init(SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL), mach.h))
        return fail("Direct3D 11 cannot be started.");
#endif
    {
        SDL_AudioSpec sp = {SDL_AUDIO_S16, 2, (int)(mach.rate + 0.5)};
#ifdef __vita__                          /* the console refuses rates above 48,000, as the Genesis' 53,267: SDL converts */
        const SDL_AudioSpec device = {SDL_AUDIO_S16, 2, 48000};
        audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &device, NULL, NULL);
        if (audio && !SDL_SetAudioStreamFormat(audio, &sp, NULL)) { SDL_DestroyAudioStream(audio); audio = NULL; }
        if (audio) vita_log("sound: %d Hz, played at %d Hz", sp.freq, device.freq);
        else vita_log("NO SOUND: %s", SDL_GetError());
#else
        audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &sp, NULL, NULL);
#endif
        if (audio && mute) SDL_SetAudioStreamGain(audio, 0);
        if (audio) SDL_ResumeAudioStreamDevice(audio);
    }
    if (want_vpad) {
        SDL_VirtualJoystickDesc d;
        SDL_INIT_INTERFACE(&d);
        d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        d.naxes = SDL_GAMEPAD_AXIS_COUNT;
        d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        d.name = "Test controller";
        vpad = SDL_OpenJoystick(SDL_AttachVirtualJoystick(&d));
        if (!vpad) return fail(SDL_GetError());
        SDL_SetJoystickVirtualAxis(vpad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -32768);
        SDL_SetJoystickVirtualAxis(vpad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -32768);
    }
    memset(&let_go, 0, sizeof let_go);
    note_show(mach_console ? "Select  Settings and buttons" : "F1  Settings and keys", 4);
    t0 = SDL_GetPerformanceCounter();
#ifdef __vita__
    game_input = input;
    {
        const SceUID g = sceKernelCreateThread("game", game_thread, 0x10000100 - 30, 512 * 1024, 0, SCE_KERNEL_CPU_MASK_USER_0, NULL);
        if (g < 0 || sceKernelStartThread(g, 0, NULL) < 0) return fail("The game's thread cannot be started.");
    }
#endif
    while (run) {
        SDL_Event e;
        Uint64 t;
        int w, h;
        bool stop;
        while (SDL_PollEvent(&e)) {
            int got = helping ? input_catch(&e) : 0;
            if (got) {                                      /* the panel waited for this key or button */
                if (got == 1) settings(true);
                help();
                continue;
            }
            if ((e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_KEY_UP) && !e.key.repeat) game_key(&e.key);
            if (e.type == SDL_EVENT_QUIT) run = false;
            else if (e.type == SDL_EVENT_GAMEPAD_ADDED) {
                for (i = 0; i < 2; i++) if (!pads[i]) { pads[i] = SDL_OpenGamepad(e.gdevice.which); break; }
                if (helping) help();
            } else if (e.type == SDL_EVENT_GAMEPAD_REMOVED) {
                for (i = 0; i < 2; i++)
                    if (pads[i] && SDL_GetGamepadID(pads[i]) == e.gdevice.which) { SDL_CloseGamepad(pads[i]); pads[i] = NULL; }
                if (helping) help();
            } else if (e.type == SDL_EVENT_KEY_DOWN && !helping && mach_menu() && !(e.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT)) &&
                       input_reserved((int)e.key.scancode)) {
                                                            /* the game's: game_key has sent it */
            } else if (input_panel(&e)) {
                panel(!helping);
            } else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
                if (helping) panel_pad(&e);
            } else if (e.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN || e.type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN) {
                if (helping) help();
            } else if (e.type == SDL_EVENT_MOUSE_WHEEL) {
                if (e.wheel.y != 0) change(ROW_ZOOM, e.wheel.y > 0 ? 1 : -1);
            } else if (helping && (e.type == SDL_EVENT_MOUSE_MOTION || (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT))) {
                bool click = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
                float d = SDL_GetWindowPixelDensity(win);
                int at = click ? note_row_at(e.button.x * d, e.button.y * d) : note_row_at(e.motion.x * d, e.motion.y * d);
                int tab = click ? note_page_at(e.button.x * d, e.button.y * d) : -1;
                if (tab >= 0) turn_page(tab);
                else if (at >= 0 && click) { chosen = at; act(0); }
                else if (at >= 0 && at != chosen) { chosen = at; help(); }
            } else if (e.type == SDL_EVENT_KEY_DOWN && (e.key.mod & SDL_KMOD_CTRL)) {
                SDL_Keycode c = e.key.key;
                if (c == SDLK_PLUS || c == SDLK_EQUALS || c == SDLK_KP_PLUS) change(ROW_ZOOM, 1);
                else if (c == SDLK_MINUS || c == SDLK_KP_MINUS) change(ROW_ZOOM, -1);
                else if (c == SDLK_0 || c == SDLK_KP_0) change(ROW_ZOOM, 0);
            } else if (e.type == SDL_EVENT_KEY_DOWN && helping && (e.key.key == SDLK_UP || e.key.key == SDLK_DOWN)) {
                step(e.key.key == SDLK_UP ? -1 : 1);
            } else if (e.type == SDL_EVENT_KEY_DOWN && helping && (e.key.key == SDLK_LEFT || e.key.key == SDLK_RIGHT)) {
                if (!e.key.repeat || (!page && chosen == ROW_ZOOM)) act(e.key.key == SDLK_LEFT ? -1 : 1);
            } else if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
                SDL_Keycode c = e.key.key;
                if (c >= SDLK_F1 && c <= SDLK_F12 && (e.key.mod & SDL_KMOD_SHIFT) && *mach.notes[0]) continue;     /* the game's */
                if (c == SDLK_RETURN && (e.key.mod & SDL_KMOD_ALT)) change(ROW_FULL, 1);
                else if (c == SDLK_F1) panel(!helping);
                else if (c == SDLK_ESCAPE && helping) panel(false);
                else if (c == SDLK_RETURN && helping) act(0);
                else if (c == SDLK_TAB && helping) turn_page(!page);
                else if (c == SDLK_F5) quick(QUICK_SAVE);
                else if (c == SDLK_F11) quick(QUICK_LOAD);
                else if (c == SDLK_F6) change(ROW_WIDE, 1);
                else if (c == SDLK_F7) change(ROW_SMOOTH, 1);
                else if (c == SDLK_F8) change(ROW_CRT, 1);
                else if (c == SDLK_F9) change(ROW_SHAPE, 1);
                else if (c == SDLK_F10) change(ROW_INTEGER, 1);
                else if (c == SDLK_P && !helping) { paused = !paused; note_show(paused ? "Paused" : NULL, 0); }
            }
        }
        if (restart_wanted) { restart_wanted = false; if (mach_restart(true)) { panel(false); note_show("The game starts anew", 2.5); } }
        if (about_wanted) {
            about_wanted = false;
            about();
            t0 = SDL_GetPerformanceCounter();               /* the game has waited */
        }
#ifdef __vita__
        if (atomic_load(&quick_is)) {
            quick_done(atomic_load(&quick_want), quick_wrong);
            atomic_store(&quick_want, QUICK_NONE);
            atomic_store(&quick_is, 0);
        }
#endif
        stop = paused || (helping && !shots);                 /* a test goes on, to take its picture */
#ifdef __vita__
        (void)t; (void)owed; (void)t0;
        atomic_store(&game_stop, stop);
        atomic_store(&game_pad[0], helping ? 0 : input_read(0, pads[0]));
        atomic_store(&game_pad[1], helping ? 0 : input_read(1, pads[1]));
        if (atomic_load(&game_over)) run = false;
        {
#else
        if (stop) sound_frames = 0;                         /* the silence is no gap */
        if (helping && was_hz != screen_hz) help();
        was_hz = screen_hz;
        t = SDL_GetPerformanceCounter();
        owed += (double)(t - t0) / (double)SDL_GetPerformanceFrequency() * mach_hz();
        t0 = t;
        if (owed > 24) owed = 1;                             /* after a stall: go on, do not hurry; a slow screen is none */
        while (owed >= 1 && !stop) {
            owed -= 1;
            p0 = input ? script(input, mach_frame_no()) : helping ? 0 : input_read(0, pads[0]);
            p1 = helping ? 0 : input_read(1, pads[1]);
            if (vpad && p0 != was_pad) fprintf(stderr, "frame %u pad %03x\n", mach_frame_no(), was_pad = p0);
            if (poke_a && mach_frame_no() == poke_at) mach_poke(poke_a, poke_v);
            if (!mach_frame(p0, p1)) { run = false; break; }
            sound();
#endif
            for (j = 0; j < SDL_GAMEPAD_BUTTON_COUNT; j++) if (hold[j] && !--hold[j]) SDL_SetJoystickVirtualButton(vpad, (int)j, false);
            if (aim && !--aim) SDL_SetJoystickVirtualAxis(vpad, SDL_GAMEPAD_AXIS_RIGHTX, 0);
            if (pull && !--pull) SDL_SetJoystickVirtualAxis(vpad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -32768);
            if (let_go_at && mach_frame_no() >= let_go_at) { SDL_PushEvent(&let_go); let_go_at = 0; }
            for (j = 0; j < keys; j++) if (reached(&key_at[j])) {
                char name[200], *one;
                snprintf(name, sizeof name, "%s", key[j]);
                for (one = strtok(name, ","); one; one = strtok(NULL, ",")) {
                    SDL_Event k;
                    memset(&k, 0, sizeof k);                /* a union: = {0} may clear its first member only */
                    if (*one == '#') {                      /* a button of the virtual controller, for four frames */
                        int b = SDL_GetGamepadButtonFromString(one + 1);
                        if (vpad && !strcmp(one, "#aim")) { SDL_SetJoystickVirtualAxis(vpad, SDL_GAMEPAD_AXIS_RIGHTX, 32767); aim = 4; }
                        else if (vpad && !strcmp(one, "#trigger")) { SDL_SetJoystickVirtualAxis(vpad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 32767); pull = 4; }
                        else if (vpad && b >= 0) { SDL_SetJoystickVirtualButton(vpad, b, true); hold[b] = 4; }
                        continue;
                    }
                    k.type = SDL_EVENT_KEY_DOWN;
                    k.key.down = true;
                    if (!strncmp(one, "Alt+", 4)) { k.key.mod = SDL_KMOD_LALT; one += 4; }
                    k.key.key = SDL_GetKeyFromName(one);
                    k.key.scancode = SDL_GetScancodeFromKey(k.key.key, NULL);
                    if (sscanf(one, "@%f:%f", &k.button.x, &k.button.y) == 2) {
                        k.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
                        k.button.button = SDL_BUTTON_LEFT;
                    }
                    if (!SDL_PushEvent(&k)) fprintf(stderr, "event not taken: %s\n", SDL_GetError());
                    if (k.type == SDL_EVENT_KEY_DOWN) { let_go = k; let_go.type = SDL_EVENT_KEY_UP; let_go.key.down = false; let_go_at = mach_frame_no() + 6; }
                }
            }
            for (j = 0; j < shots; j++) if (reached(&shot_at[j])) {
#ifdef __vita__
                w = VITA_W; h = VITA_H;
#else
                SDL_GetWindowSizeInPixels(win, &w, &h);
#endif
                video_resize(w, h);
#ifdef __vita__
                view_clock = left_.frame;
#endif
                show(0.5, w, h);
                note_update((double)SDL_GetTicks() / 1000, w, h);
                video_draw(&opt, false);
                video_save(shot[j]);
            }
            if (exit_at && mach_frame_no() >= exit_at) run = false;
        }
        if (stop) owed = 0;
#ifdef __vita__
        w = VITA_W; h = VITA_H;
        if (!helping) stick_zoom();
        vita_awake();
#else
        SDL_GetWindowSizeInPixels(win, &w, &h);
#endif
        video_resize(w, h);
#ifdef __vita__
        {
            double ahead;
            par_lock(LOCK_VIEW);
            view_clock = left_.frame;                       /* more than 1 while the next one is late: the motion goes on */
            ahead = ((double)vita_us() - left_.due) * mach_hz() / 1e6;
            par_unlock(LOCK_VIEW);
            show(stop ? 1 : SDL_clamp(ahead, 0, 8), w, h);
        }
#else
        if (w > 0 && h > 0) show(stop ? 1 : owed, w, h);
#endif
        {
            const SDL_DisplayMode *m = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(win));
            screen_hz = m ? m->refresh_rate : 0;
        }
#ifdef __vita__
        par_lock(LOCK_DRAW);
        note_update((double)SDL_GetTicks() / 1000, w, h);
        par_unlock(LOCK_DRAW);
#else
        note_update((double)SDL_GetTicks() / 1000, w, h);
#endif
#ifdef __vita__
        {
            static uint64_t last;
            const uint64_t t1 = vita_us();
            video_draw(&opt, true);
            vita_count(COUNT_VIDEO, vita_us() - t1);
            vita_count(COUNT_PICTURES, last ? vita_us() - last : 0);
            last = vita_us();
        }
#else
        video_draw(&opt, true);
#endif
        if (SDL_GetWindowFlags(win) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED)) SDL_Delay(5);
    }
    if (exit_at) fprintf(stderr, "%u gaps in the sound, reserve %.0f ms\n", gaps, reserve * 1000);
#ifdef __vita__
    atomic_store(&game_over, true);
    sceKernelDelayThread(60000);                            /* its last frame */
    vita_log("%u gaps in the sound, reserve %.0f ms", gaps, reserve * 1000);
#endif
    video_quit();
    SDL_Quit();
#ifdef __vita__
    sceKernelExitProcess(0);
#endif
    return 0;
}
