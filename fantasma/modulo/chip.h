/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
 * O chip de video do PS5 (chip.c). */
#pragma once
#include <stddef.h>
#include <stdint.h>
/* O que a biblioteca da Sony reserva para a reprojecao (96 MB, numero do Othervisor): o jogo ja conta
 * com esse gasto. O que faltar ao chip vem do que sobra no sistema. */
#define CHIP_MEMORIA (96u << 20)
int chip_permitido(void);
uint64_t chip_quanto_pedir(void);              /* o tamanho da memoria de tela que o jogo deve reservar */
/* a memoria e do jogo: existe e serve para a CPU, a GPU e o chip? Acerta o tipo se preciso. 0 = sim. aperto = o sistema
 * nao tem outra: aceita a memoria que nao deixa mudar o tipo, se a CPU e a GPU ja leem e escrevem nela */
int chip_memoria_serve(uint64_t ini, uint64_t fim, int aperto);
void chip_aperto(void);                        /* daqui em diante o chip tambem aceita essa */
void chip_jogo_ligou(void *param);             /* ReprojectionInitialize: empresta essa memoria e carrega as bibliotecas */
void chip_jogo_desligou(void);                 /* antes de o jogo soltar a memoria */
void chip_entrou(uint64_t quadros);            /* how many pictures the game has given so far */
void chip_quest_entende(void);                 /* o app do Quest abre HEVC neste canal */
void chip_cabe(int nivel);                     /* as imagens do espelho cabem em: 2 = 3840x2160, 1 = 3200x1824, 0 = 2688x1536 */
void chip_preferir_programa(int v);            /* a pessoa escolheu "Software" no Quest */
/* so a thread do codificador, a cada volta; largar = a compressao por programa solta a memoria dela */
void chip_cuidar(uint32_t kbps, void (*largar)(void));
int chip_esperar(int quest_ligado);            /* 1 = o chip ainda vai abrir: nao gastar o processador */
int chip_ocupa(void);                          /* 1 = nao comprimir por programa agora */
uint8_t *chip_guardar_programa(size_t n);      /* memoria emprestada para a compressao por programa; NULL = nao ha */
void chip_soltar_programa(void);
int chip_ligado(void);
int chip_tamanho(unsigned *w, unsigned *h);    /* 1 = ligado: o tamanho que ele quer */
int chip_comprimir(const uint8_t *i420, int chave, uint32_t kbps, void (*dividir)(void *, void (*)(void *), void **, int),
                   uint8_t **out, unsigned *n, int *saiu_chave, uint32_t *copia_us);
int chip_olhar(const uint8_t *d, uint32_t n, int hevc);
void chip_nv12(uint8_t *dst, unsigned passo, const uint8_t *src, unsigned w, unsigned h, unsigned k);
