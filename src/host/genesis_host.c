// SPDX-License-Identifier: GPL-3.0-or-later
/* genesis_host.c - a Genesis game for the window program. See machine.h. */
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0a00
#include <SDL3/SDL.h>
#include <windows.h>
#include <bcrypt.h>
#include <stdio.h>
#include "genesis.h"
#include "machine.h"

const Machine mach = {320, 224, GEN_FM_RATE, "a real Genesis", {"", ""},
    "the image of its Genesis cartridge (.bin, .md or .gen, not zipped).", false};

/* the cartridge this program was made from, by its SHA-1 */
static void *load(const char *path, size_t *size)
{
    void *d = SDL_LoadFile(path, size);
    UCHAR h[20];
    char hex[41];
    int i;
    if (!d) return NULL;
    if (*size == rt_rom_size && BCryptHash(BCRYPT_SHA1_ALG_HANDLE, NULL, 0, d, (ULONG)*size, h, sizeof h) == 0) {
        for (i = 0; i < 20; i++) snprintf(hex + i * 2, 3, "%02x", h[i]);
        if (!SDL_strcasecmp(hex, rt_rom_sha1)) return d;
    }
    SDL_free(d);
    return NULL;
}

static void *find(const char *base, size_t *size)           /* beside the program, whatever its name */
{
    int n = 0, i;
    char **f = SDL_GlobDirectory(base, "*", 0, &n);
    void *d = NULL;
    for (i = 0; f && i < n && !d; i++) {
        char p[2048];
        SDL_PathInfo pi;
        snprintf(p, sizeof p, "%s%s", base, f[i]);
        if (SDL_GetPathInfo(p, &pi) && pi.type == SDL_PATHTYPE_FILE && pi.size == rt_rom_size) d = load(p, size);
    }
    SDL_free(f);
    return d;
}

const char *mach_start(const char *path, const char *base)
{
    size_t size;
    void *data = path ? load(path, &size) : NULL;
    bool ok;
    if (!data) data = find(base, &size);
    if (!data) return "The game's cartridge image was not found. Put it into the folder of this program, or drop it on the "
                      "program. It must be the very version the program was made from.";
    ok = gen_init(data, size);
    SDL_free(data);
    return ok ? NULL : "This is not the cartridge the program was made from.";
}

bool mach_accepts(const char *path)
{
    SDL_PathInfo pi;
    size_t size;
    void *d;
    if (!SDL_GetPathInfo(path, &pi) || pi.type != SDL_PATHTYPE_FILE || pi.size != rt_rom_size) return false;
    d = load(path, &size);
    SDL_free(d);
    return d != NULL;
}

double mach_hz(void) { return 53693175.0 / (262 * 3420); }
bool mach_frame(uint16_t p0, uint16_t p1) { gen_pad[0] = p0; gen_pad[1] = p1; gen_frame(); return true; }
uint32_t mach_frame_no(void) { return gen_frame_no; }
int mach_audio(int16_t *out, int max) { return gen_audio(out, max); }
const uint32_t *mach_picture(int *pitch, int *w, int *h) { *pitch = VDP_W; *w = vdp_pic_w; *h = vdp_pic_h; return &vdp_pic[0][0]; }
const uint32_t *mach_overlay(int *h)
{
    int x, y;
    bool any = false;
    *h = vdp_pic_h;
    for (y = 0; y < vdp_pic_h; y++)
        for (x = 0; x < VDP_W; x++) any |= vdp_over[y][x] != 0;
    return any ? vdp_over[0] : NULL;
}
void mach_key(int scancode, bool down) { (void)scancode; (void)down; }
bool mach_menu(void) { return false; }
void mach_poke(unsigned addr, unsigned word) { WW(addr, word); }
