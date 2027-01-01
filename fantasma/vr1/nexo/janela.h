/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
 * O que cada ponto da imagem mandada mostra, com mais pontos no centro: a mesma conta de modulo/espelho.ll (@mapa),
 * numa tabela por eixo, como o compositor do Ghost VR le. */
#pragma once
/* f 0..1 na imagem mandada -> 0..1 no campo de visao, com la e lb as tangentes de antes e depois do centro */
static inline float jan_lugar(float f, float la, float lb, float k)
{
    const float cs = la / (la + lb), s = f - cs, lado = s < 0 ? cs : 1.0f - cs, p = (s < 0 ? -s : s) / lado;
    return cs + s / ((1.0f + k) - k * p);
}
static inline void jan_tabela(float *o, unsigned n, float la, float lb, float k)
{
    for (unsigned i = 0; i < n; i++)
        o[i] = jan_lugar(((float)i + 0.5f) / (float)n, la, lb, k);
}
/* branca, preta, 8 bits do maior ao menor, paridade, branca (espelho.c, casas) */
static inline unsigned jan_casas(unsigned c)
{
    unsigned m = 1u | 1u << 11 | (unsigned)__builtin_parity(c & 255u) << 10;
    for (int i = 0; i < 8; i++)
        m |= (c >> (7 - i) & 1u) << (2 + i);
    return m;
}
/* poe n palavras numa fila circular de tam a partir de wp; devolve o novo wp */
static inline unsigned jan_fila(unsigned *fila, unsigned tam, unsigned wp, const unsigned *cb, unsigned n)
{
    for (unsigned i = 0; i < n; i++)
        fila[(wp + i) % tam] = cb[i];
    return (wp + n) % tam;
}
