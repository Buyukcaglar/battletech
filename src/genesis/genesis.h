// SPDX-License-Identifier: GPL-3.0-or-later
/* genesis.h - the parts of the machine: machine.c (memory map, time, interrupts), vdp.c (picture), sound.c (Z80,
 * YM2612, PSG) and interp.c (the interpreter for code the recompiler did not find). */
#ifndef GENESIS_H
#define GENESIS_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "cpu.h"
#include "pad.h"
#include "state.h"

/* time: M.cyc counts 68000 clocks; a line is 3420 master clocks, the 68000's clock is a seventh of the master's */
#define MCLK_LINE 3420
#define GEN_FM_RATE (53693175.0 / 7 / 6 / 24)        /* samples a second of gen_audio */

/* the generated tables (table.c) */
extern const RtRegion rt_regions[];
extern const unsigned rt_region_count;
extern const uint32_t rt_insns[];
extern const char rt_rom_sha1[];
extern const unsigned rt_rom_size;

/* ---- for the front ends */
extern uint16_t gen_pad[2];
extern bool gen_interp_only;             /* run everything in the interpreter (a check of the generated code) */
extern uint32_t gen_frame_no;
bool gen_init(const uint8_t *rom, size_t size);      /* false: not the cartridge this program was made from */
void gen_reset(void);                                /* between two frames: the game starts anew */
void gen_frame(void);                                /* until the next picture is complete */
#ifdef SOUND_THREAD
extern bool gen_sound_wait;              /* gen_audio waits until the sound of all that ran is made */
#endif
int gen_audio(int16_t *out, int max);                /* takes up to max stereo samples made since the last call */
int gen_misses(const uint32_t **addr);               /* addresses the interpreter had to run */
uint32_t gen_state_hash(void);
enum { GEN_LAYOUT = 2 };                 /* of gen_state; another number when any part of it changes */
void gen_state(State *s);                /* between two frames: saves or loads all of the machine (state.h) */
extern void (*gen_on_vblank)(void);      /* called when the picture is complete, before the game's interrupt */
extern FILE *gen_trace;                  /* calls and video transfers are written here (with gen_interp_only) */

/* ---- machine.c */
/* Extra processor time (scene_working): the game computes on while the time of everything else stands still at gen_held. */
extern int gen_extra;                    /* 68000 clocks more in each line; 0: as the console */
extern int64_t gen_held;                 /* 0: not now */
static inline int64_t gen_now(void) { return gen_held ? gen_held : M.cyc; }
int64_t line_start(void);                /* M.cyc at the start of the current line */
int cur_line(void);
void irq_recheck(void);
/* Between gen_borrow and gen_return the game's routines can be called (registers in M) on the real memory; nothing
 * else of the machine runs, no time passes, and gen_return puts everything back. */
void gen_borrow(void);
void gen_return(void);
bool gen_call(uint32_t addr);            /* false: it did not come back */

/* ---- vdp.c */
#define VDP_W 320
#define VDP_H 240
extern uint32_t vdp_pic[VDP_H][VDP_W];   /* 0xffRRGGBB */
extern int vdp_pic_w, vdp_pic_h;
extern uint8_t vdp_vram[0x10000];
extern uint16_t vdp_cram[64], vdp_vsram[64];
extern uint8_t vdp_reg[32];
extern bool vdp_vint, vdp_hint;          /* interrupts waiting */
void vdp_reset(void);
uint32_t vdp_read(uint32_t a, int size);
void vdp_write(uint32_t a, uint32_t v, int size);
void vdp_line(int line);                 /* draws a line, or starts the vertical blank */
void vdp_hblank(int line);
void vdp_keep(void);                     /* for gen_borrow and gen_return */
void vdp_back(void);
void vdp_tile(uint8_t *out, uint32_t cell, uint32_t row);    /* eight pixels: priority 0x80, palette 0x30, colour */
uint32_t vdp_rgb(int color);
uint32_t vdp_rgb_lum(int lum, int color); /* lum 0: in shadow, 1: normal, 2: highlighted */
extern uint32_t vdp_over_sprites;        /* so many sprites, the first ones, belong to vdp_over, too */
extern uint32_t vdp_over_text;           /* not 0: and those right behind them, of 8x8 pixels, whose attributes are these or higher (to the end of the tiles) */
extern uint32_t vdp_over[VDP_H][VDP_W];  /* the window alone (the plane that does not scroll); 0: not there */

extern bool vdp_only_over;               /* the picture itself is not wanted now, only vdp_over */
void vdp_state(State *s);
void vdp_all(void);                      /* then it was: the whole picture as the memory is now */

/* ---- sound.c */
void snd_reset(void);
extern uint32_t snd_bank;                /* sound.c: a GEMS driver's table of samples, and how many; set by the game's scene file */
extern int snd_bank_count;
extern bool snd_tails;                   /* a sample that a newer one cuts off plays on */
void snd_state(State *s);
void snd_sync(int64_t cyc);              /* runs the Z80 and the sound chips up to this time */
void snd_z80_int(bool on);
void snd_bus(bool request, bool reset);
bool snd_bus_granted(void);
uint32_t snd_z80_space_read(uint32_t a);
void snd_z80_space_write(uint32_t a, uint32_t v);
void psg_write(uint32_t v, int64_t cyc);

/* ---- interp.c */
void interp_init(void);
void interp_step(void);                  /* one instruction at M.pc */

#endif
