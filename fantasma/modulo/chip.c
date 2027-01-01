/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
 * O chip de video do PS5 comprimindo a imagem do Quest, no lugar do nosso codificador por programa (codificar.c).
 *
 * De onde veio: a vez no "porteiro" (libSceResourceArbitrator), a ordem das chamadas e as estruturas do libSceVenc
 * sao do ps5-encoder, de jpsantosbembe (dominio publico, provado no 13.60), na forma que o Othervisor, de bps2414
 * (GPL-3.0-or-later, ps5/libraries/stream_venc.c e stream_os.c), usa dentro do jogo; dele vem tambem a ideia de usar a
 * memoria que o jogo reserva para a reprojecao do PS VR2, que aqui ninguem usa. Adaptado ao Nexo: abre em segundo
 * plano, com a compressao por programa valendo ate la, e volta para ela em qualquer falha.
 *
 * FrameFive (December 2026): older firmware (seen on 9.60) turns down the H.265 recipe and the way the coded picture is asked
 * for. Where that happens, procurar_hevc and tirar_procurando look for the sizes and values this firmware takes, and say in
 * the log what they found. And when the chip does not close properly the software encoder still gets memory (fechar).
 *
 * Quem faz o que: chip_cuidar, chip_comprimir e o fechar rodam na thread do codificador; o abrir, numa thread propria. */
#include "modulo.h"
#include "chip.h"
#include <emmintrin.h>
#include <stddef.h>
#include <unistd.h>

#define DESLIGA "/data/nexovr/sem_chip"      /* com este arquivo, tudo fica como antes do chip */
#define TIPO_MEMORIA 12                        /* a CPU le e escreve com cache; a GPU e o chip enxergam */
#define PROTECAO 0x33
#define P64K 0x10000ull
#define SOBRA_DO_JOGO (16ull << 20)            /* a ultima memoria livre nunca e nossa */
extern int g_cod_hw;                           /* modo captura da TV: usa o mesmo chip, pelo sistema */

/* -- a memoria --------------------------------------------------------------------- */
#define PAGINAS 4096
static struct { uint8_t *base; size_t n; uint8_t usada[PAGINAS]; } s_emp;
typedef struct { uint64_t inicio, fim; int64_t fisico; int prot, tipo; uint32_t f; char nome[36]; } mapa;
_Static_assert(sizeof(mapa) == 0x48, "mapa");
static uint64_t s_pedida;                      /* quanto pedimos ao jogo; 0 = nao pedimos */
typedef struct { uint8_t *p; size_t n; int64_t fisico; int emprestada; } bloco;

int chip_permitido(void)
{
    static int v = -1;
    if (v < 0) {
        const int fd = r_sceKernelOpen ? r_sceKernelOpen(DESLIGA, 0, 0) : -1;
        if (fd >= 0)
            r_sceKernelClose(fd);
        v = fd < 0;
        fan_host_log("chip (FrameFive 1.0.0): %s", v ? "permitido" : "desligado pelo arquivo sem_chip");
    }
    return v;
}

uint64_t chip_quanto_pedir(void)
{
    s_pedida = !chip_permitido() ? 0 : fan_cabecalho.opcoes & MOD_OP_POUPA ? 80u << 20 : CHIP_MEMORIA;
    return s_pedida ? s_pedida : 1u << 20;
}

static int s_aperto;
void chip_aperto(void) { s_aperto = 1; }
int chip_memoria_serve(uint64_t ini, uint64_t fim, int aperto)
{
    if (!r_sceKernelVirtualQuery || !r_sceKernelMtypeprotect || !r_sceKernelMprotect)
        return -1;
    for (uint64_t a = ini; a < fim;) {
        mapa m;
        memset(&m, 0, sizeof m);
        int rc = r_sceKernelVirtualQuery((const void *)a, 0, &m, sizeof m);
        if (rc || m.fim <= a) {
            fan_host_log("chip: a memoria do jogo em 0x%llx nao existe (0x%08x)", (unsigned long long)a, rc);
            return -1;
        }
        const uint64_t ate = m.fim < fim ? m.fim : fim;
        rc = m.tipo != TIPO_MEMORIA ? r_sceKernelMtypeprotect((void *)a, ate - a, TIPO_MEMORIA, PROTECAO)
             : (m.prot & PROTECAO) != PROTECAO ? r_sceKernelMprotect((void *)a, ate - a, m.prot | PROTECAO) : 0;
        fan_host_log("chip: memoria do jogo 0x%llx, %llu MiB, tipo %d, protecao 0x%x -> 0x%08x", (unsigned long long)a,
                     (unsigned long long)((ate - a) >> 20), m.tipo, m.prot, rc);
#ifdef CHIP_SEM_ESPERA                         /* jogo de PS4: se o tipo nao muda, tenta como esta (o 0 tambem tem cache e a placa o ve) */
        if (rc && m.tipo != TIPO_MEMORIA && (m.prot & PROTECAO) == PROTECAO)
            rc = 0;
#endif
        if (rc && aperto && (m.prot & PROTECAO) == PROTECAO)
            rc = 0;
        if (rc)
            return -1;
        a = ate;
    }
    return 0;
}
static int emprestar(void *onde, size_t tam)
{
    const uint64_t ini = ((uint64_t)onde + P64K - 1) & ~(P64K - 1), fim = ((uint64_t)onde + tam) & ~(P64K - 1);
    if (chip_memoria_serve(ini, fim, s_aperto) != 0)
        return -1;
    memset(s_emp.usada, 0, sizeof s_emp.usada);
    s_emp.base = (uint8_t *)ini;
    s_emp.n = fim > ini ? (fim - ini) / P64K : 0;
    if (s_emp.n > PAGINAS)
        s_emp.n = PAGINAS;
    return 0;
}

/* A compressao por programa (75 MB) e o chip nao cabem juntos: ela mora na mesma memoria emprestada e sai quando o
 * chip vai abrir (medido no Horizon: com os 96 MB pedidos ao jogo, no sistema nao sobravam 75). */
static volatile int s_parar;
static size_t s_prog_i, s_prog_n;
uint8_t *chip_guardar_programa(size_t n)
{
    const size_t quer = (n + P64K - 1) / P64K;
    if (__atomic_load_n(&s_parar, __ATOMIC_ACQUIRE) || s_prog_n)
        return NULL;
    for (size_t i = 0, seg = 0; i < s_emp.n; i++) {
        seg = s_emp.usada[i] ? 0 : seg + 1;
        if (seg < quer)
            continue;
        s_prog_i = i + 1 - quer;
        s_prog_n = quer;
        memset(s_emp.usada + s_prog_i, 1, quer);
        return s_emp.base + s_prog_i * P64K;
    }
    return NULL;
}
void chip_soltar_programa(void)
{
    if (s_prog_n)
        memset(s_emp.usada + s_prog_i, 0, s_prog_n);
    __atomic_store_n(&s_prog_n, 0, __ATOMIC_RELEASE);
}

static int pegar(bloco *b, size_t n)
{
    memset(b, 0, sizeof *b);
    b->n = (n + P64K - 1) & ~(P64K - 1);
    const size_t quer = b->n / P64K;
    for (size_t i = 0, seg = 0; i < s_emp.n; i++) {
        seg = s_emp.usada[i] ? 0 : seg + 1;
        if (seg < quer)
            continue;
        memset(s_emp.usada + i + 1 - quer, 1, quer);
        b->p = s_emp.base + (i + 1 - quer) * P64K;
        b->emprestada = 1;
        return 0;
    }
    int64_t onde = 0;
    size_t livre = 0;
    void *va = NULL;
    int rc = r_sceKernelAvailableDirectMemorySize ? r_sceKernelAvailableDirectMemorySize(0, (int64_t)16 << 30, P64K, &onde, &livre) : -1;
    if (rc == 0 && livre < b->n + SOBRA_DO_JOGO)
        rc = -1;
    if (rc == 0 && (rc = r_sceKernelAllocateDirectMemory(0, (int64_t)16 << 30, b->n, P64K, TIPO_MEMORIA, &b->fisico)) == 0 &&
        (rc = r_sceKernelMapDirectMemory(&va, b->n, PROTECAO, 0, b->fisico, P64K)) != 0)
        r_sceKernelReleaseDirectMemory(b->fisico, b->n);
    if (rc) {
        fan_host_log("chip: faltou memoria: %llu KiB (0x%08x), livre no sistema %llu KiB", (unsigned long long)(b->n >> 10), rc,
                     (unsigned long long)(livre >> 10));
        memset(b, 0, sizeof *b);
        return -1;
    }
    b->p = va;
    return 0;
}

static void soltar(bloco *b)
{
    if (b->p && b->emprestada)
        memset(s_emp.usada + (size_t)(b->p - s_emp.base) / P64K, 0, b->n / P64K);
    else if (b->p) {
        r_sceKernelMunmap(b->p, b->n);
        r_sceKernelReleaseDirectMemory(b->fisico, b->n);
    }
    memset(b, 0, sizeof *b);
}

/* -- o porteiro: a vez no chip ------------------------------------------------------ */
/* 130 leva ~80% do chip (4,5-6 ms por imagem em 1440p, medido pelo Othervisor); 120, so 20%. */
static uint32_t s_vaga;
static volatile uint32_t s_sim, s_fim;
static volatile int s_deram, s_tomaram;
static int s_ouvindo;
static int diz_estado(const uint8_t *d, const char *e, size_t n)
{
    const uint32_t k = *(const uint32_t *)(d + 4);
    for (uint32_t i = 0; i < k && i < 5; i++)
        if (!memcmp(d + 0x18 + i * 0x20, e, n))
            return 1;
    return 0;
}
static void do_porteiro(uint32_t vaga, uint32_t tipo, void *x)
{
    const uint8_t *d = x;
    if (vaga != s_vaga || !d)
        return;
    if (tipo == 1 && diz_estado(d, "RUNNING", 8)) {
        __atomic_store_n(&s_deram, d[0] == 1, __ATOMIC_RELEASE);
        __atomic_add_fetch(&s_sim, 1, __ATOMIC_ACQ_REL);
    } else if (tipo == 1)
        __atomic_add_fetch(&s_fim, 1, __ATOMIC_ACQ_REL);
    else if (tipo == 2 && diz_estado(d, "STOP", 5))
        __atomic_store_n(&s_tomaram, 1, __ATOMIC_RELEASE);     /* o sistema quer o chip de volta */
}
static int esperar(volatile uint32_t *c, uint32_t antes, int ms)
{
    for (int i = 0; i < ms / 5; i++) {
        if (__atomic_load_n(c, __ATOMIC_ACQUIRE) != antes)
            return 1;
        r_sceKernelUsleep(5000);
    }
    return 0;
}
static int pedir_vez(uint32_t vaga)
{
    s_vaga = vaga;
    s_deram = s_tomaram = 0;
    int rc = r_sceResourceArbitratorSetCallback(vaga, do_porteiro, NULL);
    if (rc < 0) {
        fan_host_log("chip: o porteiro recusou o aviso da vaga %u (0x%08x)", vaga, rc);
        return -1;
    }
    s_ouvindo = 1;
    const uint32_t antes = __atomic_load_n(&s_sim, __ATOMIC_ACQUIRE);
    rc = r_sceResourceArbitratorChangeState(vaga, "RUNNING", 0, (uint32_t)r_getpid());
    const int veio = rc >= 0 && esperar(&s_sim, antes, 5000), deu = veio && __atomic_load_n(&s_deram, __ATOMIC_ACQUIRE);
    fan_host_log("chip: vaga %u, porteiro 0x%08x, respondeu %d, deu a vez %d", vaga, rc, veio, deu);
    return deu ? 0 : -1;
}
static void devolver_vez(void)
{
    if (!s_ouvindo)
        return;
    for (int i = 0; i < 3; i++) {
        const uint32_t antes = __atomic_load_n(&s_fim, __ATOMIC_ACQUIRE);
        if (r_sceResourceArbitratorChangeState(s_vaga, "STOP", 0, (uint32_t)r_getpid()) >= 0 && esperar(&s_fim, antes, 1000))
            break;
    }
    r_sceResourceArbitratorClearCallback(s_vaga);
    s_ouvindo = 0;
}

/* -- o chip (libSceVenc) ------------------------------------------------------------ */
enum { CHIP_H264 = 1, CHIP_HEVC = 2, CABECALHOS = 0x1a0 };
#define AINDA_NAO 0x80c70101u
#define EM_PARTES 0x80c70200u
typedef struct { uint64_t tam; uint32_t codec, w, h, prof, taxa, uso, modo, vaga; uint64_t um; uint32_t r[2]; } v_receita;
typedef struct { uint64_t tam; void *p[12]; } v_config;
/* these six have room to spare: the size that counts is the one written in tam */
typedef struct { uint64_t tam; uint32_t d[30]; } v_b38;
typedef struct { uint64_t tam; uint32_t d[30]; } v_b10;
typedef struct { uint64_t tam; uint32_t d[30]; } v_b20;
typedef struct { uint64_t tam; uint32_t d[30]; } v_b28;
typedef struct { uint64_t tam; void *p[3]; } v_partida;
typedef struct { uint64_t tam, n; void *p; } v_faixa;
typedef struct { uint64_t tam, n; void *p; uint8_t marca, r[7]; } v_regiao;
typedef struct { uint64_t tam; v_faixa *a; v_regiao *b, *c; } v_memoria;
typedef struct { uint64_t tam; v_regiao *r; uint32_t w, passo, h, zero; } v_imagem;
typedef struct { uint64_t tam; uint32_t d[10]; } v_inf_imagem;
typedef struct { uint64_t tam, vale, r0; v_inf_imagem *im; uint64_t r1[2]; v_b10 *extra; uint64_t r2[3]; } v_inf;
typedef struct { uint64_t tam, estado; v_faixa *fluxo; v_inf *inf; void *extra; } v_saida;
typedef struct { uint64_t tam; struct { uint8_t d[0x80]; uint64_t n; } c[3]; } v_cabecalhos;
typedef struct { uint64_t tam; void *p[11]; } v_param;
typedef struct { uint64_t tam; uint32_t alvo, pico, bits, qp_chave, qp, r; } v_taxa;
typedef struct { uint64_t tam; uint32_t tipo, modo; } v_proxima;
_Static_assert(sizeof(v_receita) == 0x38 && sizeof(v_config) == 0x68 && sizeof(v_regiao) == 0x20 && sizeof(v_imagem) == 0x20 &&
               sizeof(v_inf_imagem) == 0x30 && sizeof(v_inf) == 0x50 && offsetof(v_inf, im) == 0x18 && offsetof(v_inf, extra) == 0x30 &&
               sizeof(v_saida) == 0x28 && sizeof(v_cabecalhos) == 0x1a0 && sizeof(v_param) == 0x60 && sizeof(v_taxa) == 0x20, "libSceVenc");

static struct {
    void *v;
    int partiu, preso, mapeada, desenhou, hevc;
    unsigned lentas;                          /* medias acima da batida, seguidas */
    unsigned vistos;                          /* a conta do tempo por quadro */
    uint64_t soma;
    unsigned w, h, passo;
    unsigned pedidos;                         /* GetCoded calls */
    uint64_t saida;                           /* what the preset says a coded picture may take */
    uint32_t de_fabrica, teto, dita;           /* teto: a taxa com que abriu; mais que ela, ele recusa */
    v_receita receita; v_b38 c1; v_b10 c2; v_b20 c3; v_config config;
    v_b28 s1; v_b10 s2, s3; v_partida partida;
    v_faixa faixa; v_regiao reg[2], entrada; v_memoria mem;
    bloco trab[3], quadro, cod;
    uint8_t cab[CABECALHOS]; uint32_t ncab;
} g;
#define INVALIDO 0x80c70011u
/* the recipe in the form this firmware takes; the first line is NexoVR's own (13.60) */
typedef struct { uint16_t uso, vaga; uint8_t receita, s1, c1, c3, modo, um; } v_jeito;
static v_jeito s_jeito = {300, 0, 0x38, 0x28, 0x38, 0x20, 3, 1};      /* vaga 0 = the one we were given */
static int s_procurou, s_achou;               /* the H.265 search: done, found */
typedef struct { uint8_t s, fluxo, inf, im, extra, conta; } v_modo;    /* sizes for GetCoded; 0 = no such part */
static v_modo s_modo = {0x28, 0x18, 0x50, 0x30, 0x10, 0};
static int s_modo_certo, s_modo_procurou;
static int s_perdidas;                         /* vezes que nao parou direito: a memoria fica com ele */

static void juntar(const uint8_t *d, uint64_t n)
{
    static const uint8_t ini[4] = {0, 0, 0, 1};
    if (n < 4 || n > 0x80 || g.ncab + n + 4 > sizeof g.cab)
        return;
    if (memcmp(d, ini, 4) && memcmp(d, ini + 1, 3)) {
        memcpy(g.cab + g.ncab, ini, 4);
        g.ncab += 4;
    }
    memcpy(g.cab + g.ncab, d, n);
    g.ncab += (uint32_t)n;
}

/* bit 0 = quadro inteiro, bit 1 = ja traz os cabecalhos */
int chip_olhar(const uint8_t *d, uint32_t n, int hevc)
{
    int r = 0;
    for (uint32_t i = 0; i + 3 < n && r != 3; i++) {
        if (d[i] || d[i + 1] || d[i + 2] != 1)
            continue;
        const int t = hevc ? d[i + 3] >> 1 & 63 : d[i + 3] & 31;
        if (hevc ? t >= 19 && t <= 21 : t == 5)
            r |= 1;
        if (t == (hevc ? 32 : 7))
            r |= 2;
        if (hevc ? t < 19 : t >= 1 && t < 5)
            break;
    }
    return r;
}

/* I420 -> NV12, a fatia k de 4: o brilho e copia; as cores, U e V intercalados */
void chip_nv12(uint8_t *dst, unsigned passo, const uint8_t *src, unsigned w, unsigned h, unsigned k)
{
    const unsigned y0 = h / 2 * k / 4 * 2, y1 = h / 2 * (k + 1) / 4 * 2;
    for (unsigned y = y0; y < y1; y++)
        memcpy(dst + (size_t)y * passo, src + (size_t)y * w, w);
    const uint8_t *u = src + (size_t)w * h, *v = u + (size_t)(w / 2) * (h / 2);
    uint8_t *uv = dst + (size_t)passo * h;
    for (unsigned y = y0 / 2; y < y1 / 2; y++) {
        const uint8_t *a = u + (size_t)y * (w / 2), *b = v + (size_t)y * (w / 2);
        uint8_t *o = uv + (size_t)y * passo;
        unsigned x = 0;
        for (; x + 16 <= w / 2; x += 16) {
            const __m128i p = _mm_loadu_si128((const __m128i *)(a + x)), q = _mm_loadu_si128((const __m128i *)(b + x));
            _mm_storeu_si128((__m128i *)(o + 2 * x), _mm_unpacklo_epi8(p, q));
            _mm_storeu_si128((__m128i *)(o + 2 * x + 16), _mm_unpackhi_epi8(p, q));
        }
        for (; x < w / 2; x++) {
            o[2 * x] = a[x];
            o[2 * x + 1] = b[x];
        }
    }
}

static void fechar(void)
{
    /* A picture still inside makes these fail for a moment: again for up to 400 ms. */
    int desmapa = g.mapeada, para = g.partiu, apaga = g.v != NULL, a = 0, b = 0, c = 0;
    if (g.preso)
        fan_host_log("chip: fechando um chip que nao respondeu");
    for (int i = 0; i < 20 && (desmapa || para || apaga); i++) {
        if (i)
            r_sceKernelUsleep(20000);
        if (desmapa && (a = r_sceVencUnmapMemory(g.v, &g.entrada)) >= 0)
            desmapa = 0;
        if (para && (b = r_sceVencStopEncode(g.v)) >= 0)
            para = 0;
        if (!para && apaga && (c = r_sceVencDeleteEncoder(g.v)) >= 0)
            desmapa = apaga = 0;
    }
    if (desmapa || para || apaga) {
        s_perdidas++;
        fan_host_log("chip: nao parou direito; a memoria fica com ele (%d): soltar 0x%08x, parar 0x%08x, apagar 0x%08x", s_perdidas, a, b, c);
        /* What the library itself works in stays with it. The rest only the chip touches, and only while it has a picture: that
         * was at most one, and 400 ms ago. Without this memory nothing at all would reach the headset: on 9.60 the software
         * encoder found none until the game was opened again. */
        for (int i = 1; i < 3; i++)
            if (g.trab[i].emprestada)
                soltar(&g.trab[i]);
        if (g.quadro.emprestada)
            soltar(&g.quadro);
        if (g.cod.emprestada)
            soltar(&g.cod);
    } else {
        for (int i = 0; i < 3; i++)
            soltar(&g.trab[i]);
        soltar(&g.quadro);
        soltar(&g.cod);
    }
    memset(&g, 0, sizeof g);
}

static uint32_t s_usada;                       /* the quality last given to the chip */
/* A taxa e por quadro: o chip acha que sao 60 por segundo, e o jogo pode estar em outro ritmo. */
static void taxa(uint32_t kbps)
{
    v_taxa t = {.tam = sizeof t};
    v_param p = {.tam = sizeof p};
    p.p[2] = &t;
    if (!g.v || r_sceVencGetConfig(g.v, &p) < 0 || !t.alvo || !t.pico)
        return;
    if (!g.de_fabrica)
        g.de_fabrica = t.alvo;
    if (!kbps)
        return;
    if (g.teto && kbps > g.teto)
        kbps = g.teto;
    const uint32_t us = FAN_FRAME_US;
    uint64_t alvo = (uint64_t)kbps * 1000 * 60 * us / 1000000;
    if (g.de_fabrica < 100000)
        alvo /= 1000;
    /* no HEVC o pico so pode mudar antes do primeiro quadro */
    if (!g.desenhou || !g.hevc) {
        const uint64_t pico = alvo * t.pico / t.alvo;
        t.bits = (uint32_t)(pico * t.bits / t.pico);
        t.pico = (uint32_t)pico;
    }
    t.alvo = (uint32_t)alvo;
    const int rc = r_sceVencSetConfig(g.v, &p);
    if (rc < 0 || g.dita++ < 3)
        fan_host_log("chip: taxa %u kbps (alvo %u, pico %u, %u bits por quadro) -> 0x%08x", kbps, t.alvo, t.pico, t.bits, rc);
}

static int entregar(int chave)
{
    if (chave) {
        v_proxima px = {.tam = sizeof px, .tipo = 1};
        v_param p = {.tam = sizeof p};
        p.p[1] = &px;
        const int rc = r_sceVencSetConfig(g.v, &p);
        if (rc < 0)
            fan_host_log("chip: pedido de quadro inteiro -> 0x%08x", rc);
    }
    v_imagem im = {.tam = sizeof im, .r = &g.entrada, .w = g.w, .passo = g.passo, .h = g.h};
    const int rc = r_sceVencSetDecodedFrame(g.v, &im);
    if (rc < 0) {
        fan_host_log("chip: recusou a imagem (0x%08x)", rc);
        return -1;
    }
    g.desenhou = 1;
    return 0;
}

/* GetCoded, asked in the way m says */
static int tirar(const v_modo *m, uint64_t *n)
{
    static struct { v_saida s; uint64_t x[8]; } s;
    static struct { v_faixa f; uint64_t x[8]; } f;
    static struct { v_inf i; uint64_t x[8]; } inf;
    static struct { v_inf_imagem i; uint64_t x[8]; } im;
    static v_b10 extra;
    memset(&s, 0, sizeof s); memset(&f, 0, sizeof f); memset(&inf, 0, sizeof inf); memset(&im, 0, sizeof im); memset(&extra, 0, sizeof extra);
    uint64_t cabe = g.cod.n - CABECALHOS;
    if (m->conta == 1 && g.saida)
        cabe = g.saida;                        /* exactly what the preset said */
    else if (m->conta == 2)
        cabe &= ~(P64K - 1);
    f.f = (v_faixa){m->fluxo, cabe, g.cod.p};
    im.i.tam = m->im;
    extra.tam = m->extra;
    inf.i.tam = m->inf;
    inf.i.im = m->im ? &im.i : NULL;
    inf.i.extra = m->extra ? &extra : NULL;
    s.s = (v_saida){.tam = m->s, .fluxo = &f.f, .inf = m->inf ? &inf.i : NULL};
    const int rc = r_sceVencGetCoded(g.v, &s.s);
    *n = f.f.n;
    return rc;
}

/* This firmware said "invalid parameter" to the usual way: every other way, with the picture that is waiting. The ways that
 * leave a part out come last. */
static int tirar_procurando(uint64_t *n)
{
    static const uint8_t ks[] = {0x28, 0x20, 0x30}, kf[] = {0x18, 0x20}, kc[] = {0, 1, 2}, ki[] = {0x50, 0x48, 0x40, 0x38, 0x30, 0x58, 0x60, 0},
                         km[] = {0x30, 0x28, 0x20, 0x18, 0x38, 0x40, 0}, ke[] = {0x10, 0x18, 0x20, 0};
    unsigned feitas = 0;
    int rc = (int)INVALIDO;
    s_modo_procurou = 1;
    for (int nulos = 0; nulos < 2; nulos++) {
        fan_host_log("chip: procurando como pedir a imagem pronta%s", nulos ? ", deixando partes de fora" : "");
        for (unsigned a = 0; a < sizeof ks; a++)
            for (unsigned b = 0; b < sizeof kf; b++)
                for (unsigned c = 0; c < sizeof kc; c++)
                    for (unsigned d = 0; d < sizeof ki; d++)
                        for (unsigned e = 0; e < sizeof km; e++)
                            for (unsigned h = 0; h < sizeof ke; h++) {
                                const v_modo m = {ks[a], kf[b], ki[d], km[e], ke[h], kc[c]};
                                if ((!m.inf || !m.im || !m.extra) != nulos || (!m.inf && (e || h)))
                                    continue;
                                feitas++;
                                rc = tirar(&m, n);
                                if ((uint32_t)rc == INVALIDO)
                                    continue;
                                s_modo = m;
                                fan_host_log("chip: ACHEI como pedir (tentativa %u): saida %x, fluxo %x, inf %x, im %x, extra %x, conta %u -> 0x%08x",
                                             feitas, m.s, m.fluxo, m.inf, m.im, m.extra, m.conta, rc);
                                return rc;
                            }
    }
    fan_host_log("chip: nenhum dos %u jeitos de pedir serviu", feitas);
    return rc;
}

/* 1 = saiu, 0 = ainda nao, -1 = erro */
static int recolher(uint8_t **out, unsigned *n, int *chave)
{
    uint64_t veio = 0;
    int rc = tirar(&s_modo, &veio);
    g.pedidos++;
    if ((uint32_t)rc == INVALIDO && !s_modo_certo && !s_modo_procurou) {
        fan_host_log("chip: 0x%08x ao pedir a imagem, no pedido %u", rc, g.pedidos);
        rc = tirar_procurando(&veio);
    }
    if ((uint32_t)rc == AINDA_NAO)
        return 0;
    if ((rc < 0 && (uint32_t)rc != EM_PARTES) || !veio || veio > g.cod.n - CABECALHOS) {
        fan_host_log("chip: sem saida (0x%08x, %llu bytes, pedido %u)", rc, (unsigned long long)veio, g.pedidos);
        g.preso = 1;
        return -1;
    }
    s_modo_certo = 1;
    uint32_t k = (uint32_t)veio;
    const int tem = chip_olhar(g.cod.p, k, g.hevc);
    *chave = tem & 1;
    if (*chave && !(tem & 2) && g.ncab) {
        memmove(g.cod.p + g.ncab, g.cod.p, k);
        memcpy(g.cod.p, g.cab, g.ncab);
        k += g.ncab;
    }
    *out = g.cod.p;
    *n = k;
    return 1;
}

static int esperar_saida(uint8_t **out, unsigned *n, int *chave, unsigned limite_us)
{
    const uint64_t t0 = fan_host_now_us();
    for (;;) {
        const int r = recolher(out, n, chave);
        if (r)
            return r;
        if (fan_host_now_us() - t0 > limite_us) {
            fan_host_log("chip: nao respondeu em %u ms", limite_us / 1000);
            g.preso = 1;
            return -1;
        }
        r_sceKernelUsleep(200);
    }
}

#define TENTA(x) do { const int rc_ = (x); if (rc_ < 0) { fan_host_log("chip: " #x " -> 0x%08x", rc_); return -1; } } while (0)
#define SEM_MEMORIA (-2)
static int preset(int hevc, unsigned w, unsigned h, int uso, const v_jeito *j)
{
    memset(&g.c1, 0, sizeof g.c1); memset(&g.c2, 0, sizeof g.c2); memset(&g.c3, 0, sizeof g.c3);
    memset(&g.s1, 0, sizeof g.s1); memset(&g.s2, 0, sizeof g.s2); memset(&g.s3, 0, sizeof g.s3);
    g.receita = (v_receita){.tam = j->receita, .codec = hevc ? CHIP_HEVC : CHIP_H264, .w = w, .h = h, .prof = 8, .taxa = 5994,
                            .uso = (uint32_t)uso, .modo = j->modo, .vaga = j->vaga == 1 ? 0 : j->vaga ? j->vaga : s_vaga, .um = j->um};
    g.c1.tam = j->c1; g.c2.tam = 0x10; g.c3.tam = j->c3;
    g.config = (v_config){.tam = sizeof g.config, .p = {&g.c1, &g.c2, &g.c3}};
    g.s1.tam = j->s1;
    g.s2.tam = g.s3.tam = 0x10;
    g.partida = (v_partida){.tam = sizeof g.partida, .p = {&g.s1, &g.s2, &g.s3}};
    return r_sceVencQueryPreset(&g.receita, &g.config, &g.partida);
}

static const v_jeito k_h264 = {300, 0, 0x38, 0x18, 0x38, 0x20, 3, 1};
/* The usual H.265 recipe was turned down: which one does this firmware take? QueryPreset only fills in tables, it does not
 * touch the chip. The first that passes is kept; the answers seen go to the log. */
static int procurar_hevc(unsigned w, unsigned h)
{
    static const uint16_t kt[][2] = {{0, 0}, {2560, 1440}, {1920, 1080}, {1280, 720}}, ku[] = {300, 100, 0, 200, 400, 500, 600, 700, 800}, kv[] = {0, 120, 1};
    static const uint8_t k1[] = {0x28, 0x20, 0x18, 0x10, 0x30}, km[] = {3, 0, 1, 2}, kr[] = {0x38, 0x30, 0x40}, kc[] = {0x38, 0x30, 0x40}, k3[] = {0x20, 0x18, 0x28}, kn[] = {1, 0};
    struct { uint32_t rc; unsigned vezes; v_jeito j; } visto[10];
    unsigned nv = 0, feitas = 0;
    int achei = 0;
    const uint64_t t0 = fan_host_now_us();
    s_procurou = 1;
    for (unsigned t = 0; t < sizeof kt / sizeof *kt && !achei; t++)
        for (unsigned r = 0; r < sizeof kr && !achei; r++)
            for (unsigned c = 0; c < sizeof kc && !achei; c++)
                for (unsigned e = 0; e < sizeof k3 && !achei; e++)
                    for (unsigned v = 0; v < 3 && !achei; v++)
                        for (unsigned o = 0; o < sizeof kn && !achei; o++)
                            for (unsigned m = 0; m < sizeof km && !achei; m++)
                                for (unsigned u = 0; u < sizeof ku / sizeof *ku && !achei; u++)
                                    for (unsigned a = 0; a < sizeof k1 && !achei; a++) {
                                        const v_jeito j = {ku[u], kv[v], kr[r], k1[a], kc[c], k3[e], km[m], kn[o]};
                                        if (++feitas % 512 == 0 && fan_host_now_us() - t0 > 3000000)
                                            goto fim;
                                        const uint32_t rc = (uint32_t)preset(1, t ? kt[t][0] : w, t ? kt[t][1] : h, j.uso, &j);
                                        unsigned i = 0;
                                        while (i < nv && visto[i].rc != rc) i++;
                                        if (i == nv && nv < 10) {
                                            visto[nv].rc = rc; visto[nv].vezes = 0; visto[nv++].j = j;
                                        }
                                        if (i < nv) visto[i].vezes++;
                                        if ((int32_t)rc >= 0) {
                                            achei = 1;
                                            s_jeito = j;
                                            fan_host_log("chip: ACHEI o H.265 em %ux%u: receita %x, uso %u, modo %u, um %u, vaga %u, s1 %x, c1 %x, c3 %x", t ? kt[t][0] : w,
                                                         t ? kt[t][1] : h, j.receita, j.uso, j.modo, j.um, g.receita.vaga, j.s1, j.c1, j.c3);
                                        }
                                    }
fim:
    for (unsigned i = 0; i < nv; i++)
        fan_host_log("chip: H.265, resposta 0x%08x %u vezes; a primeira com receita %x, uso %u, modo %u, um %u, vaga %u, s1 %x, c1 %x, c3 %x", visto[i].rc, visto[i].vezes,
                     visto[i].j.receita, visto[i].j.uso, visto[i].j.modo, visto[i].j.um, visto[i].j.vaga, visto[i].j.s1, visto[i].j.c1, visto[i].j.c3);
    fan_host_log("chip: procura do H.265: %u receitas em %llu ms, %s", feitas, (unsigned long long)((fan_host_now_us() - t0) / 1000), achei ? "achei" : "nenhuma serve");
    s_achou = achei;
    return achei;
}

static int abrir(int hevc, unsigned w, unsigned h, uint32_t kbps)
{
    if (hevc && s_procurou && !s_achou)
        return SEM_MEMORIA;                    /* this firmware has no H.265 for us: straight to the next */
    g.hevc = hevc;
    g.w = w;
    g.h = h;
    g.passo = (w + 255) & ~255u;
    /* uso 300 = baixo atraso, quadro inteiro so quando pedimos; 100 = o normal (um a cada 30, que engasga a rede) */
    const v_jeito *const j = hevc ? &s_jeito : &k_h264;
    int rc = preset(hevc, w, h, kbps ? j->uso : 100, j);
    if (rc < 0 && hevc && !s_procurou) {
        fan_host_log("chip: o H.265 de sempre nao serve aqui (0x%08x)", rc);
        rc = procurar_hevc(w, h) ? preset(hevc, w, h, s_jeito.uso, &s_jeito) : rc;
        if (!s_achou)
            return SEM_MEMORIA;
    }
    TENTA(rc);
    g.c3.d[0] = 0x100;                         /* entrada linear, passo multiplo de 256, NV12 */
    g.c3.d[1] = 0x7a;
    g.c3.d[2] = 0x6e;
    size_t cod = (g.c3.d[3] + 15u) & ~15u;
    if (!cod || cod > 32u << 20)
        cod = 4u << 20;
    g.saida = cod;
    v_cabecalhos cab;
    memset(&cab, 0, sizeof cab);
    cab.tam = hevc ? sizeof cab : 0x118;
    TENTA(r_sceVencQueryHeader(&g.config, &cab));
    for (int i = 0; i < (hevc ? 3 : 2); i++)
        juntar(cab.c[i].d, cab.c[i].n);
    g.faixa.tam = sizeof g.faixa;
    g.reg[0].tam = g.reg[1].tam = sizeof(v_regiao);
    g.mem = (v_memoria){sizeof g.mem, &g.faixa, &g.reg[0], &g.reg[1]};
    TENTA(r_sceVencQueryMemorySize(&g.config, &g.mem));
    const size_t quadro = (size_t)g.passo * ((h + 63) & ~63u) * 3 / 2;
    fan_host_log("chip: %ux%u pede %llu + %llu + %llu KiB, saida %llu KiB, imagem %llu KiB", w, h, (unsigned long long)(g.faixa.n >> 10),
                 (unsigned long long)(g.reg[0].n >> 10), (unsigned long long)(g.reg[1].n >> 10), (unsigned long long)(cod >> 10),
                 (unsigned long long)(quadro >> 10));
    if (pegar(&g.trab[0], g.faixa.n) || pegar(&g.trab[1], g.reg[0].n) || pegar(&g.trab[2], g.reg[1].n) ||
        pegar(&g.cod, cod + CABECALHOS) || pegar(&g.quadro, quadro))
        return SEM_MEMORIA;
    memset(g.trab[0].p, 0, g.trab[0].n);
    memset(g.trab[1].p, 0, g.trab[1].n);
    memset(g.trab[2].p, 0, g.trab[2].n);
    memset(g.quadro.p, 16, (size_t)g.passo * h);
    memset(g.quadro.p + (size_t)g.passo * h, 128, (size_t)g.passo * h / 2);
    g.faixa.p = g.trab[0].p; g.faixa.n = g.trab[0].n;
    for (int i = 0; i < 2; i++) {
        g.reg[i].p = g.trab[i + 1].p;
        g.reg[i].n = g.trab[i + 1].n;
    }
    TENTA(r_sceVencCreateEncoder(&g.config, &g.mem, &g.v));
    if (!g.v)
        return -1;
    TENTA(r_sceVencStartEncode(g.v, &g.partida));
    g.partiu = 1;
    g.entrada = (v_regiao){.tam = sizeof g.entrada, .n = g.quadro.n, .p = g.quadro.p, .marca = 1};
    TENTA(r_sceVencMapMemory(g.v, &g.entrada));
    g.mapeada = 1;
    g.teto = kbps;
    s_usada = 0;                               /* the wish of this moment is set again at the first picture */
    taxa(kbps);
    /* so vale como aberto se comprimir de verdade: a taxa alta demais so e recusada aqui */
    uint8_t *o;
    unsigned n;
    int chave;
    return entregar(1) == 0 && esperar_saida(&o, &n, &chave, 500000) > 0 ? 0 : -1;
}

/* -- o estado ------------------------------------------------------------------------ */
/* PEDINDO: esperando o porteiro (o programa segue comprimindo). COM_A_VEZ: falta o programa sair da memoria. */
enum { FECHADO, PEDINDO, COM_A_VEZ, ABRINDO, LIGADO };
static volatile int s_estado, s_hevc_quest;
static int s_cabe, s_falhas, s_quebrou, s_60, s_menor, s_lento;
static volatile int s_so_programa;
static uint64_t s_de_novo;
static uint32_t s_kbps;
static uint64_t s_mudou;

void chip_quest_entende(void) { __atomic_store_n(&s_hevc_quest, 1, __ATOMIC_RELEASE); }
void chip_cabe(int nivel) { s_cabe = nivel; }
void chip_preferir_programa(int v) { __atomic_store_n(&s_so_programa, v, __ATOMIC_RELEASE); }

/* 4K com o jogo a 60 (10,2 + 1,2 ms). A 90 a batida e de 11,1 ms: 3200x1792 (~8 ms, pela mesma conta);
 * se na pratica passar da batida, chip_comprimir ve e desce um tamanho. Multiplos de 16. */
static const uint16_t k_tam[3][2] = {{3840, 2160}, {3200, 1792}, {2560, 1440}};

/* FrameFive: making the 3840x2160 picture costs the PS5's GPU so much that Synapse itself went from 56 to 42 pictures a second
 * (measured on 9.60). So 3200x1792 is where we start; the empty file /data/nexovr/chip_4k asks for the largest. And when the
 * game stays under 5/6 of its pace for 15 s, one size less. */
static int s_piso = -1;
static int piso(void)
{
    if (s_piso < 0) {
        const int fd = r_sceKernelOpen ? r_sceKernelOpen("/data/nexovr/chip_4k", 0, 0) : -1;
        if (fd >= 0)
            r_sceKernelClose(fd);
        s_piso = fd < 0;
        fan_host_log("chip: comeca em %s", s_piso ? "3200x1792" : "3840x2160 (chip_4k)");
    }
    return s_piso;
}
#define JANELA 5000000u
void chip_entrou(uint64_t quadros)
{
    static uint64_t desde, antes;
    static int lentas;
    const uint64_t agora = fan_host_now_us();
    if (__atomic_load_n(&s_estado, __ATOMIC_ACQUIRE) != LIGADO || !desde || quadros < antes) {
        desde = agora;
        antes = quadros;
        lentas = 0;
        return;
    }
    if (agora - desde < JANELA)
        return;
    const uint64_t vieram = (quadros - antes) * 1000000u, cabiam = (agora - desde) * 1000000u / FAN_FRAME_US;
    /* under a third: loading or paused, that says nothing */
    if (vieram < cabiam * 5 / 6 && vieram > cabiam / 3)
        lentas++;
    else
        lentas = 0;
    desde = agora;
    antes = quadros;
    if (lentas >= 3 && g.w > 2560) {
        fan_host_log("chip: o jogo ficou 15 s abaixo do ritmo (%u de %u por s) em %ux%u; imagem menor", (unsigned)(vieram / JANELA),
                     1000000u / (unsigned)FAN_FRAME_US, g.w, g.h);
        s_lento = 1;
        lentas = 0;
    }
}

static int funcoes(void)
{
#define X(lib, ret, nome, args) if (!r_##nome) return 0;
    REAIS_CHIP(X)
#undef X
    return r_getpid && r_sceKernelMunmap;
}

static int abrir_algum(void)
{
    static const uint32_t vagas[] = {130, 120};
    int maior = s_cabe > 1 && s_60 ? 0 : s_cabe ? 1 : 2, k = 0;
    if (maior < s_menor)
        maior = s_menor;
    if (maior < piso())
        maior = piso();
    while (k < 2 && pedir_vez(vagas[k]) != 0) {
        devolver_vez();
        k++;
    }
    if (k == 2)
        return -1;
    __atomic_store_n(&s_estado, COM_A_VEZ, __ATOMIC_RELEASE);
    for (int i = 0; __atomic_load_n(&s_estado, __ATOMIC_ACQUIRE) == COM_A_VEZ; i++) {
        if (i > 1500) {                        /* a thread do codificador nao respondeu em 3 s */
            devolver_vez();
            return -1;
        }
        r_sceKernelUsleep(2000);
    }
    for (;;) {
        for (int hevc = 1; hevc >= 0; hevc--)
            for (int i = maior; i < 3; i++)
                for (int q = 4; q >= 0; q--) {
                    if (s_perdidas || s_tomaram || __atomic_load_n(&s_parar, __ATOMIC_ACQUIRE))
                        goto sair;
                    const uint32_t kbps = s_kbps * (uint32_t)q / 4;
                    const uint64_t t0 = fan_host_now_us();
                    const int rc = abrir(hevc, k_tam[i][0], k_tam[i][1], kbps);
                    if (rc == 0) {
                        fan_host_log("chip: LIGADO, %s %ux%u, ate %u kbps, vaga %u, abriu em %llu ms", hevc ? "HEVC" : "H.264", g.w, g.h,
                                     kbps, s_vaga, (unsigned long long)((fan_host_now_us() - t0) / 1000));
                        return 0;
                    }
                    fechar();
                    if (rc == SEM_MEMORIA)
                        break;
                }
        devolver_vez();
        if (++k > 1 || pedir_vez(vagas[k]) != 0)
            break;
    }
sair:
    devolver_vez();
    return -1;
}

static void *linha_abrir(void *x)
{
    (void)x;
    const int rc = abrir_algum();
    if (rc != 0) {
        s_falhas++;
        s_de_novo = fan_host_now_us() + 30000000;
        fan_host_log("chip: nao abriu (%d); vai a reserva, a compressao por programa", s_falhas);
    }
    __atomic_store_n(&s_estado, rc == 0 ? LIGADO : FECHADO, __ATOMIC_RELEASE);
    return NULL;
}

/* O jogo comeca direto no chip; a compressao por programa e so a reserva. 1 = ainda vale esperar por ele: o Quest nem
 * ligou, ou ligou ha menos de ESPERA_CHIP, ou o chip ja esta abrindo. So na primeira vez e quando o jogo muda de ritmo. */
#define ESPERA_CHIP 8000000u
static int s_primeira;
static uint64_t s_desde;
int chip_esperar(int quest_ligado)
{
#ifdef CHIP_SEM_ESPERA                         /* PS VR1: a imagem comeca pelo programa e passa ao chip quando ele abrir */
    (void)quest_ligado;
    return 0;
#endif
    const int estado = __atomic_load_n(&s_estado, __ATOMIC_ACQUIRE);
    if (!s_primeira || estado == LIGADO)
        return 0;
    if (!s_emp.n || s_falhas || s_perdidas || __atomic_load_n(&g_cod_hw, __ATOMIC_RELAXED) || __atomic_load_n(&s_so_programa, __ATOMIC_ACQUIRE)) {
        s_primeira = 0;
        return 0;
    }
    if (estado != FECHADO || !quest_ligado)
        return 1;
    const uint64_t agora = fan_host_now_us();
    if (!s_desde)
        s_desde = agora;
    if (agora - s_desde < ESPERA_CHIP)
        return 1;
    s_primeira = 0;
    fan_host_log("chip: nao comecou a abrir em %u s (Quest entende %d, funcoes %d); vai a reserva", ESPERA_CHIP / 1000000u,
                 __atomic_load_n(&s_hevc_quest, __ATOMIC_ACQUIRE), funcoes());
    return 0;
}
/* 1 = a memoria do programa esta com o chip (abrindo ou ligado), ou o jogo vai solta-la: nao comprimir por programa */
int chip_ocupa(void) { return __atomic_load_n(&s_estado, __ATOMIC_ACQUIRE) >= ABRINDO || __atomic_load_n(&s_parar, __ATOMIC_ACQUIRE); }
int chip_ligado(void) { return __atomic_load_n(&s_estado, __ATOMIC_ACQUIRE) == LIGADO; }
int chip_tamanho(unsigned *w, unsigned *h)
{
    if (!chip_ligado())
        return 0;
    const unsigned a = g.w, b = g.h;
    if (!a || !b)
        return 0;
    *w = a;
    *h = b;
    return 1;
}

/* a cada volta da thread do codificador: abre, fecha ou deixa como esta */
void chip_cuidar(uint32_t kbps, void (*largar)(void))
{
    const int estado = __atomic_load_n(&s_estado, __ATOMIC_ACQUIRE), para = __atomic_load_n(&s_parar, __ATOMIC_ACQUIRE);
    const uint64_t agora = fan_host_now_us();
    if (para && estado != LIGADO)
        largar();                              /* o jogo vai soltar a memoria: o programa sai dela */
    if (estado == COM_A_VEZ) {
        largar();
        __atomic_store_n(&s_estado, ABRINDO, __ATOMIC_RELEASE);
        return;
    }
    if (estado == PEDINDO || estado == ABRINDO)
        return;
    const int a60 = FAN_FRAME_US >= 16000u, prog = __atomic_load_n(&s_so_programa, __ATOMIC_ACQUIRE);
    if (estado == LIGADO) {
        if (a60 == s_60)
            s_mudou = agora;
        const int ritmo = agora - s_mudou > 5000000, hw = __atomic_load_n(&g_cod_hw, __ATOMIC_RELAXED);
        if (!para && !hw && !s_tomaram && !s_quebrou && !ritmo && !prog && !s_lento)
            return;
        fan_host_log("chip: fechando (%s)", para ? "o jogo saiu do VR" : hw ? "modo captura" : s_tomaram ? "o sistema pediu de volta" :
                     s_quebrou ? "falhou" : prog ? "a pessoa escolheu a compressao por programa" : ritmo ? "o jogo mudou de ritmo" :
                     "este tamanho nao cabe na batida");
        s_falhas += s_quebrou != 0;
        s_primeira = (ritmo || s_lento) && !para && !hw && !s_tomaram && !s_quebrou && !prog;
        if (ritmo)
            s_menor = 0;
        else if (s_lento)
            s_menor = g.w > 3200 ? 1 : 2;
        s_lento = 0;
        s_desde = 0;
        s_de_novo = agora + (s_primeira || prog ? 0 : 30000000);
        s_quebrou = 0;
        __atomic_store_n(&s_estado, ABRINDO, __ATOMIC_RELEASE);        /* ninguem usa o tamanho enquanto fecha */
        fechar();
        devolver_vez();
        __atomic_store_n(&s_estado, FECHADO, __ATOMIC_RELEASE);
        return;
    }
    if (para || prog || s_falhas > 1 || s_perdidas || agora < s_de_novo || !s_emp.n || !__atomic_load_n(&s_hevc_quest, __ATOMIC_ACQUIRE) ||
        __atomic_load_n(&g_cod_hw, __ATOMIC_RELAXED) || !funcoes())
        return;
    /* FrameFive: always open for the full quality. Opened at the wish of that moment, a game started with "Spare the Wi-Fi" on
     * stayed that unsharp for good, also after switching it off. */
    s_kbps = kbps < 30000 ? 30000 : kbps;
    s_60 = a60;
    s_mudou = agora;
    pthread_t t;
    __atomic_store_n(&s_estado, PEDINDO, __ATOMIC_RELEASE);
    if (pthread_create(&t, NULL, linha_abrir, NULL) == 0)
        pthread_detach(t);
    else {
        s_falhas = 9;
        __atomic_store_n(&s_estado, FECHADO, __ATOMIC_RELEASE);
    }
}

typedef struct { const uint8_t *src; unsigned k; } fatia;
static void uma_fatia(void *x) { const fatia *f = x; chip_nv12(g.quadro.p, g.passo, f->src, g.w, g.h, f->k); }

/* 0 = pronto: *out vale ate o proximo quadro */
int chip_comprimir(const uint8_t *i420, int chave, uint32_t kbps, void (*dividir)(void *, void (*)(void *), void **, int),
                   uint8_t **out, unsigned *n, int *saiu_chave, uint32_t *copia_us)
{
    static uint64_t quando;
    const uint64_t t0 = fan_host_now_us();
    if (!g.desenhou || (kbps > s_usada ? kbps - s_usada : s_usada - kbps) > s_usada / 20 + 1) {
        if (!s_usada || t0 - quando > 250000) {            /* no maximo 4 trocas por segundo */
            taxa(kbps);
            s_usada = kbps;
            quando = t0;
        }
    }
    fatia f[4];
    void *p[4];
    for (unsigned i = 0; i < 4; i++) {
        f[i] = (fatia){i420, i};
        p[i] = &f[i];
    }
    dividir(NULL, uma_fatia, p, 4);
    *copia_us = (uint32_t)(fan_host_now_us() - t0);
    if (entregar(chave) != 0 || esperar_saida(out, n, saiu_chave, 300000) < 0) {
        s_quebrou = 1;
        return -1;
    }
    {   /* cabe na batida? media de 180 quadros, depois dos 60 primeiros (abertura). Tres medias lentas seguidas (9 s a 60):
         * um carregamento do jogo passa do limite uma vez so (15,85 e 16,11 ms no HITMAN, que em 4K leva 12) e a imagem
         * ficava menor ate o fim da partida. */
        if (++g.vistos > 60)
            g.soma += fan_host_now_us() - t0;
        if (g.vistos == 240) {
            if (g.soma / 180 <= FAN_FRAME_US * 95u / 100u || g.w <= 2560)
                g.lentas = 0;
            else {
                const int chega = ++g.lentas >= 3;
                fan_host_log("chip: %ux%u leva %llu us por quadro; %s", g.w, g.h, (unsigned long long)(g.soma / 180),
                             chega ? "menor" : "espero para ver se passa");
                if (chega) {
                    g.lentas = 0;
                    s_lento = 1;
                }
            }
            g.vistos = 60;
            g.soma = 0;
        }
    }
    return 0;
}

/* -- o jogo ligou e desligou o VR --------------------------------------------------- */
void chip_jogo_ligou(void *param)
{
    void *tela = param ? ((void **)param)[1] : NULL;   /* a memoria "de tela" da reprojecao */
    if (!s_pedida || !tela || s_emp.n)
        return;
    __atomic_store_n(&s_parar, 0, __ATOMIC_RELEASE);
    if (r_sceKernelGetFsSandboxRandomWord && r_sceKernelLoadStartModule && !r_sceVencCreateEncoder) {
        static const char *const nomes[] = {"libSceResourceArbitrator.sprx", "libSceVenc.sprx"};
        const char *s = r_sceKernelGetFsSandboxRandomWord();
        for (int i = 0; i < 2; i++) {
            char c[128];
            size_t k = 0;
            c[k++] = '/';
            for (const char *q = s ? s : "system"; *q && k < 60; q++) c[k++] = *q;
            for (const char *q = "/common/lib/"; *q; q++) c[k++] = *q;
            for (const char *q = nomes[i]; *q; q++) c[k++] = *q;
            c[k] = 0;
            const int h = r_sceKernelLoadStartModule(c, 0, NULL, 0, NULL, NULL);
            fan_host_log("chip: carreguei %s -> 0x%x", nomes[i], h);
            if (h < 0)
                return;
        }
    }
    s_desde = 0;
    s_de_novo = 0;
    s_menor = s_lento = 0;
    if (emprestar(tela, s_pedida) != 0)
        s_emp.n = 0;
    else
        __atomic_store_n(&s_primeira, 1, __ATOMIC_RELEASE);
}

void chip_jogo_desligou(void)
{
    __atomic_store_n(&s_parar, 1, __ATOMIC_RELEASE);
    for (int i = 0; i < 1600 && (__atomic_load_n(&s_estado, __ATOMIC_ACQUIRE) != FECHADO || __atomic_load_n(&s_prog_n, __ATOMIC_ACQUIRE)); i++)
        r_sceKernelUsleep(5000);
    if (__atomic_load_n(&s_estado, __ATOMIC_ACQUIRE) != FECHADO || __atomic_load_n(&s_prog_n, __ATOMIC_ACQUIRE))
        fan_host_log("chip: nao fechou antes de o jogo soltar a memoria");
    s_emp.n = 0;
    __atomic_store_n(&s_parar, 0, __ATOMIC_RELEASE);
}
