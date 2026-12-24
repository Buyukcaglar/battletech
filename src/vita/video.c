// SPDX-License-Identifier: GPL-3.0-or-later
/* video.c - src/host/video.h on the PS Vita: the picture by GXM on the whole screen, 960x544 pixels, with the CRT filter.
 *
 * The CPU draws the world straight into memory the GPU reads (video_buffer). There are four such pictures and three
 * for the display, so that neither ever waits for more than the display's own rhythm. */
#include <psp2/display.h>
#include <psp2/gxm.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/processmgr.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vita.h"
#include "video.h"
#include "shaders.h"

enum { W = VITA_W, H = VITA_H, STRIDE = 960, SHOWN = 3, PICS = 4, OVER_W = 336, OVER_H = 256, EDGE = 8, GLOW_W = 240, GLOW_H = 136, ROWS_H = 480, QUADS = 48, GRID = 16, OWN_W = 640, OWN_H = 480 };
#define ALIGN(v, a) (((v) + (a) - 1) & ~((unsigned)(a) - 1))

typedef struct { const unsigned char *data; unsigned size; } Gxp;
extern const Gxp gxp_built_in[];                    /* tools/build_vita.py makes it from src/vita/shaders */

static SceGxmContext *ctx;
static SceGxmShaderPatcher *patcher;
static SceGxmRenderTarget *screen_target, *glow_target, *across_target, *rows_target;
static SceGxmColorSurface screen_surface[SHOWN], glow_surface, across_surface, rows_surface;
static SceGxmSyncObject *screen_sync[SHOWN];
static void *screen_mem[SHOWN];
static int back, front;
static SceGxmDepthStencilSurface no_depth;
static SceGxmVertexProgram *vertex;
static SceGxmFragmentProgram *frag[CG_COUNT];
static struct { const SceGxmProgramParameter *src, *dst, *inv, *org, *cell, *k, *lines, *own, *at, *to, *ik, *sharp; } uni[CG_COUNT];
static SceGxmTexture tex[PICS], over_tex[PICS], glow_tex, across_tex, rows_tex, note_tex[2], black_tex;
static SceGxmTexture world_tex[PICS], *shown_tex = &tex[0];
static uint8_t *world_mem[PICS];                    /* the world as colour numbers */
static uint32_t *palette[PICS], *pic_mem[PICS], *over_mem[PICS], *note_mem[2];
static float (*quad)[4][4];
static int quad_n, pic_now, over_now, note_now;
static uint16_t *index4, *grid_index;
static float (*grid)[(GRID + 1) * (GRID + 1)][4];       /* one for each picture in work */
static int grid_n;

static int pic_k = 1, over_h, over_y0, over_y1, note_w, note_h;
static float pic_w, pic_h, lines = 224;
static bool pic_world, over_clear[PICS];

/* ---- memory */
static void *gpu_mem(SceKernelMemBlockType type, unsigned size, SceGxmMemoryAttribFlags how)
{
    void *p = NULL;
    SceUID id;
    size = ALIGN(size, type == SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW ? 256 * 1024 : 4096);
    id = sceKernelAllocMemBlock("video", type, size, NULL);
    if (id < 0 || sceKernelGetMemBlockBase(id, &p) < 0 || sceGxmMapMemory(p, size, how) < 0) { vita_log("video: no memory, %u bytes", size); return NULL; }
    return p;
}
#define RAM(size) gpu_mem(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, size, SCE_GXM_MEMORY_ATTRIB_READ)
#define VRAM(size) gpu_mem(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, size, SCE_GXM_MEMORY_ATTRIB_RW)

static void *usse_mem(unsigned size, unsigned *offset, bool fragment)
{
    void *p = NULL;
    SceUID id;
    size = ALIGN(size, 4096);
    id = sceKernelAllocMemBlock("shaders", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, size, NULL);
    if (id < 0 || sceKernelGetMemBlockBase(id, &p) < 0) return NULL;
    if ((fragment ? sceGxmMapFragmentUsseMemory(p, size, offset) : sceGxmMapVertexUsseMemory(p, size, offset)) < 0) return NULL;
    return p;
}

/* ---- the display takes a picture at the next blank */
typedef struct { void *mem; } Show;
static void on_show(const void *data)
{
    const Show *s = data;
    SceDisplayFrameBuf f;
    memset(&f, 0, sizeof f);
    f.size = sizeof f;
    f.base = s->mem;
    f.pitch = STRIDE;
    f.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
    f.width = W;
    f.height = H;
    sceDisplaySetFrameBuf(&f, SCE_DISPLAY_SETBUF_NEXTFRAME);
    sceDisplayWaitSetFrameBuf();
}

static void *host_alloc(void *u, SceSize n) { (void)u; return malloc(n); }
static void host_free(void *u, void *p) { (void)u; free(p); }

static bool programs(void)
{
    SceGxmShaderPatcherId id[CG_COUNT];
    const SceGxmProgram *p[CG_COUNT];
    const SceGxmProgramParameter *at;
    SceGxmVertexAttribute a;
    SceGxmVertexStream s;
    static const SceGxmBlendInfo mix = {SCE_GXM_COLOR_MASK_ALL, SCE_GXM_BLEND_FUNC_ADD, SCE_GXM_BLEND_FUNC_ADD, SCE_GXM_BLEND_FACTOR_SRC_ALPHA,
                                        SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_ZERO};
    int i;
    for (i = 0; i < CG_COUNT; i++) {
#ifdef SHADER_DEV
        p[i] = shader_compile(i);
#else
        p[i] = (const SceGxmProgram *)gxp_built_in[i].data;
#endif
        if (!p[i] || sceGxmProgramCheck(p[i]) < 0 || sceGxmShaderPatcherRegisterProgram(patcher, p[i], &id[i]) < 0) { vita_log("video: program %s is no good", cg_program[i].name); return false; }
    }
    at = sceGxmProgramFindParameterByName(p[CG_VERTEX], "at");
    if (!at) return false;
    memset(&a, 0, sizeof a);
    a.format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
    a.componentCount = 4;
    a.regIndex = (uint16_t)sceGxmProgramParameterGetResourceIndex(at);
    s.stride = 16;
    s.indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
    if (sceGxmShaderPatcherCreateVertexProgram(patcher, id[CG_VERTEX], &a, 1, &s, 1, &vertex) < 0) return false;
    for (i = 1; i < CG_COUNT; i++) {
        if (sceGxmShaderPatcherCreateFragmentProgram(patcher, id[i], SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE,
                                                     i == CG_NOTE ? &mix : NULL, p[CG_VERTEX], &frag[i]) < 0) { vita_log("video: program %s was not made", cg_program[i].name); return false; }
#define FIND(n) uni[i].n = sceGxmProgramFindParameterByName(p[i], #n)
        FIND(src); FIND(dst); FIND(inv); FIND(org); FIND(cell); FIND(k); FIND(lines); FIND(own); FIND(at); FIND(to); FIND(ik); FIND(sharp);
    }
    return true;
}

static void linear(SceGxmTexture *t, const void *mem, SceGxmTextureFormat f, int w, int h)
{
    sceGxmTextureInitLinear(t, mem, f, (unsigned)w, (unsigned)h, 0);
    sceGxmTextureSetMinFilter(t, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetMagFilter(t, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetUAddrMode(t, SCE_GXM_TEXTURE_ADDR_CLAMP);
    sceGxmTextureSetVAddrMode(t, SCE_GXM_TEXTURE_ADDR_CLAMP);
}

static bool target(SceGxmRenderTarget **t, int w, int h)
{
    SceGxmRenderTargetParams rp;
    memset(&rp, 0, sizeof rp);
    rp.width = (uint16_t)w;
    rp.height = (uint16_t)h;
    rp.scenesPerFrame = 1;
    rp.multisampleMode = SCE_GXM_MULTISAMPLE_NONE;
    rp.driverMemBlock = -1;
    return sceGxmCreateRenderTarget(&rp, t) >= 0;
}

bool video_init(void *hwnd, int game_lines)
{
    SceGxmInitializeParams ip;
    SceGxmContextParams cp;
    SceGxmShaderPatcherParams pp;
    unsigned fo, vo, uo;
    void *glow, *across, *rows;
    int i;
    (void)hwnd;
    lines = (float)game_lines;
    memset(&ip, 0, sizeof ip);
    ip.displayQueueMaxPendingCount = SHOWN - 1;
    ip.displayQueueCallback = on_show;
    ip.displayQueueCallbackDataSize = sizeof(Show);
    ip.parameterBufferSize = 1024 * 1024;
    if (sceGxmInitialize(&ip) < 0) { vita_log("video: GXM does not start"); return false; }
    memset(&cp, 0, sizeof cp);
    cp.hostMemSize = SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE;
    cp.hostMem = malloc(cp.hostMemSize);
    cp.vdmRingBufferMemSize = SCE_GXM_DEFAULT_VDM_RING_BUFFER_SIZE;
    cp.vdmRingBufferMem = RAM(cp.vdmRingBufferMemSize);
    cp.vertexRingBufferMemSize = SCE_GXM_DEFAULT_VERTEX_RING_BUFFER_SIZE;
    cp.vertexRingBufferMem = RAM(cp.vertexRingBufferMemSize);
    cp.fragmentRingBufferMemSize = SCE_GXM_DEFAULT_FRAGMENT_RING_BUFFER_SIZE;
    cp.fragmentRingBufferMem = RAM(cp.fragmentRingBufferMemSize);
    cp.fragmentUsseRingBufferMemSize = SCE_GXM_DEFAULT_FRAGMENT_USSE_RING_BUFFER_SIZE;
    cp.fragmentUsseRingBufferMem = usse_mem(cp.fragmentUsseRingBufferMemSize, &fo, true);
    cp.fragmentUsseRingBufferOffset = fo;
    if (sceGxmCreateContext(&cp, &ctx) < 0) { vita_log("video: no context"); ctx = NULL; return false; }
    for (i = 0; i < SHOWN; i++) {
        if (!(screen_mem[i] = VRAM(STRIDE * H * 4))) return false;
        memset(screen_mem[i], 0, STRIDE * H * 4);
        sceGxmColorSurfaceInit(&screen_surface[i], SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                               SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, W, H, STRIDE, screen_mem[i]);
        sceGxmSyncObjectCreate(&screen_sync[i]);
    }
    if (!(glow = VRAM(256 * GLOW_H * 4))) return false;
    sceGxmColorSurfaceInit(&glow_surface, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                           SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, GLOW_W, GLOW_H, GLOW_W, glow);
    linear(&glow_tex, glow, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, GLOW_W, GLOW_H);
    if (!(rows = VRAM(W * ROWS_H * 4)) || !(across = VRAM(GLOW_W * ROWS_H * 4))) return false;
    sceGxmColorSurfaceInit(&across_surface, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                           SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, GLOW_W, ROWS_H, GLOW_W, across);
    linear(&across_tex, across, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, GLOW_W, ROWS_H);
    sceGxmColorSurfaceInit(&rows_surface, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                           SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, W, ROWS_H, W, rows);
    linear(&rows_tex, rows, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, W, ROWS_H);
    sceGxmDepthStencilSurfaceInitDisabled(&no_depth);
    if (!target(&screen_target, W, H) || !target(&glow_target, GLOW_W, GLOW_H) || !target(&rows_target, W, ROWS_H) || !target(&across_target, GLOW_W, ROWS_H)) { vita_log("video: no targets"); return false; }
    for (i = 0; i < PICS; i++) {
        if (!(world_mem[i] = RAM(VIEW_BUF_W * VIEW_BUF_H)) || !(palette[i] = RAM(1024)) || !(pic_mem[i] = RAM(OWN_W * OWN_H * 4)) || !(over_mem[i] = RAM(OVER_W * OVER_H * 4))) return false;
        memset(over_mem[i], 0, OVER_W * OVER_H * 4);
        over_clear[i] = true;
        linear(&tex[i], pic_mem[i], SCE_GXM_TEXTURE_FORMAT_A8R8G8B8, OWN_W, OWN_H);
        linear(&world_tex[i], world_mem[i], SCE_GXM_TEXTURE_FORMAT_P8_ARGB, VIEW_BUF_W, VIEW_BUF_H);
        sceGxmTextureSetPalette(&world_tex[i], palette[i]);
        linear(&over_tex[i], over_mem[i], SCE_GXM_TEXTURE_FORMAT_A8R8G8B8, OVER_W, OVER_H);
    }
    for (i = 0; i < 2; i++) if (!(note_mem[i] = RAM(W * H * 4))) return false;
    {
        uint32_t *black = RAM(8 * 8 * 4);
        if (!black) return false;
        for (i = 0; i < 64; i++) black[i] = 0xff000000u;
        linear(&black_tex, black, SCE_GXM_TEXTURE_FORMAT_A8R8G8B8, 8, 8);
    }
    quad = RAM(sizeof *quad * QUADS);
    index4 = RAM(8);
    grid = RAM(sizeof *grid * (SHOWN + 1));
    grid_index = RAM(GRID * GRID * 12);
    if (!quad || !index4 || !grid || !grid_index) return false;
    for (int rim = 0, n = 0; rim < 2; rim++) for (i = 0; i < GRID * GRID; i++) {      /* the inner cells first */
        const int cx = i % GRID, cy = i / GRID;
        if ((!cx || !cy || cx == GRID - 1 || cy == GRID - 1) != rim) continue;
        const int a = i / GRID * (GRID + 1) + i % GRID, b = a + GRID + 1, t[6] = {a, a + 1, b, a + 1, b + 1, b};
        for (int j = 0; j < 6; j++) grid_index[n++] = (uint16_t)t[j];
    }
    for (i = 0; i < 4; i++) index4[i] = (uint16_t)i;
    memset(&pp, 0, sizeof pp);
    pp.hostAllocCallback = host_alloc;
    pp.hostFreeCallback = host_free;
    pp.bufferMemSize = pp.vertexUsseMemSize = pp.fragmentUsseMemSize = 64 * 1024;
    pp.bufferMem = gpu_mem(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, pp.bufferMemSize, SCE_GXM_MEMORY_ATTRIB_RW);
    pp.vertexUsseMem = usse_mem(pp.vertexUsseMemSize, &vo, false);
    pp.vertexUsseOffset = vo;
    pp.fragmentUsseMem = usse_mem(pp.fragmentUsseMemSize, &uo, true);
    pp.fragmentUsseOffset = uo;
    if (sceGxmShaderPatcherCreate(&pp, &patcher) < 0) { vita_log("video: no shader patcher"); return false; }
    return programs();
}

void video_resize(int w, int h) { (void)w; (void)h; }                    /* the screen is what it is */

/* The next picture's memory: the GPU has at most two older ones in work, and the display's queue holds the CPU back. */
uint8_t *video_buffer(void) { return world_mem[(pic_now + 1) % PICS]; }

static void size(int w, int h, int k, bool world)
{
    pic_w = (float)w / (float)k;
    pic_h = (float)h / (float)k;
    pic_k = k;
    pic_world = world;
}

void video_world(const uint32_t *colors, int w, int h, int k)
{
    pic_now = (pic_now + 1) % PICS;
    memcpy(palette[pic_now], colors, 256 * 4);
    shown_tex = &world_tex[pic_now];
    size(w, h, k, true);
}

void video_picture(const uint32_t *px, int pitch, int w, int h, int k, bool world)
{
    int y;
    pic_now = (pic_now + 1) % PICS;
    shown_tex = &tex[pic_now];
    for (y = 0; y < h && y < OWN_H; y++) memcpy(pic_mem[pic_now] + y * OWN_W, px + y * pitch, (size_t)(w < OWN_W ? w : OWN_W) * 4);
    size(w, h, k, world);
}

static bool any(const uint32_t *p) { uint32_t a = 0; int i; for (i = 0; i < 320; i++) a |= p[i]; return a != 0; }
void video_overlay(const uint32_t *px, int pitch, int h)
{
    uint32_t *to;
    int y;
    if (h > OVER_H - 2 * EDGE) h = OVER_H - 2 * EDGE;
    over_h = px ? h : 0;
    over_now = (over_now + 1) % PICS;
    over_y0 = over_y1 = 0;                                  /* the lines with anything on them */
    if (px) {
        for (y = 0; y < h && !any(px + y * pitch); y++) {}
        over_y0 = y;
        for (y = h; y > over_y0 && !any(px + (y - 1) * pitch); y--) {}
        over_y1 = y;
    }
    to = over_mem[over_now] + EDGE * OVER_W + EDGE;
    if (px) {
        for (y = 0; y < h; y++) memcpy(to + y * OVER_W, px + y * pitch, 320 * 4);
        for (; y < OVER_H - 2 * EDGE; y++) memset(to + y * OVER_W, 0, 320 * 4);
        over_clear[over_now] = false;
    } else if (!over_clear[over_now]) { memset(over_mem[over_now], 0, OVER_W * OVER_H * 4); over_clear[over_now] = true; }
}

void video_note(const uint32_t *px, int w, int h)
{
    int y;
    note_w = px ? w : 0;
    note_h = px ? h : 0;
    if (!px) return;
    if (note_w > W) note_w = W;
    if (note_h > H) note_h = H;
    note_now ^= 1;                                          /* the other one may still be on its way; nobody types faster */
    if (ctx) sceGxmFinish(ctx);
    for (y = 0; y < note_h; y++) memcpy(note_mem[note_now] + y * W, px + y * w, (size_t)note_w * 4);
    linear(&note_tex[note_now], note_mem[note_now], SCE_GXM_TEXTURE_FORMAT_A8R8G8B8, W, H);
}

/* a rectangle of a target of w x h pixels, and the part of the picture on it: 0 to u, v0 to v */
static void part(float x0, float y0, float x1, float y1, float w, float h, float u, float v0, float v)
{
    float (*q)[4] = quad[quad_n++ % QUADS];
    int i;
    for (i = 0; i < 4; i++) {
        const float x = i & 1 ? x1 : x0, y = i & 2 ? y1 : y0;
        q[i][0] = x / w * 2 - 1; q[i][1] = 1 - y / h * 2;
        q[i][2] = i & 1 ? u : 0; q[i][3] = i & 2 ? v : v0;
    }
    sceGxmSetVertexStream(ctx, 0, q);
    sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, index4, 4);
}

static void rectangle(float x0, float y0, float x1, float y1, float w, float h, float u, float v) { part(x0, y0, x1, y1, w, h, u, 0, v); }

/* the same for the tube: its glass bulges; the cells at the rim have a program of their own */
typedef struct { float src[2], dst[2], inv[2], org[2], cell[2], k, lines, own, at[2], to[2], ik, sharp; } Uniforms;
static void use(int program, const Uniforms *u);
static void bulge(const Uniforms *r, float x0, float y0, float x1, float y1, float w, float h)
{
    float (*q)[4] = grid[grid_n++ % (SHOWN + 1)];
    int i, j;
    for (j = 0; j <= GRID; j++) for (i = 0; i <= GRID; i++, q++) {
        const float u = (float)i / GRID * 2 - 1, v = (float)j / GRID * 2 - 1;
        (*q)[0] = (x0 + (x1 - x0) * (float)i / GRID) / w * 2 - 1; (*q)[1] = 1 - (y0 + (y1 - y0) * (float)j / GRID) / h * 2;
        (*q)[2] = u * (1 + v * v * 0.020f) * 0.5f + 0.5f; (*q)[3] = v * (1 + u * u * 0.028f) * 0.5f + 0.5f;
    }
    sceGxmSetVertexStream(ctx, 0, grid[(grid_n - 1) % (SHOWN + 1)]);
    sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, grid_index, (GRID - 2) * (GRID - 2) * 6);
    use(CG_TUBE_RIM, r);
    sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, grid_index + (GRID - 2) * (GRID - 2) * 6, (GRID * GRID - (GRID - 2) * (GRID - 2)) * 6);
}

static void state(void)
{
    sceGxmSetCullMode(ctx, SCE_GXM_CULL_NONE);
    sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
    sceGxmSetVertexProgram(ctx, vertex);
}

static void use(int program, const Uniforms *u)
{
    void *b;
    sceGxmSetFragmentProgram(ctx, frag[program]);
    if (!u || sceGxmReserveFragmentDefaultUniformBuffer(ctx, &b) < 0) return;
#define SET(n, count, from) if (uni[program].n) sceGxmSetUniformDataF(b, uni[program].n, 0, count, from)
    SET(src, 2, u->src); SET(dst, 2, u->dst); SET(inv, 2, u->inv); SET(org, 2, u->org); SET(cell, 2, u->cell); SET(k, 1, &u->k); SET(lines, 1, &u->lines); SET(own, 1, &u->own);
    SET(at, 2, u->at); SET(to, 2, u->to); SET(ik, 1, &u->ik); SET(sharp, 1, &u->sharp);
}

void video_draw(const VideoOptions *o, bool vsync)
{
    static const float win_w = W, win_h = H;
    Uniforms u;
    Show show;
    float h = win_h, w = 0, shape, x = 0, y = 0;
    int program = CG_PLAIN, i;
    if (!ctx) return;
    memset(&u, 0, sizeof u);
    if (pic_w >= 1) {                                       /* as in src/host/video.c */
        shape = !o->tv_shape ? pic_w / pic_h : pic_world ? pic_w / pic_h * ((4.0f / 3.0f) / (320.0f / lines)) : 4.0f / 3.0f;
        if (h * shape > win_w) h = win_w / shape;
        if (o->integer && h >= pic_h) h = (float)(int)(h / pic_h) * pic_h;
        w = h * shape;
        x = (float)(int)((win_w - w) / 2);
        y = (float)(int)((win_h - h) / 2);
        u.src[0] = pic_w; u.src[1] = pic_h;
        u.dst[0] = w; u.dst[1] = h;
        u.inv[0] = 1.0f / (float)sceGxmTextureGetWidth(shown_tex); u.inv[1] = 1.0f / (float)sceGxmTextureGetHeight(shown_tex);
        u.k = (float)pic_k;
        u.lines = pic_h;
        if (pic_world) for (u.lines = lines; u.lines * 1.5f < pic_h && u.lines * 2 <= ROWS_H;) u.lines *= 2;
        u.cell[0] = u.cell[1] = 1;
        if (over_h) {                                       /* a text pixel on the screen: whole lines, too, if wanted */
            float v = h / (float)over_h;
            if (o->integer && !o->crt && v >= 1) v = (float)(int)(v + 0.001f);
            u.cell[0] = v * (w / pic_w) / (h / pic_h);
            u.cell[1] = v;
            for (i = 0; i < 2; i++) {                       /* 2.999 would blur, now more, now less, along a line */
                const float n = (float)(int)(u.cell[i] + 0.5f);
                if (n >= 1 && u.cell[i] > n * 0.99f && u.cell[i] < n * 1.01f) u.cell[i] = n;
            }
            u.org[0] = (float)(int)((w - u.cell[0] * 320) / 2 + 0.01f);
            u.org[1] = (float)(int)((h - u.cell[1] * (float)over_h) / 2 + 0.01f);
        }
        if (o->crt != CRT_OFF) {
            const float per = pic_h / u.lines, sy = h / u.lines;
            const bool apart = per < 0.99f || per > 1.01f;
            const float more = 1 + 1 / u.lines;             /* a row more, the last one again */
            Uniforms r = u;
            program = o->crt == CRT_TUBE ? CG_TUBE : CG_LINES;
            r.sharp = w / (pic_w * u.k) * 0.6f;
            if (r.sharp < 1) r.sharp = 1;
            r.ik = 0.25f / u.lines;
            for (i = 0; i < 2; i++) { r.at[i] = u.dst[i] / u.cell[i]; r.to[i] = 8 - u.org[i] / u.cell[i]; if (r.cell[i] < 1) r.cell[i] = 1; }
            sceGxmBeginScene(ctx, 0, rows_target, NULL, NULL, NULL, &rows_surface, &no_depth);
            state();
            {                                               /* the texts take time, so only the rows that have some look for them */
                const float all = u.lines * more, f = u.lines / h;
                float y0 = over_h && over_y1 > over_y0 ? (float)(int)((u.org[1] + u.cell[1] * (float)over_y0) * f) - 2 : 0;
                float y1 = over_h && over_y1 > over_y0 ? (float)(int)((u.org[1] + u.cell[1] * (float)over_y1) * f) + 3 : 0;
                if (y0 < 0) y0 = 0;
                if (y1 > all) y1 = all;
                use(apart ? CG_ROWS_APART_BARE : CG_ROWS_BARE, &r);
                sceGxmSetFragmentTexture(ctx, 0, shown_tex);
                if (y0 > 0) part(0, 0, w, y0, W, ROWS_H, 1, 0, y0 / u.lines);
                if (y1 < all) part(0, y1, w, all, W, ROWS_H, 1, y1 / u.lines, more);
                if (y1 > y0) {
                    use(apart ? CG_ROWS_APART : CG_ROWS_, &r);
                    sceGxmSetFragmentTexture(ctx, 0, shown_tex);
                    sceGxmSetFragmentTexture(ctx, 1, &over_tex[over_now]);
                    part(0, y0, w, y1, W, ROWS_H, 1, y0 / u.lines, y1 / u.lines);
                }
            }
            sceGxmEndScene(ctx, NULL, NULL);
            u.inv[0] = w / W; u.inv[1] = 1.0f / ROWS_H;     /* from here on the picture is the rows */
            u.own = 1 / (12 * sy * sy);
        }
    }
    if (pic_w >= 1 && o->crt == CRT_TUBE) {
        Uniforms d = u;
        d.inv[1] = u.lines / ROWS_H;
        sceGxmBeginScene(ctx, 0, across_target, NULL, NULL, NULL, &across_surface, &no_depth);
        state();
        use(CG_GLOW, &d);
        sceGxmSetFragmentTexture(ctx, 0, &rows_tex);
        rectangle(0, 0, GLOW_W, u.lines, GLOW_W, ROWS_H, 1, 1);
        sceGxmEndScene(ctx, NULL, NULL);
        d.inv[0] = 1;
        sceGxmBeginScene(ctx, 0, glow_target, NULL, NULL, NULL, &glow_surface, &no_depth);
        state();
        use(CG_GLOW_DOWN, &d);
        sceGxmSetFragmentTexture(ctx, 0, &across_tex);
        rectangle(0, 0, GLOW_W, GLOW_H, GLOW_W, GLOW_H, 1, 1);
        sceGxmEndScene(ctx, NULL, NULL);
    }
    sceGxmBeginScene(ctx, 0, screen_target, NULL, NULL, screen_sync[back], &screen_surface[back], &no_depth);
    state();
    if (pic_w < 1 || w < win_w || h < win_h) {              /* a scene does not begin with what was there */
        use(CG_NOTE, NULL);
        sceGxmSetFragmentTexture(ctx, 0, &black_tex);
        rectangle(0, 0, win_w, win_h, win_w, win_h, 1, 1);
    }
    if (pic_w >= 1) {
        use(program, &u);
        sceGxmSetFragmentTexture(ctx, 0, program == CG_PLAIN ? shown_tex : &rows_tex);
        sceGxmSetFragmentTexture(ctx, 1, &over_tex[over_now]);
        sceGxmSetFragmentTexture(ctx, 2, &glow_tex);
        if (program == CG_TUBE) bulge(&u, x, y, x + w, y + h, win_w, win_h);
        else rectangle(x, y, x + w, y + h, win_w, win_h, 1, 1);
    }
    if (note_w) {
        const float at = (float)VIDEO_NOTE_AT(H);
        use(CG_NOTE, NULL);
        sceGxmSetFragmentTexture(ctx, 0, &note_tex[note_now]);
        rectangle(at, at, at + (float)note_w, at + (float)note_h, win_w, win_h, (float)note_w / W, (float)note_h / H);
    }
    sceGxmEndScene(ctx, NULL, NULL);
    if (!vsync) return;
    sceGxmPadHeartbeat(&screen_surface[back], screen_sync[back]);
    show.mem = screen_mem[back];
    sceGxmDisplayQueueAddEntry(screen_sync[front], screen_sync[back], &show);
    front = back;
    back = (back + 1) % SHOWN;
}

bool video_save(const char *path)                           /* called after video_draw without vsync: the drawn buffer, not yet shown */
{
    static uint8_t row[W * 3];
    FILE *f;
    int x, y;
    sceGxmFinish(ctx);
    if (!(f = fopen(path, "wb"))) return false;
    fprintf(f, "P6 %d %d 255\n", W, H);
    for (y = 0; y < H; y++) {
        const uint32_t *p = (const uint32_t *)screen_mem[back] + y * STRIDE;
        for (x = 0; x < W; x++) { row[x * 3] = (uint8_t)p[x]; row[x * 3 + 1] = (uint8_t)(p[x] >> 8); row[x * 3 + 2] = (uint8_t)(p[x] >> 16); }
        fwrite(row, 1, sizeof row, f);
    }
    return fclose(f) == 0;
}

void video_quit(void)
{
    if (!ctx) return;
    sceGxmFinish(ctx);
    sceGxmDisplayQueueFinish();
}
