// SPDX-License-Identifier: GPL-3.0-or-later
/* genesis_host.c - a Genesis game for the window program. See machine.h. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include "genesis.h"
#include "machine.h"
#include "pad.h"
#include "scene.h"
#include "view.h"
#include "sha1.h"

const Machine mach = {320, 224, GEN_FM_RATE, "a real Genesis", {"", ""},
    "the image of its Genesis cartridge (.bin, .md or .gen, not zipped).", false};

/* the cartridge this program was made from, by its SHA-1 */
static void *load(const char *path, size_t *size)
{
    void *d = SDL_LoadFile(path, size);
    char hex[41];
    if (!d) return NULL;
    if (*size == rt_rom_size) {
        sha1_text(d, *size, hex);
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

bool mach_slows(void) { return scene_slows; }
int mach_mechs(void) { return scene_mechs; }
double mach_hz(void) { return 53693175.0 / (262 * 3420); }
bool mach_frame(uint16_t p0, uint16_t p1)
{
    int x, y, w, h;
#ifdef __vita__                                             /* saves a fifth of its time while the world is drawn by scene.c */
    vdp_only_over = view_scene() != NULL;
#endif
    gen_extra = scene_slows && !mach_slow ? 3 * 488 : 0;    /* four times as fast, where it is needed */
    scene_mech(mach_mech);
    scene_standby = !mach_far;
    scene_voices = snd_tails = mach_voices;
    if (view_place(&x, &y, &w, &h)) scene_reach(x, y, w, h);
    else if (!scene_busy() || !(view_opt.wide || view_opt.smooth || view_opt.zoom)) scene_reach(0, 0, 0, 0);      /* it stays for the moment after a quick load */
    if (scene_twin(mach_twin)) {                            /* the first pad has the torso and the buttons, the second one the legs */
        p1 |= p0 & 15;
        p0 = (uint16_t)((p0 & 0xff0) | p0 >> PAD_TORSO);
    }
    gen_pad[0] = p0 & 0xfff; gen_pad[1] = p1 & 0xfff; gen_frame(); return true;
}
const char *mach_save(const char *path) { return state_save(path, game_id, GEN_LAYOUT, gen_state); }
const char *mach_load(const char *path)
{
    const char *wrong = state_load(path, game_id, GEN_LAYOUT, gen_state);
    if (!wrong) view_lost();
    return wrong;
}
uint32_t mach_frame_no(void) { return gen_frame_no; }
int mach_audio(int16_t *out, int max) { return gen_audio(out, max); }
const uint32_t *mach_picture(int *pitch, int *w, int *h) { if (vdp_only_over) { vdp_all(); vdp_only_over = false; } *pitch = VDP_W; *w = vdp_pic_w; *h = vdp_pic_h; return &vdp_pic[0][0]; }
const bool mach_overlay_stays = false;
unsigned mach_overlay_no(void) { static unsigned n; return ++n; }
const uint32_t *mach_overlay(int *h)
{
    int x, y;
    bool any = false;
    *h = vdp_pic_h;
    for (y = 0; y < vdp_pic_h; y++)
        for (x = 0; x < VDP_W; x++) any |= vdp_over[y][x] != 0;
    return any ? vdp_over[0] : NULL;
}
bool mach_restart(bool now) { if (now) { gen_reset(); view_lost(); } return true; }
void mach_key(int scancode, bool down) { (void)scancode; (void)down; }
bool mach_menu(void) { return false; }
void mach_poke(unsigned addr, unsigned word) { WW(addr, word); }
