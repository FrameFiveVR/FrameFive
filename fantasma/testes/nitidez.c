/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * Da imagem de um olho de jogo (4096x4096, RGB cru) para as duas imagens de TV: a antiga
 * (960x960, inteira, uma leitura) e a de agora (o programa de espelho.ll).
 * nitidez olho.rgb velha.rgb nova.rgb fora dentro cima baixo centro */
#include <immintrin.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define N 4096
__m128 cor(int x, int y, const uint32_t *t);
static uint8_t *o;
__m128 amostra(int e, float u, float v, const uint32_t *t)
{
    (void)e; (void)t;
    float x = fminf(fmaxf(u * N - .5f, 0), N - 1.001f), y = fminf(fmaxf(v * N - .5f, 0), N - 1.001f), c[4] = {0, 0, 0, 1};
    const int i = (int)x, j = (int)y;
    x -= (float)i, y -= (float)j;
    for (int k = 0; k < 3; k++) {
        const uint8_t *p = o + 3 * ((size_t)j * N + (size_t)i) + k;
        c[k] = ((p[0] * (1 - x) + p[3] * x) * (1 - y) + (p[3 * N] * (1 - x) + p[3 * N + 3] * x) * y) / 255;
    }
    return _mm_loadu_ps(c);
}
static void gravar(const char *nome, int nova, const uint32_t *t)
{
    uint8_t *b = calloc(1920 * 1080, 3);
    for (int y = 0; y < 1080; y++)
        for (int x = 0; x < 1920; x++) {
            float c[4] = {0};
            if (nova || y < 60) _mm_storeu_ps(c, cor(x, y, t));
            else if (y < 1020) _mm_storeu_ps(c, amostra(0, ((float)(x % 960) + .5f) / 960, ((float)(y - 60) + .5f) / 960, t));
            for (int k = 0; k < 3; k++) b[3 * (y * 1920 + x) + k] = (uint8_t)lrintf(fminf(fmaxf(c[k], 0), 1) * 255);
        }
    FILE *f = fopen(nome, "wb");
    fwrite(b, 3, 1920 * 1080, f);
    fclose(f);
}
int main(int c, char **a)
{
    if (c < 9) return 2;
    o = malloc((size_t)N * N * 3);
    FILE *f = fopen(a[1], "rb");
    if (!f || fread(o, 3, (size_t)N * N, f) != (size_t)N * N) return 1;
    float l[4], k = (float)atof(a[8]), t[64] = {0}, g[4] = {1.84f, .95f, 1.33f, 1.33f};
    for (int i = 0; i < 4; i++) l[i] = (float)atof(a[4 + i]);
    ((uint32_t *)t)[28] = 1u | 1u << 11 | 1u << 9 | 1u << 10;      /* quadro 1 */
    t[30] = 1 + k;
    for (int e = 0; e < 2; e++)
        for (int i = 0; i < 2; i++) {
            const float la = l[2 * i], lb = l[2 * i + 1], s = la + lb, gs = g[2 * i] + g[2 * i + 1];
            const float x[5] = {la / s, g[2 * i] / gs, s / gs, k * s / la, k * s / lb};
            memcpy(t + 32 + 10 * e + 5 * i, x, 20);
        }
    gravar(a[2], 0, (uint32_t *)t);
    gravar(a[3], 1, (uint32_t *)t);
    return 0;
}
