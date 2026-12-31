// SPDX-License-Identifier: GPL-3.0-or-later
/* scene.c - covers a piece of the world with views and puts pictures together from them. See scene.h. */
#include "genesis.h"
#include "scene.h"
#include "view.h"
#include "par.h"

static int clamp(int v, int lo, int hi) { return v > hi ? (hi < lo ? lo : hi) : v < lo ? lo : v; }

void scene_colors(Scene *s)
{
    int i;
    s->shadows = vdp_reg[12] & 8;
    for (i = 0; i < 64; i++) { s->rgb[i] = vdp_rgb(i); s->dark[i] = vdp_rgb_lum(0, i); s->light[i] = vdp_rgb_lum(2, i); }
}

uint32_t scene_age;
SceneMap *scene_map(int x, int y, uint32_t key, bool *found)
{
    static SceneMap maps[SCENE_VIEWS + 10];
    static uint32_t clock;
    SceneMap *old = &maps[0];
    size_t i;
    key ^= scene_age * 2654435761u;
    clock++;
    for (i = 0; i < sizeof maps / sizeof maps[0]; i++) {
        SceneMap *m = &maps[i];
        if (m->used && m->x == x && m->y == y && m->key == key) { m->used = clock; *found = true; return m; }
        if (m->used < old->used) old = m;
    }
    old->x = x; old->y = y; old->key = key; old->used = clock;
    *found = false;
    return old;
}

bool scene_take(Scene *s, int cx, int cy, int w, int h)
{
    int x, y;
    s->valid = false;
    s->x = cx; s->y = cy; s->w = w; s->h = h;
    s->views = 0;
    scene_colors(s);
    for (y = cy; y < cy + h;) {
        int vy = clamp(y / SCENE_GRID * SCENE_GRID, 0, (s->at.world_h - SCENE_VIEW) & ~7), y1 = vy + SCENE_VIEW;
        if (vy < ((s->at.world_h - SCENE_VIEW) & ~7)) y1 -= s->at.less;
        if (y1 > cy + h) y1 = cy + h;
        if (y1 <= y) return false;
        for (x = cx; x < cx + w;) {
            int vx = clamp(x / SCENE_GRID * SCENE_GRID, 0, (s->at.world_w - SCENE_VIEW) & ~7), x1 = vx + SCENE_VIEW;
            SceneView *v = &s->v[s->views];
            bool ok;
            if (vx < ((s->at.world_w - SCENE_VIEW) & ~7)) x1 -= s->at.less;
            if (x1 > cx + w) x1 = cx + w;
            if (x1 <= x || s->views == SCENE_VIEWS) return false;
            v->x = vx; v->y = vy;
            v->x0 = x; v->y0 = y; v->x1 = x1; v->y1 = y1;
            gen_borrow();
            ok = scene_view(v);
            gen_return();
            if (!ok) return false;
            s->views++;
            x = x1;
        }
        y = y1;
    }
    s->tick++;
    s->valid = true;
    return true;
}

static int imax(int a, int b) { return a > b ? a : b; }
static int imin(int a, int b) { return a < b ? a : b; }
static int nearest(double v) { return (int)(v < 0 ? v - 0.5 : v + 0.5); }

void scene_link(Scene *s, const Scene *prev)
{
    enum { JUMP = 40 };                          /* further in a tick is not a movement */
    int i, n, a, b;
    for (i = 0; i < s->views; i++)
        for (n = 0; n < s->v[i].sprites; n++) {
            SceneSprite *p = &s->v[i].spr[n];
            p->dx = p->dy = 0;
            if (!p->obj) continue;
            if (n && p[-1].obj == p->obj) { p->dx = p[-1].dx; p->dy = p[-1].dy; continue; }
            for (a = 0; a < prev->views; a++)
                for (b = 0; b < prev->v[a].sprites; b++) {
                    const SceneSprite *q = &prev->v[a].spr[b];
                    int x = q->ax - p->ax, y = q->ay - p->ay;
                    if (q->obj != p->obj) continue;
                    if (x <= JUMP && x >= -JUMP && y <= JUMP && y >= -JUMP) { p->dx = x; p->dy = y; }
                    a = prev->views;
                    break;
                }
        }
}

static void draw_band(const Scene *s, double t, int k, int ox, int oy, int w, int h, ViewPixel *out, int pitch)
{
    uint8_t wide[VIEW_MAX_W + 8], top[VIEW_MAX_W + 8];
    ViewPixel line[VIEW_MAX_W + 8];              /* the map's line, in colours */
    const uint8_t *map = wide;
    ViewPixel rgb[256];                          /* by any map or sprite byte */
    struct { const SceneSprite *s; const uint8_t *pix; int x, y; } spr[SCENE_SPRITES];
    int i, n, x, y, j;
#ifdef VIEW_INDEXED                              /* 64 colours, dark, light */
#define DARK(c) (ViewPixel)(64 + (c))
#define LIGHT(c) (ViewPixel)(128 + (c))
    for (i = 0; i < 256; i++) rgb[i] = (ViewPixel)(i & 63);
#else
#define DARK(c) s->dark[c]
#define LIGHT(c) s->light[c]
    for (i = 0; i < 256; i++) rgb[i] = s->rgb[i & 63];
#endif
    for (i = 0; i < s->views; i++) {
        const SceneView *v = &s->v[i];
        int x0 = imax(v->x0 * k, ox), x1 = imin(v->x1 * k, ox + w), y0 = imax(v->y0 * k, oy), y1 = imin(v->y1 * k, oy + h);
        int count = 0, last = -1, len = x1 - x0;
        if (len <= 0 || y0 >= y1) continue;
        for (n = 0; n < v->sprites; n++) {
            const SceneSprite *p = &v->spr[n];
            spr[count].s = p;
            spr[count].pix = v->pix[n];
            spr[count].x = p->x * k + nearest(p->dx * (1 - t) * k);
            spr[count].y = p->y * k + nearest(p->dy * (1 - t) * k);
            if (spr[count].x < x1 && spr[count].x + p->w * k > x0 && spr[count].y < y1 && spr[count].y + p->h * k > y0) count++;
        }
        for (y = y0; y < y1; y++) {
            int my = y / k - v->y;
            ViewPixel *o = out + (y - oy) * pitch + (x0 - ox);
            int lo = len, hi = 0;                /* where sprites are */
            if (k == 1) map = v->map + my * SCENE_VIEW + (x0 - v->x);
            else if (my != last) {
                const uint8_t *m = v->map + my * SCENE_VIEW;
                int mx = x0 / k - v->x, f = x0 % k;
                for (x = 0; x < len;) {
                    uint8_t c = m[mx++];
                    for (; f < k && x < len; f++) wide[x++] = c;
                    f = 0;
                }
            }
            if (my != last) for (x = 0; x < len; x++) line[x] = rgb[map[x]];
            memcpy(o, line, (size_t)len * sizeof *o);
            for (n = 0; n < count; n++) {
                const SceneSprite *p = spr[n].s;
                int r = y - spr[n].y, a = imax(spr[n].x, x0) - x0, b = imin(spr[n].x + p->w * k, x1) - x0;
                const uint8_t *q;
                if (r < 0 || r >= p->h * k) continue;
                if (lo > hi) { memset(top + a, 0, (size_t)(b - a)); lo = a; hi = b; }
                if (a < lo) { memset(top + a, 0, (size_t)(lo - a)); lo = a; }
                if (b > hi) { memset(top + hi, 0, (size_t)(b - hi)); hi = b; }
                q = spr[n].pix + r / k * 32;
                j = a + x0 - spr[n].x;
                if (k == 1) { for (x = a, q += j; x < b; x++, q++) if (!(top[x] & 15)) top[x] = *q; }
                else {
                    int f = j % k;                   /* each pixel k times, the first perhaps less */
                    q += j / k;
                    for (x = a; x < b;) {
                        const uint8_t c = *q++;
                        const int end = imin(b, x + k - f);
                        if (c & 15) { for (; x < end; x++) if (!(top[x] & 15)) top[x] = c; } else x = end;
                        f = 0;
                    }
                }
            }
            for (x = lo; x < hi; x++) {
                uint8_t u = top[x];
                if (!(u & 15) || (!(u & 0x80) && (map[x] & 0x80))) continue;
                if (s->shadows && (u & 63) >= 0x3e) o[x] = u & 1 ? DARK(map[x] & 63) : LIGHT(map[x] & 63);
                else o[x] = rgb[u];
            }
            last = my;
        }
    }
}

typedef struct { const Scene *s; double t; int k, ox, oy, w, h; ViewPixel *out; int pitch; } Drawing;
static void draw_part(void *what, int part, int parts)
{
    const Drawing *d = what;
    const int from = d->h * part / parts, to = d->h * (part + 1) / parts;
    draw_band(d->s, d->t, d->k, d->ox, d->oy + from, d->w, to - from, d->out + from * d->pitch, d->pitch);
}

void scene_draw(const Scene *s, double t, int k, int ox, int oy, int w, int h, ViewPixel *out, int pitch)
{
    Drawing d = {s, t, k, ox, oy, w, h, out, pitch};
#ifdef VIEW_INDEXED
    memcpy(view_colors, s->rgb, sizeof s->rgb); memcpy(view_colors + 64, s->dark, sizeof s->dark); memcpy(view_colors + 128, s->light, sizeof s->light);
#endif
    par_run(draw_part, &d);
}

unsigned scene_ticks, scene_late;

static void tick(void)
{
    static int missing;                          /* pictures since the last tick that was not the game being slow */
    SceneWhere at;
    Scene *s;
    if (!scene_exists) return;
    if (!scene_now(&at)) {
        if (scene_busy()) scene_late++;
        if ((!scene_busy() && ++missing > 2) || gen_frame_no - view_frame() > 30) view_lost();
        return;
    }
    missing = 0;
    scene_ticks++;
    if ((s = view_take(&at))) view_show(s);
    else view_lost();
}

void scene_start(void) { gen_on_vblank = tick; }
