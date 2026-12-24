// SPDX-License-Identifier: GPL-3.0-or-later
/* shaders.h - the pictures' programs for the PS Vita's GPU, in Cg. What src/host/video.c does in one HLSL shader, made for a
 * GPU of 2011: the lines' beams are worked out in closed form instead of by samples, and the glow is a small picture.
 *
 * They are compiled once with the system's compiler (tools/build_vita.py --shaders, src/vita/shader_dev.c) into
 * src/vita/shaders/ *.gxp, which are built into the program: a player's console needs no compiler. */
#define CG_COMMON \
"float3 lin(float3 c) { return c * c * (0.3 * c + 0.7); }\n" \
"float3 enc(float3 c) { return pow(saturate(c), 0.4545); }\n" \
/* source pixels with edges one screen pixel wide, at any scale */ \
"float2 edge(float2 x, float2 scale) { float2 i = floor(x - 0.5); float2 f = x - 0.5 - i; return i + 0.5 + saturate((f - 0.5) * scale + 0.5); }\n" \
"float edge1(float x, float scale) { float i = floor(x - 0.5); float f = x - 0.5 - i; return i + 0.5 + saturate((f - 0.5) * scale + 0.5); }\n" \
/* src: the picture in game pixels, k: its pixels in one of these; dst: on the screen; inv: 1 / the texture's size;
 * org, cell: the texts in front, where on the picture and how large a pixel of theirs is (they have a clear border of 8) */ \
"uniform float2 src, dst, inv, org, cell; uniform float k, lines;\n" \
"uniform sampler2D T : TEXUNIT0; uniform sampler2D O : TEXUNIT1; uniform sampler2D G : TEXUNIT2;\n" \
"float2 over(float2 uv) { return (edge((uv * dst - org) / cell, max(cell, 1.0)) + 8) * float2(1.0 / 336.0, 1.0 / 256.0); }\n" \
"float3 px(float2 p, float2 uv) {\n" \
" float3 c = lin(tex2D(T, clamp(p * k, 0.5, src * k - 0.5) * inv).rgb);\n" \
" float4 v = tex2D(O, over(uv)); return lerp(c, lin(v.rgb), v.a);\n" \
"}\n"

static const char cg_vertex[] =
"void main(float4 at, out float4 pos : POSITION, out float2 uv : TEXCOORD0) { pos = float4(at.xy, 0.5, 1); uv = at.zw; }\n";

static const char cg_plain[] = CG_COMMON
"float4 main(float2 uv : TEXCOORD0) : COLOR {\n"
" float2 q = src * k;\n"
" float3 c = tex2D(T, clamp(edge(uv * q, max(dst / q, 1.0)), 0.5, q - 0.5) * inv).rgb;\n"
" float4 v = tex2D(O, over(uv)); return float4(lerp(c, v.rgb, v.a), 1);\n"
"}\n";

/* The CRT filter in two steps, for the screen has too many pixels for all of it at each. First the tube's rows: as wide as
 * on the screen, but only as high as there are lines, with the texts on them; the square root of the light is kept.
 * BARE: where there are no texts. What is the same for all pixels comes ready: at: dst / cell, to: 8 - org / cell; sharp: the edges' scale; ik: 1 / k. */
static const char cg_rows[] =
"uniform float2 src, inv, cell, at, to; uniform float k, ik, lines, sharp; uniform sampler2D T : TEXUNIT0; uniform sampler2D O : TEXUNIT1;\n"
"half3 lin(half3 c) { return c * c * (0.3h * c + 0.7h); }\n"
"half3 px(float2 p, float2 uv) {\n"
" half3 c = lin(tex2D(T, clamp(p, 0.5, src * k - 0.5) * inv).rgb);\n"
"#ifdef BARE\n"
" return c;\n"
"#else\n"
" float2 x = uv * at + to - 0.5, i = floor(x);\n"
" half4 v = tex2D(O, (i + 0.5 + saturate((x - i - 0.5) * cell + 0.5)) * float2(1.0 / 336.0, 1.0 / 256.0)); return lerp(c, lin(v.rgb), v.a);\n"
"#endif\n"
"}\n"
"half4 main(float2 uv : TEXCOORD0) : COLOR {\n"
" float2 p = uv * src * k; float x = p.x - 0.5, i = floor(x); p.x = i + 0.5 + saturate((x - i - 0.5) * sharp + 0.5);\n"
"#ifdef APART\n"
/* the tube's lines stay what they are when the picture shows more or less of the world; ik: a quarter of a line */
" half3 c = (px(p - float2(0, ik * src.y * k), uv - float2(0, ik)) + px(p + float2(0, ik * src.y * k), uv + float2(0, ik))) * 0.5h;\n"
"#else\n"
" half3 c = px(p, uv);\n"
"#endif\n"
" return half4(sqrt(c), 1);\n"
"}\n";

/* Then the screen. Each row is a beam, a bell curve whose width grows with its brightness. A screen pixel takes the beam's
 * mean over its own height: nearly the bell curve made wider by the pixel's own variance, height squared / 12.
 * inv: the part of the texture the rows take across, and 1 / its height; own: that variance. The tube's bulge is in the
 * grid it is drawn on (bulge() in video.c). */
#define CG_ROWS \
"uniform float2 src, dst, inv; uniform float lines, own;\n" \
"uniform sampler2D R : TEXUNIT0; uniform sampler2D G : TEXUNIT2;\n"

static const char cg_tube[] = CG_ROWS
"half3 beam(half3 s, half d) { half3 w = 0.16h * s + 0.22h; half3 r = rsqrt(w * w + (half)own); half3 e = d * r; return s * s * r * exp2(e * e * -0.7213h); }\n"
"half4 main(float2 uv : TEXCOORD0) : COLOR {\n"
" float y = uv.y * lines - 0.5, l = floor(y); half d = y - l; float2 a = float2(uv.x, l + 0.5) * inv;\n"
" half3 c = beam(tex2D(R, a).rgb, d) + beam(tex2D(R, a + float2(0, inv.y)).rgb, d - 1.0h);\n"
"#ifdef FULL\n"
/* the light around bright places, and in its alpha the darker corners; outside of the glass there is nothing */
" half4 g = tex2D(G, uv); c = (c * 0.4437h + g.rgb * g.rgb * 0.10h) * g.a;\n"
"#else\n"
" c *= 0.472h;\n"
"#endif\n"
/* c to the power of 1 / 2.2, near enough */
" half3 s = sqrt(saturate(c)); s = s * (1.2559h + s * ((-0.4964h) + s * 0.2447h));\n"
"#ifdef RIM\n"
" half2 b = saturate(min(uv, 1 - uv) * dst + 0.5); s *= b.x * b.y;\n"
"#endif\n"
" return half4(s, 1);\n"
"}\n";

/* the light around bright places, on a quarter of the screen's pixels each way: first across, every row, then down; its
 * square root is kept */
static const char cg_glow[] = CG_ROWS
"half3 lit(float2 p) { half3 s = tex2D(R, saturate(p) * inv).rgb; return s * s; }\n"
"half4 main(float2 uv : TEXCOORD0) : COLOR {\n"
"#ifdef DOWN\n"
" float2 o = float2(0, 1.6 / src.y);\n"
"#else\n"
" float2 o = float2(1.6 / src.x, 0);\n"
"#endif\n"
" half3 g = lit(uv) * 0.3444h + (lit(uv - o) + lit(uv + o)) * 0.2427h + (lit(uv - 2 * o) + lit(uv + 2 * o)) * 0.0849h;\n"
"#ifdef DOWN\n"
" float2 v = uv * (1 - uv); return half4(sqrt(g), pow(saturate(v.x * v.y * 60), 0.12));\n"
"#else\n"
" return half4(sqrt(g), 1);\n"
"#endif\n"
"}\n";

static const char cg_note[] =
"uniform sampler2D T : TEXUNIT0;\n"
"float4 main(float2 uv : TEXCOORD0) : COLOR { return tex2D(T, uv); }\n";

/* in the order of src/vita/video.c */
static const struct { const char *name, *text; int fragment; const char *macro[2]; } cg_program[] = {
    {"vertex", cg_vertex, 0, {0, 0}}, {"plain", cg_plain, 1, {0, 0}}, {"rows", cg_rows, 1, {0, 0}}, {"rows_apart", cg_rows, 1, {"APART", 0}},
    {"rows_bare", cg_rows, 1, {"BARE", 0}}, {"rows_apart_bare", cg_rows, 1, {"APART", "BARE"}},
    {"lines", cg_tube, 1, {0, 0}}, {"tube", cg_tube, 1, {"FULL", 0}}, {"tube_rim", cg_tube, 1, {"FULL", "RIM"}}, {"glow", cg_glow, 1, {0, 0}},
    {"glow_down", cg_glow, 1, {"DOWN", 0}}, {"note", cg_note, 1, {0, 0}}};
enum { CG_VERTEX, CG_PLAIN, CG_ROWS_, CG_ROWS_APART, CG_ROWS_BARE, CG_ROWS_APART_BARE, CG_LINES, CG_TUBE, CG_TUBE_RIM, CG_GLOW, CG_GLOW_DOWN, CG_NOTE, CG_COUNT };
