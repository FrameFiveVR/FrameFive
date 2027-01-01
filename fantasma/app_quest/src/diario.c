/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * O log do app: vai para o logcat e guarda os ultimos 96 KB, para a pessoa gravar um arquivo e mandar para nos
 * quando algo der errado. O arquivo sai sem enderecos de rede. */
#include "comum.h"

#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef NEXO_FRAME
#define CABE (1024 * 1024)             /* over an hour: with 96 KB a game that failed earlier in the evening was gone */
#else
#define CABE (96 * 1024)
#endif
static char s_anel[CABE];
static size_t s_ini, s_tem;
static pthread_mutex_t s_trava = PTHREAD_MUTEX_INITIALIZER;

static int num(char c) { return c >= '0' && c <= '9'; }
#ifdef NEXO_FRAME
/* Our own log is a file people post too: no network addresses in it either. In place; "x.x.x.x" is never longer than an address. */
static void linha_sem_enderecos(char *b)
{
    char *w = b;
    for (const char *r = b; *r;) {
        const char *j = r;
        int g = 0;
        while (num(*j) && g < 4) {
            for (int k = 0; num(*j) && k < 3; k++) j++;
            if (++g < 4) { if (*j != '.') break; j++; }
        }
        if (g == 4 && !num(*j) && (r == b || !num(r[-1]))) { memcpy(w, "x.x.x.x", 7); w += 7; r = j; }
        else *w++ = *r++;
    }
    *w = 0;
}
#endif
void diario(int prio, const char *f, ...)
{
    char l[1200];
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    struct tm d;
    localtime_r(&t.tv_sec, &d);
    const int k = snprintf(l, 32, "%02d:%02d:%02d.%03d ", d.tm_hour, d.tm_min, d.tm_sec, (int)(t.tv_nsec / 1000000));
    va_list a;
    va_start(a, f);
    vsnprintf(l + k, sizeof l - (size_t)k - 1, f, a);
    va_end(a);
#ifdef NEXO_FRAME
    linha_sem_enderecos(l + k);
#endif
    __android_log_write(prio, "NexoVR", l + k);
    strcat(l, "\n");
    const size_t n = strlen(l);
    pthread_mutex_lock(&s_trava);
    for (size_t i = 0; i < n; i++) {
        s_anel[(s_ini + s_tem) % CABE] = l[i];
        if (s_tem < CABE) s_tem++;
        else s_ini = (s_ini + 1) % CABE;
    }
    pthread_mutex_unlock(&s_trava);
}


/* b tem de acabar em zero */
static void sem_enderecos(FILE *f, const char *b, size_t n)
{
    for (size_t i = 0; i < n;) {
        if (n - i > 9 && !memcmp(b + i, "usuario ", 8) && num(b[i + 8])) {   /* the number of the PS5's user */
            fputs("usuario x", f);
            for (i += 8; i < n && num(b[i]); i++) {}
            continue;
        }
        /* quatro numeros com ponto no meio = um endereco: vira x.x.x.x */
        size_t j = i;
        int grupos = 0;
        while (num(b[j]) && grupos < 4) {
            size_t k = j;
            while (num(b[k]) && k - j < 3) k++;
            j = k;
            if (++grupos < 4) { if (b[j] != '.') break; j++; }
        }
        if (grupos == 4 && (i == 0 || !num(b[i - 1]))) { fputs("x.x.x.x", f); i = j; }
        else fputc(b[i++], f);
    }
}

static char s_arquivo[480];
static _Atomic int s_falta;   /* o registro do PS5 ainda nao entrou no arquivo */
int diario_inteiro(void) { return !s_falta; }
int diario_gravar(const char *arquivo, const char *cabecalho)
{
    static char b[CABE + 1];
    pthread_mutex_lock(&s_trava);
    const size_t n = s_tem;
    for (size_t i = 0; i < n; i++) b[i] = s_anel[(s_ini + i) % CABE];
    pthread_mutex_unlock(&s_trava);
    b[n] = 0;
    FILE *f = fopen(arquivo, "w");
    if (!f) return -1;
    fputs(cabecalho, f);
    sem_enderecos(f, b, n);
    snprintf(s_arquivo, sizeof s_arquivo, "%s", arquivo);
    s_falta = 1;
    return fclose(f) == 0 ? 0 : -1;
}

void diario_anexar(const uint8_t *d, uint32_t n)
{
    if (!s_arquivo[0] || !n) return;
    char *b = malloc((size_t)n + 1);
    if (!b) return;
    memcpy(b, d, n);
    b[n] = 0;
    FILE *f = fopen(s_arquivo, "a");
    if (f) {
        sem_enderecos(f, b, n);
        fclose(f);
    }
    s_arquivo[0] = 0;   /* uma vez por relatorio */
    s_falta = 0;
    free(b);
}

#ifdef NEXO_FRAME
/* the PS5's log in the folder of our own logs: one file per game that was started, always its newest text */
static _Atomic int s_outro_jogo;
void diario_outro_jogo(void) { s_outro_jogo = 1; }
void diario_ps5(const uint8_t *d, uint32_t n)
{
    static char arq[420];
    const char *h = getenv("HOME");
    if (!n) return;
    if (atomic_exchange(&s_outro_jogo, 0) || !arq[0]) {
        char t[32];
        const time_t agora = time(NULL);
        struct tm l;
        localtime_r(&agora, &l);
        strftime(t, sizeof t, "%Y%m%d-%H%M%S", &l);
        snprintf(arq, sizeof arq, "%.280s/" MARCA "-logs/ps5-%s.log", h ? h : "/tmp", t);
    }
    char *b = malloc((size_t)n + 1);
    FILE *f = b ? fopen(arq, "w") : NULL;
    if (f) {
        memcpy(b, d, n);
        b[n] = 0;
        sem_enderecos(f, b, n);
        fclose(f);
    }
    free(b);
    LOGI("PS5 log: %u bytes %s %s", n, f ? "in" : "could NOT be written to", arq);
}
#endif
