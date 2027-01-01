/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * A parte nitida da imagem esta presa num canto? As curvas do jogo dizem onde ela esta: no meio, a do meio da imagem
 * da ~0,5 (Horizon: 0,46 a 0,54); no No Man's Sky dava 0,75 nos dois olhos e nos dois eixos. Um eixo so
 * fora do meio e normal (carregamento). Preso por CANTO_VEZES olhadas seguidas (uma por segundo) = 1, uma vez. */
#ifndef CANTO_H
#define CANTO_H
#define CANTO_VEZES 3
static inline int canto_fora(const float meio[4])
{
    for (int k = 0; k < 4; k++)
        if (!((meio[k] > 0.65f && meio[k] < 1.01f) || (meio[k] < 0.35f && meio[k] > -0.01f)))
            return 0;
    return 1;
}
static inline int canto_olhar(int *seguidas, const float meio[4])
{
    if (!canto_fora(meio)) { *seguidas = 0; return 0; }
    return ++*seguidas == CANTO_VEZES;
}
#endif
