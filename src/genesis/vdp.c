// SPDX-License-Identifier: GPL-3.0-or-later
/* vdp.c - the Genesis' video processor: ports, DMA and the picture, drawn line by line.
 *
 * Left out: the interlaced modes and the FIFO's delays. A DMA from memory is done at once and the time the bus would
 * be taken is added to the processor's clock (the games' speed depends on it). */
#include "genesis.h"
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

uint32_t vdp_pic[VDP_H][VDP_W];
int vdp_pic_w = 320, vdp_pic_h = 224;
uint8_t vdp_vram[0x10000];
uint16_t vdp_cram[64], vdp_vsram[64];
uint8_t vdp_reg[32];
bool vdp_vint, vdp_hint;

static uint32_t addr, code;
static bool second, fill_wait, in_vblank;
static int hcount;
static int64_t dma_until;
static uint32_t rgb[3][64];              /* shadow, normal, highlight */

#define VRAM16(a) be16(vdp_vram + ((a) & 0xfffe))

static void color(int i)
{
    static const uint8_t lvl[15] = {0, 29, 52, 70, 87, 101, 116, 130, 144, 158, 172, 187, 206, 228, 255};
    uint32_t c = vdp_cram[i];
    uint32_t r = (c >> 1) & 7, g = (c >> 5) & 7, b = (c >> 9) & 7;
    rgb[0][i] = 0xff000000u | (uint32_t)lvl[r] << 16 | (uint32_t)lvl[g] << 8 | lvl[b];
    rgb[1][i] = 0xff000000u | (uint32_t)lvl[2 * r] << 16 | (uint32_t)lvl[2 * g] << 8 | lvl[2 * b];
    rgb[2][i] = 0xff000000u | (uint32_t)lvl[r + 7] << 16 | (uint32_t)lvl[g + 7] << 8 | lvl[b + 7];
}

void vdp_reset(void)
{
    int i;
    memset(vdp_reg, 0, sizeof vdp_reg);
    for (i = 0; i < 64; i++) color(i);
    in_vblank = true;
}

/* ------------------------------------------------------------------ ports */
static void put(uint32_t v)
{
    switch (code & 0xf) {
    case 1:
        if (addr & 1) v = (v >> 8 | v << 8) & 0xffff;
        put16(vdp_vram + (addr & 0xfffe), v);
        break;
    case 3: vdp_cram[(addr >> 1) & 63] = v & 0xeee; color((addr >> 1) & 63); break;
    case 5: if (((addr >> 1) & 63) < 40) vdp_vsram[(addr >> 1) & 63] = v & 0x7ff; break;
    }
    addr = (addr + vdp_reg[15]) & 0xffff;
}

static uint32_t get(void)
{
    uint32_t v = 0;
    switch (code & 0xf) {
    case 0: v = VRAM16(addr); break;
    case 8: v = vdp_cram[(addr >> 1) & 63]; break;
    case 4: v = ((addr >> 1) & 63) < 40 ? vdp_vsram[(addr >> 1) & 63] : 0; break;
    }
    addr = (addr + vdp_reg[15]) & 0xffff;
    return v;
}

static bool blanked(int line) { return line >= ((vdp_reg[1] & 8) ? 240 : 224) || !(vdp_reg[1] & 0x40); }

/* the time n bytes take, from now on, in 68000 clocks */
static int64_t dma_time(int n, bool copy)
{
    bool h40 = vdp_reg[12] & 1;
    int l = cur_line();
    int64_t t = 0;
    while (n > 0) {
        int per = blanked(l) ? (h40 ? 205 : 167) : (h40 ? 18 : 16);
        if (copy) per /= 2;
        if (n < per) return t + (int64_t)488 * n / per;
        n -= per;
        t += 488;
        l = (l + 1) % 262;
    }
    return t;
}

static void dma(void)
{
    uint32_t len = vdp_reg[19] | vdp_reg[20] << 8, src = vdp_reg[21] | vdp_reg[22] << 8, i;
    if (!len) len = 0x10000;
    if (!(vdp_reg[23] & 0x80)) {
        uint32_t hi = (uint32_t)(vdp_reg[23] & 0x7f) << 17;
        M.cyc += dma_time((int)len * ((code & 0xf) == 1 ? 2 : 1), false);
        for (i = 0; i < len; i++) put(RW(hi | ((src + i) & 0xffff) << 1));
    } else if ((vdp_reg[23] & 0xc0) == 0xc0) {
        dma_until = gen_now() + dma_time((int)len, true);
        for (i = 0; i < len; i++) {
            vdp_vram[(addr ^ 1) & 0xffff] = vdp_vram[((src + i) ^ 1) & 0xffff];
            addr = (addr + vdp_reg[15]) & 0xffff;
        }
    } else {
        fill_wait = true;
        return;
    }
    src += len;
    vdp_reg[21] = (uint8_t)src;
    vdp_reg[22] = (uint8_t)(src >> 8);
    vdp_reg[19] = vdp_reg[20] = 0;
}

static void fill(uint32_t v)
{
    uint32_t len = vdp_reg[19] | vdp_reg[20] << 8, i;
    if (!len) len = 0x10000;
    fill_wait = false;
    dma_until = gen_now() + dma_time((int)len, false);
    put(v);
    if ((code & 0xf) == 1) {
        for (i = 0; i < len; i++) {
            vdp_vram[(addr ^ 1) & 0xffff] = (uint8_t)(v >> 8);
            addr = (addr + vdp_reg[15]) & 0xffff;
        }
    } else {
        for (i = 0; i < len; i++) put(v);
    }
    vdp_reg[19] = vdp_reg[20] = 0;
}

static void control(uint32_t v)
{
    if (!second) {
        if ((v & 0xc000) == 0x8000) {
            unsigned r = (v >> 8) & 31;
            if (r < 24) vdp_reg[r] = (uint8_t)v;
            code = 0x10;                             /* as the hardware: the address code is lost */
            if (r <= 1) irq_recheck();
            return;
        }
        addr = (addr & 0xc000) | (v & 0x3fff);
        code = (code & 0x3c) | v >> 14;
        second = true;
        return;
    }
    second = false;
    addr = (addr & 0x3fff) | (v & 3) << 14;
    code = (code & 3) | ((v >> 2) & 0x3c);
    if (gen_trace) {
        static const char *const to[8] = {"read", "VRAM", "?", "CRAM", "read VSRAM", "VSRAM", "?", "?"};
        fprintf(gen_trace, "%u %3d      pc %06x %s %04x", gen_frame_no, cur_line(), M.pc & 0xffffff, to[code & 7], addr);
        if (code & 0x20) fprintf(gen_trace, " dma from %06x words %04x", (uint32_t)(vdp_reg[23] & 0x7f) << 17 |
                                 (uint32_t)vdp_reg[22] << 9 | (uint32_t)vdp_reg[21] << 1, vdp_reg[19] | vdp_reg[20] << 8);
        fprintf(gen_trace, " step %d\n", vdp_reg[15]);
    }
    if ((code & 0x20) && (vdp_reg[1] & 0x10)) dma();
}

static uint32_t status(void)
{
    int64_t in_line = gen_now() - line_start();
    uint32_t v = 0x3400 | 0x200;                     /* FIFO empty */
    second = false;
    if (vdp_vint) v |= 0x80;
    if (in_vblank || !(vdp_reg[1] & 0x40)) v |= 8;
    if (in_line >= 366 || in_line < 0) v |= 4;
    if (gen_now() < dma_until) v |= 2;
    return v;
}

static uint32_t hv(void)
{
    int64_t t = gen_now() - line_start();
    int l = cur_line();
    uint32_t h, v;
    if (t < 0) { t += 488; l = l ? l - 1 : 261; }
    if (t > 487) t = 487;
    if (vdp_reg[12] & 1) { h = (uint32_t)(t * 210 / 488); if (h > 0xb6) h += 0xe4 - 0xb7; }
    else { h = (uint32_t)(t * 171 / 488); if (h > 0x93) h += 0xe9 - 0x94; }
    v = (uint32_t)(l > 0xea ? l - 6 : l);
    return (v & 0xff) << 8 | (h & 0xff);
}

uint32_t vdp_read(uint32_t a, int size)
{
    uint32_t v;
    switch (a & 0x1c) {
    case 0: second = false; v = get(); break;
    case 4: v = status(); break;
    case 8: case 12: v = hv(); break;
    default: v = 0xffff; break;
    }
    return size == 2 ? v : a & 1 ? v & 0xff : v >> 8;
}

void vdp_write(uint32_t a, uint32_t v, int size)
{
    if ((a & 0x1f) >= 0x10) {
        if ((a & 0x1f) < 0x18 && (size == 2 || (a & 1))) psg_write(v & 0xff, gen_now());
        return;
    }
    if (size == 1) v |= v << 8;
    if (a & 4) control(v);
    else if (!(a & 8)) { second = false; if (fill_wait) fill(v); else put(v); }
}

/* ------------------------------------------------------------------ the picture */
#define PRI 0x80
uint32_t vdp_over[VDP_H][VDP_W];
uint32_t vdp_over_sprites, vdp_over_text;
/* the sprite number k, whose size and link are sz: does it belong to vdp_over? text: did all before it? */
static bool over_sprite(uint32_t k, uint32_t sz, uint32_t at, bool text)
{
    return k < vdp_over_sprites || (vdp_over_text && text && !(sz & 0xf00) && at >= vdp_over_text && at <= (vdp_over_text | 0x7ff));
}
static uint8_t over_ls[VDP_W];               /* 1: the sprite's pixel is one of these */
static uint8_t lb[2][VDP_W + 32], ls[VDP_W];
static bool any_over;                        /* something of this line belongs to vdp_over */

void vdp_tile(uint8_t *out, uint32_t cell, uint32_t row)
{
    uint32_t p = ((cell & 0x7ff) << 5) + ((cell & 0x1000) ? 7 - row : row) * 4;
    uint32_t d = VRAM16(p) << 16 | VRAM16(p + 2);
    const uint32_t at = ((cell >> 8 & 0x80) | (cell >> 9 & 0x30)) * 0x01010101u;
    uint32_t l = d >> 16, r = d & 0xffff;                    /* four pixels each, the left one highest */
    l = (l | l << 8) & 0x00ff00ffu; l = (l | l << 4) & 0x0f0f0f0fu;
    r = (r | r << 8) & 0x00ff00ffu; r = (r | r << 4) & 0x0f0f0f0fu;
    if (cell & 0x800) { const uint32_t t = l; l = r; r = t; }
    else { l = __builtin_bswap32(l); r = __builtin_bswap32(r); }
    l |= at; r |= at;
    memcpy(out, &l, 4);
    memcpy(out + 4, &r, 4);
}

static void plane(int which, int line, int width)
{
    static const uint8_t dim[4] = {32, 64, 32, 128};
    uint32_t base = which ? (uint32_t)(vdp_reg[4] & 7) << 13 : (uint32_t)(vdp_reg[2] & 0x38) << 10;
    uint32_t pw = dim[vdp_reg[16] & 3], ph = dim[(vdp_reg[16] >> 4) & 3];
    uint32_t hs = (uint32_t)(vdp_reg[13] & 0x3f) << 10, sx, fine;
    int col;
    switch (vdp_reg[11] & 3) {
    case 1: hs += (uint32_t)(line & 7) * 4; break;
    case 2: hs += (uint32_t)(line & ~7) * 4; break;
    case 3: hs += (uint32_t)line * 4; break;
    }
    sx = (0u - VRAM16(hs + (uint32_t)which * 2)) & 0x3ff;
    fine = sx & 7;
    /* the columns lie at x = col * 8 - fine; lb's picture starts at index 8 */
    for (col = 0; col <= width / 8; col++) {
        int vc = (vdp_reg[11] & 4) ? (col * 8 - (int)fine) >> 4 : 0;
        uint32_t y, cx;
        if (vc < 0) vc = 0;
        if (vc > 19) vc = 19;
        y = ((uint32_t)line + vdp_vsram[vc * 2 + which]) & (ph * 8 - 1);
        cx = ((sx >> 3) + (uint32_t)col) & (pw - 1);
        vdp_tile(&lb[which][8 + col * 8 - (int)fine], VRAM16(base + ((y >> 3) * pw + cx) * 2), y & 7);
    }
}

static void window(int line, int width)
{
    int vp = (vdp_reg[18] & 31) * 8, hp = (vdp_reg[17] & 31) * 16, x0 = 0, x1 = 0, x;
    bool h40 = vdp_reg[12] & 1;
    uint32_t base = (uint32_t)(vdp_reg[3] & (h40 ? 0x3c : 0x3e)) << 10;
    if ((vdp_reg[18] & 0x80) ? line >= vp : line < vp) x1 = width;
    else if (vdp_reg[17] & 0x80) { x0 = hp; x1 = width; }
    else x1 = hp;
    if (x1 > width) x1 = width;
    if (x0 < x1) any_over = true;
    for (x = x0; x < x1; x++) vdp_over[line][x] = 1;
    for (x = x0; x < x1; x += 8)
        vdp_tile(&lb[0][8 + x], VRAM16(base + (uint32_t)((line >> 3) * (h40 ? 64 : 32) + (x >> 3)) * 2), (uint32_t)line & 7);
}

static void sprites(int line, int width)
{
    bool h40 = width == 320, masked = false, seen = false, over = true;
    uint32_t sat = (uint32_t)(vdp_reg[5] & (h40 ? 0x7e : 0x7f)) << 9, n = 0, k;
    int count = 0, cells = 0, maxs = h40 ? 20 : 16;
    memset(ls, 0, sizeof ls);
    memset(over_ls, 0, sizeof over_ls);
    for (k = 0; k < (h40 ? 80u : 64u); k++) {
        uint32_t e = sat + n * 8;
        int y = (int)(VRAM16(e) & 0x3ff) - 128, x = (int)(VRAM16(e + 6) & 0x1ff);
        uint32_t sz = VRAM16(e + 2), at = VRAM16(e + 4);
        int h = (int)(sz >> 8 & 3) + 1, w = (int)(sz >> 10 & 3) + 1;
        over = over_sprite(k, sz, at, over);
        if (line >= y && line < y + h * 8) {
            int c;
            uint32_t row = (uint32_t)(line - y);
            if (++count > maxs) return;
            if (x == 0) { if (seen) masked = true; }
            else seen = true;
            if (at & 0x1000) row = (uint32_t)h * 8 - 1 - row;
            for (c = 0; c < w; c++) {
                int cx = (at & 0x800) ? w - 1 - c : c, i, px = x - 128 + c * 8;
                uint8_t t[8];
                if (++cells > width / 8) return;
                if (masked || px <= -8 || px >= width) continue;
                vdp_tile(t, (at & 0xe800) | ((at + (uint32_t)(cx * h) + (row >> 3)) & 0x7ff), row & 7);
                for (i = 0; i < 8; i++)
                    if (px + i >= 0 && px + i < width && (t[i] & 15) && !(ls[px + i] & 15)) { ls[px + i] = t[i]; if (over) { over_ls[px + i] = 1; any_over = true; } }
            }
        }
        n = sz & 0x7f;
        if (!n || n >= (h40 ? 80u : 64u)) return;
    }
}

bool vdp_only_over;
/* does the layer in front of the world have something on this line? */
static bool over_here(int line, int width)
{
    const uint32_t sat = (uint32_t)(vdp_reg[5] & (width == 320 ? 0x7e : 0x7f)) << 9;
    const int vp = (vdp_reg[18] & 31) * 8, hp = (vdp_reg[17] & 31) * 16;
    uint32_t k, n = 0;
    if ((vdp_reg[18] & 0x80) ? line >= vp : line < vp) return true;
    if ((vdp_reg[17] & 0x80) ? hp < width : hp > 0) return true;
    for (k = 0; k < 80; k++) {
        const uint32_t e = sat + n * 8, sz = VRAM16(e + 2);
        if (!over_sprite(k, sz, VRAM16(e + 4), true)) break;
        const int y = (int)(VRAM16(e) & 0x3ff) - 128;
        if (line >= y && line < y + ((int)(sz >> 8 & 3) + 1) * 8) return true;
        if (!(n = sz & 0x7f)) break;
    }
    return false;
}

static void draw(int line)
{
    int width = (vdp_reg[12] & 1) ? 320 : 256, x;
    uint32_t *out = vdp_pic[line];
    uint8_t bg = vdp_reg[7] & 63;
    bool sh = vdp_reg[12] & 8;
    vdp_pic_w = width;
    memset(vdp_over[line], 0, sizeof vdp_over[line]);
    vdp_pic_h = (vdp_reg[1] & 8) ? 240 : 224;
    if (!(vdp_reg[1] & 0x40)) { for (x = 0; x < width; x++) out[x] = rgb[1][bg]; return; }
    if (vdp_only_over && !over_here(line, width)) return;
    any_over = false;
    plane(1, line, width);
    plane(0, line, width);
    window(line, width);
    sprites(line, width);
#ifdef __ARM_NEON
    if (!sh && !any_over) {                                  /* the usual line: sixteen pixels at once */
        uint8_t num[VDP_W];
        const uint8x16_t low = vdupq_n_u8(15), col = vdupq_n_u8(63), pri = vdupq_n_u8(PRI), back = vdupq_n_u8(bg);
        for (x = 0; x < width; x += 16) {
            const uint8x16_t a = vld1q_u8(&lb[0][8 + x]), b = vld1q_u8(&lb[1][8 + x]), s = vld1q_u8(&ls[x]);
            const uint8x16_t ia = vtstq_u8(a, low), ib = vtstq_u8(b, low), is = vtstq_u8(s, low);           /* not clear */
            const uint8x16_t ha = vandq_u8(ia, vtstq_u8(a, pri)), hb = vandq_u8(ib, vtstq_u8(b, pri));      /* and in front */
            const uint8x16_t ta = vandq_u8(ia, vorrq_u8(vtstq_u8(a, pri), vmvnq_u8(hb)));
            const uint8x16_t ts = vandq_u8(is, vorrq_u8(vtstq_u8(s, pri), vmvnq_u8(vorrq_u8(ha, hb))));
            uint8x16_t c = vbslq_u8(ib, b, back);
            c = vbslq_u8(ta, a, c);
            c = vbslq_u8(ts, s, c);
            vst1q_u8(num + x, vandq_u8(c, col));
        }
        for (x = 0; x < width; x++) out[x] = rgb[1][num[x]];
        if (vdp_reg[0] & 0x20) for (x = 0; x < 8; x++) out[x] = rgb[1][bg];
        return;
    }
#endif
    for (x = 0; x < width; x++) {
        uint8_t a = lb[0][8 + x], b = lb[1][8 + x], s = ls[x], c = bg;
        int lum = sh && !((a | b) & PRI) ? 0 : 1;
        bool top = false;
        if (b & 15) c = b & 63;
        if ((a & 15) && ((a & PRI) || !((b & 15) && (b & PRI)))) c = a & 63;
        if ((s & 15) && ((s & PRI) || !(((a & 15) && (a & PRI)) || ((b & 15) && (b & PRI))))) top = true;
        if (top) {
            if (sh && (s & 63) == 0x3e) lum++;
            else if (sh && (s & 63) == 0x3f) lum = 0;
            else { c = s & 63; if (sh && ((s & PRI) || (s & 15) == 14)) lum = 1; }
        }
        out[x] = rgb[lum][c];
        if (vdp_over[line][x]) vdp_over[line][x] = a & 15 ? rgb[1][a & 63] : 0;
        else if (top && over_ls[x]) vdp_over[line][x] = out[x];
    }
    if (vdp_reg[0] & 0x20) for (x = 0; x < 8; x++) out[x] = rgb[1][bg];
}

uint32_t vdp_rgb(int i) { return rgb[1][i & 63]; }
uint32_t vdp_rgb_lum(int lum, int i) { return rgb[lum][i & 63]; }

static struct {
    uint8_t vram[0x10000], reg[32];
    uint16_t cram[64], vsram[64];
    uint32_t addr, code, rgb[3][64];
    bool second, fill_wait, vint, hint;
    int64_t dma_until;
} kept;

void vdp_keep(void)
{
    memcpy(kept.vram, vdp_vram, sizeof vdp_vram);
    memcpy(kept.reg, vdp_reg, sizeof vdp_reg);
    memcpy(kept.cram, vdp_cram, sizeof vdp_cram);
    memcpy(kept.vsram, vdp_vsram, sizeof vdp_vsram);
    memcpy(kept.rgb, rgb, sizeof rgb);
    kept.addr = addr; kept.code = code; kept.second = second; kept.fill_wait = fill_wait;
    kept.vint = vdp_vint; kept.hint = vdp_hint; kept.dma_until = dma_until;
    second = fill_wait = false;
}

void vdp_back(void)
{
    memcpy(vdp_vram, kept.vram, sizeof vdp_vram);
    memcpy(vdp_reg, kept.reg, sizeof vdp_reg);
    memcpy(vdp_cram, kept.cram, sizeof vdp_cram);
    memcpy(vdp_vsram, kept.vsram, sizeof vdp_vsram);
    memcpy(rgb, kept.rgb, sizeof rgb);
    addr = kept.addr; code = kept.code; second = kept.second; fill_wait = kept.fill_wait;
    vdp_vint = kept.vint; vdp_hint = kept.hint; dma_until = kept.dma_until;
}

void vdp_state(State *s)
{
    int i;
    state_mem(s, vdp_vram, sizeof vdp_vram);
    STATE(s, vdp_cram); STATE(s, vdp_vsram); STATE(s, vdp_reg); STATE(s, vdp_vint); STATE(s, vdp_hint);
    STATE(s, addr); STATE(s, code); STATE(s, second); STATE(s, fill_wait); STATE(s, in_vblank);
    STATE(s, hcount); STATE(s, dma_until); STATE(s, vdp_pic_w); STATE(s, vdp_pic_h); STATE(s, vdp_over_sprites); STATE(s, vdp_over_text);
    for (i = 0; i < 64; i++) color(i);
}

void vdp_all(void) { int y; const bool was = vdp_only_over; vdp_only_over = false; for (y = 0; y < vdp_pic_h; y++) draw(y); vdp_only_over = was; }

void vdp_line(int line)
{
    int h = (vdp_reg[1] & 8) ? 240 : 224;
    if (line < h) { in_vblank = false; draw(line); }
    else if (line == h) { in_vblank = true; vdp_vint = true; }
    if (line == 261) in_vblank = false;
}

void vdp_hblank(int line)
{
    if (line >= ((vdp_reg[1] & 8) ? 240 : 224)) { hcount = vdp_reg[10]; return; }
    if (--hcount < 0) { hcount = vdp_reg[10]; vdp_hint = true; }
}
