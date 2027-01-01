/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * Quem, dentro do jogo, atende os avisos de "imagem trocada" do headset.
 * Um jogo pode ter mais de uma linha de execucao recebendo o aviso (Beat Saber: duas por batida; Synapse e Horizon: uma).
 * So a que recebe conta quando le o estado das trocas. Guardar apenas a ultima que acordou errava no Beat Saber: se a outra
 * acordava por ultimo, a leitura nao contava, a batida seguinte era segurada e o jogo ia de 90 a ~52 quadros/s
 * (quadros entregues + batidas seguradas = 900 a cada 10 s). */
#ifndef AVISOS_H
#define AVISOS_H
#include <stdint.h>
#define AVISOS_LINHAS 8
typedef struct { uintptr_t linha[AVISOS_LINHAS]; unsigned vez; } avisos_t;
static inline int avisos_atende(const avisos_t *a, uintptr_t linha)
{
    for (int i = 0; i < AVISOS_LINHAS; i++)
        if (__atomic_load_n(&a->linha[i], __ATOMIC_ACQUIRE) == linha) return 1;
    return 0;
}
static inline void avisos_recebeu(avisos_t *a, uintptr_t linha)
{
    if (!linha || avisos_atende(a, linha)) return;
    for (int i = 0; i < AVISOS_LINHAS; i++) {
        uintptr_t vazio = 0;
        if (__atomic_compare_exchange_n(&a->linha[i], &vazio, linha, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return;
    }
    /* cheio (o jogo trocou de linhas muitas vezes): a mais antiga da lugar */
    __atomic_store_n(&a->linha[__atomic_fetch_add(&a->vez, 1, __ATOMIC_RELAXED) % AVISOS_LINHAS], linha, __ATOMIC_RELEASE);
}
#endif
