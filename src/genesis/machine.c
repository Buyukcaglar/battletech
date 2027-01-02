// SPDX-License-Identifier: GPL-3.0-or-later
/* machine.c - memory map, time, interrupts, controllers, and the loop that enters the generated code.
 *
 * The generated code is split into regions. A region runs until it leaves itself (call, return, jump elsewhere) or
 * until a loop in it finds that an event is due (M.cyc >= M.ev); it then sets M.pc and returns here. Interrupts are
 * taken between regions. An address no region holds is run by the interpreter and noted. */
#include <stdio.h>
#include <stdlib.h>
#include "genesis.h"
#include "scene.h"

M68K M;
uint8_t g_rom[ROM_SPACE + 4], g_ram[0x10000 + 4];
uint16_t gen_pad[2];
bool gen_interp_only;
bool scene_standby, scene_voices;
uint32_t gen_frame_no;
void (*gen_on_vblank)(void);

static uint16_t region_at[ROM_SPACE / 2];        /* region number + 1 of the instruction at an even address */
static bool force_interp, stopped, frame_done;
static bool quiet;                               /* a borrowed call: only the memory and the picture processor exist */

static int64_t frame_mclk;                       /* master clocks at the start of the frame */
static int line, half;                           /* half: 0 = the line's start is next, 1 = its blank */
static int64_t next_event;

#define MISS_MAX 4096
static uint32_t miss[MISS_MAX];
static int nmiss;
static uint8_t missed[ROM_SPACE / 16 + 0x10000 / 16];

int gen_extra;
int64_t gen_held;

int cur_line(void) { return line; }
static int64_t to_cyc(int64_t mclk) { return (mclk + 6) / 7; }
int64_t line_start(void) { return to_cyc(frame_mclk + (int64_t)line * MCLK_LINE); }
void irq_recheck(void) { M.ev = M.cyc; }

/* ------------------------------------------------------------------ controllers (three or six buttons) */
static uint8_t pad_data[3], pad_ctrl[3], pad_phase[2];
static int64_t pad_time[2];

static uint32_t pad_read(int p)
{
    uint32_t b, th, v;
    if (p == 2) return 0x7f;
    if (gen_now() - pad_time[p] > 12000) pad_phase[p] = 0;       /* about 1.6 ms without a change of TH */
    b = ~(uint32_t)gen_pad[p];
    th = (pad_ctrl[p] & 0x40) ? pad_data[p] & 0x40 : 0x40;
    if (th) v = pad_phase[p] == 3 ? (b & 0x30) | ((b >> 8) & 0x0f) : b & 0x3f;
    else if (pad_phase[p] == 3) v = (b >> 2) & 0x30;
    else if (pad_phase[p] == 4) v = ((b >> 2) & 0x30) | 0x0f;
    else v = ((b >> 2) & 0x30) | (b & 3);
    v |= th;
    return (pad_data[p] & pad_ctrl[p] & 0x80) | ((pad_data[p] & pad_ctrl[p]) & 0x7f) | (v & ~pad_ctrl[p] & 0x7f);
}

static void pad_write(int p, uint32_t v)
{
    if (p < 2) {
        if (gen_now() - pad_time[p] > 12000) pad_phase[p] = 0;
        if ((pad_data[p] & 0x40) && !(v & 0x40)) pad_phase[p] = (uint8_t)(pad_phase[p] + 1);
        pad_time[p] = gen_now();
    }
    pad_data[p] = (uint8_t)v;
}

/* ------------------------------------------------------------------ memory beyond the cartridge and the RAM */
static uint32_t io_read8(uint32_t a)
{
    if (a >= 0xa00000u && a < 0xa10000u) return snd_bus_granted() ? snd_z80_space_read(a & 0xffff) : 0xff;
    if (a < 0xa10020u && a >= 0xa10000u) {
        switch ((a >> 1) & 15) {
        case 0: return 0xa0;                             /* overseas, 60 Hz, no CD unit */
        case 1: case 2: case 3: return pad_read((int)((a >> 1) & 15) - 1);
        case 4: case 5: case 6: return pad_ctrl[((a >> 1) & 15) - 4];
        default: return 0;
        }
    }
    if ((a & ~1u) == 0xa11100u) return a & 1 ? 0 : snd_bus_granted() ? 0 : 1;
    return 0;
}

uint32_t io_read(uint32_t a, int size)
{
    if (a >= 0xc00000u && a < 0xe00000u) return vdp_read(a, size);
    if (quiet) return 0;
    if (size == 1) return io_read8(a);
    if (a >= 0xa00000u && a < 0xa10000u) { uint32_t v = io_read8(a); return v << 8 | v; }
    if (a < 0xa10020u && a >= 0xa10000u) { uint32_t v = io_read8(a | 1); return v << 8 | v; }
    return io_read8(a) << 8 | io_read8(a | 1);
}

static bool busreq, reset = true;                /* what was written to the Z80's two lines */
void io_write(uint32_t a, uint32_t v, int size)
{
    if (a >= 0xc00000u) { if (!quiet || (a & 0x1f) < 0x10) vdp_write(a, v, size); return; }
    if (quiet) return;
    if (a >= 0xa00000u && a < 0xa10000u) {
        if (snd_bus_granted()) snd_z80_space_write(a & 0xffff, size == 2 ? v >> 8 : v);
        return;
    }
    if (a >= 0xa10000u && a < 0xa10020u) {
        unsigned r = (a >> 1) & 15;
        if (size == 2 || (a & 1)) {
            if (r >= 1 && r <= 3) pad_write((int)r - 1, v & 0xff);
            else if (r >= 4 && r <= 6) pad_ctrl[r - 4] = (uint8_t)v;
        }
        return;
    }
    if (size == 1 && (a & 1)) return;
    if (size == 2) v >>= 8;
    if ((a & ~1u) == 0xa11100u) busreq = v & 1;
    else if ((a & ~1u) == 0xa11200u) reset = !(v & 1);
    else return;
    snd_sync(gen_now());
    snd_bus(busreq, reset);
}

/* ------------------------------------------------------------------ processor */
void SET_SR(uint32_t v)
{
    uint8_t s = (v >> 13) & 1;
    if (s != M.s) { uint32_t t = M.a[7]; M.a[7] = M.osp; M.osp = t; M.s = s; }
    M.t = (v >> 15) & 1;
    M.ipl = (v >> 8) & 7;
    SET_CCR(v);
    irq_recheck();
}

void RTE(void)
{
    uint32_t sr = RW(M.a[7]);
    M.pc = RL(M.a[7] + 2);
    M.a[7] += 6;
    SET_SR(sr);
}

void rt_exception(int vector) { (void)vector; force_interp = true; }

void rt_bad_pc(void) { force_interp = true; }

static void take_interrupt(int level)
{
    uint32_t sr = GET_SR();
    if (!M.s) { uint32_t t = M.a[7]; M.a[7] = M.osp; M.osp = t; M.s = 1; }
    PUSH32(M.pc);
    PUSH16(sr);
    M.t = 0;
    M.ipl = (uint8_t)level;
    M.pc = RL(4 * (24 + level));
    M.cyc += 44;
    stopped = false;
}

static void events(void)
{
    while (M.cyc >= next_event) {
        if (half == 0) {
            snd_sync(next_event);
            if (line == 224) snd_z80_int(true);
            if (line == 225) snd_z80_int(false);
            if (line == vdp_pic_h && gen_on_vblank) gen_on_vblank();
            vdp_line(line);
            half = 1;
            next_event = line_start() + 366;
        } else {
            vdp_hblank(line);
            half = 0;
            if (++line == 262) {
                line = 0;
                frame_mclk += 262 * MCLK_LINE;
                frame_done = true;
            }
            next_event = line_start();
        }
    }
    M.ev = next_event;
    if (vdp_vint && (vdp_reg[1] & 0x20) && M.ipl < 6) { vdp_vint = false; take_interrupt(6); }
    else if (vdp_hint && (vdp_reg[0] & 0x10) && M.ipl < 4) { vdp_hint = false; take_interrupt(4); }
}

/* A trace for finding one's way in a game: calls, and what goes to the video processor (the interpreter runs). */
FILE *gen_trace;
static int depth;

static void trace_step(void)
{
    uint32_t pc = M.pc & 0xffffffu, op = RW(pc);
    if (op == 0x4e75 || op == 0x4e73) depth--;
    if ((op & 0xff00) == 0x6100 || (op & 0xffc0) == 0x4e80) {
        depth++;
        interp_step();
        fprintf(gen_trace, "%u %3d %*s%06x -> %06x  d0 %08x d1 %08x a0 %06x a1 %06x a2 %06x\n", gen_frame_no, line,
                depth < 0 ? 0 : depth > 30 ? 30 : depth, "", pc, M.pc & 0xffffffu, M.d[0], M.d[1], M.a[0] & 0xffffffu,
                M.a[1] & 0xffffffu, M.a[2] & 0xffffffu);
        return;
    }
    interp_step();
}

static void note_miss(uint32_t pc)
{
    uint32_t k = pc < ROM_SPACE ? pc >> 1 : pc >= 0xe00000u ? (ROM_SPACE >> 1) + ((pc & 0xffff) >> 1) : 0;
    if (missed[k >> 3] >> (k & 7) & 1) return;
    missed[k >> 3] |= (uint8_t)(1 << (k & 7));
    if (nmiss < MISS_MAX) miss[nmiss++] = pc;
}

void gen_frame(void)
{
    bool follow = false;                 /* the address was reached from the interpreter, not from a region */
    frame_done = false;
    while (!frame_done) {
        uint32_t pc;
        unsigned r;
        if (M.cyc >= M.ev) {
            bool more = false;
            if (gen_held) { M.cyc = gen_held; gen_held = 0; }
            else more = gen_extra && half == 0 && M.cyc >= next_event && scene_working();
            events();
            if (frame_done) break;
            if (more && M.ipl < 6 && !stopped && M.cyc < M.ev) {
                gen_held = M.cyc;
                M.ev = M.cyc + gen_extra;
            }
        }
        if (stopped) { M.cyc = M.ev; continue; }
        pc = M.pc & 0xffffffu;
        if (pc == scene_hooks[0] || pc == scene_hooks[1] || pc == scene_hooks[2] || pc == scene_hooks[3] || pc == scene_hooks[4] ||
            pc == scene_hooks[5] || pc == scene_hooks[6] || pc == scene_hooks[7]) { scene_hook(pc); pc = M.pc & 0xffffffu; }
        r = pc < ROM_SPACE && !(pc & 1) ? region_at[pc >> 1] : 0;
        if (r && !force_interp && !gen_interp_only) {
            (*rt_regions[r - 1].fn)();
            follow = false;
            continue;
        }
        if (!r && !follow) note_miss(pc);
        follow = true;
        force_interp = false;
        if (RW(pc) == 0x4e72) { M.pc = pc + 4; SET_SR(RW(pc + 2)); stopped = true; continue; }
        if (gen_trace) trace_step();
        else interp_step();
    }
    snd_sync(M.cyc);
    scene_frame();
    gen_frame_no++;
}

/* ------------------------------------------------------------------ borrowed calls, for the scene (scene.c) */
static struct { M68K m; uint8_t ram[0x10000]; bool force, stop; } kept;

void gen_borrow(void)
{
    kept.m = M;
    memcpy(kept.ram, g_ram, sizeof kept.ram);
    kept.force = force_interp;
    kept.stop = stopped;
    vdp_keep();
    quiet = true;
}

void gen_return(void)
{
    M = kept.m;
    memcpy(g_ram, kept.ram, sizeof kept.ram);
    force_interp = kept.force;
    stopped = kept.stop;
    vdp_back();
    quiet = false;
}

bool gen_call(uint32_t addr)
{
    enum { HOME = 0xb00000 };                        /* nothing is there */
    uint32_t sp = M.a[7], n;
    M.ipl = 7;
    force_interp = stopped = false;
    PUSH32(HOME);
    M.pc = addr;
    for (n = 0; n < 2000000; n++) {
        uint32_t pc = M.pc & 0xffffffu;
        unsigned r;
        if (pc == HOME) return M.a[7] == sp;
        M.ev = INT64_MAX;
        r = pc < ROM_SPACE && !(pc & 1) ? region_at[pc >> 1] : 0;
        if (r && !force_interp && !gen_interp_only) { (*rt_regions[r - 1].fn)(); continue; }
        if (!r) note_miss(pc);
        force_interp = false;
        interp_step();
    }
    return false;
}

int gen_misses(const uint32_t **addr) { *addr = miss; return nmiss; }

uint32_t gen_state_hash(void)
{
    uint32_t h = 2166136261u;
    size_t i;
    for (i = 0; i < 0x10000; i++) h = (h ^ g_ram[i]) * 16777619u;
    for (i = 0; i < 0x10000; i++) h = (h ^ vdp_vram[i]) * 16777619u;
    return h;
}

void gen_state(State *s)
{
    STATE(s, M);
    state_mem(s, g_ram, 0x10000);
    STATE(s, gen_frame_no); STATE(s, force_interp); STATE(s, stopped);
    STATE(s, frame_mclk); STATE(s, line); STATE(s, half); STATE(s, next_event); STATE(s, gen_held);
    STATE(s, pad_data); STATE(s, pad_ctrl); STATE(s, pad_phase); STATE(s, pad_time); STATE(s, busreq); STATE(s, reset);
    vdp_state(s);
    snd_state(s);
    scene_state(s);
    if (!state_saving(s)) scene_age++;
}

/* the console's reset button, and more: the memory is empty, too, so that the game begins as at the first start */
void gen_reset(void)
{
    memset(&M, 0, sizeof M);
    memset(g_ram, 0, sizeof g_ram);
    M.s = 1;
    M.ipl = 7;
    force_interp = stopped = frame_done = false;
    frame_mclk = next_event = gen_held = 0;
    line = half = 0;
    memset(pad_data, 0, sizeof pad_data); memset(pad_ctrl, 0, sizeof pad_ctrl); memset(pad_phase, 0, sizeof pad_phase); memset(pad_time, 0, sizeof pad_time);
    busreq = false; reset = true;
    vdp_reset();
    snd_reset();
    M.a[7] = RL(0);
    M.pc = RL(4);
    scene_age++;
}

bool gen_init(const uint8_t *rom, size_t size)
{
    unsigned r, k;
    if (size != rt_rom_size || size > ROM_SPACE) return false;
    memset(g_rom, 0xff, sizeof g_rom);
    memcpy(g_rom, rom, size);
    for (r = 0; r < rt_region_count; r++)
        for (k = 0; k < rt_regions[r].count; k++)
            region_at[rt_insns[rt_regions[r].first + k] >> 1] = (uint16_t)(r + 1);
    memset(&M, 0, sizeof M);
    M.s = 1;
    M.ipl = 7;
    vdp_reset();
    snd_reset();
    interp_init();
    M.a[7] = RL(0);
    M.pc = RL(4);
    return true;
}
