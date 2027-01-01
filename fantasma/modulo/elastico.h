/* SPDX-License-Identifier: GPL-3.0-or-later
 * FrameFive: a beat that gives. A game at 60 whose picture is ready a little after the beat waited for the whole next one:
 * 16.7 ms became 33 (Synapse, 40 pictures a second). Nothing here is tied to a real screen, so the beat may wait for the
 * picture: at most half a beat; and once it was late, the next one comes with the picture. Only sums, for the test too. */
#pragma once
#include <stdint.h>
typedef struct { uint64_t prox, nova_us; uint32_t vistas; int atrasada; unsigned esticadas, juntas; } elastico_t;
/* 1 = beat now. trocas: how many pictures the game has delivered so far; passo: the beat, in us */
static inline int elastico_bate(elastico_t *x, uint64_t agora, uint32_t trocas, uint32_t passo)
{
    const int nova = trocas != x->vistas;
    if (nova && !x->nova_us) x->nova_us = agora;
    const uint64_t desde = x->prox - passo;            /* the last beat */
    if (agora < x->prox) {
        if (!x->atrasada || !nova || agora - desde < 4000) return 0;
        x->juntas++;                                   /* late already: go with the picture */
    } else if (!nova && agora < x->prox + passo / 2 && !x->atrasada) return 0;
    x->esticadas += agora >= x->prox + 1000;
    x->atrasada = !nova;
    x->vistas = trocas;
    x->nova_us = 0;
    x->prox = agora < x->prox + 1000 && agora >= x->prox ? x->prox + passo : agora + passo;   /* on time: keep the step exact */
    return 1;
}
