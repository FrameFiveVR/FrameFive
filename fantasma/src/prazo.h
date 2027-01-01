/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
 * Ligar e mandar com hora para desistir. Quando a rede some em silencio (cabo solto com o Wi-Fi fraco, Quest que dormiu
 * ou trocou de endereco), connect e send comuns esperam minutos: a imagem ja ficou 198 s presa num send para
 * o Wi-Fi morto com o cabo ja de volta. */
#ifndef PRAZO_H
#define PRAZO_H
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <sys/socket.h>
/* Dentro de um jogo o PS5 recusa O_NONBLOCK num socket (fcntl responde EACCES) e a ligacao espera os 75 s do kernel: em
 * uso real a imagem e a cabeca ficaram presas assim depois de cada queda do cabo. A opcao da Sony SO_NBIO funciona.
 * Descoberto pelo projeto PS5VR (GPL-3.0, app/tools/native-app/stubs/libc_ext.c). */
#define PRAZO_SO_NBIO 0x1200
static inline int prazo_sem_esperar(int fd, int sim)
{
    if (setsockopt(fd, SOL_SOCKET, PRAZO_SO_NBIO, &sim, sizeof sim) == 0)
        return 0;
    const int era = fcntl(fd, F_GETFL, 0);
    return era >= 0 && fcntl(fd, F_SETFL, sim ? era | O_NONBLOCK : era & ~O_NONBLOCK) >= 0 ? 0 : -1;
}
/* 0 = ligado; -1 = nao deu, ou passou do prazo (errno ETIMEDOUT) */
static inline int prazo_ligar(int fd, const struct sockaddr *a, socklen_t n, int ms)
{
    if (prazo_sem_esperar(fd, 1) != 0)
        return -1;                       /* sem o prazo nao liga: melhor tentar de novo que ficar preso */
    int rc = connect(fd, a, n);
    if (rc != 0 && errno == EINPROGRESS) {
        struct pollfd p = {.fd = fd, .events = POLLOUT};
        int erro = ETIMEDOUT;
        socklen_t k = sizeof erro;
        if (poll(&p, 1, ms) > 0 && getsockopt(fd, SOL_SOCKET, SO_ERROR, &erro, &k) != 0)
            erro = EIO;
        rc = erro ? -1 : 0;
        errno = erro;
    }
    const int e = errno;
    prazo_sem_esperar(fd, 0);
    errno = e;
    return rc;
}
/* manda tudo; -1 = caiu, ou nem um byte saiu durante ms */
static inline int prazo_mandar(int fd, const uint8_t *b, size_t n, int ms)
{
    for (int parado = 0; n;) {
        const ssize_t s = send(fd, b, n, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (s > 0) { b += s; n -= (size_t)s; parado = 0; continue; }
        if (s == 0 || (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK))
            return -1;
        if (parado >= ms) { errno = ETIMEDOUT; return -1; }
        struct pollfd p = {.fd = fd, .events = POLLOUT};
        if (poll(&p, 1, 100) == 0) parado += 100;
    }
    return 0;
}
#endif
