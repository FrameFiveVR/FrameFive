/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * Funcoes que a copia do jogo pula. Uma copia adaptada para um sistema mais antigo troca o salto curto por onde o jogo
 * chama uma funcao por uma resposta pronta; a vaga de importacao nunca e lida, e a nossa troca nela nao vale nada (no
 * Resident Evil Village, a do gatilho). Aqui o salto volta a ser o que o ligador escreveu.
 * Achado e metodo do Othervisor, de bps2414 (GPL-3.0-or-later, github.com/bps2414/othervisor, ps5/libraries/hooks.c,
 * straighten). La a tabela de saltos sai do arquivo do jogo; aqui, da memoria, porque o sistema ja preencheu as vagas.
 *
 * Um salto tem 16 bytes: jmp [vaga] (ff 25 d32), push numero (68 i32), jmp comeco (e9 d32). O de numero n fica em
 * comeco + 16 * (n + 1), e n e a posicao da funcao na tabela jmprel. */
#pragma once
#include "carregar.h"

#define SAL_TAM 16
#define SAL_PEDACO 0x10000u

static inline int32_t sal_i32(const uint8_t *p) { int32_t v; memcpy(&v, p, 4); return v; }

/* O comeco da tabela de saltos, se em b (que mora em `onde`) houver um salto inteiro cuja vaga confere; senao 0. */
static inline uint64_t sal_comeco(const uint8_t *b, size_t n, uint64_t onde, uint64_t base, const uint64_t *vagas, size_t nvagas)
{
    for (size_t i = 0; i + SAL_TAM <= n; i += SAL_TAM) {
        const uint8_t *p = b + i;
        if (p[0] != 0xff || p[1] != 0x25 || p[6] != 0x68 || p[11] != 0xe9)
            continue;
        const uint32_t num = (uint32_t)sal_i32(p + 7);
        const uint64_t aqui = onde + i, comeco = aqui - SAL_TAM * ((uint64_t)num + 1);
        if (num >= nvagas || !vagas[num] || comeco < base || comeco > aqui)
            continue;
        if (aqui + 6 + (uint64_t)(int64_t)sal_i32(p + 2) == vagas[num] && aqui + 16 + (uint64_t)(int64_t)sal_i32(p + 12) == comeco)
            return comeco;
    }
    return 0;
}

/* p: o salto `num`, lido de `onde`. 1 = foi trocado por outra coisa, e certo[8] diz como deve ficar; 0 = esta certo;
 * -1 = nao reconheco (sem o push com o numero dele), nao mexer. */
static inline int sal_conferir(const uint8_t p[SAL_TAM], uint64_t onde, uint64_t vaga, uint32_t num, uint8_t certo[8])
{
    const int64_t d = (int64_t)(vaga - (onde + 6));
    const int32_t d32 = (int32_t)d;
    if (p[6] != 0x68 || (uint32_t)sal_i32(p + 7) != num || d != d32)
        return -1;
    certo[0] = 0xff, certo[1] = 0x25;
    memcpy(certo + 2, &d32, 4);
    certo[6] = p[6], certo[7] = p[7];
    return memcmp(certo, p, 6) != 0;
}
