/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * A abertura do Horizon (PPSA05666). O roteiro da cena de abertura pergunta "existe jogo salvo?" e, se existe, nem
 * cria a tela dos logos: a pessoa ve preto enquanto o jogo carrega. O mesmo roteiro repete a pergunta mais tarde para
 * escolher entre jogo novo e menu, e ali a resposta tem de ser a verdadeira. Por isso so a pergunta dos logos muda,
 * reconhecida pelo lugar do roteiro de onde ela vem. Nenhum arquivo e nenhum save e tocado. */
#pragma once
#include <stdint.h>
#include <string.h>

#define ABE_NOME    0x61140bbu       /* no eboot: o texto "HasAnySaveData" */
#define ABE_TABELA  0x6bccc90u       /* a linha {nome, funcao} da tabela que o motor le ao subir */
#define ABE_FUNCAO  0x2151b50u
#define ABE_ROTEIRO 2624             /* tamanho do roteiro da cena de abertura */
#define ABE_LUGAR   0x7eb            /* onde ele esta quando pergunta por causa dos logos */

/* quadro: o que o motor passa a toda funcao chamada por roteiro (+0x10 a funcao do roteiro, +0x20 onde ela esta) */
static inline int abertura_dos_logos(const uint8_t *quadro)
{
    const uint8_t *no, *onde, *rot;
    int32_t tam;
    memcpy(&no, quadro + 0x10, 8);
    memcpy(&onde, quadro + 0x20, 8);
    if (!no || !onde)
        return 0;
    memcpy(&rot, no + 0x60, 8);
    memcpy(&tam, no + 0x68, 4);
    return rot && tam == ABE_ROTEIRO && onde == rot + ABE_LUGAR && rot[ABE_LUGAR] == 0x16 && rot[ABE_LUGAR - 9] == 0x1c;
}

/* A linha da tabela e a que conhecemos? Outra versao do jogo, ou outro jogo, fica como esta. */
static inline int abertura_confere(uint64_t base, const uint64_t linha[2], const char nome[16])
{
    return linha[0] == base + ABE_NOME && linha[1] == base + ABE_FUNCAO && !memcmp(nome, "HasAnySaveData", 15);
}
