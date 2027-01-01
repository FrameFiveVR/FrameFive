/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * A queda do cabo repetida no PC, com a linha de rede e o envio de verdade (codificar.c):
 * 127.0.0.1 = o cabo; 127.0.0.2 = o Wi-Fi, que aceita e nunca le (morreu calado); 127.0.0.3 = o Quest no endereco novo. */
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "modulo.h"
#define X(lib, ret, nome, args) ret (*r_##nome) args;
REAIS(X)
#undef X
int g_cod_hw;
volatile unsigned fan_frame_us = 11111;
mod_cabecalho fan_cabecalho;
static double seg(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec / 1e9; }
void fan_host_log(const char *f, ...)
{
    if (strstr(f, "diagnostico")) return;
    va_list a; va_start(a, f); printf("    %6.1f s  ", seg()); vprintf(f, a); puts(""); va_end(a);
}
uint64_t fan_host_now_us(void) { return (uint64_t)(seg() * 1e6); }
void fan_video_diagnostico(void) {}
#ifndef ANTIGO
static uint32_t s_ip_cabeca;
void cab_rede_ip(uint32_t ip) { s_ip_cabeca = ip; }
#endif
/* o PS5 dentro de um jogo: O_NONBLOCK recusado num socket, SO_NBIO aceito (rodar_religar.sh troca as duas funcoes) */
int __real_fcntl(int, int, ...);
int __real_setsockopt(int, int, int, const void *, socklen_t);
int __wrap_fcntl(int f, int k, long v)
{
    if (k == F_SETFL && (v & O_NONBLOCK)) { errno = EACCES; return -1; }
    return __real_fcntl(f, k, v);
}
int __wrap_setsockopt(int f, int a, int b, const void *p, socklen_t n)
{
    if (a != SOL_SOCKET || b != 0x1200) return __real_setsockopt(f, a, b, p, n);
    const int era = __real_fcntl(f, F_GETFL, 0);
    return __real_fcntl(f, F_SETFL, *(const int *)p ? era | O_NONBLOCK : era & ~O_NONBLOCK);
}
static int Dorme(unsigned u) { return usleep(u); }
#ifdef ANTIGO
#include "../build/testes/codificar_antigo.c"
#else
#include "../modulo/codificar.c"
#endif
int chip_tamanho(unsigned *w, unsigned *h) { (void)w; (void)h; return 0; }
int chip_ocupa(void) { return 0; }
int chip_esperar(int q) { (void)q; return 0; }
void chip_quest_entende(void) {}
void chip_preferir_programa(int v) { (void)v; }

typedef struct { const char *ip; int le, ls, fd; volatile uint64_t bytes; volatile int parar; } quest;
static void *atende(void *x)
{
    quest *q = x;
    static uint8_t lixo[4][1 << 16];
    while (!q->parar) {
        struct pollfd p = {.fd = q->ls, .events = POLLIN};
        if (q->fd < 0) {
            if (poll(&p, 1, 50) <= 0) continue;
            q->fd = accept(q->ls, NULL, NULL);
            uint8_t oi[48] = {0};
            send(q->fd, oi, sizeof oi, MSG_NOSIGNAL);
        }
        if (!q->le) { usleep(50000); continue; }
        struct pollfd r = {.fd = q->fd, .events = POLLIN};
        if (poll(&r, 1, 50) <= 0) continue;
        const ssize_t n = recv(q->fd, lixo[q->ip[8] & 3], 1 << 16, 0);
        if (n <= 0) { close(q->fd); q->fd = -1; } else q->bytes += (uint64_t)n;
    }
    if (q->fd >= 0) close(q->fd);
    close(q->ls);
    return NULL;
}
static void subir(quest *q, pthread_t *t)
{
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(COD_PORTA)};
    const int sim = 1;
    inet_pton(AF_INET, q->ip, &a.sin_addr);
    q->ls = socket(AF_INET, SOCK_STREAM, 0); q->fd = -1;
    setsockopt(q->ls, SOL_SOCKET, SO_REUSEADDR, &sim, sizeof sim);
    if (bind(q->ls, (struct sockaddr *)&a, sizeof a) || listen(q->ls, 2)) { perror("porta"); exit(1); }
    pthread_create(t, NULL, atende, q);
}
static void *imagens(void *x)      /* 90 por segundo, 100 KB cada, como no jogo */
{
    (void)x;
    static uint8_t q[100000];
    for (;;) { if (c.fd >= 0) enviar(3, q, sizeof q, 0, 2560, 1440, 0); usleep(11111); }
    return NULL;
}
static double ate(quest *q, double prazo)   /* quanto demorou para a imagem chegar neste Quest; -1 = nao chegou */
{
    const double de = seg();
    const uint64_t era = q->bytes;
    while (seg() - de < prazo) { if (q->bytes > era + 500000) return seg() - de; usleep(20000); }
    return -1;
}
static int diz(const char *nome, double t, double max)
{
    const int ok = t >= 0 && t <= max;
    if (t < 0) printf("%s: %s: NAO voltou\n", ok ? "certo" : "ERRADO", nome);
    else printf("%s: %s: %.1f s\n", ok ? "certo" : "ERRADO", nome, t);
    return !ok;
}
int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    r_sceKernelUsleep = Dorme;
    c.fd = -1;
    inet_pton(AF_INET, "127.0.0.2", &fan_cabecalho.pc_ip);
    quest cabo = {.ip = "127.0.0.1", .le = 1}, wifi = {.ip = "127.0.0.2", .le = 0}, novo = {.ip = "127.0.0.3", .le = 1}, cabo2 = {.ip = "127.0.0.1", .le = 1};
    pthread_t tc, tw, tn, tc2, tr, ti;
    int ruim = 0;
    subir(&cabo, &tc); subir(&wifi, &tw);
    pthread_create(&tr, NULL, cod_rede, NULL);
    pthread_create(&ti, NULL, imagens, NULL);
    ruim |= diz("jogando pelo cabo", ate(&cabo, 5), 3);
    cabo.parar = 1; pthread_join(tc, NULL);      /* o cabo cai; o Wi-Fi aceita e morre calado */
    usleep(3000000);
    subir(&cabo2, &tc2);                         /* o cabo volta */
    ruim |= diz("o cabo voltou, com o Wi-Fi morto", ate(&cabo2, 12), 6);
    cabo2.parar = 1; pthread_join(tc2, NULL);
    /* o Wi-Fi nem responde (Quest fora da rede): a fila cheia de quem nao atende faz a ligacao esperar */
    quest cabo3 = {.ip = "127.0.0.1", .le = 1};
    pthread_t tc3;
    struct sockaddr_in mudo = {.sin_family = AF_INET, .sin_port = htons(COD_PORTA)};
    inet_pton(AF_INET, "127.0.0.4", &mudo.sin_addr);
    const int lm = socket(AF_INET, SOCK_STREAM, 0), um = 1;
    __real_setsockopt(lm, SOL_SOCKET, SO_REUSEADDR, &um, sizeof um);
    if (bind(lm, (struct sockaddr *)&mudo, sizeof mudo) || listen(lm, 0)) return 1;
    for (int i = 0; i < 3; i++) {
        const int f = socket(AF_INET, SOCK_STREAM, 0);
        __real_fcntl(f, F_SETFL, O_NONBLOCK);
        connect(f, (struct sockaddr *)&mudo, sizeof mudo);
    }
    fan_cabecalho.pc_ip = mudo.sin_addr.s_addr;
    usleep(4000000);
    subir(&cabo3, &tc3);
    ruim |= diz("o cabo voltou, com o Quest fora do Wi-Fi", ate(&cabo3, 10), 4);
    cabo3.parar = 1; pthread_join(tc3, NULL);
    subir(&novo, &tn);                           /* sem cabo, e o Quest com outro endereco */
    inet_pton(AF_INET, "127.0.0.3", &fan_cabecalho.pc_ip);
    ruim |= diz("o Quest mudou de endereco", ate(&novo, 12), 6);
#ifndef ANTIGO
    /* ninguem atende: a fila cheia faz o connect esperar, como um aparelho desligado */
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t k = sizeof a;
    const int ls = socket(AF_INET, SOCK_STREAM, 0);
    if (bind(ls, (struct sockaddr *)&a, sizeof a) || listen(ls, 0) || getsockname(ls, (struct sockaddr *)&a, &k)) return 1;
    for (int i = 0; i < 2; i++) { const int f = socket(AF_INET, SOCK_STREAM, 0); prazo_ligar(f, (struct sockaddr *)&a, sizeof a, 100); }
    const double de = seg();
    const int rc = prazo_ligar(socket(AF_INET, SOCK_STREAM, 0), (struct sockaddr *)&a, sizeof a, 1500);
    ruim |= diz("aparelho desligado: desiste de ligar", rc == -1 ? seg() - de : -1, 1.8);
#endif
    puts(ruim ? "ERRADO: religar" : "OK: religar");
    fflush(stdout);
    _exit(ruim);
}
