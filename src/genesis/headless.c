// SPDX-License-Identifier: GPL-3.0-or-later
/* headless.c - runs a game without a window, for the tests and for finding code.
 *
 * Usage: GAME_headless ROM [--frames N] [--input FRAME:BUTTONS[:HOLD],...] [--shots DIR --every N] [--wav FILE]
 *                      [--misses FILE] [--interp] [--hash N]
 *                      [--wide WxH]   takes the scene that large; counts how often it equals the game's own picture
 *                      [--steps FRAME:DIR] [--zoom N]   the view at eighths of the way from that frame to the next, as the
 *                      window shows it at 1080 lines (16:9); measures the time of all views
 *                      [--trace FROM:TO:FILE] [--dump FRAME:FILE]   (FILE: RAM, VRAM, CRAM, VSRAM, registers)
 *                      [--poke FRAME:ADDR:WORD]   (hex; up to 16 times)
 *                      [--tour FROM:SPEED:ROW:ADDR:OFFSET[:FIRST]]   moves the player over the whole map, line by line; its x and
 *                      y (+4) are at ADDR, or where the pointer at OFFSET of the object at ADDR points; FIRST: the row to begin with
 *                      [--hold FROM:ADDR:WORD]   writes the word before every frame (up to 4 times)
 *                      [--mech N]   BattleTech: the player has the enemy's mech N
 *                      [--ram EVERY:DIR]   the RAM every so many frames, as DIR/FRAME.ram
 *                      [--reach WxH]  enemies live in so much of the world around the screen
 *                      [--standby]    of those, the ones beyond the game's own screen do nothing
 *                      [--torso FROM:KEY:LENGTH,...]   BattleTech: two sticks, these keys for the torso, --input's for the legs
 *                      [--state FRAME:FILE]   a quicksave when so many frames are done
 *                      [--load FRAME:FILE]   loads one then; the frames count on from where it was made
 * BUTTONS are letters: U D L R A B C X Y Z S (start). */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "genesis.h"
#include "scene.h"
#include "view.h"
#include "tour.h"
#include "sample.h"

static struct { uint32_t from, to; uint16_t b; } in[1024];
static int nin;

static uint16_t buttons(const char *s)
{
    static const char k[] = "UDLRBCASZYXM";
    uint16_t b = 0;
    for (; *s && *s != ':' && *s != ','; s++) { const char *p = strchr(k, *s); if (p) b |= (uint16_t)(1 << (p - k)); }
    return b;
}

/* the scene: taken when a picture is complete, and compared with the next one, which shows the same tick */
static Scene scene;
static int wide_w, wide_h;
static uint32_t wide[1024 * 2048], same, anim, differ, off;
static bool fresh;
static clock_t scene_time;

static void on_vblank(void)
{
    static uint32_t own[VDP_H][VDP_W];
    clock_t t;
    if (fresh) {
        int x, y, n = 0, m = 0, i, k, fx = 0, fy = 0;
        static uint8_t near[VDP_H][VDP_W];           /* where objects are: their animation is a tick ahead */
        memset(near, 0, sizeof near);
        for (i = 0; i < scene.views; i++)
            for (k = 0; k < scene.v[i].sprites; k++) {
                const SceneSprite *p = &scene.v[i].spr[k];
                for (y = p->y - scene.at.cam_y - 16; y < p->y - scene.at.cam_y + p->h + 16; y++)
                    for (x = p->x - scene.at.cam_x - 16; x < p->x - scene.at.cam_x + p->w + 16; x++)
                        if (y >= 0 && y < VDP_H && x >= 0 && x < VDP_W) near[y][x] = 1;
            }
        scene_colors(&scene);
        scene_draw(&scene, 1, 1, scene.at.cam_x, scene.at.cam_y, vdp_pic_w, vdp_pic_h, own[0], VDP_W);
        for (y = 0; y < vdp_pic_h; y++)
            for (x = 0; x < vdp_pic_w; x++)
                if (!vdp_over[y][x] && own[y][x] != vdp_pic[y][x]) { if (near[y][x]) m++; else { if (!n) { fx = x; fy = y; } n++; } }
        if (n) { differ++; off += (uint32_t)n; } else if (m) anim++; else same++;
        /* SCENE_NEAR: so many pixels beside the objects count as a difference, too; a rotor's step is some hundred */
        if ((n || (getenv("SCENE_NEAR") && m >= atoi(getenv("SCENE_NEAR")))) && getenv("SCENE_DIFF")) {      /* a folder: the scene above the game's own picture */
            char p[512];
            FILE *f;
            snprintf(p, sizeof p, "%s/%06u.ppm", getenv("SCENE_DIFF"), gen_frame_no);
            if ((f = fopen(p, "wb"))) {
                fprintf(f, "P6 %d %d 255\n", vdp_pic_w, vdp_pic_h * 2);
                for (y = 0; y < vdp_pic_h * 2; y++)
                    for (x = 0; x < vdp_pic_w; x++) {
                        uint32_t c = y < vdp_pic_h ? own[y][x] : vdp_pic[y - vdp_pic_h][x];
                        fputc(c >> 16 & 255, f); fputc(c >> 8 & 255, f); fputc(c & 255, f);
                    }
                fclose(f);
            }
        }
        if (m && getenv("SCENE_NEAR") && m >= atoi(getenv("SCENE_NEAR"))) printf("near %u: %d pixels beside objects\n", gen_frame_no, m);
        if (n && getenv("SCENE_LOG")) printf("frame %u: %d pixels differ, the first at %d, %d: %06x, not %06x\n", gen_frame_no, n, fx, fy, own[fy][fx] & 0xffffff, vdp_pic[fy][fx] & 0xffffff);
    }
    t = clock();
    if ((fresh = scene_now(&scene.at))) {
        int x0 = scene.at.cam_x + 160 - wide_w / 2, y0 = scene.at.cam_y + 112 - wide_h / 2;
        if (x0 > scene.at.world_w - wide_w) x0 = scene.at.world_w - wide_w;
        if (y0 > scene.at.world_h - wide_h) y0 = scene.at.world_h - wide_h;
        fresh = scene_take(&scene, x0 < 0 ? 0 : x0, y0 < 0 ? 0 : y0, wide_w, wide_h);
    }
    if (fresh) {
        scene_draw(&scene, 1, 1, scene.x, scene.y, scene.w, scene.h, wide, scene.w);
        scene_time += clock() - t;
    }
}

/* what the window program shows, without the window */
static uint32_t view_px[VIEW_MAX_W * VIEW_MAX_H];
static clock_t view_time;
static uint32_t view_count, view_message;

static void steps(const char *dir)
{
    int w, h, k, i, x, y, n = dir ? 8 : 1;
    for (i = 0; i < n; i++) {
        clock_t t = clock();
        char p[512];
        FILE *f;
        if (!view_draw(i / 8.0, 1080, view_px, VIEW_MAX_W, &w, &h, &k)) return;
        view_time += clock() - t;
        view_count++;
        if (!dir) break;
        snprintf(p, sizeof p, "%s/%d.ppm", dir, i);
        if (!(f = fopen(p, "wb"))) return;
        fprintf(f, "P6 %d %d 255\n", w, h);
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++) { uint32_t c = view_px[y * VIEW_MAX_W + x]; fputc(c >> 16 & 255, f); fputc(c >> 8 & 255, f); fputc(c & 255, f); }
        fclose(f);
    }
    for (y = 0; y < vdp_pic_h; y++) if (vdp_over[y][0]) { if (!view_message) printf("first message over the world: frame %u\n", gen_frame_no); view_message++; break; }
}

static void shot(const char *dir)
{
    char p[512];
    FILE *f;
    int x, y;
    snprintf(p, sizeof p, "%s/%06u.ppm", dir, gen_frame_no);
    if (!(f = fopen(p, "wb"))) return;
    if (fresh) {
        fprintf(f, "P6 %d %d 255\n", scene.w, scene.h);
        for (x = 0; x < scene.w * scene.h; x++) { fputc(wide[x] >> 16 & 255, f); fputc(wide[x] >> 8 & 255, f); fputc(wide[x] & 255, f); }
        fclose(f);
        return;
    }
    fprintf(f, "P6 %d %d 255\n", vdp_pic_w, vdp_pic_h);
    for (y = 0; y < vdp_pic_h; y++)
        for (x = 0; x < vdp_pic_w; x++) {
            uint32_t c = vdp_pic[y][x];
            fputc(c >> 16 & 255, f); fputc(c >> 8 & 255, f); fputc(c & 255, f);
        }
    fclose(f);
}

static struct { uint32_t from, at, off; } t;
static void tour_frame(void)
{
    const uint32_t o = t.off ? RL(t.at) : 0, at = t.off ? RL(o + t.off) : t.at;
    int x = (int16_t)RW(at), y = (int16_t)RW(at + 4);
    if (!fresh || scene.at.world_w <= 320 || (t.off && !o)) return;      /* no map in the last picture: needs --wide */
    tour.inside = t.off != 0;                                /* the Strike games */
    /* a sprite far from the camera would come back into the picture */
    tour_step(&x, &y, scene.at.cam_x, scene.at.cam_y, 320, 224, scene.at.world_w, scene.at.world_h, 120, 80);
    WW(at, x);
    WW(at + 4, y);
}

int main(int argc, char **argv)
{
    const char *shots = NULL, *wav = NULL, *misses = NULL;
    uint32_t frames = 600, every = 60, hash = 0, reset_at = 0, i;
    FILE *f, *fw = NULL;
    uint8_t *rom;
    long n;
    uint32_t total = 0;
    clock_t t0;
    uint32_t tfrom = 0, tto = 0, dat = 0;
    uint32_t steps_at = 0;
    char *steps_dir = NULL;
    char *te, *tfile = NULL, *dfile = NULL, *ram_dir = NULL;
    uint32_t ram_every = 0;
    struct { uint32_t at, a, v; } poke[16];
    struct { uint32_t at, a, v; } hold[4];
    struct { uint32_t from, to; uint16_t b; } to[64];
    struct { uint32_t at; const char *file; } state = {~0u, NULL}, back = {~0u, NULL};
    int a, npoke = 0, nhold = 0, mech = 0, nto = 0, reach_w = 0, reach_h = 0;
    bool twin = false;
    if (argc < 2) { fprintf(stderr, "usage: %s ROM [options]\n", argv[0]); return 2; }
    for (a = 2; a < argc; a++) {
        if (!strcmp(argv[a], "--interp")) gen_interp_only = true;
        else if (!strcmp(argv[a], "--standby")) scene_standby = true;
        else if (a + 1 >= argc) return 2;
        else if (!strcmp(argv[a], "--frames")) frames = (uint32_t)atoi(argv[++a]);
        else if (!strcmp(argv[a], "--every")) every = (uint32_t)atoi(argv[++a]);
        else if (!strcmp(argv[a], "--hash")) hash = (uint32_t)atoi(argv[++a]);
        else if (!strcmp(argv[a], "--voices")) scene_voices = snd_tails = true;
        else if (!strcmp(argv[a], "--reset")) reset_at = (uint32_t)atoi(argv[++a]);
        else if (!strcmp(argv[a], "--shots")) shots = argv[++a];
        else if (!strcmp(argv[a], "--wav")) wav = argv[++a];
        else if (!strcmp(argv[a], "--misses")) misses = argv[++a];
        else if (!strcmp(argv[a], "--wide")) {
            if (sscanf(argv[++a], "%dx%d", &wide_w, &wide_h) != 2 || wide_w < 320 || wide_h < 224 || wide_w * wide_h > 1024 * 2048) return 2;
            gen_on_vblank = on_vblank;
        }
        else if (!strcmp(argv[a], "--steps")) {
            steps_at = (uint32_t)strtoul(argv[++a], &te, 10);
            steps_dir = te + 1;
            view_init();
            view_shape(16.0 / 9 / ((4.0 / 3.0) / (320.0 / 224.0)));
        }
        else if (!strcmp(argv[a], "--poke")) { if (npoke == 16 || sscanf(argv[++a], "%u:%x:%x", &poke[npoke].at, &poke[npoke].a, &poke[npoke].v) != 3) return 2; npoke++; }
        else if (!strcmp(argv[a], "--hold")) { if (nhold == 4 || sscanf(argv[++a], "%u:%x:%x", &hold[nhold].at, &hold[nhold].a, &hold[nhold].v) != 3) return 2; nhold++; }
        else if (!strcmp(argv[a], "--tour")) { if (sscanf(argv[++a], "%u:%d:%d:%x:%u:%d", &t.from, &tour.speed, &tour.row, &t.at, &t.off, &tour.first) < 5 || tour.speed < 1 || tour.row < 1) return 2; }
        else if (!strcmp(argv[a], "--extra")) gen_extra = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--state")) { state.at = (uint32_t)strtoul(argv[++a], &te, 10); state.file = te + 1; }
        else if (!strcmp(argv[a], "--load")) { back.at = (uint32_t)strtoul(argv[++a], &te, 10); back.file = te + 1; }
        else if (!strcmp(argv[a], "--reach")) { if (sscanf(argv[++a], "%dx%d", &reach_w, &reach_h) != 2) return 2; }
        else if (!strcmp(argv[a], "--mech")) mech = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--ram")) { ram_every = (uint32_t)strtoul(argv[++a], &te, 10); ram_dir = te + 1; if (!ram_every) return 2; }
        else if (!strcmp(argv[a], "--torso")) {               /* two sticks: FROM:KEY:LENGTH,... for the torso */
            const char *s = argv[++a];
            for (twin = true; s && *s && nto < 64; s = strchr(s, ','), s += s != NULL) {
                char *e;
                to[nto].from = (uint32_t)strtoul(s, &e, 10);
                to[nto].b = buttons(e + 1);
                e = strpbrk(e + 1, ":,");
                to[nto].to = to[nto].from + (e && *e == ':' ? (uint32_t)atoi(e + 1) : 6);
                nto++;
            }
        }
        else if (!strcmp(argv[a], "--zoom")) view_opt.zoom = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--trace")) { tfrom = (uint32_t)strtoul(argv[++a], &te, 10); tto = (uint32_t)strtoul(te + 1, &te, 10); tfile = te + 1; }
        else if (!strcmp(argv[a], "--dump")) { dat = (uint32_t)strtoul(argv[++a], &te, 10); dfile = te + 1; }
        else if (!strcmp(argv[a], "--input")) {
            const char *s = argv[++a];
            while (s && *s && nin < 1024) {
                char *e;
                in[nin].from = (uint32_t)strtoul(s, &e, 10);
                in[nin].b = buttons(e + 1);
                e = strpbrk(e + 1, ":,");
                in[nin].to = in[nin].from + (e && *e == ':' ? (uint32_t)atoi(e + 1) : 6);
                nin++;
                s = strchr(s, ',');
                if (s) s++;
            }
        } else return 2;
    }
    if (!(f = fopen(argv[1], "rb"))) { perror(argv[1]); return 1; }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    rewind(f);
    rom = malloc((size_t)n);
    if (!rom || fread(rom, 1, (size_t)n, f) != (size_t)n) return 1;
    fclose(f);
    if (!gen_init(rom, (size_t)n)) { fprintf(stderr, "not the cartridge this program was made from\n"); return 1; }
    if (wav && (fw = fopen(wav, "wb"))) fseek(fw, 44, SEEK_SET);
#ifdef SOUND_THREAD
    gen_sound_wait = true;
#endif
    t0 = clock();
    for (i = 0; i < frames; i++) {
        static int16_t s[4096];
        int k;
        const char *wrong = NULL;
        if (i == back.at) { back.at = ~0u; wrong = state_load(back.file, "test", GEN_LAYOUT, gen_state); i = gen_frame_no; }
        if (i == state.at) { state.at = ~0u; wrong = state_save(state.file, "test", GEN_LAYOUT, gen_state); }
        if (wrong) { fprintf(stderr, "state: %s\n", wrong); return 1; }
        sample_frame(i);
        gen_pad[0] = 0;
        for (k = 0; k < nin; k++) if (i >= in[k].from && i < in[k].to) gen_pad[0] |= in[k].b;
        for (k = 0; k < npoke; k++) if (poke[k].at == i) WW(poke[k].a, poke[k].v);
        for (k = 0; k < nhold; k++) if (i >= hold[k].at) WW(hold[k].a, hold[k].v);
        if (t.from && i >= t.from) tour_frame();
        if (tour.done) frames = i + 1;
        if (tour.w && i > t.from + 1500) gen_pad[0] &= (uint16_t)~(1u << 7);      /* Start would open the game's map screen */
        if (tfile && i == tfrom) { gen_trace = fopen(tfile, "w"); gen_interp_only = true; }
        if (tfile && i == tto) { fclose(gen_trace); gen_trace = NULL; gen_interp_only = false; }
        scene_mech(mech);
        if (reach_w) {
            SceneWhere w;
            if (scene_now(&w)) scene_reach(w.cam_x + 160 - reach_w / 2, w.cam_y + 112 - reach_h / 2, reach_w, reach_h);
        }
        gen_pad[1] = 0;
        if (scene_twin(twin)) {
            gen_pad[1] = gen_pad[0] & 15;
            gen_pad[0] &= (uint16_t)~15u;
            for (k = 0; k < nto; k++) if (i >= to[k].from && i < to[k].to) gen_pad[0] |= to[k].b;
        }
        if (reset_at && gen_frame_no == reset_at) gen_reset();
        gen_frame();
        if (getenv("TICKS") && gen_frame_no % 60 == 0) { static unsigned o; fprintf(stderr, "%u:%u ", gen_frame_no, scene_late - o); o = scene_late; }
        if (steps_dir) steps(gen_frame_no == steps_at ? steps_dir : NULL);
        if (dfile && gen_frame_no == dat && (f = fopen(dfile, "wb"))) {
            fwrite(g_ram, 1, 0x10000, f);
            fwrite(vdp_vram, 1, 0x10000, f);
            fwrite(vdp_cram, 2, 64, f);
            fwrite(vdp_vsram, 2, 64, f);
            fwrite(vdp_reg, 1, 32, f);
            fclose(f);
        }
        if (ram_dir && gen_frame_no % ram_every == 0) {
            char p[512];
            snprintf(p, sizeof p, "%s/%06u.ram", ram_dir, gen_frame_no);
            if ((f = fopen(p, "wb"))) { fwrite(g_ram, 1, 0x10000, f); fclose(f); }
        }
        while ((k = gen_audio(s, 2048)) > 0) { if (fw) fwrite(s, 4, (size_t)k, fw); total += (uint32_t)k; }
        if (shots && gen_frame_no % every == 0) shot(shots);
        if (hash && gen_frame_no % hash == 0) printf("%u %08x\n", gen_frame_no, gen_state_hash());
    }
    sample_end();
    {
        const uint32_t *m;
        int k, c = gen_misses(&m);
        double s = (double)(clock() - t0) / CLOCKS_PER_SEC;
        fprintf(stderr, "%u frames in %.2f s (%.0f a second), pc %06x, %d addresses interpreted\n", frames, s,
                frames / (s > 0 ? s : 1), M.pc, c);
        if (scene_ticks) fprintf(stderr, "%u ticks in time, %u frames without one\n", scene_ticks, scene_late);
        tour_report(stderr);
        if (view_count) fprintf(stderr, "%u views, %.2f ms each, %u with a message\n", view_count,
                                1000.0 * (double)view_time / CLOCKS_PER_SEC / view_count, view_message);
        if (same + anim + differ) fprintf(stderr, "scenes: %u equal to the game's picture, %u but for a step of an animation, %u not (%.0f pixels each), %.2f ms each\n", same, anim,
                                   differ, differ ? (double)off / differ : 0.0, 1000.0 * (double)scene_time / CLOCKS_PER_SEC / (same + anim + differ));
        if (misses && (f = fopen(misses, "w"))) { for (k = 0; k < c; k++) fprintf(f, "%06x\n", m[k]); fclose(f); }
    }
    if (fw) {
        uint32_t h[11] = {0x46464952, 36 + total * 4, 0x45564157, 0x20746d66, 16, 0x00020001, 53267, 53267 * 4,
                          0x00100004, 0x61746164, total * 4};
        rewind(fw);
        fwrite(h, 4, 11, fw);
        fclose(fw);
    }
    return 0;
}
