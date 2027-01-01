/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * O pouco de biblioteca C que o modulo usa. Ele entra no jogo antes de a
 * biblioteca C do jogo estar pronta, entao nao conta com ela. */
#include "modulo.h"

#include <stdarg.h>

void *memcpy(void *d, const void *s, size_t n)
{
    void *r = d;
    __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory");
    return r;
}
void *memset(void *d, int c, size_t n)
{
    void *r = d;
    __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory");
    return r;
}
void *memmove(void *d, const void *s, size_t n)
{
    uint8_t *a = d;
    const uint8_t *b = s;
    if (a <= b || a >= b + n)
        return memcpy(d, s, n);
    while (n--)
        a[n] = b[n];
    return d;
}
int memcmp(const void *a, const void *b, size_t n)
{
    const uint8_t *x = a, *y = b;
    for (; n; n--, x++, y++)
        if (*x != *y)
            return *x - *y;
    return 0;
}
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return (uint8_t)*a - (uint8_t)*b;
}
int strncmp(const char *a, const char *b, size_t n)
{
    for (; n && *a && *a == *b; n--)
        a++, b++;
    return n ? (uint8_t)*a - (uint8_t)*b : 0;
}

/* as contas pelo x87: precisao de sobra para angulos de poucos radianos */
double sin(double x) { long double r; __asm__("fsin" : "=t"(r) : "0"((long double)x) : "cc"); return (double)r; }
double cos(double x) { long double r; __asm__("fcos" : "=t"(r) : "0"((long double)x) : "cc"); return (double)r; }
float sinf(float x) { return (float)sin(x); }
float cosf(float x) { return (float)cos(x); }
float sqrtf(float x) { float r; __asm__("sqrtss %1, %0" : "=x"(r) : "x"(x)); return r; }

/* -- texto: %d %i %u %x %X %p %s %c %f, com l ll z, largura, 0 e .precisao --- */
typedef struct { char *o; size_t n, p; } saida;
static void poe(saida *s, char c) { if (s->p + 1 < s->n) s->o[s->p] = c; s->p++; }
static void numero(saida *s, uint64_t v, unsigned base, int neg, int larg, int zero)
{
    char t[24];
    int n = 0;
    do t[n++] = "0123456789abcdef"[v % base]; while (v /= base);
    if (neg && zero)
        poe(s, '-');
    for (int i = n + neg; i < larg; i++)
        poe(s, zero ? '0' : ' ');
    if (neg && !zero)
        poe(s, '-');
    while (n)
        poe(s, t[--n]);
}
static int texto(char *o, size_t n, const char *f, va_list ap)
{
    saida s = {o, n, 0};
    for (; *f; f++) {
        if (*f != '%') { poe(&s, *f); continue; }
        int zero = 0, larg = 0, prec = 3, l = 0;
        if (*++f == '0') { zero = 1; f++; }
        for (; *f >= '0' && *f <= '9'; f++) larg = larg * 10 + *f - '0';
        if (*f == '.') for (f++, prec = 0; *f >= '0' && *f <= '9'; f++) prec = prec * 10 + *f - '0';
        for (; *f == 'l' || *f == 'z'; f++) l = 1;
        switch (*f) {
        case 'd': case 'i': {
            const int64_t v = l ? va_arg(ap, int64_t) : va_arg(ap, int);
            numero(&s, v < 0 ? 0 - (uint64_t)v : (uint64_t)v, 10, v < 0, larg, zero);
            break; }
        case 'u': numero(&s, l ? va_arg(ap, uint64_t) : va_arg(ap, unsigned), 10, 0, larg, zero); break;
        case 'x': case 'X': numero(&s, l ? va_arg(ap, uint64_t) : va_arg(ap, unsigned), 16, 0, larg, zero); break;
        case 'p': poe(&s, '0'); poe(&s, 'x'); numero(&s, (uint64_t)va_arg(ap, void *), 16, 0, 0, 0); break;
        case 'c': poe(&s, (char)va_arg(ap, int)); break;
        case 's': { const char *t = va_arg(ap, const char *); for (t = t ? t : "(nulo)"; *t; t++) poe(&s, *t); break; }
        case 'f': {
            double v = va_arg(ap, double);
            const int neg = v < 0;
            uint64_t e = 1;
            for (int i = 0; i < prec; i++) e *= 10;
            const double m = (neg ? -v : v) * (double)e + 0.5;
            if (!(m < 1e18)) { poe(&s, '?'); break; }
            numero(&s, (uint64_t)m / e, 10, neg, 0, 0);
            if (prec) { poe(&s, '.'); numero(&s, (uint64_t)m % e, 10, 0, prec, 1); }
            break; }
        case 0: f--; break;
        default: poe(&s, *f);
        }
    }
    if (n) o[s.p < n ? s.p : n - 1] = 0;
    return (int)s.p;
}

void fan_host_log(const char *f, ...)
{
    char l[400];
    va_list ap;
    va_start(ap, f);
    int n = texto(l, sizeof l - 1, f, ap);
    va_end(ap);
    if (n > (int)sizeof l - 2)
        n = (int)sizeof l - 2;
    l[n++] = '\n';
    while (__atomic_exchange_n(&g_conversa.trava, 1, __ATOMIC_ACQUIRE))
        __builtin_ia32_pause();
    const uint64_t w = g_conversa.escrito;
    for (int i = 0; i < n; i++)
        g_conversa.log[(w + (uint64_t)i) % MOD_LOG] = l[i];
    __atomic_store_n(&g_conversa.escrito, w + (uint64_t)n, __ATOMIC_RELEASE);
    __atomic_store_n(&g_conversa.trava, 0, __ATOMIC_RELEASE);
}

/* -- o que os fontes comuns chamam pelo nome vai para a funcao que o residente achou */
uint64_t fan_host_now_us(void) { return r_sceKernelGetProcessTime(); }
int pthread_mutex_lock(pthread_mutex_t *m) { return r_pthread_mutex_lock(m); }
int pthread_mutex_unlock(pthread_mutex_t *m) { return r_pthread_mutex_unlock(m); }
int pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *x) { return r_pthread_create(t, a, f, x); }
int pthread_detach(pthread_t t) { return r_pthread_detach(t); }
int socket(int a, int b, int c) { return r_socket(a, b, c); }
int connect(int f, const struct sockaddr *a, socklen_t n) { return r_connect(f, a, n); }
int setsockopt(int f, int a, int b, const void *c, socklen_t n) { return r_setsockopt(f, a, b, c, n); }
int getsockopt(int f, int a, int b, void *c, socklen_t *n) { return r_getsockopt ? r_getsockopt(f, a, b, c, n) : -1; }
int fcntl(int f, int c, ...)
{
    __builtin_va_list l;
    __builtin_va_start(l, c);
    const long v = __builtin_va_arg(l, long);
    __builtin_va_end(l);
    return r_fcntl && r_getsockopt ? r_fcntl(f, c, v) : -1;   /* sem elas, prazo_ligar liga do jeito comum */
}
ssize_t send(int f, const void *b, size_t n, int x) { return r_send(f, b, n, x); }
ssize_t recv(int f, void *b, size_t n, int x) { return r_recv(f, b, n, x); }
int poll(struct pollfd *p, nfds_t n, int t) { return r_poll(p, n, t); }
int close(int f) { return r_close(f); }
int usleep(useconds_t u) { return r_sceKernelUsleep(u); }
unsigned sleep(unsigned s) { r_sceKernelUsleep(s * 1000000u); return 0; }
int *__error(void) { return r___error(); }
