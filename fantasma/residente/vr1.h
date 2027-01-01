/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md */
#ifndef VR1_H
#define VR1_H
#include <stdint.h>
#define PORTA_VR1 47364
extern int g_pt;
extern const uint8_t vr1_elf[], vr1_elf_fim[];
enum { VR1_PRONTO, VR1_DESLIGADO, VR1_FALHOU, VR1_DESISTIU };
void vr1_iniciar(void);                           /* comeca so a anotar quando ha jogo aberto; nao liga nada */
int vr1_ligar(int (*desistir)(void));             /* liga o programa, se preciso; espera o descanso */
int vr1_ligado(void);                             /* o programa de PS VR1 atende */
int jogo_aberto(void);                            /* main.c: ha algum jogo (de PS4 ou PS5) aberto */
int vr1_desligado(void);                          /* main.c: a pessoa criou sem_vr1 */
void aviso(const char *f, ...) __attribute__((format(printf, 1, 2)));   /* main.c: recado na tela do PS5 */
void diga(const char *f, ...) __attribute__((format(printf, 1, 2)));
#endif
