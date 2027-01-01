/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
 * O que o codigo do NexoVR (cabeca, rede, codificador) chama pelo nome, respondido com o que o agente do Ghost VR ja
 * achou no jogo. E o papel de modulo/mini.c nos jogos de PS VR2. */
#include "../../modulo/modulo.h"
#include "../../modulo/chip.h"
#include <stdarg.h>

/* do lado do agente (agente.c, core.c) */
int agent_vsnprintf(char *o, size_t n, const char *f, va_list ap);
void nx_diga(const char *linha);
uint64_t nx_agora(void);
int nx_dormir(uint32_t us);
int nx_linha(void *(*f)(void *), void *x);
void *nexo_memoria(size_t n);
extern int (*p_socket)(int, int, int), (*p_connect)(int, const void *, uint32_t);
extern int (*p_setsockopt)(int, int, int, const void *, uint32_t), (*p_getsockopt)(int, int, int, void *, uint32_t *);
extern int (*p_fcntl)(int, int, long), (*p_poll)(void *, uint32_t, int), (*p_close)(int), *(*p_error)(void);
extern int64_t (*p_send)(int, const void *, size_t, int), (*p_recv)(int, void *, size_t, int);

mod_cabecalho fan_cabecalho;
int g_cod_hw;                        /* a captura do PS5 nao vale aqui: a imagem e sempre a nossa */
extern int g_cod_pequeno;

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
double sin(double x) { long double r; __asm__("fsin" : "=t"(r) : "0"((long double)x) : "cc"); return (double)r; }
double cos(double x) { long double r; __asm__("fcos" : "=t"(r) : "0"((long double)x) : "cc"); return (double)r; }
float sinf(float x) { return (float)sin(x); }
float cosf(float x) { return (float)cos(x); }
float sqrtf(float x) { float r; __asm__("sqrtss %1, %0" : "=x"(r) : "x"(x)); return r; }

void fan_host_log(const char *f, ...)
{
    char l[400], m[300];             /* o escritor do agente nao conhece %ll; aqui long ja tem 64 bits */
    size_t n = 0;
    for (const char *p = f; *p && n < sizeof m - 1; p++)
        if (!(*p == '+' && p > f && p[-1] == '%') &&     /* nem %+ */
            !(p[0] == 'l' && p[1] == 'l' && p > f && (p[-1] == '%' || p[-1] == '+' || (p[-1] >= '0' && p[-1] <= '9'))))
            m[n++] = *p;
    m[n] = 0;
    va_list ap;
    va_start(ap, f);
    agent_vsnprintf(l, sizeof l, m, ap);
    va_end(ap);
    nx_diga(l);
}
uint64_t fan_host_now_us(void) { return nx_agora(); }
int usleep(useconds_t u) { return nx_dormir(u); }
unsigned sleep(unsigned s) { nx_dormir(s * 1000000u); return 0; }

/* a trava: uma palavra dentro do proprio pthread_mutex_t (zero = livre, como PTHREAD_MUTEX_INITIALIZER) */
_Static_assert(sizeof(pthread_mutex_t) >= 4, "a trava cabe");
int pthread_mutex_lock(pthread_mutex_t *m)
{
    for (unsigned n = 0; __atomic_exchange_n((uint32_t *)(void *)m, 1, __ATOMIC_ACQUIRE); n++)
        if (n < 200) __builtin_ia32_pause(); else nx_dormir(50);
    return 0;
}
int pthread_mutex_unlock(pthread_mutex_t *m) { __atomic_store_n((uint32_t *)(void *)m, 0, __ATOMIC_RELEASE); return 0; }
int pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *x) { (void)a; memset(t, 0, sizeof *t); return nx_linha(f, x); }
int pthread_detach(pthread_t t) { (void)t; return 0; }

int socket(int a, int b, int c) { return p_socket ? p_socket(a, b, c) : -1; }
int connect(int f, const struct sockaddr *a, socklen_t n) { return p_connect(f, a, n); }
int setsockopt(int f, int a, int b, const void *c, socklen_t n) { return p_setsockopt(f, a, b, c, n); }
int getsockopt(int f, int a, int b, void *c, socklen_t *n) { return p_getsockopt ? p_getsockopt(f, a, b, c, n) : -1; }
int fcntl(int f, int c, ...)
{
    va_list l;
    va_start(l, c);
    const long v = va_arg(l, long);
    va_end(l);
    return p_fcntl ? p_fcntl(f, c, v) : -1;
}
ssize_t send(int f, const void *b, size_t n, int x) { return p_send(f, b, n, x); }
ssize_t recv(int f, void *b, size_t n, int x) { return p_recv(f, b, n, x); }
int poll(struct pollfd *p, nfds_t n, int t) { return p_poll(p, n, t); }
int close(int f) { return p_close(f); }
int *__error(void) { static int sem; return p_error ? p_error() : &sem; }

/* o que codificar.c pede direto ao sistema */
static int dormir(unsigned u) { return nx_dormir(u); }
static int da_reserva(int64_t a, int64_t b, size_t n, size_t d, int e, int64_t *f)
{
    (void)a; (void)b; (void)d; (void)e;
    *f = (int64_t)(uintptr_t)nexo_memoria(n);
    return *f ? 0 : -1;
}
static int ja_mapeada(void **va, size_t n, int p, int f, int64_t o, size_t al) { (void)n; (void)p; (void)f; (void)al; *va = (void *)(uintptr_t)o; return 0; }
static int nao_volta(int64_t o, size_t n) { (void)o; (void)n; return -1; }
int (*r_sceKernelUsleep)(unsigned) = dormir;
/* a memoria vem toda de nexo_memoria, que respeita a do jogo: nunca do sistema por fora */
int (*r_sceKernelAllocateDirectMemory)(int64_t, int64_t, size_t, size_t, int, int64_t *) = da_reserva;
int (*r_sceKernelMapDirectMemory)(void **, size_t, int, int, int64_t, size_t) = ja_mapeada;
int (*r_sceKernelReleaseDirectMemory)(int64_t, size_t) = nao_volta;
/* o chip so usa a memoria que lhe demos */
static int nao_sobra(int64_t a, int64_t b, size_t c, int64_t *o, size_t *n) { (void)a; (void)b; (void)c; (void)o; *n = 0; return 0; }
int (*r_sceKernelAvailableDirectMemorySize)(int64_t, int64_t, size_t, int64_t *, size_t *) = nao_sobra;
void fan_video_diagnostico(void) {}

/* -- o chip de video: modulo/chip.c, igual ao dos jogos de PS VR2. A memoria e as bibliotecas ja vem prontas (agente.c) */
const char *(*r_sceKernelGetFsSandboxRandomWord)(void);          /* vazio: chip.c nao carrega nada por conta propria */
int (*r_sceKernelLoadStartModule)(const char *, size_t, const void *, uint32_t, void *, int *);
int (*r_sceKernelOpen)(const char *, int, uint16_t);             /* "sem_chip" quem olha e o programa de fora */
int (*r_sceKernelClose)(int);
int (*r_sceKernelMunmap)(void *, size_t);
static int nada_solta(void *p, size_t n) { (void)p; (void)n; return -1; }
int nx_chip_ligar(void *m)
{
    void *param[2] = {NULL, m};
#define X(lib, ret, nome, args) if (!r_##nome) { fan_host_log("chip: falta " #nome); return -1; }
    REAIS_CHIP(X)
#undef X
    _Static_assert(CHIP_MEMORIA == 96u << 20, "NX_CHIP_MEMORIA");
    r_sceKernelMunmap = nada_solta;
    chip_quanto_pedir();
    chip_jogo_ligou(param);
    return 0;
}
void nx_chip_cabe(int n) { chip_cabe(n); }

void cod_medir(const uint8_t *yuv, unsigned w, unsigned h, uint64_t chegou);
void nx_ip(uint32_t ip) { __atomic_store_n(&fan_cabecalho.pc_ip, ip, __ATOMIC_RELAXED); if (ip) cab_rede_ip(ip); }
void nx_comecar(uint32_t ip)
{
    g_cod_pequeno = 1;               /* a memoria para 2688x1536 basta: e o tamanho que mandamos (medidas.h) */
    nx_ip(ip);
    fan_set_cabeca(cab_pose);
    fan_set_controles(cab_controle_at);
    cab_rede_iniciar_ip(ip);
}
void nx_mandar(const fan_quadro *q, const uint8_t *yuv, unsigned w, unsigned h)
{
    cab_quadro(q);                   /* de onde foi desenhado vai na frente da imagem */
    cod_medir(yuv, w, h, nx_agora());
}
