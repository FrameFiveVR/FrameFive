/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md */
#include <pthread.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include "../residente/captura_troca.h"
/* a parte do som como a que esta no console: atende um por vez; versao 0 = sair; ocupada = ja serve o Quest por `ocupada` ms */
static int s_porta, s_ocupada;
static void *antiga(void *x)
{
    const int ls = *(int *)x;
    if (s_ocupada) usleep((unsigned)s_ocupada * 1000);
    for (int sair = 0; !sair;) {
        const int f = accept(ls, NULL, NULL);
        uint32_t h[8] = {0};
        const ssize_t n = recv(f, h, sizeof h, MSG_WAITALL);
        sair = n == (ssize_t)sizeof h && h[0] == 0x31435647u && h[1] == 0;
        close(f);
    }
    close(ls);
    return NULL;
}
static int caso(int ocupada, int prazo, int esperado, const char *nome)
{
    int ls = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t n = sizeof a;
    if (bind(ls, (struct sockaddr *)&a, sizeof a) || listen(ls, 2) || getsockname(ls, (struct sockaddr *)&a, &n)) return 1;
    s_porta = ntohs(a.sin_port); s_ocupada = ocupada;
    pthread_t t;
    pthread_create(&t, NULL, antiga, &ls);
    const int r = captura_tirar_antiga(s_porta, prazo);
    pthread_join(t, NULL);
    printf("%s: %s (%d)\n", r == esperado ? "certo" : "ERRADO", nome, r);
    return r != esperado || porta_local(s_porta) >= 0;   /* no fim a porta tem de estar livre */
}
int main(void)
{
    int ruim = caso(0, 2000, 1, "a antiga sai na hora");
    ruim |= caso(700, 2000, 1, "ocupada com o Quest: sai em seguida");
    ruim |= caso(1500, 300, -1, "demora mais que o prazo: avisa, e sai depois");
    ruim |= captura_tirar_antiga(s_porta, 300) != 0;     /* ninguem na porta */
    puts(ruim ? "ERRADO: troca do som" : "OK: troca do som");
    return ruim;
}
