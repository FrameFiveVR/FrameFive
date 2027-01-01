/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * canto.h com as curvas medidas no PS5 (o ponto do meio de cada uma). */
#include <stdio.h>
#include "../modulo/canto.h"
int main(void)
{
    const float nms[4] = {.7498f, .7497f, .7498f, .7497f}, nms0[4] = {.2904f, .4996f, .7081f, .4996f}, nms2[4] = {.2707f, .2498f, .4495f, .2498f},
                hor[4] = {.5365f, .4988f, .4634f, .4988f}, hor0[4] = {.5360f, .8335f, .4618f, .8335f}, lixo[4] = {9e9f, .75f, .75f, .75f};
    int s = 0, ruim = 0, trocas = 0;
    ruim |= canto_fora(hor) || canto_fora(hor0) || canto_fora(nms0) || canto_fora(nms2) || canto_fora(lixo) || !canto_fora(nms);
    for (int i = 0; i < 1000; i++) ruim |= canto_olhar(&s, i % 7 ? hor : hor0);
    ruim |= canto_olhar(&s, nms) || canto_olhar(&s, hor);          /* um instante so nao conta */
    for (int i = 0; i < 100; i++) trocas += canto_olhar(&s, nms);
    ruim |= trocas != 1;
    puts(ruim ? "ERRADO: canto" : "OK: canto");
    return ruim;
}
