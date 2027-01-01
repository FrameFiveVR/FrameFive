/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * A busca do ajuste da mascara (residente/mascara.h) numa imagem de memoria: teste_mascara <arquivo> [vaga hex...] */
#include "../residente/mascara.h"
#include <stdio.h>
#include <stdlib.h>
static mas_estado m;
static uint8_t b[MAS_PEDACO];
int main(int c, char **v)
{
    FILE *f = c > 1 ? fopen(v[1], "rb") : NULL;
    if (!f) return 2;
    uint64_t off = 0;
    for (;; off += MAS_PEDACO - MAS_SOBRA) {
        fseek(f, (long)off, SEEK_SET);
        if (fread(b, 1, sizeof b, f) != sizeof b) break;
        mas_olhar(&m, b, sizeof b, off);
        if (m.texto) break;
    }
    mas_escolher(&m);
    printf("nome em 0x%llx, %d consultas, %d vagas:", (unsigned long long)m.texto, m.ncand, m.nvagas);
    int ruim = m.nvagas != c - 2;
    for (int i = 0; i < m.nvagas; i++) {
        printf(" 0x%llx", (unsigned long long)m.vagas[i]);
        int ok = 0;
        for (int k = 2; k < c; k++) ok |= strtoull(v[k], NULL, 16) == m.vagas[i];
        ruim |= !ok;
    }
    puts(ruim ? "  ERRO" : "  certo");
    return ruim;
}
