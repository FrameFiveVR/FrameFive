/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * Letras da placa de estado: 5x7 pontos, desenhadas aqui (sem fonte de terceiros). */
#include "comum.h"

#include <string.h>

/* 7 linhas por letra; bit 4 = ponto da esquerda */
static const struct { char c; uint8_t l[7]; } LETRAS[] = {
    {'A', {14, 17, 17, 31, 17, 17, 17}}, {'B', {30, 17, 17, 30, 17, 17, 30}}, {'C', {14, 17, 16, 16, 16, 17, 14}},
    {'D', {30, 17, 17, 17, 17, 17, 30}}, {'E', {31, 16, 16, 30, 16, 16, 31}}, {'F', {31, 16, 16, 30, 16, 16, 16}},
    {'G', {14, 17, 16, 23, 17, 17, 15}}, {'H', {17, 17, 17, 31, 17, 17, 17}}, {'I', {14, 4, 4, 4, 4, 4, 14}},
    {'J', {7, 2, 2, 2, 2, 18, 12}},      {'K', {17, 18, 20, 24, 20, 18, 17}}, {'L', {16, 16, 16, 16, 16, 16, 31}},
    {'M', {17, 27, 21, 21, 17, 17, 17}}, {'N', {17, 17, 25, 21, 19, 17, 17}}, {'O', {14, 17, 17, 17, 17, 17, 14}},
    {'P', {30, 17, 17, 30, 16, 16, 16}}, {'Q', {14, 17, 17, 17, 21, 18, 13}}, {'R', {30, 17, 17, 30, 20, 18, 17}},
    {'S', {15, 16, 16, 14, 1, 1, 30}},   {'T', {31, 4, 4, 4, 4, 4, 4}},       {'U', {17, 17, 17, 17, 17, 17, 14}},
    {'V', {17, 17, 17, 17, 17, 10, 4}},  {'W', {17, 17, 17, 21, 21, 21, 10}}, {'X', {17, 17, 10, 4, 10, 17, 17}},
    {'Y', {17, 17, 10, 4, 4, 4, 4}},     {'Z', {31, 1, 2, 4, 8, 16, 31}},     {'0', {14, 17, 19, 21, 25, 17, 14}},
    {'1', {4, 12, 4, 4, 4, 4, 14}},      {'2', {14, 17, 1, 2, 4, 8, 31}},     {'3', {31, 2, 4, 2, 1, 17, 14}},
    {'4', {2, 6, 10, 18, 31, 2, 2}},     {'5', {31, 16, 30, 1, 1, 17, 14}},   {'6', {6, 8, 16, 30, 17, 17, 14}},
    {'7', {31, 1, 2, 4, 8, 8, 8}},       {'8', {14, 17, 17, 14, 17, 17, 14}}, {'9', {14, 17, 17, 15, 1, 2, 12}},
    {'.', {0, 0, 0, 0, 0, 12, 12}},      {':', {0, 12, 12, 0, 12, 12, 0}},    {'-', {0, 0, 0, 31, 0, 0, 0}},
    {'/', {1, 2, 2, 4, 8, 8, 16}},       {'%', {25, 26, 2, 4, 8, 11, 19}},
};

static const uint8_t *letra(char c)
{
    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    for (size_t i = 0; i < sizeof LETRAS / sizeof LETRAS[0]; i++)
        if (LETRAS[i].c == c) return LETRAS[i].l;
    return NULL;   /* espaco e o que nao temos */
}

/* fundo azul e letras amarelas, como a placa da pagina; cada linha centrada */
void letras_pintar(uint32_t *px, int w, int h, const char *const *linhas, int n)
{
    const uint32_t fundo = 0xff5a2818u, tinta = 0xff00d7ffu;   /* ABGR na memoria = RGBA */
    for (int i = 0; i < w * h; i++) px[i] = fundo;
    if (n <= 0) return;
    const int celula_h = h / (n < 3 ? 3 : n);
    for (int k = 0; k < n; k++) {
        const int len = (int)strlen(linhas[k]);
        if (!len) continue;
        int e = (celula_h * 6 / 10) / 7;               /* tamanho do ponto */
        if (len * 6 * e > w * 95 / 100) e = (w * 95 / 100) / (len * 6);
        if (e < 1) e = 1;
        const int x0 = (w - len * 6 * e + e) / 2;
        const int y0 = (h - n * celula_h) / 2 + k * celula_h + (celula_h - 7 * e) / 2;
        for (int j = 0; j < len; j++) {
            const uint8_t *g = letra(linhas[k][j]);
            if (!g) continue;
            for (int y = 0; y < 7 * e; y++)
                for (int x = 0; x < 5 * e; x++) {
                    const int X = x0 + j * 6 * e + x, Y = y0 + y;
                    if (X >= 0 && X < w && Y >= 0 && Y < h && (g[y / e] >> (4 - x / e) & 1)) px[Y * w + X] = tinta;
                }
        }
    }
}
