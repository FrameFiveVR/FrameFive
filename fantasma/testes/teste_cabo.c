/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * cabo.c e cabo_chave.c de verdade. "chave PASTA": gera e grava uma assinatura para o openssl conferir.
 * "PORTA PASTA SEGUNDOS": espera o rele (rele_usb.py ou o Quest de mentira) e conversa. */
#define _GNU_SOURCE
#include "../residente/cabo.h"
int g_pt;
#include <arpa/inet.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
static int s_fd; static uint8_t *s_onde;
static void diga(const char *f, ...) { va_list a; va_start(a, f); struct timespec t; clock_gettime(CLOCK_REALTIME, &t); printf("[%ld.%03ld] ", t.tv_sec % 1000, t.tv_nsec / 1000000); vprintf(f, a); va_end(a); puts(""); fflush(stdout); }
static int tudo(void *b, size_t n, int le) { for (size_t k = 0; k < n;) { ssize_t r = le ? read(s_fd, (char *)b + k, n - k) : write(s_fd, (char *)b + k, n - k); if (r <= 0) return -1; k += (size_t)r; } return 0; }
static int f_fd(short *e) { *e = POLLIN; return s_fd; }
#define VER(...) do { if (getenv("VER")) diga(__VA_ARGS__); } while (0)
static int f_ler(void *b, uint32_t n) { uint32_t h[2] = {'R', n}; s_onde = b; return tudo(h, 8, 0); }
static int f_escrever(const void *b, uint32_t n) { uint32_t h[2] = {'W', n}; VER("> %u %.4s", n, n == 24 ? (const char *)b : ""); return tudo(h, 8, 0) || tudo((void *)b, n, 0); }
static int f_colher(uint32_t *leu)
{
    int r = 0, n = 0; uint32_t h[2]; struct pollfd p = {.fd = s_fd, .events = POLLIN};
    while (poll(&p, 1, 0) > 0) {
        if (ioctl(s_fd, FIONREAD, &n) || n == 0) return -1;
        if (tudo(h, 8, 1)) return -1;
        if (h[0] == 'r') { if (tudo(s_onde, h[1], 1)) return -1; *leu = h[1]; r |= 1; VER("< %u %.4s", h[1], h[1] == 24 ? (char *)s_onde : ""); }
        else if (h[0] == 'w') r |= 2;
        else return -1;
    }
    return r;
}
static volatile int s_sair;
static void *relogio(void *x) { sleep((unsigned)atoi(x)); s_sair = 1; return NULL; }
/* o residente instala o app: manda 700 KB para um servico do adb e espera a volta */
static void *servico(void *x)
{
    (void)x; sleep(2); static uint8_t b[700000]; char r[64] = ""; int n = 0;
    const int fd = cabo_servico("exec:instala");
    for (size_t f = 0; fd >= 0 && f < sizeof b;) { ssize_t k = send(fd, b + f, sizeof b - f, 0); if (k <= 0) break; f += (size_t)k; }
    if (fd >= 0) { n = (int)recv(fd, r, 60, 0); close(fd); }
    printf("servico: %s\n", n > 0 && !strcmp(r, "Success") ? "certo" : "ERROR"); fflush(stdout);
    return NULL;
}
int main(int c, char **v)
{
    char arq[300]; static cabo_chave k; struct timespec a, b;
    cabo_diga = cabo_aviso = diga;
    snprintf(arq, sizeof arq, "%s/cabo.chave", v[2]);
    clock_gettime(CLOCK_MONOTONIC, &a);
    const int rc = cabo_chave_abrir(&k, arq);
    clock_gettime(CLOCK_MONOTONIC, &b);
    printf("chave rc %d em %ld ms\n", rc, (b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000);
    if (rc) return 1;
    if (!strcmp(v[1], "chave")) {
        uint8_t tk[20], s[256]; char p[800];
        for (int i = 0; i < 20; i++) tk[i] = (uint8_t)(i * 7 + 1);
        cabo_chave_assinar(&k, tk, s);
        snprintf(arq, sizeof arq, "%s/token", v[2]); FILE *f = fopen(arq, "wb"); fwrite(tk, 20, 1, f); fclose(f);
        snprintf(arq, sizeof arq, "%s/assinatura", v[2]); f = fopen(arq, "wb"); fwrite(s, 256, 1, f); fclose(f);
        cabo_chave_publica(&k, p, sizeof p);
        snprintf(arq, sizeof arq, "%s/publica", v[2]); f = fopen(arq, "wb"); fputs(p, f); fclose(f);
        return 0;
    }
    int l = socket(AF_INET, SOCK_STREAM, 0), sim = 1; struct sockaddr_in e = {.sin_family = AF_INET, .sin_port = htons(atoi(v[1]))};
    setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &sim, sizeof sim);
    if (bind(l, (void *)&e, sizeof e) || listen(l, 1)) return 2;
    puts("esperando o rele"); fflush(stdout);
    s_fd = accept(l, NULL, NULL);
    setsockopt(s_fd, 6, 1, &sim, sizeof sim);
    pthread_t t; pthread_create(&t, NULL, relogio, v[3]);
    pthread_t ts; pthread_create(&ts, NULL, servico, NULL);
    cabo_fio fio = {f_fd, f_ler, f_escrever, f_colher, 512};
    printf("acabou: %d\n", cabo_conversar(&fio, &k, &s_sair));
}
