// SPDX-License-Identifier: GPL-3.0-or-later
/* scene_battletech.c - the world of BattleTech, read from the game's memory.
 *
 * The map: two arrays of bytes, one for each plane, MAP_W a line. A byte names a block of 4x4 tiles, 32x32 pixels.
 * Everything that moves has records of 26 bytes, which the game puts into two lists and sorts by depth:
 *   +0 picture (negative: its tiles are in the video memory already), +4 x, +6 y (in the list: on the screen),
 *   +8 the tile's attributes, +10 mirrored, +12 depth, +14 order, +22 x, +24 y in the world.
 * A picture: .l sprites, .l tiles, .w -, x, -, y of its middle, 4 bytes for each sprite, the tiles.
 * The lists hold only what is near the screen, so shots, effects and enemies are read from their own arrays. Enemies
 * further than 100 pixels from the screen do not exist in the game.
 * Trees and walls (plane A) hide a sprite, unless the game's routine ABOVE finds that it stands before them or flies.
 * The game zooms by itself, to half the size (SHIFT 1), with other tiles and pictures; here all is in its pixels. */
#include "genesis.h"
#include "scene.h"
#include <stdlib.h>

const bool scene_exists = true, scene_slows = true;

enum {
    LOOP = 0x00f9c6, LOOP_END = 0x00f9cc,        /* waits for the vertical blank */
    LOOP2 = 0x00f960, LOOP2_END = 0x00f966,
    LEVEL = 0x00f93c, LEVEL_END = 0x00fb98,      /* the main loop */
    PAUSE = 0x00fa46, PAUSE_END = 0x00fa58,      /* where it calls the screens behind Start */
    CAM_X = 0xffca86, CAM_Y = 0xffca88, SHIFT = 0xffca5e,
    MAP_A = 0xfff7d0, MAP_B = 0xfff7d4, MAP_W = 0xff054c, BLOCKS = 0xff0030,
    WORLD_W = 0xff0550, WORLD_H = 0xff0552,
    PLAYER = 0xffd264, SECOND = 0xffd4da, TWO_PLAYERS = 0xffca60,
    LIST1 = 0xffcee4, LIST1_N = 114, LIST2 = 0xffd0ac, LIST2_N = 110,
    EFFECTS = 0xff0cb6, SHOTS = 0xff244e, ENEMIES1 = 0xffd750, ENEMIES2 = 0xffd9d0,
    SAT_WORDS = 0xff3478, SAT1 = 0xff3bfe, SAT2 = 0xff3bfc,
    ABOVE = 0x004d2c, DRAFT = 0xff36fc, DRAFT_N = 80, DRAFT_MORE = 0xff397c  /* a list of sprites; depth and height of each */
};

static uint32_t loop_sp;

void scene_frame(void) {}

static bool shown(void) { return vdp_pic_w == 320 && (vdp_reg[1] & 0x40); }

/* the main loop is somewhere in its tick: its own code, or a routine it called */
bool scene_busy(void)
{
    uint32_t pc = M.pc & 0xffffffu, from;
    bool in = false;
    if (loop_sp && shown()) {
        in = pc >= LEVEL && pc < LEVEL_END;
        if (!in && M.a[7] < loop_sp) {
            from = RL(loop_sp - 4) & 0xffffffu;
            in = from >= LEVEL && from < LEVEL_END && !(from > PAUSE && from <= PAUSE_END);
        }
    }
    if (!in) vdp_over_sprites = 0;
    return in;
}

/* A tick has two halves, each ended by a wait for the vertical blank: after LOOP the picture, one frame, and after LOOP2
 * the movement of all, two frames. With many enemies the console needed a frame more, and the whole game became slower.
 * More processor time in the last frame that a half may take prevents that, and never makes a tick shorter than it was. */
bool scene_working(void)
{
    static uint32_t seen;                        /* vertical blanks until the last wait */
    static int may;                              /* the frames of the half behind it */
    const uint32_t pc = M.pc & 0xffffffu, now = gen_frame_no + (cur_line() > 224);
    const bool one = pc >= LOOP && pc <= LOOP_END, two = pc >= LOOP2 && pc <= LOOP2_END;
    if ((one || two) && shown()) {
        loop_sp = M.a[7];
        seen = now;
        may = one ? 1 : 2;
        return false;
    }
    return may && now - seen >= (uint32_t)may && now - seen < 30 && scene_busy();
}

bool scene_now(SceneWhere *w)
{
    uint32_t pc = M.pc & 0xffffffu, s = RW(SHIFT) & 1;
    int text;
    if (pc < LOOP || pc > LOOP_END || !shown()) return false;
    loop_sp = M.a[7];
    text = (int)RW(SAT_WORDS) / 4 - (int)RW(SAT1) - (int)RW(SAT2);
    vdp_over_sprites = 4 + (uint32_t)(text > 0 && text < 60 ? text : 0);     /* the first four: the status display */
    w->cam_x = (int16_t)RW(CAM_X) >> s;
    w->cam_y = (int16_t)RW(CAM_Y) >> s;
    w->world_w = (int)RW(WORLD_W) >> s;
    w->world_h = (int)RW(WORLD_H) >> s;
    w->less = 0;
    w->focus_x = w->cam_x + 160;
    w->focus_y = w->cam_y + 112;
    if (!RW(TWO_PLAYERS)) {
        w->focus_x = (int16_t)RW(PLAYER + 260) >> s;
        w->focus_y = ((int16_t)RW(PLAYER + 264) - (int16_t)RW(PLAYER + 268)) >> s;
    }
    return w->world_w >= SCENE_VIEW && w->world_h >= SCENE_VIEW;
}

/* ---- the map */
static uint32_t block(uint32_t map, int x, int y)
{
    int w = (int)RW(MAP_W), h = (int)RW(WORLD_H) >> 5;
    return x < 0 || y < 0 || x >= w || y >= h ? 0 : RB(map + (uint32_t)(y * w + x));
}

static const uint8_t *map_pixels(const SceneView *v)
{
    uint32_t a = RL(MAP_A), b = RL(MAP_B), set = RL(BLOCKS), key = set * 31;
    int bx = v->x >> 5, by = v->y >> 5, x, y, r, i;
    static uint32_t look[0x400];                         /* stands for what each tile looks like */
    bool found;
    SceneMap *m;
    for (i = 0; i < 0x400; i++) {
        const uint32_t *t = (const uint32_t *)(vdp_vram + i * 32);
        for (look[i] = (uint32_t)i, r = 0; r < 8; r++) look[i] = (look[i] ^ t[r]) * 16777619u;
    }
    for (y = 0; y <= SCENE_VIEW / 32; y++)
        for (x = 0; x <= SCENE_VIEW / 32; x++) {
            uint32_t ba = set + block(a, bx + x, by + y) * 32, bb = set + block(b, bx + x, by + y) * 32;
            key = ((key ^ ba) * 16777619u ^ bb) * 16777619u;
            for (i = 0; i < 32; i += 2) key = ((key ^ look[RW(ba + i) & 0x3ff]) * 16777619u ^ look[RW(bb + i) & 0x3ff]) * 16777619u;
        }
    m = scene_map(v->x, v->y, key, &found);
    if (found) return m->pix;
    for (y = 0; y < SCENE_VIEW / 8; y++)
        for (x = 0; x < SCENE_VIEW / 8; x++) {
            int tx = v->x / 8 + x, ty = v->y / 8 + y;
            uint32_t in = (uint32_t)((ty & 3) * 4 + (tx & 3)) * 2;
            uint32_t ca = RW(set + block(a, tx >> 2, ty >> 2) * 32 + in), cb = RW(set + block(b, tx >> 2, ty >> 2) * 32 + in);
            uint8_t bg = vdp_reg[7] & 63;
            for (r = 0; r < 8; r++) {
                uint8_t ta[8], tb[8], *o = m->pix + (y * 8 + r) * SCENE_VIEW + x * 8;
                vdp_tile(ta, ca, (uint32_t)r);
                vdp_tile(tb, cb, (uint32_t)r);
                for (i = 0; i < 8; i++) {               /* plane A is always before objects without priority */
                    if (ta[i] & 15) o[i] = (ta[i] & 63) | 0x80;
                    else o[i] = tb[i] & 15 ? tb[i] & 63 : bg;
                }
            }
        }
    return m->pix;
}

/* ---- what moves */
typedef struct Rec { uint32_t at; int z, order; } Rec;
static Rec recs[400];
static int rec_count;

static void add(uint32_t at, int order)
{
    int i;
    if (rec_count == (int)(sizeof recs / sizeof recs[0]) || !RL(at)) return;
    for (i = 0; i < rec_count; i++) if (recs[i].at == at) return;
    recs[rec_count].at = at;
    recs[rec_count].z = (int16_t)RW(at + 12);
    recs[rec_count++].order = order;
}

static int before(const void *p, const void *q)
{
    const Rec *a = p, *b = q;
    return a->z != b->z ? (a->z > b->z ? -1 : 1) : a->order > b->order ? -1 : a->order < b->order;
}

/* the sorted list: behind its end lie remains of the one before sorting */
static bool listed(uint32_t list, int n, uint32_t from, uint32_t to, int order)
{
    int32_t last = 0x7fffffff;
    bool any = false;
    for (; n; n--, list += 4) {
        uint32_t p = RL(list) & 0xffffffu;
        int32_t key;
        if (!p || (key = (int32_t)RL(p + 12)) >= last) break;
        last = key;
        if (p >= from && p < to) { add(p, order + (int)(key & 0xffff)); any = true; }
    }
    return any;
}

static void mech(uint32_t at, uint32_t list, int n, int order)
{
    static const uint8_t part[] = {26, 0, 52, 78, 182};
    int i;
    if (listed(list, n, at, at + 0x276, order) || at == PLAYER || RW(at + 564)) return;
    for (i = 0; i < 5; i++) {                            /* the other mech, further away */
        int x = (int16_t)RW(at + part[i] + 22) - (int16_t)RW(at + 260), y = (int16_t)RW(at + part[i] + 24) - (int16_t)RW(at + 264);
        if (x > -80 && x < 80 && y > -120 && y < 80) add(at + part[i], order + n - i);
    }
}

static void enemies(uint32_t at, int count, int order)
{
    for (; count; count--, at += 0x140, order -= 4) {
        if (!RL(at + 162) || RW(at + 80) || RW(at + 140)) continue;
        add(at, order);
        if (RL(at + 26) && RW(at + 38) == RW(at + 12) && RW(at + 26 + 22) == RW(at + 22)) add(at + 26, order - 1);
    }
}

static void collect(void)
{
    enum { FIRST = 1000 };                               /* of the same depth, list 1 is in front */
    uint32_t i, o;
    rec_count = 0;
    mech(PLAYER, LIST1, LIST1_N, FIRST);
    mech(SECOND, LIST2, LIST2_N, 0);
    for (i = 0; i < 30; i++) {
        o = EFFECTS + i * 68;
        if (!RL(o + 28) || (RW(o + 26) == 8 && (int16_t)RW(o + 58) <= 60 && (RW(o + 58) & 1))) continue;     /* it blinks */
        add(o, FIRST + LIST1_N - 21 - (int)i);
    }
    for (i = 0; i < 32; i++) {
        o = SHOTS + i * 128;
        if (!RL(o + 54)) continue;
        add(o, FIRST + LIST1_N - 51 - 2 * (int)i);
        if (RL(o + 58)) add(o + 26, FIRST + LIST1_N - 52 - 2 * (int)i);
    }
    listed(LIST1, LIST1_N, SHOTS, SHOTS + 32 * 128, FIRST);  /* and those that ended after the list was made */
    listed(LIST1, LIST1_N, ENEMIES1, ENEMIES1 + 2 * 0x140, FIRST);
    listed(LIST2, LIST2_N, ENEMIES2, ENEMIES2 + 20 * 0x140, 0);
    enemies(ENEMIES1, 2, FIRST + LIST1_N - 11);
    enemies(ENEMIES2, 20, LIST2_N - 11);
    qsort(recs, (size_t)rec_count, sizeof recs[0], before);
}

typedef struct Draft { int x, y, ax, ay; uint32_t size, at, tiles, obj; } Draft;
static Draft draft[SCENE_SPRITES];
static int drafts;

static void sprite(const SceneView *v, int x, int y, uint32_t size, uint32_t at, uint32_t tiles, uint32_t obj, int ax, int ay)
{
    int w = (int)(size >> 2 & 3) * 8 + 8, h = (int)(size & 3) * 8 + 8;
    if (drafts == SCENE_SPRITES || x >= v->x1 + 64 || y >= v->y1 + 64 || x + w <= v->x0 - 64 || y + h <= v->y0 - 64) return;
    draft[drafts++] = (Draft){x, y, ax, ay, size, at, tiles, obj};
}

/* the game decides which sprites are above the trees */
static bool above(int cx, int cy, uint32_t s)
{
    int from, i, n;
    for (from = 0; from < drafts; from += n) {
        n = drafts - from < DRAFT_N ? drafts - from : DRAFT_N;
        for (i = 0; i < n; i++) {
            const Draft *d = &draft[from + i];
            uint32_t o = DRAFT + (uint32_t)i * 8, z = RW(d->obj + 12);
            int sy = d->ay - (cy >> s);
            WW(o, (uint32_t)(d->y - (cy >> s) + 0x80) & 0xffff);
            WW(o + 2, d->size << 8);
            WW(o + 4, d->at & 0xffff);
            WW(o + 6, (uint32_t)(d->x - (cx >> s) + 0x80) & 0xffff);
            WW(DRAFT_MORE + (uint32_t)i * 4, z);
            WW(DRAFT_MORE + (uint32_t)i * 4 + 2, (z - (uint32_t)((sy << s) + cy)) & 0xffff);
        }
        M.a[0] = DRAFT;
        M.a[1] = DRAFT_MORE;
        M.d[7] = (uint32_t)n * 4;
        if (!gen_call(ABOVE)) return false;
        for (i = 0; i < n; i++) draft[from + i].at |= RW(DRAFT + (uint32_t)i * 8 + 4) & 0x8000;
    }
    return true;
}

static void finish(SceneView *v, const Draft *f)
{
    SceneSprite *s = &v->spr[v->sprites];
    uint32_t w = (f->size >> 2 & 3) + 1, h = (f->size & 3) + 1, at = f->at, c, row;
    s->x = f->x; s->y = f->y;
    s->w = (uint8_t)(w * 8);
    s->h = (uint8_t)(h * 8);
    s->obj = f->obj; s->ax = f->ax; s->ay = f->ay;
    for (row = 0; row < h * 8; row++)
        for (c = 0; c < w; c++) {
            uint32_t tc = at & 0x800 ? w - 1 - c : c, n = tc * h + (row >> 3), d, i;
            uint8_t *o = v->pix[v->sprites] + row * 32 + c * 8, look = (uint8_t)((at >> 8 & 0x80) | (at >> 9 & 0x30));
            if (!f->tiles) { vdp_tile(o, (at & 0xe800) | ((at + n) & 0x7ff), row & 7); continue; }
            d = RL(f->tiles + n * 32 + (row & 7) * 4);
            for (i = 0; i < 8; i++) o[i] = (uint8_t)(look | ((at & 0x800 ? d >> i * 4 : d >> (28 - i * 4)) & 15));
        }
    v->sprites++;
}

bool scene_view(SceneView *v)
{
    uint32_t s = RW(SHIFT) & 1;
    int cx = (int16_t)RW(CAM_X), cy = (int16_t)RW(CAM_Y), i;
    v->map = map_pixels(v);
    v->sprites = drafts = 0;
    collect();
    for (i = 0; i < rec_count; i++) {
        uint32_t r = recs[i].at, pic = RL(r), n, k, at = RW(r + 8), tiles, e;
        int x = (((int16_t)RW(r + 22) - cx) >> s) + (cx >> s), y = (((int16_t)RW(r + 24) - cy) >> s) + (cy >> s);
        bool flip = RW(r + 10);
        if ((int32_t)pic < 0) pic = 0u - pic;
        if (pic >= 0x400000) continue;
        n = RL(pic);
        if (flip) at += 0x800;
        if (!n) {                                        /* one sprite, whose tiles are always in the video memory */
            uint32_t size = RL(pic + 4) & 15;
            int mid = (int)RL(pic + 8);
            sprite(v, x + (flip ? mid - (int)(size & 12) * 2 - 7 : -mid), y - (int)RL(pic + 12), size, at + RL(pic + 16), 0, r, x, y);
            continue;
        }
        if (n > 80) continue;
        tiles = pic + 16 + n * 4;
        for (k = 0; k < n; k++) {
            uint32_t size;
            int px;
            e = pic + 16 + k * 4;
            size = RB(e + 2);
            px = (int)RB(e) - (int16_t)RW(pic + 10);
            if (flip) px = -px - (int)(size & 12) * 2 - 7;
            sprite(v, x + px, y + (int8_t)RB(e + 1) - (int16_t)RW(pic + 14), size, at, tiles, r, x, y);
            tiles += RB(e + 3) * 32;
        }
    }
    if (!above(cx, cy, s)) return false;
    for (i = 0; i < drafts; i++) finish(v, &draft[i]);
    return true;
}
