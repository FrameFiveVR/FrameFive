/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
 * Os jogos de PS VR1 (de PS4) sao de um segundo programa (vr1/, sobre o Ghost VR), que vem aqui dentro. O residente so o liga
 * quando a pessoa abre um jogo de PS VR1 pelo app do Quest (biblioteca.c), antes de o jogo abrir: quem so joga PS VR2 nunca
 * o tem rodando. Vai pelo carregador do proprio console, como faz com a captura: se ele cair, o residente e os jogos de PS VR2 seguem.
 * Ele atende em 127.0.0.1:47364: recebe 1 letra (p = console em portugues) e responde o pid dele.
 * Nunca e enviado com jogo aberto, nem antes de 1 min do fechamento: enviar logo apos fechar derruba o console. */
#include "cabo.h"
#include "captura_troca.h"
#include "vr1.h"
#include <pthread.h>
#include <stddef.h>
#include <sys/time.h>
#include <time.h>

#ifndef VR1_PASSO_US
#define VR1_PASSO_US 1000000
#define VR1_DESCANSO_MS 60000        /* sem jogo aberto ha tanto tempo */
#define VR1_ESPERA_MS 25000          /* o antigo tem ate 10 s para sair */
#define VR1_FECHAR_MS 15000          /* o outro jogo tem ate aqui para fechar */
#define VR1_CARREGADOR 9021
#endif

static volatile uint64_t s_visto;    /* a ultima vez com jogo aberto (0 = nenhum ate agora) */

static uint64_t relogio(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}
/* o pid do programa que atende, ou 0 */
static int vr1_pid(void)
{
    const int s = porta_local(PORTA_VR1);
    if (s < 0)
        return 0;
    const struct timeval tv = {.tv_sec = 2};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    int32_t pid = 0;
    const char l = 'e';                  /* that program knows English and Portuguese */
    if (send(s, &l, 1, MSG_NOSIGNAL) != 1 || recv(s, &pid, 4, MSG_WAITALL) != 4)
        pid = 0;
    close(s);
    return pid;
}
static int vr1_enviar(const uint8_t *b, size_t n)
{
    const int s = porta_local(VR1_CARREGADOR);
    if (s < 0)
        return -1;
    size_t foi = 0;
    while (foi < n) {
        const ssize_t k = send(s, b + foi, n - foi, MSG_NOSIGNAL);
        if (k <= 0)
            break;
        foi += (size_t)k;
    }
    shutdown(s, SHUT_WR);
    close(s);
    return foi == n ? 0 : -2;
}
/* anota ate quando houve jogo aberto, para o descanso valer tambem quando ele foi fechado fora do NexoVR */
static void *vr1_vigiar(void *x)
{
    (void)x;
    for (;; usleep(VR1_PASSO_US))
        if (jogo_aberto())
            s_visto = relogio();
    return NULL;
}
int vr1_ligado(void) { return vr1_pid() != 0; }
int vr1_ligar(int (*desistir)(void))
{
    static int novo;                          /* o desta versao ja entrou */
    if (vr1_desligado())
        return VR1_DESLIGADO;
    const int antes = vr1_pid();
    if (novo && antes)
        return VR1_PRONTO;
    /* tres olhadas seguidas sem jogo; e, se houve um, o descanso */
    const uint64_t limite = relogio() + VR1_FECHAR_MS;
    int vazias = 0, disse = 0;
    while (vazias < 3) {
        if (desistir && desistir())
            return VR1_DESISTIU;
        const uint64_t agora = relogio(), visto = s_visto;
        if (jogo_aberto()) {
            s_visto = agora;
            vazias = 0;
            if (agora > limite + (disse ? VR1_DESCANSO_MS : 0)) {
                diga("PS VR1: ha outro jogo aberto; nao ligo o programa");
                return VR1_FALHOU;
            }
        } else if (visto && agora - visto < VR1_DESCANSO_MS) {
            vazias = 0;
            if (!disse) {
                disse = 1;
                diga("PS VR1: fechou um jogo ha pouco; espero %d s", (int)((VR1_DESCANSO_MS - (agora - visto)) / 1000) + 1);
                aviso(FALA("FrameFive: preparing PS VR1. The game opens by itself in up to 1 minute",
                           "FrameFive: PS VR1 voorbereiden. De game opent vanzelf, binnen 1 minuut"));
            }
        } else
            vazias++;
        usleep(VR1_PASSO_US / 4);
    }
    const int foi = vr1_enviar(vr1_elf, (size_t)(vr1_elf_fim - vr1_elf));
    const uint64_t ate = relogio() + VR1_ESPERA_MS;
    while (!foi && relogio() < ate) {
        const int pid = vr1_pid();
        if (pid && pid != antes) {
            novo = 1;
            diga("PS VR1: programa ligado, pid %d%s", pid, antes ? " (no lugar do anterior)" : "");
            usleep(VR1_PASSO_US);             /* ele acaba de se arrumar antes de o jogo abrir */
            return VR1_PRONTO;
        }
        usleep(200000);
    }
    diga("PS VR1: o programa nao ligou (%s)", foi == -1 ? "o carregador da porta 9021 nao atende" :
         foi ? "o envio parou no meio" : "nao respondeu; ver vr1/agent.log");
    return VR1_FALHOU;
}
void vr1_iniciar(void)
{
    pthread_t t;
    if (pthread_create(&t, NULL, vr1_vigiar, NULL) == 0)
        pthread_detach(t);
}
