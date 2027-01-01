/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * As bordas pretas em volta da imagem. O Unreal nao desenha o que a lente do PS VR2 nao mostraria (um oval), e no
 * Quest esse pedaco aparece preto. E um ajuste do proprio motor, "vr.HiddenAreaMask" (1 = corta, 0 = desenha tudo).
 *
 * Como achar em qualquer jogo de Unreal, sem endereco fixo: o codigo que consulta o ajuste tem sempre a mesma forma,
 *   lea rsi,[nome]; mov edx,1; call (procura); ...; call [..+0x60] (pega os dados); ...; mov [vaga],rax
 * e a vaga guarda para sempre onde moram os dois numeros do ajuste (linha do jogo e linha do desenho).
 * So le o programa; so escreve nesses dois numeros. Nada de codigo trocado. */
#pragma once
#include <stdint.h>
#include <string.h>

#define MAS_PEDACO (512u * 1024u)
#define MAS_SOBRA 256u               /* cada pedaco repete o fim do anterior */
#define MAS_CAND 2048
typedef struct {
    struct { uint64_t nome, vaga; } cand[MAS_CAND];
    int ncand, nvagas;
    uint64_t texto, vagas[8];
} mas_estado;

static int32_t mas_i32(const uint8_t *p) { int32_t v; memcpy(&v, p, 4); return v; }

/* p: n bytes lidos do jogo no endereco `a`. Anota as consultas e o nome do ajuste. */
static void mas_olhar(mas_estado *m, const uint8_t *p, uint32_t n, uint64_t a)
{
    static const char nome[] = "vr.HiddenAreaMask";   /* no jogo cada letra ocupa 2 bytes, e termina em zero */
    const uint32_t tam = 2 * sizeof nome;
    for (uint32_t i = 0; i + tam <= n; i++) {
        if (p[i] == 'v' && p[i + 2] == 'r' && !p[i + 1] && !m->texto) {
            uint32_t k = 0;
            while (k < sizeof nome && p[i + 2 * k] == (uint8_t)nome[k] && !p[i + 2 * k + 1]) k++;
            if (k == sizeof nome) m->texto = a + i;
        }
        if (p[i] != 0x48 || p[i + 1] != 0x8d || p[i + 2] != 0x35 || i + 160 > n || m->ncand >= MAS_CAND) continue;
        const uint8_t *q = p + i + 7;
        uint32_t k = 0;
        while (k < 12 && !(q[k] == 0xba && mas_i32(q + k + 1) == 1)) k++;
        if (k == 12) continue;
        for (k += 5; k < 80 && !(q[k] == 0xff && q[k + 2] == 0x60 && (q[k + 1] & 0xf8) == 0x50); k++) {}
        if (k >= 80) continue;
        uint32_t f = k + 3;
        while (f < k + 24 && !(q[f] == 0x48 && q[f + 1] == 0x89 && q[f + 2] == 0x05)) f++;
        if (f == k + 24) continue;
        const uint64_t nm = a + i + 7 + (uint64_t)(int64_t)mas_i32(q - 4);
        const uint64_t vg = a + i + 7 + f + 7 + (uint64_t)(int64_t)mas_i32(q + f + 3);
        if (m->ncand && m->cand[m->ncand - 1].vaga == vg) continue;
        m->cand[m->ncand].nome = nm;
        m->cand[m->ncand++].vaga = vg;
    }
}

/* depois de achar o nome: fica so com as vagas dele */
static int mas_escolher(mas_estado *m)
{
    m->nvagas = 0;
    for (int i = 0; m->texto && i < m->ncand; i++) {
        int ja = m->cand[i].nome != m->texto;
        for (int k = 0; k < m->nvagas; k++) ja |= m->vagas[k] == m->cand[i].vaga;
        if (!ja && m->nvagas < 8) m->vagas[m->nvagas++] = m->cand[i].vaga;
    }
    return m->nvagas;
}
