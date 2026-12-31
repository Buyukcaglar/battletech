// SPDX-License-Identifier: GPL-3.0-or-later
/* input.c - see input.h. */
#include <string.h>
#include "pad.h"
#include "input.h"

#define NB "\xc2\xa0"                            /* a blank inside a cap */
#define A_LEFT "\xe2\x86\x90"
#define A_UP "\xe2\x86\x91"
#define A_RIGHT "\xe2\x86\x92"
#define A_DOWN "\xe2\x86\x93"
#define DASH "\xe2\x80\x93"
#ifdef __vita__
#define PANEL_ABOUT "Settings, buttons and what this program is."
#else
#define PANEL_ABOUT "On the keyboard it is always F1."
#endif
enum { NONE = -1, AXIS = 100, STICK_ON = 14000, TRIGGER_ON = 12000 };   /* pad codes: a button, or AXIS + 2 * axis + (1: positive) */
#define AX(a, up) (AXIS + 2 * SDL_GAMEPAD_AXIS_##a + (up))
#define BT(b) SDL_GAMEPAD_BUTTON_##b

static const uint16_t bit[ACT_COUNT] = {PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_A, PAD_B, PAD_C, PAD_X, PAD_Y, PAD_Z, PAD_MODE, PAD_START, 0};
static const char *const name[ACT_COUNT] = {"up", "down", "left", "right", "a", "b", "c", "x", "y", "z", "mode", "start", "panel"};

typedef struct { int key, pad; } Bind;
#define ARROWS {SDL_SCANCODE_UP, BT(DPAD_UP)}, {SDL_SCANCODE_DOWN, BT(DPAD_DOWN)}, {SDL_SCANCODE_LEFT, BT(DPAD_LEFT)}, {SDL_SCANCODE_RIGHT, BT(DPAD_RIGHT)}
static const Bind common[ACT_COUNT] = {          /* A, B, C lie in a row as on the Genesis' own controller */
    ARROWS,
    {SDL_SCANCODE_Z, BT(WEST)}, {SDL_SCANCODE_X, BT(SOUTH)}, {SDL_SCANCODE_C, BT(EAST)},
    {SDL_SCANCODE_A, BT(LEFT_SHOULDER)}, {SDL_SCANCODE_S, BT(NORTH)}, {SDL_SCANCODE_D, BT(RIGHT_SHOULDER)},
    {NONE, NONE}, {SDL_SCANCODE_RETURN, BT(START)}, {NONE, BT(BACK)}};

static const Bind dos[ACT_COUNT] = {             /* the keys are the DOS games' own */
    ARROWS,
    {SDL_SCANCODE_Z, BT(WEST)}, {SDL_SCANCODE_X, BT(SOUTH)}, {SDL_SCANCODE_C, BT(EAST)},
    {SDL_SCANCODE_LCTRL, BT(LEFT_SHOULDER)}, {SDL_SCANCODE_TAB, BT(NORTH)}, {SDL_SCANCODE_F3, BT(RIGHT_SHOULDER)},
#ifdef __vita__                                  /* no button in its sticks */
    {SDL_SCANCODE_ESCAPE, AX(RIGHTX, 1)},
#else
    {SDL_SCANCODE_ESCAPE, BT(LEFT_STICK)},
#endif
    {SDL_SCANCODE_SPACE, BT(START)}, {NONE, BT(BACK)}};

#define DIRECTIONS "Up", "Down", "Left", "Right"
#define STRIKE6 "Hellfires (A)", "Hydras (B)", "Guns (C)"
#define STRIKE "Hellfires, jink (A)", "Hydras (B)", "Guns (C)"
#define WEAPONS "The game's own options can exchange the\nweapons of A, B and C."
#define SIX "With JOYSTICK: 3 BUTTON in the game's own options\nthe Hellfire button does this instead."
#define DOS "Hellfires", "Hydras", "Guns", "Jink", "Map", "Mission status", "The game's options", "Skip, leave the map"
#define DOS_ABOUT [ACT_X] = "Hold it and press left or right to slide sideways.", [ACT_Y] = "The cockpit's map. From there F2 and F3 show the\nmissions and their state.", \
    [ACT_MODE] = "Sounds, and the end of the game. It is simplest to\nchange the keys here and not there."
static const struct Game {
    const char *id, *label[ACT_COUNT], *about[ACT_COUNT];
    const Bind *bind;                            /* NULL: common */
} game[] = {                                     /* from the games' options and their reading of the controller */
    {"urban", {DIRECTIONS, STRIKE6, "Jink (X)", "Release load (Y)", "Button Z", "Mode", "Start"},
     {[ACT_A] = WEAPONS, [ACT_B] = WEAPONS, [ACT_C] = WEAPONS, [ACT_X] = SIX, [ACT_Y] = SIX, [ACT_Z] = "The game has no use for it that is known.", [ACT_MODE] = "The game has no use for it that is known."}, NULL},
    {"desert-gen", {DIRECTIONS, STRIKE, [ACT_START] = "Start"}, {[ACT_A] = WEAPONS, [ACT_B] = WEAPONS, [ACT_C] = WEAPONS}, NULL},
    {"jungle-gen", {DIRECTIONS, STRIKE, [ACT_START] = "Start"}, {[ACT_A] = WEAPONS, [ACT_B] = WEAPONS, [ACT_C] = WEAPONS}, NULL},
    {"battletech", {DIRECTIONS, "Weapon A", "Weapon B", "Weapon C", [ACT_START] = "Start"}, {0}, NULL},
    {"desert", {DIRECTIONS, DOS}, {DOS_ABOUT}, dos},
    {"jungle", {DIRECTIONS, DOS}, {DOS_ABOUT}, dos},
    {"", {DIRECTIONS, "Button A", "Button B", "Button C", "Button X", "Button Y", "Button Z", "Mode", "Start"}, {0}, NULL}};

static const struct Game *now = &game[SDL_arraysize(game) - 1];
static Bind bind[ACT_COUNT];
int input_stick = STICK_LEFT;
bool input_both;
static int waiting = NONE, rest_axis[2][SDL_GAMEPAD_AXIS_COUNT];
static SDL_JoystickID rest_id[2];
static bool resting[2];

void input_defaults(void)
{
    memcpy(bind, now->bind ? now->bind : common, sizeof bind);
    input_stick = STICK_LEFT;
}

void input_init(const char *id)
{
    size_t i;
    for (i = 0; i < SDL_arraysize(game) - 1; i++) if (!strcmp(game[i].id, id)) { now = &game[i]; break; }
    input_defaults();
}

void input_save(FILE *f)
{
    int i;
    for (i = 0; i < ACT_COUNT; i++) fprintf(f, "key_%s=%d\npad_%s=%d\n", name[i], bind[i].key, name[i], bind[i].pad);
    fprintf(f, "stick=%d\n", input_stick);
}

bool input_load(const char *n, int v)
{
    int i;
    if (!strcmp(n, "stick")) { input_stick = SDL_clamp(v, 0, STICK_COUNT - 1); if (input_stick == STICK_BOTH && !input_both) input_stick = STICK_LEFT; return true; }
    if (strncmp(n, "key_", 4) && strncmp(n, "pad_", 4)) return false;
    for (i = 0; i < ACT_COUNT; i++)
        if (!strcmp(n + 4, name[i])) {
            if (n[0] == 'k' && input_reserved(v)) return true;               /* it has another use now: the default stays */
            if (n[0] == 'k') bind[i].key = v > 0 && v < SDL_SCANCODE_COUNT ? v : NONE;
            else bind[i].pad = (v >= 0 && v < SDL_GAMEPAD_BUTTON_COUNT) || (v >= AXIS && v < AXIS + 2 * SDL_GAMEPAD_AXIS_COUNT) ? v : NONE;
            return true;
        }
    return false;
}

const char *input_label(int act) { return act == ACT_PANEL ? "This panel" : now->label[act]; }
const char *input_about(int act) { return act == ACT_PANEL ? PANEL_ABOUT : now->about[act] ? now->about[act] : ""; }

static void no_break(const char *s, char *to, size_t size)
{
    size_t n = 0;
    for (; *s && n + 3 < size; s++) {
        if (*s == ' ') { memcpy(to + n, NB, 2); n += 2; }
        else to[n++] = *s;
    }
    to[n] = 0;
}

static const char *button_name(int b, SDL_Gamepad *g)
{
#ifdef __vita__
    const SDL_GamepadType t = SDL_GAMEPAD_TYPE_PS3;          /* its names for the four buttons; a PlayStation TV's have more */
    (void)g;
    if (b == BT(LEFT_SHOULDER)) return "L";
    if (b == BT(RIGHT_SHOULDER)) return "R";
    if (b == BT(BACK)) return "Select";
    if (b == BT(START)) return "Start";
#else
    SDL_GamepadType t = g ? SDL_GetGamepadType(g) : SDL_GAMEPAD_TYPE_XBOXONE;
#endif
    bool ps = t == SDL_GAMEPAD_TYPE_PS3 || t == SDL_GAMEPAD_TYPE_PS4 || t == SDL_GAMEPAD_TYPE_PS5;
    bool nin = t >= SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO && t <= SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR;
    switch (b) {
    case BT(SOUTH): case BT(EAST): case BT(WEST): case BT(NORTH):
        switch (SDL_GetGamepadButtonLabelForType(t, (SDL_GamepadButton)b)) {
        case SDL_GAMEPAD_BUTTON_LABEL_A: return "A";
        case SDL_GAMEPAD_BUTTON_LABEL_B: return "B";
        case SDL_GAMEPAD_BUTTON_LABEL_X: return "X";
        case SDL_GAMEPAD_BUTTON_LABEL_Y: return "Y";
        case SDL_GAMEPAD_BUTTON_LABEL_CROSS: return "Cross";
        case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE: return "Circle";
        case SDL_GAMEPAD_BUTTON_LABEL_SQUARE: return "Square";
        case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE: return "Triangle";
        default: return b == BT(SOUTH) ? "A" : b == BT(EAST) ? "B" : b == BT(WEST) ? "X" : "Y";
        }
    case BT(DPAD_UP): return "Pad" NB A_UP;
    case BT(DPAD_DOWN): return "Pad" NB A_DOWN;
    case BT(DPAD_LEFT): return "Pad" NB A_LEFT;
    case BT(DPAD_RIGHT): return "Pad" NB A_RIGHT;
    case BT(LEFT_SHOULDER): return ps ? "L1" : nin ? "L" : "LB";
    case BT(RIGHT_SHOULDER): return ps ? "R1" : nin ? "R" : "RB";
    case BT(LEFT_STICK): return ps ? "L3" : "Left" NB "stick";
    case BT(RIGHT_STICK): return ps ? "R3" : "Right" NB "stick";
    case BT(BACK): return t == SDL_GAMEPAD_TYPE_PS5 ? "Create" : ps ? "Share" : nin ? "Minus" : "View";
    case BT(START): return ps ? "Options" : nin ? "Plus" : "Menu";
    case BT(GUIDE): return "Guide";
    case BT(LEFT_PADDLE1): return "Paddle" NB "L1";
    case BT(LEFT_PADDLE2): return "Paddle" NB "L2";
    case BT(RIGHT_PADDLE1): return "Paddle" NB "R1";
    case BT(RIGHT_PADDLE2): return "Paddle" NB "R2";
    case BT(TOUCHPAD): return "Touchpad";
    case AX(LEFT_TRIGGER, 1): return ps ? "L2" : nin ? "ZL" : "LT";
    case AX(RIGHT_TRIGGER, 1): return ps ? "R2" : nin ? "ZR" : "RT";
    case AX(LEFTX, 0): return "L-stick" NB A_LEFT;
    case AX(LEFTX, 1): return "L-stick" NB A_RIGHT;
    case AX(LEFTY, 0): return "L-stick" NB A_UP;
    case AX(LEFTY, 1): return "L-stick" NB A_DOWN;
    case AX(RIGHTX, 0): return "R-stick" NB A_LEFT;
    case AX(RIGHTX, 1): return "R-stick" NB A_RIGHT;
    case AX(RIGHTY, 0): return "R-stick" NB A_UP;
    case AX(RIGHTY, 1): return "R-stick" NB A_DOWN;
    default: return "Extra";
    }
}

void input_names(int act, SDL_Gamepad *g, char *key, char *pad, size_t size)
{
    const char *k;
    int c = act == ACT_PANEL ? SDL_SCANCODE_F1 : bind[act].key;
    switch (c) {
    case NONE: k = DASH; break;
    case SDL_SCANCODE_UP: k = A_UP; break;
    case SDL_SCANCODE_DOWN: k = A_DOWN; break;
    case SDL_SCANCODE_LEFT: k = A_LEFT; break;
    case SDL_SCANCODE_RIGHT: k = A_RIGHT; break;
    case SDL_SCANCODE_RETURN: k = "Enter"; break;
    default:
        k = SDL_GetKeyName(SDL_GetKeyFromScancode((SDL_Scancode)c, SDL_KMOD_NONE, false));
        if (!*k) k = SDL_GetScancodeName((SDL_Scancode)c);
        if (!*k) k = "?";
    }
    no_break(k, key, size);
    snprintf(pad, size, "%s", bind[act].pad == NONE ? DASH : button_name(bind[act].pad, g));
}

/* ---- */

void input_wait(int act, SDL_Gamepad *const *pads, int count)
{
    int i, a;
    waiting = act;
    for (i = 0; i < 2; i++) {
        rest_id[i] = i < count && pads[i] ? SDL_GetGamepadID(pads[i]) : 0;
        for (a = 0; a < SDL_GAMEPAD_AXIS_COUNT; a++) rest_axis[i][a] = rest_id[i] ? SDL_GetGamepadAxis(pads[i], (SDL_GamepadAxis)a) : 0;
    }
}

int input_waiting(void) { return waiting; }

bool input_reserved(int key)
{
    return key == SDL_SCANCODE_F1 || key == SDL_SCANCODE_F5 || key == SDL_SCANCODE_F11 || (key >= SDL_SCANCODE_F6 && key <= SDL_SCANCODE_F10) || key == SDL_SCANCODE_P ||
           key == SDL_SCANCODE_LGUI || key == SDL_SCANCODE_RGUI || key == SDL_SCANCODE_PRINTSCREEN;
}

static int take_pad(int code)                    /* an input has one use: the action that had it gets the old one */
{
    int i;
    for (i = 0; i < ACT_COUNT; i++) if (i != waiting && bind[i].pad == code) bind[i].pad = bind[waiting].pad;
    bind[waiting].pad = code;
    waiting = NONE;
    return 1;
}

int input_catch(const SDL_Event *e)
{
    int i;
    if (waiting == NONE) return 0;
    if (e->type == SDL_EVENT_KEY_DOWN) {
        int key = (int)e->key.scancode;
        if (key == SDL_SCANCODE_ESCAPE) { waiting = NONE; return 2; }
        if (e->key.repeat || waiting == ACT_PANEL || input_reserved(key) || key == SDL_SCANCODE_UNKNOWN) return -1;
        for (i = 0; i < ACT_COUNT; i++) if (i != waiting && bind[i].key == key) bind[i].key = bind[waiting].key;
        bind[waiting].key = key;
        waiting = NONE;
        return 1;
    }
    if (e->type == SDL_EVENT_MOUSE_BUTTON_DOWN) { waiting = NONE; return 2; }
    if (e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) return take_pad(e->gbutton.button);
    if (e->type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
        int a = e->gaxis.axis, v = e->gaxis.value;
        if (a < 0 || a >= SDL_GAMEPAD_AXIS_COUNT || SDL_abs(v) < 20000) return 0;
        if (((input_stick == STICK_LEFT || input_stick == STICK_BOTH) && a <= SDL_GAMEPAD_AXIS_LEFTY) ||
            ((input_stick == STICK_RIGHT || input_stick == STICK_BOTH) && (a == SDL_GAMEPAD_AXIS_RIGHTX || a == SDL_GAMEPAD_AXIS_RIGHTY))) return 0;
        for (i = 0; i < 2; i++) if (rest_id[i] == e->gaxis.which && SDL_abs(rest_axis[i][a]) > 10000) return 0;   /* was held before */
        return take_pad(AXIS + 2 * a + (v > 0));
    }
    return 0;
}

static bool down(SDL_Gamepad *g, int code)
{
    int v, a;
    if (code == NONE) return false;
    if (code < AXIS) return SDL_GetGamepadButton(g, (SDL_GamepadButton)code);
    a = (code - AXIS) / 2;
    v = SDL_GetGamepadAxis(g, (SDL_GamepadAxis)a);
    if (a == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || a == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) return v > TRIGGER_ON;
    return code & 1 ? v > STICK_ON : v < -STICK_ON;
}

static uint16_t stick_way(SDL_Gamepad *g, bool left)
{
    int x = SDL_GetGamepadAxis(g, left ? SDL_GAMEPAD_AXIS_LEFTX : SDL_GAMEPAD_AXIS_RIGHTX);
    int y = SDL_GetGamepadAxis(g, left ? SDL_GAMEPAD_AXIS_LEFTY : SDL_GAMEPAD_AXIS_RIGHTY);
    return (uint16_t)((x < -STICK_ON ? PAD_LEFT : x > STICK_ON ? PAD_RIGHT : 0) | (y < -STICK_ON ? PAD_UP : y > STICK_ON ? PAD_DOWN : 0));
}

/* With both thumbs on the sticks the fire buttons are out of reach, so what the fingers hold fires, too, unless it has other work */
static uint16_t fingers(SDL_Gamepad *g)
{
#ifdef __vita__
    static const struct { int pad, act; } more[] = {{SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, ACT_A}, {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, ACT_B}};
#else
    static const struct { int pad, act; } more[] = {{AXIS + 2 * SDL_GAMEPAD_AXIS_RIGHT_TRIGGER + 1, ACT_A},
        {AXIS + 2 * SDL_GAMEPAD_AXIS_LEFT_TRIGGER + 1, ACT_B}, {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, ACT_C}};
#endif
    uint16_t b = 0;
    size_t i;
    int a;
    for (i = 0; i < SDL_arraysize(more); i++) {
        for (a = 0; a < ACT_COUNT; a++) if (input_label(a) && bind[a].pad == more[i].pad) break;
        if (a == ACT_COUNT && down(g, more[i].pad)) b |= bit[more[i].act];
    }
    return b;
}

uint16_t input_read(int player, SDL_Gamepad *g)
{
    uint16_t b = 0;
    int i;
    if (player == 0) {
        const bool *k = SDL_GetKeyboardState(NULL);
        SDL_Keymod m = SDL_GetModState();
        for (i = 0; i < ACT_COUNT; i++) {
            int c = bind[i].key;
            if (c == NONE || !k[c]) continue;
            if ((m & SDL_KMOD_ALT) && c == SDL_SCANCODE_RETURN) continue;             /* full screen */
            if ((m & SDL_KMOD_CTRL) && (c == SDL_SCANCODE_0 || c == SDL_SCANCODE_MINUS || c == SDL_SCANCODE_EQUALS ||
                                        c == SDL_SCANCODE_KP_0 || c == SDL_SCANCODE_KP_MINUS || c == SDL_SCANCODE_KP_PLUS)) continue;   /* zoom */
            b |= bit[i];
        }
    }
    if (g) {
        for (i = 0; i < ACT_COUNT; i++) if (down(g, bind[i].pad)) b |= bit[i];
        if (input_stick != STICK_OFF) b |= stick_way(g, input_stick != STICK_RIGHT);
        if (input_stick == STICK_BOTH) b |= (uint16_t)(stick_way(g, false) << PAD_TORSO | fingers(g));
    }
    if ((b & (PAD_UP | PAD_DOWN)) == (PAD_UP | PAD_DOWN)) b &= (uint16_t)~(PAD_UP | PAD_DOWN);      /* no real pad can do this */
    if ((b & (PAD_LEFT | PAD_RIGHT)) == (PAD_LEFT | PAD_RIGHT)) b &= (uint16_t)~(PAD_LEFT | PAD_RIGHT);
    if (resting[player]) { if (b) return 0; resting[player] = false; }
    return b;
}

bool input_panel(const SDL_Event *e)
{
    int c = bind[ACT_PANEL].pad;
    static bool was;
    if (c == NONE) return false;
    if (c < AXIS) return e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e->gbutton.button == c;
    if (e->type == SDL_EVENT_GAMEPAD_AXIS_MOTION && e->gaxis.axis == (c - AXIS) / 2) {
        bool is = c & 1 ? e->gaxis.value > STICK_ON : e->gaxis.value < -STICK_ON, edge = is && !was;
        was = is;
        return edge;
    }
    return false;
}

bool input_uses_axis(int axis)
{
    int i;
    for (i = 0; i < ACT_COUNT; i++) if (bind[i].pad >= AXIS && (bind[i].pad - AXIS) / 2 == axis) return true;
    return (input_stick == STICK_RIGHT || input_stick == STICK_BOTH) && (axis == SDL_GAMEPAD_AXIS_RIGHTX || axis == SDL_GAMEPAD_AXIS_RIGHTY);
}

void input_rest(void) { resting[0] = resting[1] = true; }
