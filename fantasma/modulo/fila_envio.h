/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * A fila entre quem comprime e quem manda. Antes a mesma linha fazia os dois: comprimir em 4K leva ~12 ms dos 16,7 da
 * batida, e cada soluco do Wi-Fi no envio (3 a 100 ms) segurava o quadro seguinte. Medido no HITMAN com o Quest 3: com 0,6 ms
 * de envio saiam 60 de 60 quadros; com 3,8 ms, 53. Um produtor, um consumidor; nenhum quadro ja comprimido e jogado fora
 * (os seguintes dependem dele): com a fila cheia, quem comprime espera, como antes. */
#pragma once
#include <stdint.h>
#include <string.h>
#define FE_VAGAS 3u
#define FE_TAM (2u * 1024u * 1024u)
typedef struct {
    uint8_t *mem;                        /* FE_VAGAS * FE_TAM */
    struct { unsigned n, w, h, ligacao; int chave, cabecalho; uint64_t t, chegou; } v[FE_VAGAS];
    uint32_t postos, mandados;           /* so crescem */
} fila_envio;
static inline int fe_cheia(const fila_envio *f) { return __atomic_load_n(&f->postos, __ATOMIC_ACQUIRE) - __atomic_load_n(&f->mandados, __ATOMIC_ACQUIRE) >= FE_VAGAS; }
static inline int fe_vazia(const fila_envio *f) { return __atomic_load_n(&f->postos, __ATOMIC_ACQUIRE) == __atomic_load_n(&f->mandados, __ATOMIC_ACQUIRE); }
/* so com vaga e n <= FE_TAM */
static inline void fe_por(fila_envio *f, const uint8_t *b, unsigned n, int chave, int cabecalho, unsigned w, unsigned h, uint64_t t, uint64_t chegou, unsigned ligacao)
{
    const uint32_t i = f->postos % FE_VAGAS;
    memcpy(f->mem + (size_t)i * FE_TAM, b, n);
    f->v[i].n = n, f->v[i].w = w, f->v[i].h = h, f->v[i].ligacao = ligacao;
    f->v[i].chave = chave, f->v[i].cabecalho = cabecalho, f->v[i].t = t, f->v[i].chegou = chegou;
    __atomic_store_n(&f->postos, f->postos + 1, __ATOMIC_RELEASE);
}
static inline void fe_tirar(fila_envio *f) { __atomic_store_n(&f->mandados, f->mandados + 1, __ATOMIC_RELEASE); }
