/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
 * Carrega no PC o MESMO modulo.elf que entra no jogo, com as mesmas contas do
 * residente, e faz de conta que e um jogo: procura as funcoes, abre o headset,
 * entrega quadros com as fichas de textura. O PS5 em volta (memoria, tela, GPU,
 * PC na rede) e de mentira, mas confere cada pacote que recebe.
 * Uso: teste_modulo modulo.elf eboot.elf */
#include "../residente/carregar.h"
#include "../residente/porta.h"
#include "../src/fantasma.h"

#include <setjmp.h>
#include <signal.h>
#include <immintrin.h>
#include <math.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static int s_erros;
#define CHECA(c, ...) do { if (!(c)) { s_erros++; printf("FALHOU linha %d: %s ", __LINE__, #c); printf(" " __VA_ARGS__); puts(""); } } while (0)

static uint8_t *abrir(const char *c, size_t *n)
{
    FILE *f = fopen(c, "rb");
    if (!f) { perror(c); exit(2); }
    fseek(f, 0, SEEK_END);
    *n = (size_t)ftell(f);
    rewind(f);
    uint8_t *b = malloc(*n + 1);
    if (fread(b, 1, *n, f) != *n) exit(2);
    fclose(f);
    return b;
}

/* -- o kernel de mentira -------------------------------------------------------- */
static uint64_t m_tempo(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000 + (uint64_t)t.tv_nsec / 1000; }
static int m_dorme(unsigned u) { return usleep(u); }
static uint8_t *s_mem; static size_t s_tam;
static int m_aloca(int64_t a, int64_t b, size_t n, size_t al, int t, int64_t *o) { (void)a; (void)b; (void)al; CHECA(t == 12); s_tam = n; *o = 0x1000000; return 0; }
static int m_mapeia(void **p, size_t n, int prot, int f, int64_t o, size_t al)
{
    (void)f; (void)o;
    CHECA(prot == 0x33 && n == s_tam);
    uint8_t *q = mmap(0, n + al, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    s_mem = (uint8_t *)(((uintptr_t)q + al - 1) & ~(uintptr_t)(al - 1));
    *p = s_mem;
    return 0;
}
static int m_solta(int64_t o, size_t n) { (void)o; (void)n; return 0; }
static int m_trava(uint64_t *m) { while (__atomic_exchange_n(m, 1, __ATOMIC_ACQUIRE)) usleep(5); return 0; }
static int m_destrava(uint64_t *m) { __atomic_store_n(m, 0, __ATOMIC_RELEASE); return 0; }
static int m_cria(pthread_t *t, const void *a, void *(*f)(void *), void *x) { CHECA(!a); return pthread_create(t, NULL, f, x); }
static int *m_erro(void) { static int e; return &e; }
/* a rede do PS5 usa numeros do FreeBSD */
static int m_liga(int f, const uint8_t *a, unsigned n)
{
    struct sockaddr_in d = {.sin_family = AF_INET};
    CHECA(n == 16 && a[1] == AF_INET);
    memcpy(&d.sin_port, a + 2, 2);
    memcpy(&d.sin_addr, a + 4, 4);
    return connect(f, (struct sockaddr *)&d, sizeof d);
}
static ssize_t m_envia(int f, const void *b, size_t n, int x) { CHECA((x & ~0x20080) == 0); return send(f, b, n, MSG_NOSIGNAL | (x & 0x80 ? MSG_DONTWAIT : 0)); }
static int m_opcao(int f, int a, int b, const void *c, unsigned n) { (void)f; (void)a; (void)b; (void)c; (void)n; return 0; }

/* -- as bibliotecas de mentira ---------------------------------------------------- */
static int m_sysmodulo(uint32_t id) { (void)id; return (int)0x805a1000; }
static int m_carrega(const char *c, size_t n, const void *a, uint32_t f, void *o, int *r) { (void)c; (void)n; (void)a; (void)f; (void)o; (void)r; return -1; }
static int m_pad(int u, int t, int i, const void *p) { (void)u; (void)i; (void)p; CHECA(t == 0); return 77; }
static int s_pad_lido;
static int m_pad_le(int h, void *d) { s_pad_lido = h; *(uint32_t *)d = 0x4000; return 0; }
static int m_pad_h(int u, int t, int i) { (void)u; (void)t; (void)i; return 77; }
static int m_pad_f(int h) { return h == 77 ? 0 : -1; }

#define TV 0x1234
static struct { void *dados; int conjunto; } s_telas[16];
static int s_flips_meus, s_flips_do_jogo, s_ultimo = -1, s_jogo_flipando;
static int64_t s_arg;
static int m_abre(int u, int b, int i, const void *p) { (void)u; (void)i; (void)p; CHECA(b == 0); return TV; }
static int s_fechou;
static int m_fecha(int h) { CHECA(h == TV); s_fechou++; return 0; }
static void m_attr(uint8_t *a, uint64_t f, uint32_t t, uint32_t l, uint32_t al, uint64_t o, uint32_t r0, uint64_t r1)
{
    (void)o; (void)r0; (void)r1;
    CHECA(f == 0x8000000000000000ull && t == 0 && l == 1920 && al == 1080);
    a[0] = 0x5a;
}
static int m_registra(int h, int c, int i, void *const *b, int n, const uint8_t *a, int k, void *o)
{
    (void)o;
    CHECA(h == TV && k == 0 && i + n <= 16 && a);
    for (int j = 0; j < n; j++) {
        CHECA(!s_telas[i + j].dados && b[4 * j] && !b[4 * j + 1]);
        s_telas[i + j].dados = b[4 * j];
        s_telas[i + j].conjunto = c;
    }
    return 0;
}
static int m_flip(int h, int i, int m, int64_t a)
{
    CHECA(h == TV && i >= 0 && i < 16 && s_telas[i].dados && m == 1);
    s_ultimo = i;
    s_arg = a;
    if (s_jogo_flipando) s_flips_do_jogo++; else s_flips_meus++;
    return 0;
}
static int m_zero(void) { return 0; }
static uint32_t *m_setflip(void *l, uint32_t h, int32_t i, uint32_t m, int64_t a) { (void)l; (void)m; (void)a; CHECA(h == TV); s_ultimo = i; return l; }
static uint32_t *m_marca(void *l, uint8_t e, int16_t ev, uint64_t d, int8_t ds, uint32_t *onde, uint32_t in, uint64_t v, uint16_t g, uint16_t r, int8_t s, int32_t p)
{
    (void)ev; (void)ds; (void)in; (void)g; (void)r; (void)s; (void)p;
    CHECA(e == 40 && d == 0 && (uint8_t *)onde > s_mem && (uint8_t *)onde < s_mem + s_tam);
    *onde = (uint32_t)v;             /* a GPU terminou na hora */
    return l;
}

/* -- a GPU de mentira: le cada pacote e roda o programa de espelho.ll -------------- */
__m128 cor(int x, int y, const uint32_t *t);
float amostra_falsa(int e, int x, int y, int c) { return c == 0 ? (float)x / 4096 : c == 1 ? (float)y / 2048 : e ? 1.0f : 0.25f; }
static uint64_t ficha_end(const uint32_t *t) { return (uint64_t)t[0] << 8 | (uint64_t)(t[1] & 0xff) << 40; }
static unsigned ficha_l(const uint32_t *t) { return ((t[1] >> 30) | (t[2] & 0xfff) << 2) + 1; }
static unsigned ficha_a(const uint32_t *t) { return (t[2] >> 14 & 0x3fff) + 1; }
static uint32_t s_olhos[2][8];
__m128 amostra(int e, float u, float v, const uint32_t *t)
{
    const uint32_t *f = t + 8 * e;
    if (u < 0 || u > 1 || v < 0 || v > 1) s_erros++;
    return _mm_setr_ps(amostra_falsa(e, (int)(u * (float)ficha_l(f)), (int)(v * (float)ficha_a(f)), 0),
                       amostra_falsa(e, (int)(u * (float)ficha_l(f)), (int)(v * (float)ficha_a(f)), 1), e ? 1.0f : 0.25f, 1.0f);
}
/* a curva, como a GPU a le: bilinear, pontos em (i + 0,5) / n */
float curva(int e, int eixo, float u, const uint32_t *t)
{
    const uint32_t *f = t + 64 + 16 * e + 8 * eixo;
    const float *v = (const float *)ficha_end(f);
    const unsigned n = ficha_l(f) & 0x3fff;
    if ((f[1] >> 20 & 0x1ff) != 22 || f[3] >> 28 != 8) s_erros++;
    const float x = fminf(fmaxf(u * (float)n - 0.5f, 0), (float)(n - 1));
    const unsigned i = (unsigned)x, j = i + 1 < n ? i + 1 : i;
    return v[i] + (v[j] - v[i]) * (x - (float)i);
}
static float torto(int k, float u) { return k < 2 ? u * u * (3 - 2 * u) * 0.5f + u * 0.5f : u + 0.1f * sinf(6.2831853f * u); }
static int s_copias;
static int s_envios, s_pintar = 1, s_travar;
static uint32_t s_sh[0x1000];
static int m_submete(const void *d)
{
    const uint32_t *w, n_ = 0;
    uint32_t n = n_;
    memcpy(&w, d, 8);
    memcpy(&n, (const uint8_t *)d + 8, 4);
    CHECA((const uint8_t *)w >= s_mem && n < 512);
    if (s_travar) return 0;
    uint32_t i = 0, esperas = 0, marcas = 0, rodou = 0;
    memset(s_sh, 0xee, sizeof s_sh);
    while (i < n) {
        const uint32_t h = w[i], op = h >> 8 & 0xff, c = (h >> 16 & 0x3fff) + 1;
        const uint32_t *p = w + i + 1;
        CHECA(h >> 30 == 3 && i + 1 + c <= n, "pacote %08x em %u", h, i);
        if (op == 0x49) {            /* RELEASE_MEM */
            CHECA(c == 7 && (p[0] & 0x3f) == 20 && (p[0] >> 8 & 15) == 5 && p[1] >> 29 == 1);
            uint32_t *m = (uint32_t *)((uint64_t)p[3] << 32 | p[2]);
            CHECA((uint8_t *)m > s_mem && (uint8_t *)m < s_mem + s_tam);
            *m = p[4];
            marcas++;
        } else if (op == 0x3c) {     /* WAIT_REG_MEM: o valor tem de estar la, senao travaria */
            CHECA(c == 6 && (p[0] & 7) == 3);
            CHECA(*(uint32_t *)((uint64_t)p[2] << 32 | p[1]) == p[3]);
            esperas++;
        } else if (op == 0x58) {
            CHECA(c == 7);
        } else if (op == 0x76) {
            for (uint32_t k = 0; k + 1 < c; k++) s_sh[p[0] + k] = p[1 + k];
        } else if (op == 0x15) {
            CHECA(c == 4 && p[0] == 240 && p[1] == 135 && p[2] == 1 && p[3] == 0x8041 && esperas == 1);
            const uint32_t *r = s_sh;
            CHECA(r[0x207] == 8 && r[0x208] == 8 && r[0x209] == 1 && r[0x204] == 0 && r[0x215] == 0 && r[0x228] == 0);
            CHECA((r[0x213] >> 1 & 31) == 4 && (r[0x213] & 0x180) == 0x180 && (r[0x213] >> 11 & 3) == 1);
            CHECA(((uint64_t)r[0x20d] << 40 | (uint64_t)r[0x20c] << 8) == (uint64_t)s_mem + s_tam - 0x200000);
            const uint32_t *t = (const uint32_t *)((uint64_t)r[0x243] << 32 | r[0x242]);
            CHECA(((uintptr_t)t & 15) == 0);
            memcpy(s_olhos, t, 64);
            uint32_t *o = (uint32_t *)ficha_end(t + 16);
            CHECA(ficha_l(t + 16) == 1920 && ficha_a(t + 16) == 1080 && ((uintptr_t)o & 0x1fffff) == 0);
            CHECA((t[19] >> 20 & 31) == 27 && t[19] >> 28 == 9 && (t[17] >> 20 & 0x1ff) == 56);
            if (s_pintar)
                for (int y = 0; y < 1080; y++)
                    for (int x = 0; x < 1920; x++) {
                        float c4[4];
                        _mm_storeu_ps(c4, cor(x, y, t));
                        uint32_t v = 0;      /* B G R A, como o programa da GPU grava */
                        for (int k = 0; k < 3; k++) v |= (uint32_t)lrintf(fminf(fmaxf(c4[k], 0), 1) * 255) << (8 * (2 - k));
                        o[y * 1920 + x] = v | 0xff000000u;
                    }
            rodou++;
        } else if (op == 0x50) {     /* DMA_DATA */
            CHECA(c == 6 && p[0] == 0xe0300000u && rodou);
            uint8_t *pa = (uint8_t *)((uint64_t)p[4] << 32 | p[3]);
            CHECA(pa > s_mem && pa + p[5] <= s_mem + s_tam && p[5] <= 0x4000);
            memcpy(pa, (const void *)((uint64_t)p[2] << 32 | p[1]), p[5]);
            s_copias++;
        } else if (op == 0x46) CHECA(c == 1 && p[0] == 0x407 && rodou);
        else CHECA(0, "pacote desconhecido 0x%x", op);
        i += 1 + c;
    }
    CHECA(i == n && marcas == 2 && rodou == 1);
    s_envios++;
    return 0;
}

/* -- o PC de mentira na rede: manda a cabeca, recebe os quadros ---------------------- */
static volatile uint16_t s_pede_centro;
static volatile int s_fanq, s_fanq_n; static uint8_t s_fanq_b[64];
static void *pc(void *x)
{
    const int f = *(int *)x;
    struct sockaddr_in de; socklen_t t = sizeof de;
    uint8_t b[256], m[80] = "FAN1", c[80] = "FANC";
    uint32_t seq = 0, sessao = 99;
    int ligado = 0;
    for (;;) {
        struct pollfd p = {f, POLLIN, 0};
        if (poll(&p, 1, 8) > 0) {
            const ssize_t n = recvfrom(f, b, sizeof b, 0, (struct sockaddr *)&de, &t);
            ligado = 1;
            if (n == 64 && !memcmp(b, "FANQ", 4)) { memcpy(s_fanq_b, b, 64); memcpy((void *)&s_fanq_n, b + 4, 4); s_fanq++; }
            else if (n == 16 && !memcmp(b, "FANH", 4)) { memset(m, 0, 80); memcpy(m, "FANO", 4); sendto(f, m, 80, 0, (void *)&de, t); }
        }
        if (!ligado) continue;
        const uint64_t agora = m_tempo();
        const float pos[3] = {0.1f, 1.5f, -0.2f}, q[4] = {0, 0.5f, 0, 0.8660254f}, olhos = 0.064f;
        memset(m, 0, 80);
        memcpy(m, "FAN1", 4); seq++;
        memcpy(m + 4, &seq, 4); memcpy(m + 8, &sessao, 4); m[12] = 3;
        memcpy(m + 14, (const void *)&s_pede_centro, 2);
        memcpy(m + 16, &agora, 8); memcpy(m + 24, pos, 12); memcpy(m + 36, q, 16); memcpy(m + 76, &olhos, 4);
        sendto(f, m, 80, 0, (void *)&de, t);
        uint8_t vis[80] = "FANV";
        const float vt[5] = {1.2f, 1.1f, 1.2f, 1.5f, 0.9f};
        memcpy(vis + 24, vt, 20);
        sendto(f, vis, 80, 0, (void *)&de, t);
        memcpy(c + 4, &seq, 4); memcpy(c + 8, &sessao, 4); c[12] = 7; c[14] = 4 /* A */; c[78] = c[79] = 128;
        memcpy(c + 16, &agora, 8); memcpy(c + 24, pos, 12); memcpy(c + 36, q, 16);
        sendto(f, c, 80, 0, (void *)&de, t);
    }
    return NULL;
}

/* o sistema de mentira: um aviso dele na fila, e nenhum depois */
static int s_avisos = 1;
static uint8_t s_menu_cima = 1;
static int m_ss_estado(uint8_t *o) { memset(o, 0, 16); memcpy(o, &s_avisos, 4); o[4] = s_menu_cima; return 0; }
static int m_ss_aviso(uint32_t *e) { if (!s_avisos) return -1; s_avisos--; *e = 0x10000003; return 0; }

/* uma pasta num disco de blocos de 64 KB, no formato do PS5: numero, tamanho da linha, tipo, letras, nome */
static int s_li_pasta;
static int m_abre_arq(const char *c, int f, uint16_t m) { (void)f; (void)m; s_li_pasta = 0; return strstr(c, "app0") ? 77 : -2; }
static int m_lista(int fd, char *b, int n)
{
    if (fd != 77) return -1;
    if (n < 65536) return (int)0x80020016;
    if (s_li_pasta++) return 0;
    for (int i = 0; i < 1500; i++, b += 24) {
        memset(b, 0, 24);
        b[4] = 24, b[6] = 8, b[7] = 5;
        snprintf(b + 8, 16, "a%04d", i);
    }
    const unsigned fim = 65536 - 1499 * 24;          /* a ultima linha vai ate o fim do bloco, como no console */
    b[-20] = (char)(fim & 255), b[-19] = (char)(fim >> 8);
    memset(b, 0, 65536 - 1500 * 24);
    return 65536;
}
static const struct { const char *nome; void *f; } k_mentiras[] = {
    {"sceKernelGetProcessTime", m_tempo}, {"sceKernelUsleep", m_dorme}, {"sceKernelAllocateDirectMemory", m_aloca},
    {"sceKernelMapDirectMemory", m_mapeia}, {"sceKernelReleaseDirectMemory", m_solta}, {"pthread_mutex_lock", m_trava},
    {"pthread_mutex_unlock", m_destrava}, {"pthread_create", m_cria}, {"pthread_detach", pthread_detach}, {"socket", socket},
    {"connect", m_liga}, {"setsockopt", m_opcao}, {"send", m_envia}, {"recv", recv}, {"poll", poll}, {"close", close},
    {"__error", m_erro}, {"sceKernelLoadStartModule", m_carrega}, {"sceSysmoduleLoadModule", m_sysmodulo}, {"scePadOpen", m_pad}, {"scePadReadState", m_pad_le},
    {"scePadGetHandle", m_pad_h}, {"scePadClose", m_pad_f}, {"sceVideoOutOpen", m_abre}, {"sceVideoOutClose", m_fecha},
    {"sceVideoOutSetBufferAttribute2", m_attr}, {"sceVideoOutRegisterBuffers2", m_registra}, {"sceVideoOutSubmitFlip", m_flip},
    {"sceSystemServiceGetStatus", m_ss_estado}, {"sceSystemServiceReceiveEvent", m_ss_aviso}, {"sceKernelOpen", m_abre_arq}, {"sceKernelGetdents", m_lista},
    {"sceAgcDcbSetFlip", m_setflip}, {"sceAgcCbReleaseMem", m_marca}, {"sceAgcDriverSubmitDcb", m_submete},
};
static uint8_t *s_base;
static size_t s_base_tam;
static int s_de_nos;
static __attribute__((noinline)) int m_dlsym(int h, const char *nome, void **o)
{
    (void)h;
    /* como o console: quem chama de um lugar que o sistema nao conhece nao acha nada */
    const uint8_t *de = __builtin_return_address(0);
    if (s_base && de >= s_base && de < s_base + s_base_tam) { s_de_nos++; return -1; }
    for (size_t i = 0; i < sizeof k_mentiras / sizeof *k_mentiras; i++)
        if (!strcmp(nome, k_mentiras[i].nome)) { *o = k_mentiras[i].f; return 0; }
    return -1;
}

/* -- a tabela de um eboot de verdade: o nosso app, no formato do PS5 ------------------- */
static void tabela(const car_modulo *m, const char *caminho)
{
    size_t n;
    uint8_t *f = abrir(caminho, &n);
    const Elf64_Ehdr *eh = (const Elf64_Ehdr *)f;
    const uint8_t *dyn = NULL;
    size_t tdyn = 0;
    for (int i = 0; i < eh->e_phnum; i++)
        if (car_ph(f, i)->p_type == PT_DYNAMIC)
            dyn = f + car_ph(f, i)->p_offset, tdyn = car_ph(f, i)->p_filesz;
    uint64_t pd[40] = {0}, tsym = 0;
    for (size_t k = 0; dyn && k + 16 <= tdyn; k += 16) {
        uint64_t e[2];
        memcpy(e, dyn + k, 16);
        if (e[0] == 0x6100003f) tsym = e[1];
        else if (e[0] < 40) pd[e[0]] = e[1];
    }
    const uint8_t *em[40] = {0};     /* endereco -> posicao no arquivo */
    for (int d = 0; d < 40; d++)
        for (int i = 0; i < eh->e_phnum; i++) {
            const Elf64_Phdr *p = car_ph(f, i);
            if (p->p_type == PT_LOAD && pd[d] >= p->p_vaddr && pd[d] < p->p_vaddr + p->p_filesz)
                em[d] = f + p->p_offset + (pd[d] - p->p_vaddr);
        }
    CHECA(em[DT_SYMTAB] && em[DT_STRTAB] && tsym);
    if (!em[DT_SYMTAB] || !em[DT_STRTAB]) return;
    car_lista l = {0};
    const int a = pd[DT_PLTRELSZ] ? car_vagas(&l, 0, em[DT_SYMTAB], tsym, (const char *)em[DT_STRTAB], pd[DT_STRSZ], em[DT_JMPREL], pd[DT_PLTRELSZ]) : 0;
    const int b = pd[DT_RELASZ] ? car_vagas(&l, 0, em[DT_SYMTAB], tsym, (const char *)em[DT_STRTAB], pd[DT_STRSZ], em[DT_RELA], pd[DT_RELASZ]) : 0;
    int nossas = 0;
    for (size_t i = 0; i < l.n; i++) {
        const mod_troca *t = car_troca(m, l.v[i].nid);
        if (t) { nossas++; printf("  %s", (char *)car_na_copia(m, t->nome)); }
    }
    /* funcoes irmas: pela biblioteca, nao pelo nome */
    car_lista z = {0};
    car_vaga v3[4] = {{"", "A", 0, 1}, {"desconhecid", "A", 0, 1}, {"desconhecid", "B", 0, 1}, {"desconhecid", "A", 0, 2}};
    const mod_cabecalho *cz = (const mod_cabecalho *)(m->copia + m->cabecalho);
    const mod_troca *tz = car_na_copia(m, cz->trocas);
    memcpy(v3[0].nid, car_na_copia(m, tz[0].nid), 12);
    z.v = v3, z.n = 4;
    CHECA(car_irma_de_vr(m, &z, v3 + 1) && !car_irma_de_vr(m, &z, v3 + 2) && !car_irma_de_vr(m, &z, v3 + 3));
    CHECA(l.n && l.v[0].lib[0], "lib '%s'", l.n ? l.v[0].lib : "");
    printf("\neboot: %d + %d importacoes, %d que o modulo trocaria\n", a, b, nossas);
    CHECA(a >= 0 && b >= 0 && nossas >= 6);
    free(f);
}

static car_modulo s_m;
static void *por_nome(const char *nome)
{
    const mod_cabecalho *c = (const mod_cabecalho *)(s_m.copia + s_m.cabecalho);
    const mod_troca *t = car_na_copia(&s_m, c->trocas);
    for (uint32_t i = 0; i < c->ntrocas; i++)
        if (!strcmp(car_na_copia(&s_m, t[i].nome), nome)) return (void *)t[i].funcao;
    printf("sem troca para %s\n", nome);
    exit(1);
}

static mod_conversa *s_conversa;
static sigjmp_buf s_volta;
static int s_vezes;
static uintptr_t s_ruim = 0x40;
static void (*s_trata)(int, const void *, const void *);
static void quebra_aqui(int n, siginfo_t *i, void *c)
{
    (void)c;
    const uint64_t info[10] = {(uint64_t)n, 0, 0, (uint64_t)i->si_addr}, ctx[64] = {0};
    if (++s_vezes == 2) siglongjmp(s_volta, 1);
    s_trata(n, info, ctx);
}
/* sigaction do console: o teste chama o tratador com um contexto como o de la */
static struct { void *f; int32_t op; uint32_t m[4]; } s_sinal[32];
static int f_sigaction(int n, const void *nova, void *antiga)
{
    if (antiga) memcpy(antiga, &s_sinal[n], sizeof s_sinal[0]);
    if (nova) memcpy(&s_sinal[n], nova, sizeof s_sinal[0]);
    return 0;
}
static void *residente(void *x)      /* so confirma os pedidos, como o residente faz */
{
    (void)x;
    uint64_t lido = 0;
    for (;;) {
        if (__atomic_load_n(&s_conversa->queda, __ATOMIC_ACQUIRE) == 1) __atomic_store_n(&s_conversa->queda, 2, __ATOMIC_RELEASE);
        __atomic_store_n(&s_conversa->feito, __atomic_load_n(&s_conversa->pedido, __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);
        for (const uint64_t w = __atomic_load_n(&s_conversa->escrito, __ATOMIC_ACQUIRE); lido < w; lido++)
            putchar(s_conversa->log[lido % MOD_LOG]);
        fflush(stdout);
        usleep(2000);
    }
    return NULL;
}

static uint8_t *s_porta;
static uint64_t *s_saiu;
static uint64_t soma_teste(uint64_t a, uint64_t b) { return a + b; }
void *passa(void *x)
{
    (void)x;
    uint64_t r, antes, depois;
    __asm__ volatile("mov %%rsp, %1\n mov $1000, %%rbx\n mov $100, %%r13\n mov $10, %%rdi\n mov $1, %%rsi\n call *%3\n mov %%rsp, %2\n"
                     : "=a"(r), "=&r"(antes), "=&r"(depois) : "r"(s_porta)
                     : "rbx", "r13", "rdi", "rsi", "rcx", "rdx", "memory", "cc");
    s_saiu[0] = r, s_saiu[1] = antes == depois;
    return NULL;
}

int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    size_t n;
    uint8_t *elf = abrir(argv[1], &n);
    const size_t tam = car_tamanho(elf);
    uint8_t *base = mmap(0, tam, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    const char *erro = car_preparar(elf, (uint64_t)base, &s_m);
    if (erro) { puts(erro); return 1; }
    s_base = base, s_base_tam = tam;
    const mod_cabecalho *cc = (const mod_cabecalho *)(s_m.copia + s_m.cabecalho);
    ((mod_cabecalho *)cc)->pc_ip = htonl(INADDR_LOOPBACK);
    memcpy(base, s_m.copia, tam);
    const mod_importa *imp = car_na_copia(&s_m, cc->importa);
    for (uint32_t i = 0; i < cc->nimporta; i++) {
        void *f = NULL;
        const char *nome = car_na_copia(&s_m, imp[i].nome);
        if (!strcmp(nome, "sceKernelDlsym")) f = m_dlsym;
        else if (!strcmp(nome, "sigaction")) f = f_sigaction;
        else if (m_dlsym(0, nome, &f)) f = m_zero;
        memcpy((void *)imp[i].vaga, &f, 8);
    }
    s_conversa = (mod_conversa *)cc->conversa;
    tabela(&s_m, argv[2]);

    int s = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(47360), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    if (bind(s, (struct sockaddr *)&a, sizeof a)) { perror("bind"); return 2; }
    pthread_t t;
    pthread_create(&t, NULL, residente, NULL);
    pthread_create(&t, NULL, pc, &s);
    s_sinal[11].f = (void *)0x1234;  /* o jogo ja tinha o dele */
    ((void (*)(void))cc->iniciar)();

    /* a porta: um "jogo" de mentira passa por ela, chama por nos e volta como estava */
    {
        static uint8_t *cod; static porta_caixa cx; static uint64_t saiu[5];
        static const uint8_t jogo[] = {0x48, 0x8d, 0x04, 0x37, 0x48, 0x01, 0xd8, 0x4c, 0x01, 0xe8, 0xc3};  /* rdi+rsi+rbx+r13 */
        cod = mmap(NULL, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        memset(cod, 0x90, 512);
        memcpy(cod + porta_codigo(cod, (uint64_t)&cx) + 64, jogo, sizeof jogo);
        memset(&cx, 0x5a, sizeof cx);
        porta_caixa foi = cx, li, antes;
        pthread_t tj;
        void *passa(void *x);
        s_porta = cod, s_saiu = saiu;
        pthread_create(&tj, NULL, passa, NULL);
        while (__atomic_load_n(&cx.chegou, __ATOMIC_ACQUIRE) != PORTA_AQUI) usleep(100);
        li = cx;
        porta_antes(&li, (const uint64_t *)li.rc, &antes);
        CHECA(!memcmp(&antes, &foi, sizeof foi), "a caixa");
        cx.arg[0] = 40, cx.arg[1] = 2;
        __atomic_store_n(&cx.funcao, (uint64_t)soma_teste, __ATOMIC_RELEASE);
        while (__atomic_load_n(&cx.funcao, __ATOMIC_ACQUIRE)) usleep(100);
        CHECA(cx.rc == 42);
        cx.arg[0] = li.pilha;
        __atomic_store_n(&cx.funcao, cc->retomar, __ATOMIC_RELEASE);
        usleep(5000);
        memset(cod, 0x90, 512);
        memcpy(cod + 8, jogo, sizeof jogo);
        cx = antes;
        *(volatile uint32_t *)cc->livre = 1;
        pthread_join(tj, NULL);
        CHECA(saiu[0] == 1111 && saiu[1] == 1, "voltou %llu, pilha %llu", (unsigned long long)saiu[0], (unsigned long long)saiu[1]);
        CHECA(!memcmp(&cx, &foi, sizeof foi), "a caixa depois");
    }
    CHECA(s_mem == NULL);            /* nada de memoria antes de o VR ligar */

    /* o jogo procura as funcoes pelo nome, como o PS5VR */
    int (*sysmod)(uint32_t) = por_nome("sceSysmoduleLoadModule");
    int (*carrega)(const char *, size_t, const void *, uint32_t, void *, int *) = por_nome("sceKernelLoadStartModule");
    int (*dlsym_)(int, const char *, void **) = por_nome("sceKernelDlsym");
    CHECA(sysmod(0x12a) == 0);
    CHECA(sysmod(0x99) != 0);
    int (*carregada)(uint32_t) = por_nome("sceSysmoduleIsLoaded");
    CHECA(carregada(0x12a) == 0);
    int r = 5;
    const int lib = carrega("/abc/common/lib/libSceHmd2.sprx", 0, NULL, 0, NULL, &r);
    CHECA(lib > 0 && r == 0);
    CHECA(carrega("/app0/outra.prx", 0, NULL, 0, NULL, &r) < 0);
#define PEGA(ret, nome, ...) ret (*nome)(__VA_ARGS__) = NULL; CHECA(dlsym_(lib, #nome, (void **)&nome) == 0 && nome)
    PEGA(int, sceHmd2Initialize, const void *);
    PEGA(int, sceHmd2Open, int, int, int, const void *);
    PEGA(int, sceHmd2GetFieldOfViewWithoutHandle, float *);
    PEGA(int, sceHmd2ReprojectionEnableVrMode, uint64_t);
    PEGA(int, sceHmd2ReprojectionDisableVrMode, void);
    PEGA(int, sceHmd2ReprojectionBeginFrame, uint64_t);
    PEGA(int, sceHmd2ReprojectionGetPredictedDisplayTime, uint64_t, uint64_t *);
    PEGA(int, sceHmd2ReprojectionSetParam, uint32_t, uint64_t, const void *, const void *);
    PEGA(int, sceHmd2ReprojectionEnableMirroring, const void *);
    PEGA(int, sceVrTracker2RegisterDevice, int, int);
    PEGA(int, sceVrTracker2GetResult, const void *, void *);
    PEGA(int, sceHmd2GazeGetResult, const void *, void *);
    void *nada = NULL;
    CHECA(dlsym_(lib, "naoExiste", &nada) != 0 && !nada);
    CHECA(dlsym_(5, "naoExiste", &nada) != 0 && !nada);
    CHECA(dlsym_(5, "sceKernelUsleep", &nada) == 0 && nada);      /* uma do sistema, pela passagem direta */
    {
        int (*abre)(const char *, int, uint16_t) = por_nome("sceKernelOpen");
        int (*lista)(int, char *, int) = por_nome("sceKernelGetdents");
        char b[16384];
        for (int vez = 0; vez < 2; vez++) {
            CHECA(abre("/app0/Media", 0, 0) == 77);
            int quantas = 0, rc;
            while ((rc = lista(77, b, sizeof b)) > 0)
                for (int k = 0; k < rc; k += (uint8_t)b[k + 4] | (uint8_t)b[k + 5] << 8, quantas++) {
                    char nome[16];
                    snprintf(nome, sizeof nome, "a%04d", quantas);
                    CHECA(!strcmp(nome, b + k + 8));
                }
            CHECA(rc == 0 && quantas == 1500, "a pasta deu %d nomes, fim %d", quantas, rc);
            /* largada no meio e outra aberta com o mesmo numero: comeca do zero */
            CHECA(abre("/app0/Media", 0, 0) == 77 && lista(77, b, sizeof b) > 0);
        }
        CHECA(abre("/nada", 0, 0) == -2 && lista(5, b, sizeof b) == -1);
    }
    CHECA(s_de_nos == 0, "o sistema viu %d buscas vindas do modulo", s_de_nos);
    {
        uint32_t ficha[8] = {0}; int qual = 0;
        int (*porh)(int, void *), (*poe_c)(int), (*le_c)(int *);
        CHECA(!dlsym_(lib, "sceHmd2GetDeviceInformationByHandle", (void **)&porh) && !dlsym_(lib, "sceVrTracker2SetCoordinateSystem", (void **)&poe_c) &&
              !dlsym_(lib, "sceVrTracker2GetCoordinateSystem", (void **)&le_c));
        CHECA(porh(0x0e020000, ficha) == 0 && ficha[2] == 4000 && ficha[7] == 0 && porh(3, ficha) != 0);
        CHECA(poe_c(1) == 0 && le_c(&qual) == 0 && qual == 1 && poe_c(2) == 0);
    }
    CHECA(sceHmd2GazeGetResult(0, 0) < 0 && sceHmd2GazeGetResult(0, 0) < 0);

    /* o resto vem da tabela de importacao */
    int (*abre)(int, int, int, const void *) = por_nome("sceVideoOutOpen");
    int (*registra)(int, int, int, void *, int, void *, int, void *) = por_nome("sceVideoOutRegisterBuffers2");
    int (*flip)(int, int, int, int64_t) = por_nome("sceVideoOutSubmitFlip");
    int (*pad)(int, int, int, const void *) = por_nome("scePadOpen");
    int (*le_pad)(int, void *) = por_nome("scePadVrControllerReadState");
    {   /* o controle falso lido como comum: responde o DualSense */
        int (*comum)(int, void *) = por_nome("scePadReadState");
        uint32_t bt[64] = {0};
        const int falso = pad(1, 4, 0, NULL);
        CHECA(comum(falso, bt) == 0 && bt[0] == 0x4000 && s_pad_lido != falso, "leu 0x%x", s_pad_lido);
        const int um = s_pad_lido;
        CHECA(comum(0x77, bt) == 0 && s_pad_lido == 0x77, "leu 0x%x", s_pad_lido);
        (void)um;
    }
    CHECA(pad(1, 0, 0, NULL) == 77);
    const int tv = abre(0xff, 0, 0, NULL);
    CHECA(tv == TV);
    static uint32_t telas[2];
    void *bt[8] = {&telas[0], 0, 0, 0, &telas[1]};
    uint8_t attr[80] = {0};
    CHECA(registra(tv, 0, 0, bt, 2, attr, 0, NULL) == 0);

    CHECA(sceHmd2Initialize(attr) == 0);
    const int hmd = sceHmd2Open(1, 0, 0, NULL);
    CHECA(hmd > 0 && sceVrTracker2RegisterDevice(0, hmd) == 0);
    const int esq = pad(1, 3, 0, NULL), dir = pad(1, 4, 0, NULL);
    CHECA(esq > 0 && dir > 0 && esq != dir && sceVrTracker2RegisterDevice(1, dir) == 0);
    CHECA(sceHmd2ReprojectionEnableMirroring(attr) == 0 && sceHmd2ReprojectionEnableVrMode(0x2000f) == 0);
    const int vh = abre(0xff, 32, 0, NULL);
    CHECA(vh > 0 && vh != tv);

    /* dois olhos na mesma textura de 4096x2048, formato sRGB, como um jogo pode mandar */
    static uint32_t camada[3][0x130 / 4] __attribute__((aligned(16)));
    static struct { void *c; uint32_t n, r; } conj[3];
    void *bv[12] = {0};
    for (int i = 0; i < 3; i++) {
        const uint64_t end = 0x2000000000ull + (uint64_t)i * 0x4000000;
        uint32_t f[8] = {(uint32_t)(end >> 8), (uint32_t)(end >> 40) | 0x82u << 20 | 3u << 30, 4095 >> 2 | 2047u << 14, 4u | 5u << 3 | 6u << 6 | 7u << 9 | 27u << 20 | 9u << 28, 0, 7u << 20, 0, 0};
        camada[i][0] = 0x10;
        memcpy(camada[i] + 1, f, 32);
        memcpy(camada[i] + 9, f, 32);
        conj[i].c = camada[i];
        conj[i].n = 1;
        bv[4 * i] = &conj[i];
    }
    /* a imagem 2 vem deformada, com uma curva por olho e eixo, como a do No Man's Sky */
    static float cv[4][2048] __attribute__((aligned(256)));
    ((uint8_t *)camada[2])[0x44] = 1;
    for (int k = 0; k < 4; k++) {
        const uint32_t n = k % 2 ? 2040 : 2000;
        for (uint32_t i = 0; i < n; i++) cv[k][i] = torto(k, ((float)i + 0.5f) / (float)n);
        const uint64_t va = (uint64_t)(uintptr_t)cv[k];
        const uint32_t f[8] = {(uint32_t)(va >> 8), (uint32_t)(va >> 40) | 22u << 20 | ((n - 1) & 3u) << 30, (n - 1) >> 2, 4u | 8u << 28, 0, 7u << 20, 0, 0};
        memcpy((uint8_t *)camada[2] + 0x48 + 0x60 * (k / 2) + 0x20 * (k % 2), f, 32);
    }
    CHECA(registra(vh, 0, 0, bv, 3, attr, 0x10, NULL) == 0);
    memset(camada, 0xee, sizeof camada), memset(conj, 0xee, sizeof conj);   /* o Unity registra da pilha: depois vira lixo */

    usleep(300000);                  /* a rede sobe e a cabeca chega */
    {   /* a pessoa centraliza no Quest: o jogo ve um aviso a mais e o recebe uma vez, sem perder os do sistema */
        int (*estado)(uint8_t *) = por_nome("sceSystemServiceGetStatus"), (*aviso)(uint32_t *) = por_nome("sceSystemServiceReceiveEvent");
        uint8_t o[16]; uint32_t e = 0;
        CHECA(estado && aviso && estado(o) == 0 && *(int *)o == 1);
        s_pede_centro = 1;
        usleep(100000);
        CHECA(estado(o) == 0 && *(int *)o == 2, "avisos na fila %d", *(int *)o);
        CHECA(aviso(&e) == 0 && e == 0x1000000A, "aviso 0x%x", e);
        CHECA(aviso(&e) == 0 && e == 0x10000003 && aviso(&e) != 0 && estado(o) == 0 && *(int *)o == 0);
        puts("aviso de centralizado: conferido");
        CHECA(estado(o) == 0 && o[4] == 0, "a menu that was there from the start is hidden");
        s_menu_cima = 0; CHECA(estado(o) == 0 && o[4] == 0);
        s_menu_cima = 1; CHECA(estado(o) == 0 && o[4] == 1, "a menu opened later reaches the game");
        s_menu_cima = 0; CHECA(estado(o) == 0 && o[4] == 0);
        puts("menu on top: checked");
    }
    static uint8_t lp[0x148] __attribute__((aligned(16)));
    uint32_t *u = (uint32_t *)lp;
    u[0] = 0x10, u[2] = 4096, u[3] = 2048, u[4] = 4096, u[5] = 2048;
    u[10] = 2000, u[11] = 2048, u[12] = 0, u[13] = 0;
    u[14] = 2000, u[15] = 2048, u[16] = 2048, u[17] = 0;
    const float ta[8] = {1.84f, 0.95f, 1.33f, 1.33f, 0.95f, 1.84f, 1.33f, 1.33f};
    memcpy(lp + 0x48, ta, 32);
    struct { void *c; int n, r; void *e; } param = {lp, 1, 0, NULL};
    const uint64_t t0 = m_tempo();
    int quadros = 0, codigos = 0;
    for (uint64_t q = 1; q <= 40; q++) {
        while (sceHmd2ReprojectionBeginFrame(q) != 0) usleep(1000);
        struct { uint32_t tam; int h; uint64_t z, quando, y, quadro, w; } pr = {q & 1 ? 0x30 : 0x20, hmd, 0, 0, 0, q, 0};
        CHECA(sceHmd2ReprojectionGetPredictedDisplayTime(q, &pr.quando) == 0);
        float res[0x100] = {0};
        CHECA(sceVrTracker2GetResult(&pr, res) == 0);
        if (q == 20) CHECA(fabsf(res[0x74 / 4]) < 1e-3f && fabsf(res[0x60 / 4]) < 1e-3f && fabsf(res[0x64 / 4] - 1.5f) < 1e-3f && ((uint32_t *)res)[2] >= 1, "a cabeca do PC chegou ao jogo, no centro: %f %f %f", res[0x74 / 4], res[0x60 / 4], res[0x64 / 4]);
        if (q == 20) { float volta[7]; memcpy(volta, (const void *)(s_fanq_b + 16), 28); CHECA(fabsf(volta[0] - 0.1f) < 1e-3f && fabsf(volta[2] + 0.2f) < 1e-3f && fabsf(volta[4] - 0.5f) < 1e-3f, "a pose volta ao espaco do Quest: %f %f %f", volta[0], volta[2], volta[4]); }
        memcpy(lp + 0x68, res + 0x60 / 4, 12);
        memcpy(lp + 0x74, res + 0x70 / 4, 16);
        const int b = (int)(q % 3);
        CHECA(sceHmd2ReprojectionSetParam((uint32_t)b, q, &param, NULL) == 0);
        const int antes = s_fanq;
        CHECA(flip(vh, b, 2, (int64_t)q) == 0);
        for (int i = 0; i < 400 && s_fanq == antes; i++) usleep(1000);
        quadros += s_fanq > antes && s_fanq_n == (int)q;
        if (s_ultimo < 13) { CHECA(0, "tela %d", s_ultimo); break; }
        const uint32_t *im = s_telas[s_ultimo].dados;
        unsigned cod = 0, par = 0;
#define CASA(k) ((im[20 * 1920 + 60 * (k) + 30] & 0xff) > 128)
        for (int k = 2; k < 10; k++) { cod = cod << 1 | CASA(k); par ^= CASA(k); }
        codigos += CASA(0) && !CASA(1) && CASA(11) && CASA(10) == par && cod == q && s_arg == (int64_t)q;
        if (q == 1 || q == 2) {      /* cada olho no seu lugar, do recorte certo; na 2, pela curva do jogo */
            /* a conta da pagina: de uma direcao para o ponto na TV; ali tem de estar o ponto certo da textura */
            float tq[4];
            memcpy(tq, (const void *)(s_fanq_b + 44), 16);
            const float k = (float)(s_fanq_b[14] - 1) / 100;
            CHECA(fabsf(k - 0.9f) < 0.011f && fabsf(tq[0] - 1.2f) < 1e-5f && fabsf(tq[3] - 1.33f) < 1e-5f, "k %f tan %f %f", k, tq[0], tq[3]);
            for (int o = 0; o < 2; o++)
                for (int px = -9; px <= 9; px++)
                    for (int py = -9; py <= 9; py++) {
                        const float l = o ? tq[1] : tq[0], rr = o ? tq[0] : tq[1];
                        const float tx = (float)px / 10 * (px < 0 ? l : rr), ty = (float)py / 10 * (py < 0 ? tq[2] : tq[3]);
                        const float ax = fabsf((float)px / 10), ay = fabsf((float)py / 10);
                        const float sx = (l + (px < 0 ? -l : rr) * ax * (1 + k) / (1 + k * ax)) / (l + rr);
                        const float sy = (tq[2] + (py < 0 ? -tq[2] : tq[3]) * ay * (1 + k) / (1 + k * ay)) / (tq[2] + tq[3]);
                        const uint32_t v = im[(60 + (int)(sy * 1020)) * 1920 + 960 * o + (int)(sx * 960)];
                        const float gl = o ? 0.95f : 1.84f;
                        float ru = (tx + gl) / 2.79f, rv = (ty + 1.33f) / 2.66f;
                        if (q == 2) ru = torto(2 * o, ru), rv = torto(2 * o + 1, rv);
                        const float eu = (o ? 0.5f : 0) + ru * 2000 / 4096, ev = rv;
                        if (abs((int)(v >> 16 & 255) - (int)(eu * 255)) > 2 || abs((int)(v >> 8 & 255) - (int)(ev * 255)) > 2 || (v & 255) != (o ? 255u : 64u))
                            CHECA(0, "olho %d ponto %d %d: %08x, queria %f %f", o, px, py, v, eu * 255, ev * 255);
                    }
            CHECA((s_olhos[0][1] >> 20 & 0x1ff) == 56);
            CHECA(s_telas[13].conjunto == 1 && s_telas[15].dados);
        }
    }
    printf("quadros 40: aviso ao PC %d, codigo lido na TV %d, tempo %.1f ms por quadro (GPU de mentira)\n", quadros, codigos, (double)(m_tempo() - t0) / 40000);
    CHECA(quadros >= 38 && codigos >= 38);
    CHECA(s_copias == 4, "copias %d", s_copias);

    /* o controle */
    uint8_t ep[0x68] = {0};
    CHECA(le_pad(dir, ep) == 0 && ep[0x40] == 1 && (*(uint32_t *)ep & FAN_BT_XIS));
    CHECA(le_pad(77, ep) != 0);

    uint8_t fi[16];
    memset(fi, 0xAA, sizeof fi);
    int (*info_pad)(int, void *) = por_nome("scePadVrControllerGetDeviceInformation");
    CHECA(info_pad(dir, fi) == 0 && fi[7] == 1 && fi[8] == 0xAA && info_pad(77, fi) != 0);

    /* o No Man's Sky: fecha a TV ao entrar no VR; o espelho continua e faz o flip sozinho */
    int (*fecha)(int) = por_nome("sceVideoOutClose");
    CHECA(fecha(tv) == 0 && s_fechou == 0);
    const int antes_nms = s_flips_meus;
    while (sceHmd2ReprojectionBeginFrame(400) != 0) usleep(1000);
    sceHmd2ReprojectionSetParam(0, 400, &param, NULL);
    CHECA(flip(vh, 0, 2, 400) == 0);
    for (int i = 0; i < 600 && s_arg != 400; i++) usleep(1000);
    CHECA(s_flips_meus == antes_nms + 1 && s_arg == 400, "flips %d -> %d", antes_nms, s_flips_meus);
    CHECA(abre(0xff, 0, 0, NULL) == tv && s_fechou == 0);

    /* um jogo que tambem desenha na TV: o flip dele sai com a nossa imagem */
    s_pintar = 0;
    s_jogo_flipando = 1;
    CHECA(flip(tv, 0, 1, 500) == 0 && s_ultimo >= 13 && s_arg == 500);
    s_jogo_flipando = 0;
    int meus = s_flips_meus;
    while (sceHmd2ReprojectionBeginFrame(41) != 0) usleep(1000);
    sceHmd2ReprojectionSetParam(0, 41, &param, NULL);
    flip(vh, 0, 2, 41);
    usleep(50000);
    CHECA(s_flips_meus == meus, "nao briga com o flip do jogo");

    /* um jogo que entrega a imagem pela GPU, com outro numero no flip */
    usleep(350000);
    uint32_t *(*setflip)(void *, uint32_t, int32_t, uint32_t, int64_t) = por_nome("sceAgcDcbSetFlip");
    while (sceHmd2ReprojectionBeginFrame(42) != 0) usleep(1000);
    sceHmd2ReprojectionSetParam(1, 42, &param, NULL);
    uint32_t lista[64] = {0}, *pl = lista;
    CHECA(setflip(lista, (uint32_t)vh, 1, 1, 7777) != NULL);
    usleep(60000);
    CHECA(s_fanq_n == 42 && s_arg == 7777, "quadro %d arg %ld", s_fanq_n, s_arg);
    uint32_t (*segura)(uint32_t **, uint32_t, uint32_t, uint32_t, int32_t) = por_nome("sceAgcDriverWaitUntilSafeForRendering");
    segura(&pl, 7, 0, (uint32_t)vh, 0);
    CHECA(pl == lista + 7 && lista[0] == 0xc0051000u);

    /* a GPU para de responder: o espelho desliga sozinho, o jogo nao trava */
    s_travar = 1;
    while (sceHmd2ReprojectionBeginFrame(43) != 0) usleep(1000);
    sceHmd2ReprojectionSetParam(2, 43, &param, NULL);
    CHECA(flip(vh, 2, 2, 43) == 0);
    usleep(250000);
    CHECA(flip(tv, 1, 1, 501) == 0 && s_ultimo == 1, "a TV voltou a ser do jogo");
    CHECA(sceHmd2ReprojectionDisableVrMode() == 0);
    usleep(50000);
    {   /* o jogo quebra: os registradores chegam ao residente e o tratador do jogo volta */
        uint64_t info[10] = {11, 0, 0, 0xdead0}, ctx[64] = {0};
        for (int i = 0; i < 25; i++) ctx[8 + i] = 0x1000u + (unsigned)i;
        ctx[8 + 21] = 0x43, ctx[8 + 24] = 0x3b;
        void (*trata)(int, const void *, const void *) = (void (*)(int, const void *, const void *))s_sinal[11].f;
        CHECA(s_sinal[11].op == 0x50 && s_sinal[6].f == (void *)trata && (void *)trata != (void *)0x1234);
        trata(11, info, ctx);
        CHECA(s_conversa->queda == 2 && s_conversa->queda_sinal == 11 && s_conversa->queda_end == 0xdead0);
        CHECA(s_conversa->queda_r[20] == 0x1014 && s_conversa->queda_r[23] == 0x1017 && s_conversa->queda_r[1] == 0x1001);
        CHECA(s_sinal[11].f == (void *)0x1234);
        /* de verdade: acesso invalido, o modulo anota, sai, e so entao o tratador do jogo recebe */
        s_conversa->queda = s_conversa->queda_sinal = 0;
        s_trata = trata;
        struct sigaction k = {.sa_sigaction = quebra_aqui, .sa_flags = SA_SIGINFO | SA_NODEFER};
        sigaction(SIGSEGV, &k, NULL);
        if (!sigsetjmp(s_volta, 1)) *(volatile int *)s_ruim = 1;
        CHECA(s_vezes == 2 && s_conversa->queda == 2 && s_conversa->queda_end == 0x40, "vezes %d", s_vezes);
    }
    printf("%d envios a GPU conferidos, %d erros\n", s_envios, s_erros);
    return s_erros != 0;
}
