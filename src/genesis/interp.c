// SPDX-License-Identifier: GPL-3.0-or-later
/* interp.c - one instruction at a time through Musashi, for code the recompiler did not find and as the check of the
 * code it made. The state is M's; Musashi's copy is loaded before and stored after each instruction. */
#include "genesis.h"
#include "m68k.h"

unsigned int m68k_read_memory_8(unsigned int a) { return RB(a); }
unsigned int m68k_read_memory_16(unsigned int a) { return RW(a); }
unsigned int m68k_read_memory_32(unsigned int a) { return RL(a); }
void m68k_write_memory_8(unsigned int a, unsigned int v) { WB(a, v); }
void m68k_write_memory_16(unsigned int a, unsigned int v) { WW(a, v); }
void m68k_write_memory_32(unsigned int a, unsigned int v) { WL(a, v); }

void interp_init(void)
{
    m68k_init();
    m68k_set_cpu_type(M68K_CPU_TYPE_68000);
    m68k_pulse_reset();
    m68k_execute(1);
}

void interp_step(void)
{
    int i;
    uint32_t sr;
    m68k_set_reg(M68K_REG_SR, GET_SR());
    for (i = 0; i < 8; i++) m68k_set_reg((m68k_register_t)(M68K_REG_D0 + i), M.d[i]);
    for (i = 0; i < 7; i++) m68k_set_reg((m68k_register_t)(M68K_REG_A0 + i), M.a[i]);
    m68k_set_reg(M68K_REG_USP, M.s ? M.osp : M.a[7]);
    m68k_set_reg(M68K_REG_ISP, M.s ? M.a[7] : M.osp);
    m68k_set_reg(M68K_REG_PC, M.pc);
    M.cyc += m68k_execute(1);
    for (i = 0; i < 8; i++) M.d[i] = m68k_get_reg(NULL, (m68k_register_t)(M68K_REG_D0 + i));
    for (i = 0; i < 7; i++) M.a[i] = m68k_get_reg(NULL, (m68k_register_t)(M68K_REG_A0 + i));
    sr = m68k_get_reg(NULL, M68K_REG_SR);
    M.s = (sr >> 13) & 1;
    M.a[7] = m68k_get_reg(NULL, M.s ? M68K_REG_ISP : M68K_REG_USP);
    M.osp = m68k_get_reg(NULL, M.s ? M68K_REG_USP : M68K_REG_ISP);
    M.t = (sr >> 15) & 1;
    if (M.ipl != ((sr >> 8) & 7)) irq_recheck();
    M.ipl = (sr >> 8) & 7;
    SET_CCR(sr);
    M.pc = m68k_get_reg(NULL, M68K_REG_PC);
}
