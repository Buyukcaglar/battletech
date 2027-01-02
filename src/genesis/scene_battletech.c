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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const bool scene_exists = true, scene_slows = true;

enum {
    LOOP = 0x00f9c6, LOOP_END = 0x00f9cc,        /* waits for the vertical blank */
    LOOP2 = 0x00f960, LOOP2_END = 0x00f966,
    LEVEL = 0x00f8ec, LEVEL_END = 0x00fb98,      /* the main loop, from where it fades in */
    COLOURS = 0x016292, FADE = 0x01637e, FADE_END = 0x016384, FADE_IN = 0x01c526, BEGUN = 0x00f8f2,    /* waits for a fade; returns to: a world was made; a mission begins */
    LETTERS = 0xa780,                            /* the sprites of the text that runs through: palette 1, in front, these tiles */
    PAUSE = 0x00fa46, PAUSE_END = 0x00fa58,      /* where it calls the screens behind Start */
    CAM_X = 0xffca86, CAM_Y = 0xffca88, SHIFT = 0xffca5e,
    MAP_A = 0xfff7d0, MAP_B = 0xfff7d4, MAP_W = 0xff054c, BLOCKS = 0xff0030,
    WORLD_W = 0xff0550, WORLD_H = 0xff0552,
    PLAYER = 0xffd264, SECOND = 0xffd4da, TWO_PLAYERS = 0xffca60,
    LIST1 = 0xffcee4, LIST1_N = 114, LIST2 = 0xffd0ac, LIST2_N = 110,
    EFFECTS = 0xff0cb6, SHOTS = 0xff244e, ENEMIES1 = 0xffd750, ENEMIES2 = 0xffd9d0,
    ABOVE = 0x004d2c, DRAFT = 0xff36fc, DRAFT_N = 80, DRAFT_MORE = 0xff397c  /* a list of sprites; depth and height of each */
};

static uint32_t loop_sp;

static bool shown(void) { return vdp_pic_w == 320 && (vdp_reg[1] & 0x40); }

/* A mission is over: the main loop was left at LEVEL_END, and until LEFT the world fades out, as it stands. */
enum { LEFT = 0x00fc72 };
static bool leaves(void)
{
    const uint32_t pc = M.pc & 0xffffffu;
    uint32_t from;
    if (!loop_sp || !shown()) return false;
    if (pc >= LEVEL_END && pc < LEFT) return true;
    if (M.a[7] >= loop_sp) return false;
    from = RL(loop_sp - 4) & 0xffffffu;
    return from > LEVEL_END && from <= LEFT;
}

void scene_frame(void) {}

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
    in = in || leaves();
    if (!in) vdp_over_sprites = vdp_over_text = 0;
    return in;
}

/* A tick has two halves, each ended by a wait for the vertical blank: after LOOP the picture, one frame, and after LOOP2
 * the movement of all, two frames. With many enemies the console needed a frame more, and the whole game became slower.
 * More processor time in the last frame that a half may take prevents that, and never makes a tick shorter than it was. */
static uint32_t seen;                            /* vertical blanks until the last wait */
static int may;                                  /* the frames of the half behind it */
bool scene_working(void)
{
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

/* The game waits until a world it made has faded in: all is there already. The colours are computed in the interrupt, so
 * the wait may lie below that on the stack. Gives where its return address is, or 0. */
static uint32_t fades_in(void)
{
    const uint32_t pc = M.pc & 0xffffffu;
    uint32_t i;
    if (!(pc >= FADE && pc <= FADE_END) && !(pc >= COLOURS && pc < FADE)) return 0;
    for (i = 0; i < 200; i += 2) if (RL(M.a[7] + i) == FADE_IN) return M.a[7] + i;
    return 0;
}

bool scene_now(SceneWhere *w)
{
    uint32_t pc = M.pc & 0xffffffu, s = RW(SHIFT) & 1;
    if (!shown()) return false;
    if (pc >= LOOP && pc <= LOOP_END) loop_sp = M.a[7];
    else if (!leaves()) {
        const uint32_t at = fades_in();
        if (!at) return false;
        if ((RL(at + 24) & 0xffffffu) == BEGUN) loop_sp = at + 28;
    }
    vdp_over_sprites = 4;                                /* the status display */
    vdp_over_text = LETTERS;                             /* the game's count of them is a tick ahead of the picture */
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

/* ---- two sticks
 * "Dual start" lets two players share the mech: while the word MODE of the mech is negative, pad 2 walks, and pad 1 turns
 * the torso to where it points and fires. A mission copies it from what was chosen at the title. */
enum { MODE = 0x150, CHOSEN_MODE = 0xffcaca };

static bool twin;                        /* it was made so here */
bool scene_twin(bool on)
{
    const bool now = on && !RW(TWO_PLAYERS) && scene_busy();
    if (now) WW(PLAYER + MODE, 0xffff);
    else if (twin && !on && !RW(TWO_PLAYERS)) WW(PLAYER + MODE, RW(CHOSEN_MODE));
    twin = on && (twin || now);
    return now;
}

/* ---- the enemies' mechs for the player
 * A mech is made from a list of pairs, .l field, .l value, ended by 0; a negative field: go through another list first.
 * The player's is OWN in one mission as in the other, an enemy's is named in the mission's table. The fields are the same,
 * but the player's pictures are more: a body for each of 4 steps, 16 frames of legs in each direction. So the tables are
 * written anew, behind the cartridge's end, and OWN leads there. The pictures are copied, too, as an enemy has the
 * colours of its mission: here each becomes the nearest grey of the player's palette, by its brightness.
 * The game draws the player's body and arms 4 pixels lower than an enemy's (0x01cbee), and only an enemy's legs go with the
 * sway of its body (0x01cfcc; mirrored in the directions 1 to 3). Both are in the copies, else a mech is too short.
 * Weapons, ammunition and armour stay the player's; size, reach and speed are the mech's own. */
enum { OWN = 0x08d014, MISSIONS = 0x006f6a, SPACE = 0x200000, SPACE_EACH = 0x60000, MECHS = 6,
       THUNDER = 0x08c822, THUNDER_MISSION = 4, SPACE_LAST = 0x20000 };     /* the sixth comes in the last mission, by the code at 0x00b99a */
const int scene_mechs = MECHS;

static int count;                       /* the pictures copied for the mech that is being made */
static uint32_t fill, fill_end;          /* the next free byte behind the cartridge; each mech has a place of its own */
static void put(uint32_t v, int size) { while (size--) g_rom[fill++] = (uint8_t)(v >> size * 8); }

static uint32_t field(uint32_t list, uint32_t f)
{
    uint32_t v = 0, more;
    for (; RL(list); list += 8) {
        if (RL(list) == f) v = RL(list + 4);
        else if ((int32_t)RL(list) < 0 && (more = field(RL(list + 4), f)) != 0) v = more;
    }
    return v;
}

/* The way of a mech's body with each step, x and y in a byte each; an enemy has 4 steps for the player's 8. */
static uint32_t sway(uint32_t from, uint32_t dir, uint32_t step) { return RW(field(from, 0x256) + (dir * 4 + step / 2) * 2); }

/* a picture of a mech in the player's colours, moved by dx and dy; negative: mirrored */
static uint32_t recoloured(uint32_t pic, const uint8_t *to, int dx, int dy)
{
    static struct { uint32_t from, at; int dx, dy; } done[600];
    const bool flip = (int32_t)pic < 0;
    uint32_t from = flip ? 0u - pic : pic, n, size, at, i;
    for (i = 0; i < (uint32_t)count; i++) if (done[i].from == from && done[i].dx == dx && done[i].dy == dy) return flip ? 0u - done[i].at : done[i].at;
    if (from >= rt_rom_size) return pic;
    n = RL(from);
    size = 16 + n * 4 + RL(from + 4) * 32;
    if (!n || n > 80 || size > 0x4000 || from + size > rt_rom_size || fill + size > fill_end - 0x4000 || count == 600) return pic;
    at = fill;
    for (i = 0; i < size; i++) {
        const uint8_t b = g_rom[from + i];
        put(i < 16 + n * 4 ? b : (uint32_t)(to[b >> 4] << 4 | to[b & 15]), 1);
    }
    i = fill;                                            /* its middle, which is taken off */
    fill = at + 8;
    put(RL(from + 8) - (uint32_t)dx, 4);
    put(RL(from + 12) - (uint32_t)dy, 4);
    fill = i;
    done[count].from = from;
    done[count].dx = dx;
    done[count].dy = dy;
    done[count++].at = at;
    return flip ? 0u - at : at;
}

/* gives the list for OWN */
static uint32_t make_mech(int m)
{
    static const uint16_t colours[5][5] = {              /* 5-9 and again 10-14 of an enemy; 1-4 are the same in all missions */
        {0x48c, 0x46a, 0x448, 0x004, 0x000}, {0xaaa, 0x666, 0x444, 0x222, 0x000}, {0xa8a, 0xa66, 0x646, 0x622, 0x202},
        {0xea8, 0xc84, 0x664, 0x624, 0x202}, {0x486, 0x666, 0x262, 0x042, 0x020}};
    static const uint16_t first[5] = {0, 0xaaa, 0x888, 0x444, 0x000}, grey[8] = {0xeee, 0xccc, 0xaaa, 0x888, 0x666, 0x444, 0x222, 0x000};
    enum { BODY, RIGHT, LEFT, LEGS, UP = -4 };
    static const uint16_t as_is[] = {0x142, 0x184, 0x186, 0x188, 0x18e, 0x252, 0x25e};
    const uint32_t from = m < 5 ? RL(RL(MISSIONS + (uint32_t)m * 4) + 0x2a) : THUNDER;
    const uint16_t *const own_colours = colours[m < 5 ? m : THUNDER_MISSION];
    static uint32_t pics[4][128];
    static const int many[4] = {64, 16, 16, 128};
    uint32_t table[4], bob, dx, dy, guns, list, body, i, k;
    uint8_t to[16];
    fill = SPACE + (uint32_t)m * SPACE_EACH;
    fill_end = fill + (m < 5 ? SPACE_EACH : SPACE_LAST);
    count = 0;
    to[0] = 0;
    to[15] = 9;                                          /* a light: the red of the player's */
    for (i = 1; i < 15; i++) {
        const uint16_t c = i < 5 ? first[i] : own_colours[(i - 5) % 5];
        const int light = ((c & 15) * 5 + (c >> 4 & 15) * 9 + (c >> 8 & 15) * 2) / 12;           /* a third lighter */
        int best = 0;
        for (k = 1; k < 8; k++) if (abs((grey[k] & 15) - light) < abs((grey[best] & 15) - light)) best = (int)k;
        to[i] = (uint8_t)(best + 1);
    }
    body = field(from, 0x23e);
    for (i = 0; i < 64; i++) pics[BODY][i] = recoloured(RL(body + (i & 15) * 4), to, 0, UP);
    for (i = 0; i < 16; i++) {                           /* of four, the first: not firing */
        pics[RIGHT][i] = recoloured(RL(field(from, 0x242) + i * 16), to, 0, UP);
        pics[LEFT][i] = recoloured(RL(field(from, 0x246) + i * 16), to, 0, UP);
    }
    for (i = 0; i < 128; i++) {
        const uint32_t dir = i >> 4, way = sway(from, dir, i & 7);
        const int x = (int8_t)(way >> 8), y = (int8_t)way;
        pics[LEGS][i] = recoloured(RL(field(from, 0x24a) + (dir * 9 + (i & 15) / 2) * 4), to, dir > 0 && dir < 4 ? -x : x, y);
    }
    fill = (fill + 1) & ~1u;
    for (k = 0; k < 4; k++)
        for (table[k] = fill, i = 0; i < (uint32_t)many[k]; i++) put(pics[k][i], 4);
    for (bob = fill, i = 0; i < 64; i++) put(sway(from, i >> 3, i & 7), 2);
    /* a step of the player's legs is half of an enemy's, and the way is in sixteenths of a pixel */
    for (dx = fill, i = 0; i < 8; i++) { k = (uint32_t)(int8_t)RB(field(from, 0x236) + i) * 8; put((uint32_t)((int)k > 127 ? 127 : (int)k < -127 ? -127 : (int)k), 1); }
    for (dy = fill, i = 0; i < 8; i++) put((uint32_t)((int8_t)RB(field(from, 0x23a) + i) * 8), 1);
    /* where shots leave it, 128 bytes for each kind of weapon mount: the player has two more, which are on the body as 2 is */
    for (guns = fill, i = 0; i < 5 * 128; i++) put(RB(field(from, 0x25a) + (i < 3 * 128 ? i : 2 * 128 + (i & 127))), 1);
    list = fill;
    for (i = OWN; RL(i); i += 8) {
        uint32_t f = RL(i), v = RL(i + 4);
        for (k = 0; k < sizeof as_is / sizeof as_is[0]; k++) if (f == as_is[k]) v = field(from, f);
        switch (f) {
        case 0x23e: v = table[BODY]; break;
        case 0x242: v = table[RIGHT]; break;
        case 0x246: v = table[LEFT]; break;
        case 0x24a: v = table[LEGS]; break;
        case 0x256: v = bob; break;
        case 0x236: v = dx; break;
        case 0x23a: v = dy; break;
        case 0x25a: v = guns; break;
        }
        put(f, 4);
        put(v, 4);
    }
    put(0, 4);
    if (getenv("MECH_SIZE")) fprintf(stderr, "mech %d: %d pictures, 0x%x bytes of 0x%x\n", m, count, fill - (SPACE + (uint32_t)m * SPACE_EACH), fill_end - (SPACE + (uint32_t)m * SPACE_EACH));
    return list;
}

/* A mission goes on with the mech it began with, whatever is chosen meanwhile: what was made stays. */
static uint32_t lists[MECHS];
static uint8_t own[12];                  /* what the cartridge has at OWN; all are made after that list */
static uint32_t mech_list(int m)
{
    uint8_t now[sizeof own];
    if (lists[m]) return lists[m];
    memcpy(now, g_rom + OWN, sizeof own);
    if (RL(OWN) != 0xffffffffu) memcpy(own, now, sizeof own);
    memcpy(g_rom + OWN, own, sizeof own);
    lists[m] = make_mech(m);
    memcpy(g_rom + OWN, now, sizeof own);
    return lists[m];
}

enum { BANK = 0x1b51d2, BANK_COUNT = 35 };              /* the driver's samples: sound.c plays on what is cut off */
void scene_mech(int n)
{
    static int is;
    snd_bank = BANK;
    snd_bank_count = BANK_COUNT;
    if (RW(TWO_PLAYERS) || n < 0 || n > scene_mechs) n = 0;
    if (n == is) return;
    if (!is) memcpy(own, g_rom + OWN, sizeof own);
    memcpy(g_rom + OWN, own, sizeof own);
    is = n;
    if (n) {
        const uint32_t list = mech_list(n - 1);
        fill = OWN;
        put(0xffffffffu, 4);
        put(list, 4);
        put(0, 4);
    }
}

/* ---- enemies in all of the picture
 * The game keeps 250 enemies in a store, 16 bytes each: +0 there, +6 x, +8 y, +14 not 0: it comes only when the player is that
 * near (squared), out of the ground. WAKE gives those within 32 pixels of the screen one of 20 places, where they live; SLEEP
 * puts those further than 100 pixels from it back. An enemy for which WAKE finds no place is lost, so some always stay free:
 * the nearest are woken first, and when places become few, the furthest beyond the screen go back to the store. */
enum { STORE = 0xff14ae, STORED = 250, WAKE = 0x005d9e, SLEEP = 0x010390, SLEEP_BOUNDS = 0x0103a4, PLACES = 20, SPARE = 6, FEW = 3,
       NEAR_WAKE = 32, NEAR_SLEEP = 100 };
/* Shots and the like end when NEAR finds them more than 96 pixels beyond the screen (128 below): D0 x, D1 y, gives D2 not 0. In a
 * wider picture they fly to 64 pixels beyond its edge.
 * Stand-by: the enemies' minds are run by THINK, which leaves out those whose word +80 is not 0; THOUGHT is where it returns to.
 * An enemy further than the game lets one live does not think, so it neither walks nor fires, as if it were not there yet. */
enum { NEAR = 0x00369e, NEAR_SHOT = 64, THINK = 0x01ece0, THOUGHT = 0x00ff12, RESTS = 0x5342 };
/* ---- a voice beside the other sounds
 * All sounds are sequences of the GEMS driver, and the voices and many effects in them are samples, of which the console plays
 * one at a time. So the game makes room for a voice (0x00e650): it stops all that sounds (STOP_ALL, called from VOICE_STOPS)
 * and sets a count at GAG, and as long as that runs the sounds the game asks for in a tick are dropped when they are sent
 * (SEND, which returns to SENT). With scene_voices the stop is left out and SEND sees no count after a voice; sound.c plays a
 * sample on that a newer one cuts off. Another voice still waits for the count. */
enum { STOP_ALL = 0x001f1c, VOICE_STOPS = 0x00e666, SEND = 0x00e5f8, SENT = 0x00fa04, GAG = 0xffcb32 };
const uint32_t scene_hooks[SCENE_HOOKS] = {WAKE, SLEEP, NEAR, THINK, THOUGHT, STOP_ALL, SEND, SENT};

static struct { int x, y, w, h; } reach;
void scene_reach(int x, int y, int w, int h) { reach.x = x; reach.y = y; reach.w = w; reach.h = h; }

static int free_places(void)
{
    int i, n = 0;
    for (i = 0; i < PLACES; i++) n += !RL(ENEMIES2 + (uint32_t)i * 0x140 + 162);
    return n;
}

/* how far a point is beyond the game's own screen */
static int beyond(int x, int y)
{
    const int cx = (int16_t)RW(CAM_X), cy = (int16_t)RW(CAM_Y);
    const int dx = x < cx ? cx - x : x > cx + 320 ? x - cx - 320 : 0, dy = y < cy ? cy - y : y > cy + 224 ? y - cy - 224 : 0;
    return dx > dy ? dx : dy;
}

static bool reached(int x, int y, int more)
{
    return x >= reach.x - more && x <= reach.x + reach.w + more && y >= reach.y - more && y <= reach.y + reach.h + more;
}

/* the game's own routine wakes one of the store: the others are hidden from it, and the camera is there for a moment */
static void wake(uint32_t which)
{
    static uint8_t there[STORED];
    const M68K m = M;
    const uint32_t cx = RW(CAM_X), cy = RW(CAM_Y);
    uint32_t i;
    for (i = 0; i < STORED; i++) {
        there[i] = (uint8_t)RB(STORE + i * 16);
        if (i != which) WB(STORE + i * 16, 0);
    }
    WW(CAM_X, (RW(STORE + which * 16 + 6) - 160) & 0xffff);
    WW(CAM_Y, (RW(STORE + which * 16 + 8) - 112) & 0xffff);
    gen_call(WAKE);
    WW(CAM_X, cx);
    WW(CAM_Y, cy);
    for (i = 0; i < STORED; i++) if (i != which) WB(STORE + i * 16, there[i]);
    M = m;
}

void scene_hook(uint32_t pc)
{
    static bool voice;
    static uint16_t gag;
    int i;
    if (pc == STOP_ALL) {
        if (scene_voices && (RL(M.a[7]) & 0xffffffu) == VOICE_STOPS) { voice = true; M.pc = RL(M.a[7]); M.a[7] += 4; }
        return;
    }
    if (pc == SEND) {
        if (!RW(GAG)) voice = false;
        else if (scene_voices && voice) { gag = RW(GAG); WW(GAG, 0); }
        return;
    }
    if (pc == SENT) {
        if (gag) { WW(GAG, gag); gag = 0; }
        return;
    }
    if (pc == THOUGHT) {                                 /* whatever happened meanwhile */
        for (i = 0; i < PLACES; i++) if (RW(ENEMIES2 + (uint32_t)i * 0x140 + 80) == RESTS) WW(ENEMIES2 + (uint32_t)i * 0x140 + 80, 0);
        return;
    }
    if (!reach.w || RW(TWO_PLAYERS) || (RW(SHIFT) & 1)) return;
    if (pc == NEAR) {
        const int x = (int16_t)M.d[0], y = (int16_t)M.d[1], cx = (int16_t)RW(CAM_X), cy = (int16_t)RW(CAM_Y);
        const bool in = (x >= cx - 96 && x <= cx + 320 + 96 && y >= cy - 96 && y <= cy + 212 + 128) || reached(x, y, NEAR_SHOT);
        M.d[2] = (M.d[2] & 0xffff0000u) | !in;
        M.pc = RL(M.a[7]);
        M.a[7] += 4;
        return;
    }
    if (pc == THINK) {
        if (!scene_standby || (M.a[3] & 0xffffffu) != SECOND) return;
        for (i = 0; i < PLACES; i++) {
            const uint32_t o = ENEMIES2 + (uint32_t)i * 0x140;
            if (RL(o + 162) && !RW(o + 80) && beyond((int16_t)RW(o + 52), (int16_t)RW(o + 56)) > NEAR_SLEEP) WW(o + 80, RESTS);
        }
        return;
    }
    if (pc == WAKE) {
        int left = free_places() - SPARE, last = -1;
        while (left-- > 0) {                             /* the nearest that was not tried yet */
            int best = -1, how = 0;
            for (i = 0; i < STORED; i++) {
                const uint32_t o = STORE + (uint32_t)i * 16;
                const int x = (int16_t)RW(o + 6), y = (int16_t)RW(o + 8), d = beyond(x, y) * STORED + i;
                if (!RB(o) || RW(o + 14) || d <= last || d < (NEAR_WAKE + 1) * STORED || (best >= 0 && d >= how) || !reached(x, y, NEAR_WAKE)) continue;
                best = i;
                how = d;
            }
            if (best < 0) return;
            wake((uint32_t)best);
            last = how;
        }
    } else if (M.a[0] == (uint32_t)(int32_t)(int16_t)(ENEMIES2 & 0xffff)) {
        const int cx = (int16_t)RW(CAM_X), cy = (int16_t)RW(CAM_Y), few = free_places() < FEW;
        int x0 = reach.x - NEAR_SLEEP, y0 = reach.y - NEAR_SLEEP, x1 = reach.x + reach.w + NEAR_SLEEP, y1 = reach.y + reach.h + NEAR_SLEEP, far = 0;
        if (few)
            for (i = 0; i < PLACES; i++) {
                const uint32_t o = ENEMIES2 + (uint32_t)i * 0x140;
                const int d = RL(o + 162) ? beyond((int16_t)RW(o + 52), (int16_t)RW(o + 56)) : 0;
                if (d > far) far = d;
            }
        if (far) {                                       /* all but the furthest */
            far = far > NEAR_SLEEP ? far - 1 : NEAR_SLEEP;
            if (x0 < cx - far) x0 = cx - far;
            if (y0 < cy - far) y0 = cy - far;
            if (x1 > cx + 320 + far) x1 = cx + 320 + far;
            if (y1 > cy + 224 + far) y1 = cy + 224 + far;
        }
        if (x0 > cx - NEAR_SLEEP) x0 = cx - NEAR_SLEEP;                              /* never less than the game's own */
        if (y0 > cy - NEAR_SLEEP) y0 = cy - NEAR_SLEEP;
        if (x1 < cx + 320 + NEAR_SLEEP) x1 = cx + 320 + NEAR_SLEEP;
        if (y1 < cy + 212 + NEAR_SLEEP) y1 = cy + 212 + NEAR_SLEEP;
        M.d[0] = (uint32_t)(x0 + 100) & 0xffff;          /* what follows adds D0 and D1, and 100 on each side */
        M.d[1] = (uint32_t)(y0 + 100) & 0xffff;
        M.d[2] = (uint32_t)(x1 - x0 - 200) & 0xffff;
        M.d[3] = (uint32_t)(y1 - y0 - 200) & 0xffff;
        M.pc = SLEEP_BOUNDS;
    }
}

void scene_state(State *s)
{
    uint8_t m, there;
    STATE(s, loop_sp); STATE(s, seen); STATE(s, may); STATE(s, twin); STATE(s, reach);
    for (m = 0; m < 5; m++) {                            /* the mission may need the tables of any of them */
        there = lists[m] != 0;
        STATE(s, there);
        if (there) mech_list(m);
    }
    if (!state_saving(s)) mech_list(5);                  /* the sixth came later, and the file has no place for it: always */
}
