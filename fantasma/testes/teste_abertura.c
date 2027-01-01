/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * abertura.h: so a pergunta dos logos muda; a que escolhe entre jogo novo e menu, nao.
 * Com um arquivo no argumento, usa o roteiro lido do console em vez do inventado. */
#include <stdio.h>
#include "../modulo/abertura.h"
int main(int c, char **v)
{
    static uint8_t rot[ABE_ROTEIRO], no[0x80], quadro[0x40];
    rot[ABE_LUGAR] = 0x16; rot[ABE_LUGAR - 9] = 0x1c;
    if (c > 1) {
        FILE *f = fopen(v[1], "rb");
        if (!f || fread(rot, 1, sizeof rot, f) != sizeof rot) return puts("ERRADO: arquivo"), 1;
    }
    const uint8_t *p = rot, *n = no;
    int32_t tam = sizeof rot;
    int sim = 0, ruim = 0;
    memcpy(no + 0x60, &p, 8); memcpy(no + 0x68, &tam, 4); memcpy(quadro + 0x10, &n, 8);
    for (int i = 0; i < ABE_ROTEIRO; i++) {
        p = rot + i; memcpy(quadro + 0x20, &p, 8);
        if (abertura_dos_logos(quadro)) { sim++; ruim |= i != ABE_LUGAR; }
    }
    ruim |= sim != 1;
    p = rot + ABE_LUGAR; memcpy(quadro + 0x20, &p, 8);
    tam--; memcpy(no + 0x68, &tam, 4); ruim |= abertura_dos_logos(quadro);          /* outro roteiro */
    n = 0; memcpy(quadro + 0x10, &n, 8); ruim |= abertura_dos_logos(quadro);         /* chamada de fora de roteiro */
    const uint64_t b = 0x400000, certo[2] = {b + ABE_NOME, b + ABE_FUNCAO}, outro[2] = {b + ABE_NOME, b + 1};
    ruim |= !abertura_confere(b, certo, "HasAnySaveData") || abertura_confere(b, outro, "HasAnySaveData") ||
            abertura_confere(b, certo, "HasAnySaveDatX");
    puts(ruim ? "ERRADO: abertura" : "OK: abertura");
    return ruim;
}
