/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * Cabo que cai toda hora: ligar e desligar sem parar atrapalha mais do que ajuda. Tres quedas em um minuto = o jogo segue
 * no Wi-Fi por um tempo antes de o cabo ser tentado de novo; insistiu, a espera dobra (ate 4 minutos). */
#pragma once
#include <stdint.h>

#define PAUSA_QUEDAS 3
#define PAUSA_JANELA 60000u
#define PAUSA_MIN 60000u
#define PAUSA_MAX 240000u
#define PAUSA_FIRME 120000u   /* ligado por mais que isto = o cabo esta bom: esquece as quedas */
typedef struct { uint64_t quedas[PAUSA_QUEDAS]; int n; uint32_t espera; } cabo_pausa;

/* O cabo ficou ligado por `durou` ms e caiu agora. Devolve quantos ms esperar (0 = tenta logo). */
static uint32_t pausa_caiu(cabo_pausa *p, uint64_t agora, uint64_t durou)
{
    if (durou >= PAUSA_FIRME) *p = (cabo_pausa){0};
    if (p->n == PAUSA_QUEDAS) {
        for (int i = 1; i < PAUSA_QUEDAS; i++) p->quedas[i - 1] = p->quedas[i];
        p->n--;
    }
    p->quedas[p->n++] = agora;
    if (p->n < PAUSA_QUEDAS || agora - p->quedas[0] > PAUSA_JANELA) return 0;
    p->espera = !p->espera ? PAUSA_MIN : p->espera * 2 > PAUSA_MAX ? PAUSA_MAX : p->espera * 2;
    p->n = 0;
    return p->espera;
}
