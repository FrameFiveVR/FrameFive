/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * O relato escrito pela pessoa: o que ela digitou e o envio. */
#pragma once
#include <stdatomic.h>
#include <string.h>

/* o programa que recebe (pasta relatos/ do projeto); por aqui so da para enviar */
#define RELATO_URL ""     /* FrameFive sends nothing; the report is a file the person attaches */
#define RELATO_MAX 400

typedef struct {
    _Atomic int estado;      /* 0 nada, 1 enviando, 2 enviado, 3 nao deu */
    char codigo[8];          /* vale com estado 2 */
} relato_t;
extern relato_t g_relato;
void relato_enviar(const char *arquivo);   /* espera o registro do PS5 entrar no arquivo (ate 8 s) e manda */

/* -- o texto: contas sem Android, para o teste no PC -- */
static inline int rel_por(char *t, const char *c)   /* 1 = coube */
{
    const size_t n = strlen(t), k = strlen(c);
    if (n + k > RELATO_MAX) return 0;
    memcpy(t + n, c, k + 1);
    return 1;
}
static inline void rel_apagar(char *t)              /* uma letra inteira, com o acento */
{
    size_t n = strlen(t);
    while (n && ((unsigned char)t[--n] & 0xc0) == 0x80) ;
    t[n] = 0;
}
static inline int rel_vazio(const char *t) { return t[strspn(t, " .,")] == 0; }
