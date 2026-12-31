// SPDX-License-Identifier: GPL-3.0-or-later
/* note.c - see note.h. The letters come from the font the build puts into the program (font.c). */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#pragma GCC diagnostic ignored "-Wunused-function"
#include "stb_truetype.h"
#include "note.h"
#include "video.h"

extern const unsigned char font_data[];

enum { ROWS = 24 };
#define PANEL_W 25.0f                            /* in units; a unit is about a line of text */
#define ROW_H 1.72f

#define INK 0xffeef2f6u
#define DIM 0xff93a1b0u
#define GOLD 0xffffb84du
#ifdef __vita__                                  /* no keys to name, and their column goes */
enum { CONSOLE = 1 };
#define SETTING_X 0
#else
enum { CONSOLE = 0 };
#define SETTING_X u * 6.6f
#endif

static uint32_t px[VIDEO_NOTE * VIDEO_NOTE];
static int pw, ph;
static stbtt_fontinfo font;

static char text[256], title[64], hint[256];
static double left, end;
static bool fresh, shown, open;
static int drawn_w, drawn_h, rows, row, page;
static float tab_x[3], tab_y0, tab_y1;
static struct { char keys[48], label[48], value[48], pad[48]; int kind; bool on, dead, wait; float y0, y1; } list[ROWS];
static float panel_x0, panel_x1;

/* ---- drawing: colours are 0xAARRGGBB, not multiplied by their alpha */

static void dot(int x, int y, uint32_t c, float cover)
{
    float a = (float)(c >> 24) / 255 * cover, b, o;
    uint32_t *p, r = 0;
    int s;
    if (x < 0 || y < 0 || x >= pw || y >= ph || a <= 0) return;
    p = &px[y * pw + x];
    if (cover >= 1 && (c >> 24 == 255 || !*p)) { *p = c; return; }
    b = (float)(*p >> 24) / 255 * (1 - a);
    o = a + b;
    for (s = 0; s < 24; s += 8) r |= (uint32_t)(((float)(c >> s & 255) * a + (float)(*p >> s & 255) * b) / o + 0.5f) << s;
    *p = (uint32_t)(o * 255 + 0.5f) << 24 | r;
}

/* a box with round corners, from colour c at the top to d at the bottom; soft: width of its edge */
static void box(float x0, float y0, float x1, float y1, float r, uint32_t c, uint32_t d, float soft)
{
    float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, hw = (x1 - x0) / 2 - r, hh = (y1 - y0) / 2 - r;
    int x, y, s;
    for (y = (int)(y0 - soft); (float)y < y1 + soft; y++) {
        float t = fminf(fmaxf(((float)y - y0) / (y1 - y0), 0), 1);
        uint32_t m = 0;
        for (s = 0; s < 32; s += 8) m |= (uint32_t)((float)(c >> s & 255) * (1 - t) + (float)(d >> s & 255) * t + 0.5f) << s;
        for (x = (int)(x0 - soft); (float)x < x1 + soft; x++) {
            float qx = fabsf((float)x + 0.5f - cx) - hw, qy = fabsf((float)y + 0.5f - cy) - hh;
            float dist;
            if (qx <= 0 && qy <= 0 && fmaxf(qx, qy) - r <= -0.5f * soft) { dot(x, y, m, 1); continue; }
            dist = hypotf(fmaxf(qx, 0), fmaxf(qy, 0)) + fminf(fmaxf(qx, qy), 0) - r;
            dot(x, y, m, fminf(fmaxf(0.5f - dist / soft, 0), 1));
        }
    }
}

static int letter(const char **s)                /* UTF-8, up to three bytes */
{
    const unsigned char *u = (const unsigned char *)*s;
    if (u[0] >= 0xe0 && u[1] && u[2]) { *s += 3; return (u[0] & 15) << 12 | (u[1] & 63) << 6 | (u[2] & 63); }
    if (u[0] >= 0xc0 && u[1]) { *s += 2; return (u[0] & 31) << 6 | (u[1] & 63); }
    *s += 1;
    return u[0];
}

/* returns the width; y is the middle of the capital letters. c 0: measures only */
static float words(const char *s, float x, float y, float size, uint32_t c)
{
    float scale = stbtt_ScaleForPixelHeight(&font, size * 1.25f), x0 = x;
    int base = (int)(y + size * 0.33f + 0.5f);
    while (*s) {
        int ch = letter(&s), adv, lsb, gw, gh, gx, gy, a, b;
        stbtt_GetCodepointHMetrics(&font, ch, &adv, &lsb);
        if (c) {
            float fx = floorf(x);
            unsigned char *g = stbtt_GetCodepointBitmapSubpixel(&font, scale, scale, x - fx, 0, ch, &gw, &gh, &gx, &gy);
            for (b = 0; g && b < gh; b++)
                for (a = 0; a < gw; a++) if (g[b * gw + a]) dot((int)fx + gx + a, base + gy + b, c, (float)g[b * gw + a] / 255);
            stbtt_FreeBitmap(g, NULL);
        }
        x += (float)adv * scale;
    }
    return x - x0;
}

static void caps(const char *keys, float x, float y, float u, bool dead)
{
    char one[48];
    while (*keys) {
        size_t n = strcspn(keys, " ");
        float w, size = u * 0.72f;
        snprintf(one, sizeof one, "%.*s", (int)n, keys);
        keys += n;
        while (*keys == ' ') keys++;
        w = fmaxf(words(one, 0, 0, size, 0) + u * 0.6f, u * 1.2f);
        box(x, y - u * 0.56f, x + w, y + u * 0.64f, u * 0.26f, 0xff0a0e13u, 0xff0a0e13u, 1);
        box(x, y - u * 0.6f, x + w, y + u * 0.52f, u * 0.26f, 0xff4a5868u, 0xff303b48u, 1);
        box(x + 1, y - u * 0.6f + 1, x + w - 1, y + u * 0.52f - 1, u * 0.24f, 0xff364351u, 0xff262f3au, 1);
        words(one, x + (w - words(one, 0, 0, size, 0)) / 2, y - u * 0.04f, size, dead ? DIM : INK);
        x += w + u * 0.22f;
    }
}

static void clear(float w, float h)
{
    pw = (int)fminf(w, VIDEO_NOTE);
    ph = (int)fminf(h, VIDEO_NOTE);
    memset(px, 0, (size_t)pw * (size_t)ph * 4);
}

static struct { const char *text; char head[64], foot[80]; int first; bool open; } big;
static int *line_at, lines_n, line_room;        /* where the lines of big.text begin */

static void break_lines(float width, float size)
{
    const float scale = stbtt_ScaleForPixelHeight(&font, size * 1.25f);
    const char *s = big.text, *from = s, *blank = NULL;
    float x = 0;
    lines_n = 0;
#define LINE(p) do { if (lines_n == line_room) line_at = realloc(line_at, (size_t)(line_room = line_room * 2 + 256) * sizeof *line_at); \
                     line_at[lines_n++] = (int)((p) - big.text); } while (0)
    LINE(s);
    while (*s) {
        const char *was = s;
        int ch = letter(&s), adv, lsb;
        if (ch == '\n') { LINE(s); from = s; blank = NULL; x = 0; continue; }
        if (ch == ' ') blank = s;
        stbtt_GetCodepointHMetrics(&font, ch, &adv, &lsb);
        x += (float)adv * scale;
        if (x > width && ch != ' ') {
            s = blank && blank > from ? blank : was > from ? was : s;
            LINE(s);
            from = s; blank = NULL; x = 0;
        }
    }
#undef LINE
}

static void draw_text(int window_w, int window_h)
{
    static const char *broken;
    const float u = fmaxf((float)window_h / 30, 13), m = u * 0.4f, w = (float)window_w - 2 * (float)VIDEO_NOTE_AT(window_h), h = (float)window_h - 2 * (float)VIDEO_NOTE_AT(window_h);
    const float size = u * 0.92f, step = u * 1.32f, top = u * 3.4f;
    const int fit = (int)((h - top - u * 2.2f) / step);
    char one[512];
    int i;
    clear(w, h);
    if (broken != big.text) { break_lines(w - 2 * m - u * 2.4f, size); broken = big.text; }
    if (big.first > lines_n - fit) big.first = lines_n - fit;
    if (big.first < 0) big.first = 0;
    box(m, m, w - m, h - m, u * 0.7f, 0xff3b4755u, 0xff222b35u, 1);
    box(m + 1, m + 1, w - m - 1, h - m - 1, u * 0.68f, 0xff1b232du, 0xff0f151cu, 1);
    box(m + u * 1.1f, u * 1.4f, m + u * 1.3f, u * 2.6f, u * 0.1f, GOLD, 0xfff07f2eu, 1);
    words(big.head, m + u * 1.8f, u * 2, u * 1.35f, INK);
    for (i = 0; i < fit && big.first + i < lines_n; i++) {
        const int a = line_at[big.first + i], b = big.first + i + 1 < lines_n ? line_at[big.first + i + 1] : a + (int)strlen(big.text + a);
        snprintf(one, sizeof one, "%.*s", b - a, big.text + a);
        one[strcspn(one, "\n")] = 0;
        words(one, m + u * 1.2f, top + step * ((float)i + 0.5f), size, INK);
    }
    if (lines_n > fit) {                         /* where in the text this is */
        const float y0 = top, y1 = top + step * (float)fit, k = (y1 - y0) / (float)lines_n;
        box(w - m - u * 0.6f, y0, w - m - u * 0.4f, y1, u * 0.1f, 0xff2c3540u, 0xff2c3540u, 1);
        box(w - m - u * 0.6f, y0 + k * (float)big.first, w - m - u * 0.4f, fmaxf(y0 + k * (float)(big.first + fit), y0 + k * (float)big.first + u * 0.4f), u * 0.1f, GOLD, GOLD, 1);
    }
    words(big.foot, m + u * 1.2f, h - m - u * 0.95f, u * 0.8f, DIM);
}

static void draw_line(int window_h)              /* up to four lines */
{
    float u = fmaxf((float)window_h / 36, 13), w = 0, m = u * 0.4f, h;
    char t[sizeof text], *line[4], *p;
    int i, n = 0;
    snprintf(t, sizeof t, "%s", text);
    for (p = t; p && n < 4; n++) {
        line[n] = p;
        if ((p = strchr(p, '\n'))) *p++ = 0;
        w = fmaxf(w, words(line[n], 0, 0, u, 0) + u * 1.9f);
    }
    h = u * (2 + 1.25f * (float)(n - 1));
    clear(w + 2 * m, h + 2 * m);
    box(m, m * 1.3f, m + w, m * 1.3f + h, u * 0.5f, 0x90000000u, 0x90000000u, m);
    box(m, m, m + w, m + h, u * 0.5f, 0xf01c2530u, 0xf0131a22u, 1);
    box(m + u * 0.5f, m + u * 0.55f, m + u * 0.68f, m + h - u * 0.55f, u * 0.09f, GOLD, GOLD, 1);
    for (i = 0; i < n; i++) words(line[i], m + u * 1.15f, m + u * (1 + 1.25f * (float)i), u, INK);
}

static void draw_panel(int window_w, int window_h)
{
    float units = 2.9f + 1.5f + ROW_H * (float)rows + 3.0f + 1.5f, u, m, x, r, y, x1;
    int i;
    u = fminf((float)window_h * 0.95f / (units + 0.8f), (float)window_w * 0.95f / (PANEL_W + 0.8f));
    u = fminf(fminf(u, (float)window_h / 30), VIDEO_NOTE / (units + 0.8f));
    m = u * 0.4f;
    clear(u * PANEL_W + 2 * m, u * units + 2 * m);
    box(m, m * 1.3f, m + u * PANEL_W, m * 1.3f + u * units, u * 0.7f, 0xa0000000u, 0xa0000000u, m);
    box(m, m, m + u * PANEL_W, m + u * units, u * 0.7f, 0xff3b4755u, 0xff222b35u, 1);
    box(m + 1, m + 1, m + u * PANEL_W - 1, m + u * units - 1, u * 0.68f, 0xf41b232du, 0xf40f151cu, 1);
    x = m + u * 1.1f;
    r = m + u * (PANEL_W - 1.1f);
    panel_x0 = m + u * 0.45f;
    panel_x1 = x1 = m + u * (PANEL_W - 0.45f);
    y = m + u * 1.6f;
    box(x, y - u * 0.6f, x + u * 0.2f, y + u * 0.6f, u * 0.1f, GOLD, 0xfff07f2eu, 1);
    words(title, x + u * 0.7f, y, u * 1.35f, INK);
    {                                            /* the tabs */
        static const char *const tab[2] = {"Settings", "Controls"};
        float w0 = words(tab[0], 0, 0, u * 0.85f, 0) + u * 1.2f, w1 = words(tab[1], 0, 0, u * 0.85f, 0) + u * 1.2f;
        tab_x[0] = r - w0 - w1;
        tab_x[1] = r - w1;
        tab_x[2] = r;
        tab_y0 = y - u * 0.8f;
        tab_y1 = y + u * 0.8f;
        box(tab_x[0] - u * 0.12f, tab_y0 - u * 0.12f, r + u * 0.12f, tab_y1 + u * 0.12f, u * 0.5f, 0xff0c1117u, 0xff0c1117u, 1);
        box(tab_x[page], tab_y0, tab_x[page + 1], tab_y1, u * 0.4f, 0xffffc264u, 0xfff5993au, 1);
        for (i = 0; i < 2; i++) words(tab[i], tab_x[i] + u * 0.6f, y, u * 0.85f, i == page ? 0xff1a1206u : DIM);
    }
    y = m + u * 2.9f;
    for (i = 0; i < rows; i++) {
        uint32_t ink = list[i].dead ? DIM : INK;
        float c;
        if (i == 0) {
            c = y + u * 0.6f;
            if (page) {
                words("ACTION", x, c, u * 0.68f, GOLD);
                if (!CONSOLE) words("KEYBOARD", x + u * 10.0f, c, u * 0.68f, GOLD);
                words(CONSOLE ? "BUTTON" : "CONTROLLER", x + u * 16.2f, c, u * 0.68f, GOLD);
            } else {
                if (!CONSOLE) words("KEY", x, c, u * 0.68f, GOLD);
                words("SETTING", x + SETTING_X, c, u * 0.68f, GOLD);
            }
            box(x, c + u * 0.6f, r, c + u * 0.6f + 1, 0, 0xff34404du, 0xff34404du, 1);
            y += u * 1.5f;
        }
        list[i].y0 = y;
        list[i].y1 = y + u * ROW_H;
        c = y + u * ROW_H / 2;
        if (i == row) {
            box(panel_x0, y + 1, x1, y + u * ROW_H - 1, u * 0.35f, 0x38ffb84du, 0x22ffb84du, 1);
            box(panel_x0, y + u * 0.35f, panel_x0 + u * 0.14f, y + u * (ROW_H - 0.35f), u * 0.07f, GOLD, GOLD, 1);
        }
        if (page) {
            words(list[i].label, x, c, u * 0.95f, ink);
            if (list[i].kind == NOTE_BIND) {
                if (list[i].wait) words(CONSOLE ? "Press a button\xe2\x80\xa6" : "Press a key or a button\xe2\x80\xa6", x + u * 10.0f, c, u * 0.9f, GOLD);
                else {
                    if (!CONSOLE) caps(list[i].keys, x + u * 10.0f, c, u, false);
                    caps(list[i].pad, x + u * 16.2f, c, u, false);
                }
            }
        } else {
            if (!CONSOLE) caps(list[i].keys, x, c, u, list[i].dead);
            words(list[i].label, x + SETTING_X, c, u * 0.95f, ink);
        }
        if (list[i].dead) words("not in this game yet", r - words("not in this game yet", 0, 0, u * 0.8f, 0), c, u * 0.8f, DIM);
        else if (list[i].kind == NOTE_SWITCH) {
            bool on = list[i].on;
            float k = on ? r - u * 0.55f : r - u * 1.45f;
            const char *t = on ? "On" : "Off";
            box(r - u * 2, c - u * 0.55f, r, c + u * 0.55f, u * 0.55f, on ? 0xff48b86eu : 0xff3a4552u, on ? 0xff2f9a56u : 0xff2c3540u, 1);
            box(k - u * 0.4f, c - u * 0.4f, k + u * 0.4f, c + u * 0.4f, u * 0.4f, 0xffffffffu, 0xffd9e0e8u, 1);
            words(t, r - u * 2.45f - words(t, 0, 0, u * 0.85f, 0), c, u * 0.85f, on ? INK : DIM);
        } else if (list[i].kind == NOTE_CHOICE) {
            float v = words(list[i].value, 0, 0, u * 0.9f, 0);
            bool mark = i == row;
            float a = words("\xe2\x86\x92", 0, 0, u * 0.9f, 0);
            if (mark) words("\xe2\x86\x92", r - a, c, u * 0.9f, GOLD);
            words(list[i].value, r - a - u * 0.35f - v, c, u * 0.9f, INK);
            if (mark) words("\xe2\x86\x90", r - a * 2 - u * 0.7f - v, c, u * 0.9f, GOLD);
        }
        y += u * ROW_H;
    }
    {                                            /* about the chosen row, then how to use the panel */
        char a[256];
        char *b;
        float c = y + u * 1.0f;
        snprintf(a, sizeof a, "%s", hint);
        b = strchr(a, '\n');
        if (b) *b++ = 0;
        words(a, x, c, u * 0.82f, INK);
        if (b) words(b, x, c + u * 1.1f, u * 0.82f, INK);
        y += u * 3.0f;
        box(x, y - 0.5f, r, y + 0.5f, 0, 0xff34404du, 0xff34404du, 1);
#ifdef __vita__
        words(page ? "\xe2\x86\x91 \xe2\x86\x93  choose     Cross  set anew     L  Settings"
                   : "\xe2\x86\x91 \xe2\x86\x93  choose     \xe2\x86\x90 \xe2\x86\x92  change     R  Controls", x, y + u * 0.72f, u * 0.74f, DIM);
        words("Circle  close", r - words("Circle  close", 0, 0, u * 0.74f, 0), y + u * 0.72f, u * 0.74f, DIM);
#else
        words(page ? "\xe2\x86\x91 \xe2\x86\x93  choose     Enter  set anew     Tab  Settings"
                   : "\xe2\x86\x91 \xe2\x86\x93  choose     \xe2\x86\x90 \xe2\x86\x92  change     Tab  Controls", x, y + u * 0.72f, u * 0.74f, DIM);
        words("F1  close", r - words("F1  close", 0, 0, u * 0.74f, 0), y + u * 0.72f, u * 0.74f, DIM);
#endif
    }
}

/* ---- */

void note_show(const char *t, double seconds)
{
    snprintf(text, sizeof text, "%s", t ? t : "");
    left = seconds;
    end = 0;
    fresh = true;
}

void note_panel(const char *t, int which, const NoteRow *l, int count, int chosen, const char *about)
{
    int i;
    snprintf(title, sizeof title, "%s", t);
    snprintf(hint, sizeof hint, "%s", about);
    rows = count < ROWS ? count : ROWS;
    for (i = 0; i < rows; i++) {
        snprintf(list[i].keys, sizeof list[i].keys, "%s", l[i].keys ? l[i].keys : "");
        snprintf(list[i].pad, sizeof list[i].pad, "%s", l[i].pad ? l[i].pad : "");
        list[i].wait = l[i].wait;
        snprintf(list[i].label, sizeof list[i].label, "%s", l[i].label);
        snprintf(list[i].value, sizeof list[i].value, "%s", l[i].value ? l[i].value : "");
        list[i].kind = l[i].kind;
        list[i].on = l[i].on;
        list[i].dead = l[i].dead;
        list[i].y0 = list[i].y1 = -1;
    }
    row = chosen;
    page = which;
    open = fresh = true;
    text[0] = 0;
}

int note_text(const char *head, const char *t, int first, const char *foot)
{
    big.open = head != NULL;
    fresh = true;
    if (!head) return 0;
    if (!font.data) stbtt_InitFont(&font, font_data, 0);
    snprintf(big.head, sizeof big.head, "%s", head);
    snprintf(big.foot, sizeof big.foot, "%s", foot);
    big.text = t;
    big.first = first;
    if (lines_n && first > lines_n - 14) big.first = first = lines_n > 14 ? lines_n - 14 : 0;
    if (first < 0) big.first = first = 0;
    return first;
}
bool note_text_open(void) { return big.open; }

void note_panel_close(void) { if (open) { open = false; fresh = true; } }

int note_row_at(float x, float y)
{
    int i;
    x -= (float)VIDEO_NOTE_AT(drawn_h);
    y -= (float)VIDEO_NOTE_AT(drawn_h);
    if (open && x >= panel_x0 && x < panel_x1)
        for (i = 0; i < rows; i++) if (y >= list[i].y0 && y < list[i].y1) return i;
    return -1;
}

int note_page_at(float x, float y)
{
    x -= (float)VIDEO_NOTE_AT(drawn_h);
    y -= (float)VIDEO_NOTE_AT(drawn_h);
    if (!open || y < tab_y0 || y >= tab_y1 || x < tab_x[0] || x >= tab_x[2]) return -1;
    return x >= tab_x[1];
}

void note_update(double now, int window_w, int window_h)
{
    if (window_w < 1 || window_h < 1) return;
    if (fresh || (shown && (window_h != drawn_h || window_w != drawn_w))) {
        if (fresh) end = left > 0 ? now + left : 0;
        fresh = false;
        shown = big.open || open || text[0];
        drawn_w = window_w;
        drawn_h = window_h;
        if (shown && !font.data && !stbtt_InitFont(&font, font_data, 0)) shown = false;
        if (shown) {
            if (big.open) draw_text(window_w, window_h);
            else if (open) draw_panel(window_w, window_h);
            else draw_line(window_h);
            video_note(px, pw, ph);
        } else video_note(NULL, 0, 0);
    } else if (shown && !open && !big.open && end > 0 && now > end) {
        shown = false;
        text[0] = 0;
        video_note(NULL, 0, 0);
    }
}
