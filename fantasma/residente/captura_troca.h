/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * Ao atualizar o NexoVR, a parte do som que ja rodava no PS5 continuava sendo a antiga (a nova so entra com a porta livre).
 * Aqui o residente novo pede a antiga para sair, de dentro do console (127.0.0.1, que ela sempre aceita), e espera a porta
 * ficar livre. O pedido e o mesmo desde a primeira versao: o "oi" com versao 0.
 * Devolve 0 = nao havia nenhuma, 1 = saiu, -1 = nao saiu no prazo. */
#ifndef CAPTURA_TROCA_H
#define CAPTURA_TROCA_H
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdint.h>
#include <sys/socket.h>
#include <unistd.h>
static int porta_local(int porta)
{
    const int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0)
        return -1;
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)porta), .sin_addr.s_addr = htonl(0x7f000001u)};
    if (connect(s, (struct sockaddr *)&a, sizeof a) != 0) {
        close(s);
        return -1;
    }
    return s;
}
static int captura_tirar_antiga(int porta, int prazo_ms)
{
    const uint32_t oi[8] = {0x31435647u, 0};     /* "GVC1", versao 0: sair */
    int s = porta_local(porta);
    if (s < 0)
        return 0;
    const int foi = send(s, oi, sizeof oi, 0) == (ssize_t)sizeof oi;
    shutdown(s, SHUT_WR);
    char c;
    struct timeval tv = {.tv_sec = prazo_ms / 1000, .tv_usec = prazo_ms % 1000 * 1000};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    const int atendeu = recv(s, &c, 1, 0) == 0;  /* ela fecha a ligacao quando atende o pedido */
    close(s);                                    /* sem resposta (ocupada): o pedido fica na fila dela; nao insistir, enche a fila */
    if (!atendeu)
        return -1;
    for (int i = 0; foi && i < prazo_ms / 100; i++) {
        if ((s = porta_local(porta)) < 0)
            return 1;
        close(s);
        usleep(100000);
    }
    return -1;
}
#endif
