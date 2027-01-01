/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * O Quest ligado por cabo no proprio console. Ver cabo.c. */
#pragma once
extern int g_pt;                                     /* 1 = o console esta em portugues */
#define FALA(en, pt) (g_pt ? pt : en)
#include <poll.h>
#include <stdint.h>

/* chave (cabo_chave.c): RSA de 2048 bits, uma por console */
typedef struct { uint64_t n[32], d[32], rr[32], inv; } cabo_chave;
int cabo_chave_abrir(cabo_chave *k, const char *arquivo);            /* le, ou cria e guarda; 0 = pronta */
void cabo_chave_assinar(const cabo_chave *k, const uint8_t token[20], uint8_t sai[256]);
int cabo_chave_publica(const cabo_chave *k, char *sai, int cap);     /* texto que o Quest guarda; devolve o tamanho com o zero */

/* o cabo em si: uma leitura e uma escrita de cada vez */
typedef struct {
    int (*fd)(short *eventos);
    int (*ler)(void *b, uint32_t n);                 /* comeca; 0 = ok */
    int (*escrever)(const void *b, uint32_t n);      /* comeca; 0 = ok */
    int (*colher)(uint32_t *leu);                    /* 1 = leitura pronta, 2 = escrita pronta; -1 = caiu */
    uint32_t pacote;                                 /* tamanho do pacote de entrada */
} cabo_fio;

#define CABO_MAX (128u * 1024u)
int cabo_conversar(const cabo_fio *t, const cabo_chave *k, const volatile int *sair);   /* volta quando o cabo cai */
extern void (*cabo_diga)(const char *f, ...);
extern void (*cabo_aviso)(const char *f, ...);
int cabo_servico(const char *nome);                  /* abre um servico do adb no Quest; devolve o fio, -1 = sem cabo */
unsigned cabo_vezes(void);                           /* quantas vezes o cabo ja ligou: mudou = acabou de voltar */
void cabo_iniciar(void);                             /* cabo_ps5.c */
