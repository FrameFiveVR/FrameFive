/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * O registro do PS5 que vai junto no "Relatar um problema" do app: o comeco e o fim de cada arquivo e,
 * no de agora, tambem o comeco do ultimo jogo aberto (e la que os defeitos aparecem). */
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { const char *arquivo; uint32_t comeco, fim; } rel_parte;
static const rel_parte k_rel[] = {
    {"residente.log", 48u << 10, 160u << 10}, {"residente_anterior.log", 16u << 10, 64u << 10},
    {"captura.log", 8u << 10, 24u << 10},     {"vr1/agent.log", 8u << 10, 24u << 10},
};
#define REL_N (sizeof k_rel / sizeof k_rel[0])

#define REL_JOGO (48u << 10)
/* onde comeca a linha do ultimo "abriu <jogo>" entre a e b; -1 = nao ha */
static long rel_ultimo_jogo(FILE *f, long a, long b)
{
    static char l[4096];
    long achei = -1, onde = a;
    if (fseek(f, a, SEEK_SET) != 0) return -1;
    while (onde < b && fgets(l, sizeof l, f)) {
        const char *p = l[0] == '[' ? strstr(l, "] abriu ") : NULL;
        if (p && p - l < 24) achei = onde;
        onde = ftell(f);
    }
    return achei;
}

/* Tudo num pedaco so de memoria (quem chama solta). NULL = sem memoria. */
static char *rel_juntar(const char *pasta, uint32_t *quanto)
{
    size_t cabe = 1 + REL_JOGO + 40;
    for (size_t i = 0; i < REL_N; i++) cabe += k_rel[i].comeco + k_rel[i].fim + 160;
    char *b = malloc(cabe);
    if (!b) return NULL;
    size_t n = 0;
    for (size_t i = 0; i < REL_N; i++) {
        char c[256];
        snprintf(c, sizeof c, "%s/%s", pasta, k_rel[i].arquivo);
        FILE *f = fopen(c, "rb");
        if (!f) continue;
        fseek(f, 0, SEEK_END);
        const long t = ftell(f);
        rewind(f);
        n += (size_t)snprintf(b + n, 80, "\n===== PS5 %s (%ld bytes) =====\n", k_rel[i].arquivo, t);
        const long inteiro = (long)(k_rel[i].comeco + k_rel[i].fim);
        if (t > 0 && t <= inteiro)
            n += fread(b + n, 1, (size_t)t, f);
        else if (t > 0) {
            n += fread(b + n, 1, k_rel[i].comeco, f);
            n += (size_t)snprintf(b + n, 40, "\n[...]\n");
            const long fim = t - (long)k_rel[i].fim, jogo = i ? -1 : rel_ultimo_jogo(f, (long)k_rel[i].comeco, fim);
            if (jogo >= 0 && fseek(f, jogo, SEEK_SET) == 0) {
                const long q = fim - jogo < (long)REL_JOGO ? fim - jogo : (long)REL_JOGO;
                n += fread(b + n, 1, (size_t)q, f);
                if (q == (long)REL_JOGO) n += (size_t)snprintf(b + n, 40, "\n[...]\n");
            }
            if (fseek(f, t - (long)k_rel[i].fim, SEEK_SET) == 0)   /* o arquivo pode crescer enquanto lemos: so ate o limite */
                n += fread(b + n, 1, k_rel[i].fim, f);
        }
        fclose(f);
    }
    *quanto = (uint32_t)n;
    return b;
}
