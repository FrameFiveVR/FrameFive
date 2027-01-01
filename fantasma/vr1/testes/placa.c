/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
 * A placa de mentira: os mesmos programas (gpu/compose.c do Ghost VR e nexo/gpu_yuv.c) rodando no processador,
 * lendo e gravando a memoria pelos descritores de verdade que o agente montou. Compilado com clang, sem biblioteca. */
#include "../ghost/ps4/gpu/compose.c"
#include "../nexo/gpu_yuv.c"
typedef unsigned char u8_;
static u8_ *base(const unsigned *t) { return (u8_ *)(((unsigned long)t[0] | (unsigned long)(t[1] & 0xff) << 32) << 8); }
int ruim;                                       /* leituras fora da imagem */
static float4 texel(int8 t8, int x, int y)
{
    const unsigned *t = (const unsigned *)&t8, w = (t[2] & 0x3fff) + 1, h = (t[2] >> 14 & 0x3fff) + 1, p = (t[4] >> 13 & 0x3fff) + 1;
    const unsigned f = t[1] >> 20 & 0x3f;
    x = x < 0 ? 0 : x >= (int)w ? (int)w - 1 : x, y = y < 0 ? 0 : y >= (int)h ? (int)h - 1 : y;
    const unsigned v = ((unsigned *)base(t))[(unsigned long)y * p + x];
    if (f == 9)
        return (float4){(v & 1023) / 1023.f, (v >> 10 & 1023) / 1023.f, (v >> 20 & 1023) / 1023.f, 1};
    return (float4){(v & 255) / 255.f, (v >> 8 & 255) / 255.f, (v >> 16 & 255) / 255.f, (v >> 24) / 255.f};
}
static void fora(int8 t8, int x, int y)
{
    const unsigned *t = (const unsigned *)&t8;
    if (x < 0 || y < 0 || x > (int)(t[2] & 0x3fff) || y > (int)(t[2] >> 14 & 0x3fff)) __atomic_fetch_add(&ruim, 1, 0);
}
float4 LOAD_host(int8 t, int x, int y) { fora(t, x, y); return texel(t, x, y); }
float LOAD1_host(int8 t8, int x) { const unsigned *t = (const unsigned *)&t8; if (x < 0 || x > (int)(t[2] & 0x3fff)) { ruim++; return 0; } return ((float *)base(t))[x]; }
float4 SAMPLE_host(int8 t8, int4 s, float u, float v)
{
    (void)s;
    const unsigned *t = (const unsigned *)&t8;
    const float x = u * ((t[2] & 0x3fff) + 1) - .5f, y = v * ((t[2] >> 14 & 0x3fff) + 1) - .5f;
    const int a = (int)floorf(x), b = (int)floorf(y);
    const float fx = x - a, fy = y - b;
    return (texel(t8, a, b) * (1 - fx) + texel(t8, a + 1, b) * fx) * (1 - fy) + (texel(t8, a, b + 1) * (1 - fx) + texel(t8, a + 1, b + 1) * fx) * fy;
}
void STORE_host(float4 c, int8 t8, int x, int y)
{
    const unsigned *t = (const unsigned *)&t8;
    unsigned v = 0;
    fora(t8, x, y);
    for (int i = 0; i < 3; i++)
        v |= (unsigned)((c[i] < 0 ? 0 : c[i] > 1 ? 1 : c[i]) * 1023.f + .5f) << 10 * i;
    ((unsigned *)base(t))[(unsigned long)y * ((t[4] >> 13 & 0x3fff) + 1) + x] = v | 3u << 30;
}
static _Thread_local u8_ *s_out;
static _Thread_local unsigned s_tam;
f4 pc_ler(i8v t, int x, int y) { return (f4)LOAD_host((int8)t, x, y); }
void pc_por(unsigned v, int onde) { if ((unsigned)onde >= s_tam) ruim++; else s_out[onde] = (u8_)v; }
void placa_linha(int yuv, const void *k, int y, int w)
{
    if (yuv) {
        const unsigned *d = (const unsigned *)((const u8_ *)k + 64);
        s_out = (u8_ *)((unsigned long)d[0] | (unsigned long)(d[1] & 0xffff) << 32), s_tam = d[2];
        for (int x = 0; x < w; x++) pc_ponto(k, x, y);
    } else
        for (int x = 0; x < w; x++) compose_host(k, x, y);
}
