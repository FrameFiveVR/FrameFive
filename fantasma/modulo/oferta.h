/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
 * A memoria que o jogo reserva para o PS VR2 e que aqui ninguem usa. O motor dos Resident Evil toma a memoria toda: a
 * nossa reserva era recusada (0x80020023) e o headset ficava sem imagem. No PS VR2 o jogo entrega um pedaco para a
 * imagem da TV (96 MB, sceHmd2ReprojectionEnableMirroring); as nossas imagens cabem nele. O tamanho e a ideia de
 * desenhar ali sao do Othervisor (bps2414, GPL-3.0-or-later, ps5/libraries/hmd2.c e hooks.c). */
#pragma once
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#define OF_ESPELHO 0x5FA0000ull              /* o que o PS VR2 pede para as imagens da TV */
#define OF_TELA    0x59C0000ull              /* o que pedimos a mais a um jogo que nao tem esse espelho */
#define OF_TV      0x870000ull               /* 1920x1080: 15 x 9 blocos de 64 KiB */
#define OF_64K(n)  (((n) + 0xffffull) & ~0xffffull)

enum { OF_DO_ESPELHO, OF_DA_TELA, OF_FONTES };
#ifndef OFERTA_SO_NUMEROS
static struct { uint8_t *p; size_t n; } s_of[OF_FONTES];
static pthread_mutex_t s_of_trava = PTHREAD_MUTEX_INITIALIZER;

static void oferta_por(int fonte, void *p, size_t n)
{
    const uint64_t i = OF_64K((uint64_t)(uintptr_t)p), f = ((uint64_t)(uintptr_t)p + n) & ~0xffffull;
    pthread_mutex_lock(&s_of_trava);
    s_of[fonte].p = p && f > i ? (uint8_t *)(uintptr_t)i : NULL;
    s_of[fonte].n = p && f > i ? f - i : 0;
    pthread_mutex_unlock(&s_of_trava);
}

/* As imagens num pedaco so: `ntv` da TV e `ns` do streaming, de `stream` bytes cada. 0 = couberam. */
static int oferta_dividir(uint8_t *p, size_t n, int ntv, int ns, size_t stream, void **tv, void **st)
{
    const size_t s = OF_64K(stream);
    if (!p || (size_t)ntv * OF_TV + (size_t)ns * s > n)
        return -1;
    for (int i = 0; i < ntv; i++)
        tv[i] = p + (size_t)i * OF_TV;
    for (int i = 0; i < ns; i++)
        st[i] = p + (size_t)ntv * OF_TV + (size_t)i * s;
    return 0;
}
#endif
