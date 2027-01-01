/* SPDX-License-Identifier: GPL-3.0-or-later
 * FrameFive: rest mode. The resident's own lines (cut out of main.c by rodar_sono.sh) against a false loader and a false
 * sound part, with a clock we push ahead; and the sound part's server with its listening socket killed under it. */
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
static volatile long long s_pulo;    /* ms the clock is ahead */
static uint64_t agora_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000ull + t.tv_nsec / 1000000 + s_pulo; }
static volatile int s_q, s_envio_n, s_som, s_loader_ok = 1;
int biblioteca_ligada(void) { return s_q; }
static void diga(const char *f, ...) { va_list a; va_start(a, f); printf("   "); vprintf(f, a); puts(""); va_end(a); }
#define CAPTURA_TROCA_H
#include <unistd.h>
#include <sys/socket.h>
static int captura_tirar_antiga(int p, int t) { (void)p, (void)t; const int r = s_som; s_som = 0; return r; }
static int porta_local(int p)
{
    int v[2];
    if (p == 9768 ? !s_som : 0) { errno = ECONNREFUSED; return -1; }
    if (p == 9021) { s_envio_n++; if (s_loader_ok) s_som = 1; }
    socketpair(AF_UNIX, SOCK_STREAM, 0, v);
    return v[0];
}
static const uint8_t captura_elf[64]; static const uint8_t *const fim_ = captura_elf + 64;
#define captura_elf_fim fim_
#include "sono_corte.h"
static uint64_t conf;
static void volta(int n) { while (n--) { if (captura_visita()) conf = 0; if (!conf || agora_ms() - conf >= 60000) { captura_garantir(); conf = agora_ms(); } usleep(2000); } }
static void min(int n) { while (n--) { s_pulo += 10000; volta(5); } }   /* 10 s at a time: awake */
static int ruim;
#define TEM(c, t) (printf("%s: %s\n", (c) ? "certo" : "ERRADO", t), ruim |= !(c))
int main(void)
{
    pthread_t t;
    volta(5);                      TEM(s_envio_n == 1 && s_som, "start: sent once, sound part on");
    pthread_create(&t, NULL, vigiar_sono, NULL); usleep(100000);
    min(1); volta(50);             TEM(s_envio_n == 1, "awake, no headset: nothing more");
    s_q = 1; volta(50);            TEM(s_envio_n == 1, "headset comes, sound part alive: nothing");
    s_som = 0; s_pulo += 7200000; volta(800);  /* asleep 2 h with the headset connected; the sound part gone */
                                   TEM(s_envio_n == 1, "woke up: nothing to the loader");
    TEM(s_acordadas == 1, "the sleep was noticed");
    for (int i = 0; i < 30; i++) { s_pulo += 10000; volta(600 / 10); } /* 5 min later */
                                   TEM(s_envio_n == 1, "5 min later, same connection: still nothing");
    s_q = 0; volta(5); s_acordou_ms = agora_ms() - 61000; s_loader_ok = 0; s_q = 1; volta(20);
                                   TEM(s_envio_n == 2, "a new visit: one try");
    for (int i = 0; i < 20; i++) { s_pulo += 10000; volta(60); }
                                   TEM(s_envio_n == 2, "it failed: not again in this visit");
    s_q = 0; volta(5); s_loader_ok = 1; s_acordou_ms = agora_ms() - 61000; s_acordadas = s_acordadas; s_q = 1; volta(20);
                                   TEM(s_envio_n == 3 && s_som, "next visit: on again");
    return ruim;
}
