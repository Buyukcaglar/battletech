// SPDX-License-Identifier: GPL-3.0-or-later
/* video.c - the picture on the window, by Direct3D 11, with the CRT filter as a pixel shader.
 *
 * The filter works in linear light. A source line is a beam whose width grows with its brightness; each screen pixel
 * takes the beam's mean over its own height (several samples), so the lines stay even at any window size. */
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <initguid.h>
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_4.h>
#include <stdio.h>
#include <string.h>
#include "video.h"

#define TEX_W 4096
#define TEX_H 2048

static const char shader[] =
"cbuffer C : register(b0) { float2 src; float2 tex; float2 dst; float2 org; float crt; float k; float over; float lines; float4 note; float2 cell; };\n"
"Texture2D T : register(t0); Texture2D O : register(t1); Texture2D N : register(t2); SamplerState L : register(s0);\n"
"float4 vs(uint i : SV_VertexID) : SV_Position { return float4(i == 1 ? 3 : -1, i == 2 ? -3 : 1, 0, 1); }\n"
"float3 lin(float3 c) { return c * c * (0.3 * c + 0.7); }\n"
"float3 enc(float3 c) { return pow(saturate(c), 1 / 2.2); }\n"
/* source pixels with edges one screen pixel wide, at any scale */
"float edge(float x, float scale) { float i = floor(x - 0.5); float f = x - 0.5 - i; return i + 0.5 + saturate((f - 0.5) * scale + 0.5); }\n"
/* the picture: the world at p, in game pixels, already on its grid; the texts in front at q, on their own grid, which
 * is another one when the view is zoomed */
"float3 px(float2 p, float2 q) {\n"
" float3 c = lin(T.SampleLevel(L, clamp(p * k, 0.5, src * k - 0.5) / tex, 0).rgb);\n"
" if (over > 0) {\n"
"  float2 o = (q / src * dst - floor((dst - cell * float2(320, over)) / 2 + 0.01)) / cell, s = max(1, cell);\n"
"  if (all(o > 0) && o.x < 320 && o.y < over) { float4 v = O.SampleLevel(L, float2(edge(o.x, s.x), edge(o.y, s.y)) / float2(320, 240), 0); c = lerp(c, lin(v.rgb), v.a); }\n"
" }\n"
" return c;\n"
"}\n"
"float4 tube(float4 pos) {\n"
" float2 uv = (pos.xy - org) / dst;\n"
" float2 scale = dst / src;\n"
" if (crt > 1.5) { float2 c = uv * 2 - 1; c *= 1 + c.yx * c.yx * float2(0.020, 0.028); uv = c * 0.5 + 0.5; }\n"
" float2 b = saturate(min(uv, 1 - uv) * dst + 0.5);\n"
" float inside = b.x * b.y;\n"
" if (inside <= 0) return float4(0, 0, 0, 1);\n"
" float2 p = uv * src;\n"
" float2 fine = max(1, scale / k);\n"
" float x = edge(p.x * k, crt > 0.5 ? max(1, fine.x * 0.6) : fine.x) / k;\n"
" if (crt < 0.5) return float4(enc(px(float2(x, edge(p.y * k, fine.y) / k), p)) * inside, 1);\n"
/* the tube's lines stay what they are when the picture shows more or less of the world */
" float per = src.y / lines, ly = p.y / per, sy = dst.y / lines, apart = abs(per - 1) < 0.01 ? 0 : per * 0.25;\n"
" float3 sum = 0;\n"
" const int N = 6;\n"
" for (int s = 0; s < N; s++) {\n"
"  float y = ly + ((s + 0.5) / N - 0.5) / sy;\n"
"  float l0 = floor(y - 0.5) + 0.5;\n"
"  for (int k = 0; k < 2; k++) {\n"
"   float yl = l0 + k; float2 a = float2(x, yl * per - apart), b = float2(x, yl * per + apart);\n"
"   float3 c = (px(a, float2(p.x, a.y)) + px(b, float2(p.x, b.y))) / 2;\n"
"   float3 w = 0.22 + 0.16 * sqrt(c); float d = y - yl;\n"
"   sum += c * exp(-d * d / (2 * w * w)) * (0.4 / w);\n"
"  }\n"
" }\n"
" float3 c = sum / N * 1.18;\n"
" if (crt > 1.5) {\n"
"  float3 g = 0; float t = 0;\n"
"  for (int j = -2; j <= 2; j++) for (int i = -2; i <= 2; i++) { float w = exp(-(i * i + j * j) * 0.35); g += px(p + float2(i, j) * 1.6, p + float2(i, j) * 1.6) * w; t += w; }\n"
"  c = c * 0.94 + g / t * 0.10;\n"
"  float m = max(1, floor(dst.y / 720)); uint q = (uint)(pos.x / m) % 3;\n"
"  float3 a = q == 0 ? float3(1.36, 0.74, 0.74) : q == 1 ? float3(0.74, 1.36, 0.74) : float3(0.74, 0.74, 1.36);\n"
"  if (sy >= 3) c *= a;\n"
"  float2 v = uv * (1 - uv); c *= pow(saturate(v.x * v.y * 60), 0.12);\n"
" }\n"
" return float4(enc(c) * inside, 1);\n"
"}\n"
"float4 ps(float4 pos : SV_Position) : SV_Target {\n"
" float4 c = tube(pos); float2 p = pos.xy - note.xy;\n"
" if (all(p > 0) && all(p < note.zw)) { float4 v = N.Load(int3(p, 0)); c = float4(lerp(c.rgb, v.rgb, v.a), 1); }\n"
" return c;\n"
"}\n";

static ID3D11Device *dev;
static ID3D11DeviceContext *ctx;
static IDXGISwapChain1 *chain;
static ID3D11RenderTargetView *rtv;
static ID3D11Texture2D *tex, *over, *note;
static ID3D11ShaderResourceView *srv[3];
static int note_w, note_h;
static ID3D11Buffer *cb;
static ID3D11VertexShader *vs;
static ID3D11PixelShader *ps;
static ID3D11SamplerState *smp;
static int win_w, win_h, pic_k = 1, over_h;
static float pic_w, pic_h;
static bool pic_world;

static ID3DBlob *compile(const char *entry, const char *target)
{
    ID3DBlob *code = NULL, *err = NULL;
    if (FAILED(D3DCompile(shader, sizeof shader - 1, "video", NULL, NULL, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err)))
        fprintf(stderr, "shader: %s\n", err ? (const char *)ID3D10Blob_GetBufferPointer(err) : "?");
    return code;
}

static float lines = 224;                /* of the game's own picture */

static bool target(void)
{
    ID3D11Texture2D *back;
    if (FAILED(IDXGISwapChain1_GetBuffer(chain, 0, &IID_ID3D11Texture2D, (void **)&back))) return false;
    ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)back, NULL, &rtv);
    ID3D11Texture2D_Release(back);
    return rtv != NULL;
}

bool video_init(void *hwnd, int game_lines)
{
    static const D3D_DRIVER_TYPE kinds[] = {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP};
    IDXGIFactory2 *fac = NULL;
    IDXGIDevice *dxdev = NULL;
    IDXGIAdapter *adapter = NULL;
    DXGI_SWAP_CHAIN_DESC1 sd = {0};
    D3D11_TEXTURE2D_DESC td = {0};
    D3D11_BUFFER_DESC bd = {0};
    D3D11_SAMPLER_DESC ss = {0};
    ID3DBlob *a, *b;
    RECT r;
    int i;
    for (i = 0; i < 2 && !dev; i++)
        D3D11CreateDevice(NULL, kinds[i], NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &ctx);
    if (!dev) return false;
    /* The device's own factory: the swap chain belongs to that one, and only there can DXGI's Alt+Enter be switched off.
     * (On another factory the call succeeds without effect, and DXGI and the program both change the window.) */
    if (FAILED(ID3D11Device_QueryInterface(dev, &IID_IDXGIDevice, (void **)&dxdev))) return false;
    if (SUCCEEDED(IDXGIDevice_GetAdapter(dxdev, &adapter))) {
        IDXGIAdapter_GetParent(adapter, &IID_IDXGIFactory2, (void **)&fac);
        IDXGIAdapter_Release(adapter);
    }
    IDXGIDevice_Release(dxdev);
    if (!fac) return false;
    lines = (float)game_lines;
    GetClientRect(hwnd, &r);
    win_w = r.right;
    win_h = r.bottom;
    sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    if (FAILED(IDXGIFactory2_CreateSwapChainForHwnd(fac, (IUnknown *)dev, hwnd, &sd, NULL, NULL, &chain))) return false;
    IDXGIFactory2_MakeWindowAssociation(fac, hwnd, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
    IDXGIFactory2_Release(fac);
    td.Width = TEX_W;
    td.Height = TEX_H;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    ID3D11Device_CreateTexture2D(dev, &td, NULL, &tex);
    ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)tex, NULL, &srv[0]);
    td.Width = 320;
    td.Height = 240;
    ID3D11Device_CreateTexture2D(dev, &td, NULL, &over);
    ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)over, NULL, &srv[1]);
    td.Width = td.Height = VIDEO_NOTE;
    ID3D11Device_CreateTexture2D(dev, &td, NULL, &note);
    ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)note, NULL, &srv[2]);
    bd.ByteWidth = 80;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    ID3D11Device_CreateBuffer(dev, &bd, NULL, &cb);
    ss.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    ss.AddressU = ss.AddressV = ss.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    ID3D11Device_CreateSamplerState(dev, &ss, &smp);
    a = compile("vs", "vs_4_0");
    b = compile("ps", "ps_4_0");
    if (!a || !b) return false;
    ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(a), ID3D10Blob_GetBufferSize(a), NULL, &vs);
    ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &ps);
    ID3D10Blob_Release(a);
    ID3D10Blob_Release(b);
    return target() && tex && srv[0] && over && srv[1] && note && srv[2] && cb && smp && vs && ps;
}

void video_resize(int w, int h)
{
    if (!chain || w < 1 || h < 1 || (w == win_w && h == win_h)) return;
    win_w = w;
    win_h = h;
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, NULL, NULL);
    if (rtv) ID3D11RenderTargetView_Release(rtv);
    rtv = NULL;
    IDXGISwapChain1_ResizeBuffers(chain, 0, (UINT)w, (UINT)h, DXGI_FORMAT_UNKNOWN, 0);
    target();
}

void video_overlay(const uint32_t *px, int pitch, int h)
{
    D3D11_BOX b = {0, 0, 0, 320, (UINT)h, 1};
    over_h = px ? h : 0;
    if (px) ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)over, 0, &b, px, (UINT)pitch * 4, 0);
}

void video_note(const uint32_t *px, int w, int h)
{
    D3D11_BOX b = {0, 0, 0, (UINT)w, (UINT)h, 1};
    note_w = px ? w : 0;
    note_h = px ? h : 0;
    if (px) ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)note, 0, &b, px, (UINT)w * 4, 0);
}

void video_picture(const uint32_t *px, int pitch, int w, int h, int k, bool world)
{
    D3D11_BOX b = {0, 0, 0, (UINT)w, (UINT)h, 1};
    pic_w = (float)w / (float)k;
    pic_h = (float)h / (float)k;
    pic_k = k;
    pic_world = world;
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)tex, 0, &b, px, (UINT)pitch * 4, 0);
}

void video_draw(const VideoOptions *o, bool vsync)
{
    static const float black[4] = {0, 0, 0, 1};
    D3D11_VIEWPORT vp = {0, 0, (float)win_w, (float)win_h, 0, 1};
    float c[20] = {0}, h = (float)win_h, w, shape;
    if (!rtv || pic_w < 1) return;
    shape = !o->tv_shape ? pic_w / pic_h : pic_world ? pic_w / pic_h * ((4.0f / 3.0f) / (320.0f / lines)) : 4.0f / 3.0f;
    if (h * shape > (float)win_w) h = (float)win_w / shape;
    if (o->integer && h >= pic_h) h = (float)(int)(h / pic_h) * pic_h;
    w = h * shape;
    c[0] = pic_w;
    c[1] = pic_h;
    c[2] = TEX_W;
    c[3] = TEX_H;
    c[4] = w;
    c[5] = h;
    c[6] = (float)(int)(((float)win_w - w) / 2);
    c[7] = (float)(int)(((float)win_h - h) / 2);
    c[8] = (float)o->crt;
    c[9] = (float)pic_k;
    c[10] = (float)over_h;
    c[11] = pic_h;
    if (pic_world) for (c[11] = lines; c[11] * 1.5f < pic_h;) c[11] *= 2;
    c[12] = c[13] = (float)VIDEO_NOTE_AT(win_h);
    c[14] = (float)note_w;
    c[15] = (float)note_h;
    if (over_h) {                                            /* a text pixel on the window: whole lines, too, if wanted */
        float v = h / (float)over_h;
        if (o->integer && !o->crt && v >= 1) v = (float)(int)(v + 0.001f);
        c[16] = v * (w / pic_w) / (h / pic_h);
        c[17] = v;
        for (int i = 16; i < 18; i++) {                      /* 2.999 would blur, now more, now less, along a line */
            const float n = (float)(int)(c[i] + 0.5f);
            if (n >= 1 && c[i] > n * 0.99f && c[i] < n * 1.01f) c[i] = n;
        }
    }
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)cb, 0, NULL, c, 0, 0);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, NULL);
    ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, black);
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 3, srv);
    ID3D11DeviceContext_PSSetSamplers(ctx, 0, 1, &smp);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &cb);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
    if (vsync) IDXGISwapChain1_Present(chain, 1, 0);
}

bool video_save(const char *path)        /* called after video_draw without vsync: the drawn buffer, not yet shown */
{
    ID3D11Texture2D *back = NULL, *copy = NULL;
    D3D11_TEXTURE2D_DESC d;
    D3D11_MAPPED_SUBRESOURCE m;
    FILE *f;
    UINT x, y;
    if (FAILED(IDXGISwapChain1_GetBuffer(chain, 0, &IID_ID3D11Texture2D, (void **)&back))) return false;
    ID3D11Texture2D_GetDesc(back, &d);
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    d.MiscFlags = 0;
    ID3D11Device_CreateTexture2D(dev, &d, NULL, &copy);
    if (copy) ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)copy, (ID3D11Resource *)back);
    ID3D11Texture2D_Release(back);
    if (!copy || FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)copy, 0, D3D11_MAP_READ, 0, &m))) return false;
    if ((f = fopen(path, "wb"))) {
        fprintf(f, "P6 %u %u 255\n", d.Width, d.Height);
        for (y = 0; y < d.Height; y++)
            for (x = 0; x < d.Width; x++) {
                const uint8_t *p = (const uint8_t *)m.pData + y * m.RowPitch + x * 4;
                fputc(p[2], f); fputc(p[1], f); fputc(p[0], f);
            }
        fclose(f);
    }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)copy, 0);
    ID3D11Texture2D_Release(copy);
    return f != NULL;
}

void video_quit(void)
{
    if (ctx) ID3D11DeviceContext_ClearState(ctx);
    if (rtv) ID3D11RenderTargetView_Release(rtv);
    if (chain) IDXGISwapChain1_Release(chain);
    if (ctx) ID3D11DeviceContext_Release(ctx);
    if (dev) ID3D11Device_Release(dev);
}
