/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * As duas pontas de verdade: a pergunta do residente (residente/vr1.c) e a porta do programa de PS VR1 (vr1/ghost/ps4/payload/main.c,
 * recortada em build/porta_real.inc por rodar.sh). O anterior ainda segura a porta por 1 s. */
#pragma GCC diagnostic ignored "-Wunused-function"
#include "../residente/vr1.c"
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
const uint8_t vr1_elf[1] = {0};
__asm__(".global vr1_elf_fim\n.set vr1_elf_fim, vr1_elf + 1\n");
int g_pt = 1;
int jogo_aberto(void) { return 0; }
int vr1_desligado(void) { return 0; }
void diga(const char *f, ...) { (void)f; }
void aviso(const char *f, ...) { (void)f; }
#define CTL_PORT 9087
#define g_pt s_pt_programa
static volatile int g_pt;
#include "../build/porta_real.inc"
#undef g_pt
int main(void)
{
    const pid_t a = fork();
    if (!a) { pthread_t t; pthread_create(&t, NULL, nexo_porta, NULL); sleep(1); _exit(0); }
    usleep(300000);
    const int p1 = vr1_pid();
    const pid_t b = fork();
    if (!b) { pthread_t t; pthread_create(&t, NULL, nexo_porta, NULL); sleep(3); _exit(s_pt_programa ? 0 : 1); }
    int p2 = 0, st = 0;
    for (int i = 0; i < 25 && p2 != b; i++) { usleep(100000); p2 = vr1_pid(); }
    int cheio = 0;
    for (int i = 0; i < 200; i++) cheio += vr1_pid() != b;      /* perguntar muito nao entope a porta */
    waitpid(a, NULL, 0);
    waitpid(b, &st, 0);
    const int ok = p1 == a && p2 == b && !cheio && WEXITSTATUS(st) == 0 && vr1_pid() == 0;
    printf("%s: anterior %d, novo assume %d, 200 perguntas (%d falhas), lingua %s, caiu = sem resposta\n", ok ? "certo" : "ERRADO", p1 == a, p2 == b, cheio, WEXITSTATUS(st) ? "nao" : "sim");
    return !ok;
}
