/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
 * Poe na TV o que o jogo mandou ao headset que nao existe. O jogo entrega cada
 * imagem com a ficha de textura (T#) dos dois olhos; aqui a GPU le essas fichas
 * e escreve uma imagem de 1920x1080 nossa, na porta da TV do proprio jogo.
 *
 * Pacotes e registradores da GPU: VIVR ps5vk_compute.c, Mesa ac_cmdbuf.h.
 * Formato das imagens e da porta: PS5VR app_vr.c e eng_agc_runtime.c. */
#include "canto.h"
#include "modulo.h"
#include "oferta.h"
#include "../build/modulo/espelho_gpu.h"
#include "../build/modulo/espelho_tv_gpu.h"

#ifdef FAN_MEDIR_CODIFICADOR
#include "chip.h"
void cod_esquecer(void);
void cod_medir(const uint8_t *yuv, unsigned w, unsigned h, uint64_t chegou_us);   /* codificador por software */
#endif

#define LARG 1920u
#define ALT  1080u
/* Imagem so do streaming (nao vai a TV). A 90 quadros/s o codificador tem 11,1 ms por quadro: 2944x1664 levava
 * ~12,5 ms, entao 2688x1536 (16% menos pontos). Multiplos de 16 (o H.264 le o YUV direto). */
#define STREAM_LARG 2688u
#define STREAM_ALT 1536u
/* Jogo a 60 (meia taxa): 16,7 ms por quadro, entao ~1,41x mais pontos. 2688x1536 levava ~7 ms; na mesma conta
 * 3200x1824 leva ~10 ms (estimado, nao medido). A mesma proporcao (olho 1600x1733 contra 1344x1459). */
#define STREAM60_LARG 3200u
#define STREAM60_ALT 1824u
/* Com o chip de video (chip.c), jogo a 60: 4K, 1920x2052 por olho */
#define STREAM4K_LARG 3840u
#define STREAM4K_ALT 2160u
#define NTV  5                       /* imagens da TV em rodizio: com 3, a TV ainda mostrava uma quando a desenhavamos de novo (lousa torta) */
#define NSTREAM 4   /* imagens do streaming: 1 sendo comprimida + 2 na fila + 1 sendo desenhada */
#define NFLIP 32                     /* quadros entregues pela GPU em andamento */
#define TAM_IMAGEM 0xa00000u         /* TV: 15 x 9 blocos de 64 KiB, no multiplo de 2 MiB */
#define TAM_4K 0x2000000u            /* TV em 4K (modo hardware): 3840x2160 em blocos de 64 KiB */
/* a imagem do streaming sai da GPU ja em YUV 4:2:0 linear (Y, U, V), pronta pro codificador */
#define TAM_YUV(l, a) (((l) * (a) * 3u / 2u + 0x1fffffu) & ~0x1fffffu)
#define TAM_STREAM_DE(g) ((g) > 1 ? TAM_YUV(STREAM4K_LARG, STREAM4K_ALT) : (g) ? TAM_YUV(STREAM60_LARG, STREAM60_ALT) : TAM_YUV(STREAM_LARG, STREAM_ALT))
#define TAM_TUDO_DE(g) (NTV * TAM_IMAGEM + NSTREAM * TAM_STREAM_DE(g) + 0x200000u)
_Static_assert(TAM_YUV(STREAM60_LARG, STREAM60_ALT) >= TAM_YUV(STREAM_LARG, STREAM_ALT), "a maior vem primeiro");
#define O_CODIGO 0x0000u
#define O_TABELA 0x4000u
#define O_LISTA  0x8000u
#define O_MARCAS 0xc000u             /* 0 barreira, 4 fim, 0x100.. flips pela GPU, 0x400 + 8 * imagem: imagem lida */
#define O_MEDIDA 0x10000u            /* a curva que medimos, para o modo 2 */
#define O_COPIA  0x20000u            /* as quatro curvas do jogo, 0x4000 cada, so para o log */
#define ESPERA_US 100000u

static struct {
    uint8_t *mem;                    /* a memoria de controle; antes dela as NTV imagens */
    void *imagem[NTV + NSTREAM];
    uint64_t chegou_us, chegou_pego;   /* quando o quadro do jogo ficou pronto (fim da GPU dele) */
    int tentou, tv, nossa, registrado, desistiu, tv120;
    unsigned tl, ta;                 /* o tamanho das imagens da TV agora (1920x1080, ou 3840x2160 no modo hardware) */
    int em4k, sem4k, reg1080, reg4k, base;   /* os dois tamanhos ficam registrados juntos: 1080 em 13-15, 4K em 10-12 */
    void *img1080[NTV], *img4k[NTV];
    int cabe60;                      /* 1 = a memoria cabe a imagem maior (jogo a 60) */
    int conjunto, proximo;           /* livres na porta da TV */
    int pronta;                      /* indice na porta da ultima imagem completa, -1 = nenhuma */
    uint64_t flip_do_jogo_us;
    /* copia da camada do mundo de cada imagem do jogo; n = quantas havia; cima = os olhos da camada de cima (menus,
     * textos), tem_cima = se ha */
    struct { uint32_t c[0x130 / 4], n, cam[4][0x130 / 4], ncam, plana; } olhos[16];   /* plana: only a flat picture, type 0x12 */
      /* cam: cada camada registrada, inteira */
    /* o pedido, do jogo para a nossa linha de trabalho */
    uint32_t pedidos, atendidos;
    uint32_t t[2][8], c[4][8];       /* os olhos; as curvas: olho * 2 + eixo, zeros = nao tem */
    uint32_t aviso[8], tem_aviso;    /* o painel por cima de tudo (fan_quadro.aviso) */
    uint32_t cima[2][8], tem_cima, cima_c[4][8];   /* os olhos da camada de cima e as curvas dela (zeros = nao tem) */
    fan_quadro q;
    int64_t arg;
    struct { int imagem; int64_t arg; uint32_t valor; } flip[NFLIP];
    uint32_t flip_escrito, flip_lido;
    /* A imagem do jogo so volta para ele depois de lida (como no PS VR2): pedidos = trocas feitas pelo jogo com ela,
     * vistos = as que chegaram a nos; a GPU do jogo espera O_MARCAS + 0x400 + 8 * imagem alcancar os pedidos. */
    uint32_t pedidos_img[16], vistos_img[16];
    uint64_t liberou_us;
    /* o que o jogo ve como "na tela" (GetFlipStatus): so o quadro que ja lemos */
    uint32_t lido_total;
    int64_t lido_arg;
    int lido_img, img_atual;
    int do_jogo;                     /* as imagens estao na memoria do jogo: 1 + de onde (oferta.h); 0 = nossas */
    int conj1080;                    /* o conjunto em que registramos as de 1080 */
} e = {.tv = -1, .pronta = -1, .tl = LARG, .ta = ALT};
/* Modo hardware (o Quest pede com "H"): sem o streaming por software; a TV em 4K com dois quadros por imagem (o atual
 * em cima, o anterior embaixo), que a captura do PS5 comprime por hardware. */
int g_cod_hw;
static pthread_mutex_t s_trava = PTHREAD_MUTEX_INITIALIZER;

/* Modo 2: a curva do olho direito do No Man's Sky medida numa imagem dele (2026-12-18), na largura.
 * E a do olho esquerdo aplicada por cima da do direito; o esquerdo sai reto. So para comparar. */
static const float k_medida[64] = {
    0.0020f, 0.0057f, 0.0093f, 0.0128f, 0.0165f, 0.0205f, 0.0250f, 0.0299f,
    0.0351f, 0.0407f, 0.0466f, 0.0529f, 0.0597f, 0.0673f, 0.0758f, 0.0853f,
    0.0958f, 0.1076f, 0.1260f, 0.1518f, 0.1805f, 0.2116f, 0.2463f, 0.2832f,
    0.3226f, 0.3645f, 0.4070f, 0.4496f, 0.4935f, 0.5375f, 0.5804f, 0.6211f,
    0.6586f, 0.6936f, 0.7264f, 0.7573f, 0.7855f, 0.8105f, 0.8327f, 0.8544f,
    0.8744f, 0.8913f, 0.9042f, 0.9131f, 0.9206f, 0.9273f, 0.9333f, 0.9388f,
    0.9437f, 0.9483f, 0.9525f, 0.9565f, 0.9602f, 0.9638f, 0.9672f, 0.9705f,
    0.9738f, 0.9770f, 0.9803f, 0.9836f, 0.9870f, 0.9905f, 0.9941f, 0.9980f,
};

static void limpar_cache(const void *p, size_t n)
{
    for (const char *c = (const char *)((uintptr_t)p & ~(uintptr_t)63); c < (const char *)p + n; c += 64)
        __builtin_ia32_clflush(c);
    __builtin_ia32_mfence();
}

_Static_assert(OF_TV <= TAM_IMAGEM && NTV * OF_TV + NSTREAM * OF_64K(STREAM4K_LARG * STREAM4K_ALT * 3ull / 2) <= OF_ESPELHO &&
               NTV * OF_TV + NSTREAM * OF_64K(STREAM4K_LARG * STREAM4K_ALT * 3ull / 2) <= OF_TELA, "cabe na memoria do jogo");
#define TAM_CONTROLE 0x40000u
static void preparar_controle(uint8_t *m)
{
    memset(m, 0, 0x10000);
    memcpy(m + O_CODIGO, k_espelho_tv, sizeof k_espelho_tv);
    memcpy(m + O_CODIGO + 0x2000, k_espelho, sizeof k_espelho);
    memcpy(m + O_MEDIDA, k_medida, sizeof k_medida);
    limpar_cache(m, 0x11000);
    __atomic_store_n(&e.mem, m, __ATOMIC_RELEASE);
}

/* The marks alone (256 KiB). A game that lends us its mirror memory (The 7th Guest VR) sends its first 3 pictures within 20 ms,
 * before the images are in place. Without the marks those swaps were lost, and the game waited for them forever: black. */
static pthread_mutex_t s_controle_trava = PTHREAD_MUTEX_INITIALIZER;
static int garantir_controle(void)
{
    if (__atomic_load_n(&e.mem, __ATOMIC_ACQUIRE))
        return 0;
    pthread_mutex_lock(&s_controle_trava);
    int rc = 0;
    if (!e.mem) {
        int64_t onde = 0;
        void *va = NULL;
        rc = r_sceKernelAllocateDirectMemory(0, (int64_t)16 << 30, TAM_CONTROLE, 0x10000, 12, &onde);
        if (rc == 0 && (rc = r_sceKernelMapDirectMemory(&va, TAM_CONTROLE, 0x33, 0, onde, 0x10000)) != 0)
            r_sceKernelReleaseDirectMemory(onde, TAM_CONTROLE);
        if (rc == 0 && va)
            preparar_controle(va);
        else {
            static int dito;
            if (!dito++)
                fan_host_log("espelho: nem %u KiB de controle o sistema deu (0x%08x)", TAM_CONTROLE >> 10, rc);
            rc = -1;
        }
    }
    pthread_mutex_unlock(&s_controle_trava);
    return rc;
}

int esp_apertado(uint64_t mib)
{
    int64_t onde = 0;
    size_t livre = 0;
    if (!r_sceKernelAvailableDirectMemorySize || r_sceKernelAvailableDirectMemorySize(0, (int64_t)16 << 30, 0x10000, &onde, &livre) != 0)
        livre = 0;
    fan_host_log("memoria: o maior pedaco livre no sistema tem %llu MiB", (unsigned long long)(livre >> 20));
    return livre < mib << 20;
}

static uint64_t s_espera_de;         /* 0 = nenhuma oferta a caminho */
static int s_devolver;
void esp_aguardar_oferta(void)
{
    if (garantir_controle() == 0)
        fan_host_log("espelho: controle pronto antes do primeiro quadro");
    __atomic_store_n(&s_espera_de, fan_host_now_us(), __ATOMIC_RELEASE);
}
void esp_oferecer(int da_tela, void *p, size_t n)
{
    oferta_por(da_tela, p, n);
    fan_host_log("memoria: o jogo entregou %llu MiB em %p (%s)", (unsigned long long)(n >> 20), p, da_tela ? "tela" : "espelho da TV");
}
void esp_devolver_memoria(int da_tela)
{
    oferta_por(da_tela, NULL, 0);
    if (__atomic_load_n(&e.do_jogo, __ATOMIC_ACQUIRE) != 1 + da_tela)
        return;
    __atomic_store_n(&s_devolver, 1, __ATOMIC_RELEASE);          /* quem larga e a linha de trabalho */
    for (int i = 0; i < 3000 && __atomic_load_n(&e.do_jogo, __ATOMIC_ACQUIRE); i++)
        r_sceKernelUsleep(1000);
    if (__atomic_load_n(&e.do_jogo, __ATOMIC_ACQUIRE))
        fan_host_log("memoria: nao larguei a do jogo a tempo");
}

#ifdef FAN_MEDIR_CODIFICADOR
/* As imagens na memoria do jogo; o controle (marcas que a GPU do jogo tambem escreve) fica sempre em memoria nossa. */
static int reservar_no_jogo(void)
{
    int feito = 0;
    pthread_mutex_lock(&s_of_trava);
    for (int f = 0; f < OF_FONTES && !feito; f++) {
        if (!s_of[f].p)
            continue;
        const uint64_t ini = (uint64_t)(uintptr_t)s_of[f].p;
        if (chip_memoria_serve(ini, ini + s_of[f].n, 1) != 0) {
            s_of[f].p = NULL;
            continue;
        }
        if (garantir_controle() != 0)
            break;
        for (int g = fan_cabecalho.opcoes & MOD_OP_POUPA ? 0 : chip_permitido() ? 2 : 1; g >= 0 && !feito; g--) {
            const size_t st = g > 1 ? STREAM4K_LARG * STREAM4K_ALT * 3u / 2u : g ? STREAM60_LARG * STREAM60_ALT * 3u / 2u : STREAM_LARG * STREAM_ALT * 3u / 2u;
            void *tv[NTV];
            if (oferta_dividir(s_of[f].p, s_of[f].n, NTV, NSTREAM, st, tv, e.imagem + NTV) != 0)
                continue;
            for (int i = 0; i < NTV; i++)
                e.img1080[i] = e.imagem[i] = tv[i];
            e.cabe60 = g;
            chip_cabe(g);
            __atomic_store_n(&e.do_jogo, 1 + f, __ATOMIC_RELEASE);
            feito = 1;
            fan_host_log("espelho: imagens na memoria do jogo, %p, %llu MiB (nivel %d)", (void *)s_of[f].p, (unsigned long long)(s_of[f].n >> 20), g);
        }
        if (!feito)
            s_of[f].p = NULL;
    }
    pthread_mutex_unlock(&s_of_trava);
    return feito ? 0 : -1;
}
#endif

void esp_reservar(void)
{
    if (e.img1080[0])
        return;
#ifdef FAN_MEDIR_CODIFICADOR
    /* o sistema no fim: primeiro a do jogo, e a que sobrar fica para o chip; com folga, a nossa, como sempre */
    const int aperto = __atomic_load_n(&s_espera_de, __ATOMIC_ACQUIRE) || s_of[OF_DA_TELA].p;
    if (aperto && reservar_no_jogo() == 0)
        return;
    /* o jogo ja perguntou o tamanho do espelho e vai entrega-lo logo depois de ligar o VR */
    const uint64_t de = __atomic_load_n(&s_espera_de, __ATOMIC_ACQUIRE);
    if (de && !e.tentou) {
        static uint64_t vr_de;
        if (!vr_de)
            vr_de = fan_host_now_us();
        if (fan_host_now_us() - vr_de < 3000000)
            return;
    }
    static uint64_t tentou_us;                       /* sem memoria: de novo a cada 1 s, e nao a cada volta */
    if (tentou_us && fan_host_now_us() - tentou_us < 1000000)
        return;
    tentou_us = fan_host_now_us();
#endif
    int64_t onde = 0;
    void *va = NULL;
    /* Primeiro com lugar para a imagem maior (jogo a 60); se o jogo nao tiver, a de sempre. */
#ifdef FAN_MEDIR_CODIFICADOR
    int rc = -1, grande = fan_cabecalho.opcoes & MOD_OP_POUPA ? 0 : chip_permitido() ? 2 : 1;
#else
    int rc = -1, grande = 1;
#endif
    for (; grande >= 0; grande--) {
        const size_t tam = TAM_TUDO_DE(grande);
        va = NULL;
        rc = r_sceKernelAllocateDirectMemory(0, (int64_t)16 << 30, tam, 0x200000, 12 /* WB_ONION */, &onde);
        if (rc == 0 && (rc = r_sceKernelMapDirectMemory(&va, tam, 0x33, 0, onde, 0x200000)) != 0)
            r_sceKernelReleaseDirectMemory(onde, tam);
        if (rc == 0 && va)
            break;
        if (grande && !e.tentou)
            fan_host_log("espelho: sem memoria para a imagem maior (0x%08x); fica %ux%u", rc, grande > 1 ? STREAM60_LARG : STREAM_LARG,
                         grande > 1 ? STREAM60_ALT : STREAM_ALT);
    }
    if (rc != 0 || !va) {
#ifdef FAN_MEDIR_CODIFICADOR
        if (!aperto && reservar_no_jogo() == 0)
            return;
#endif
        if (!e.tentou++)
            fan_host_log("espelho: sem memoria para a TV (0x%08x)", rc);
        return;
    }
    for (int i = 0; i < NTV; i++)
        e.img1080[i] = e.imagem[i] = (uint8_t *)va + (size_t)i * TAM_IMAGEM;                   /* TV */
    const size_t tam_stream = TAM_STREAM_DE(grande);
    for (int i = 0; i < NSTREAM; i++)
        e.imagem[NTV + i] = (uint8_t *)va + (size_t)NTV * TAM_IMAGEM + (size_t)i * tam_stream;  /* streaming */
    uint8_t *m = (uint8_t *)va + (size_t)NTV * TAM_IMAGEM + (size_t)NSTREAM * tam_stream;
    e.cabe60 = grande;
#ifdef FAN_MEDIR_CODIFICADOR
    chip_cabe(grande);
#endif
    pthread_mutex_lock(&s_controle_trava);
    if (!e.mem)
        preparar_controle(m);
    pthread_mutex_unlock(&s_controle_trava);
    fan_host_log("espelho: %u MiB reservados em %p (imagem a 60: %s)", (unsigned)(TAM_TUDO_DE(grande) >> 20), va,
                 grande > 1 ? "ate 3840x2160" : grande ? "3200x1824" : "nao cabe");
}

/* -- a porta da TV do jogo --------------------------------------------------- */
void esp_abriu_tv(int h)
{
    pthread_mutex_lock(&s_trava);
    e.tv = h;
    e.registrado = e.desistiu = e.conjunto = e.proximo = e.nossa = 0;
    e.reg1080 = e.reg4k = 0;
    e.pronta = -1;
    pthread_mutex_unlock(&s_trava);
}

void esp_fechou_tv(int h)
{
    pthread_mutex_lock(&s_trava);
    if (h == e.tv) {
        e.tv = e.pronta = -1;
        e.registrado = 0;
    }
    pthread_mutex_unlock(&s_trava);
}

/* Ha jogos que, ao entrar no VR, fecham a TV e ficam so com a porta do headset. O espelho e o ritmo
 * (os avisos de vblank ja ligados) dependem dela: continua aberta, agora nossa. */
static int s_guardada = -1;
static uint32_t s_enviada;       /* o numero da ultima lista nossa mandada a GPU */
int esp_guardar_tv(int h)
{
    fan_stats st;
    fan_get_stats(&st);
    pthread_mutex_lock(&s_trava);
    const int fica = h >= 0 && h == e.tv && st.vr_mode;
    if (fica) {
        s_guardada = h;
        e.nossa = 1;
    }
    pthread_mutex_unlock(&s_trava);
    return fica;
}

int esp_devolver_tv(void)
{
    pthread_mutex_lock(&s_trava);
    const int h = s_guardada;
    if (h >= 0) {
        s_guardada = -1;
        e.nossa = 0;
    }
    pthread_mutex_unlock(&s_trava);
    return h;
}

void esp_registrou_tv(int conjunto, int inicio, int n)
{
    pthread_mutex_lock(&s_trava);
    if (conjunto >= e.conjunto)
        e.conjunto = conjunto + 1;
    if (inicio + n > e.proximo)
        e.proximo = inicio + n;
    pthread_mutex_unlock(&s_trava);
}

int esp_tv(void) { return __atomic_load_n(&e.tv, __ATOMIC_RELAXED); }

/* Vale tambem para o flip "sem imagem" (indice negativo): se os dois flips forem, o do jogo e o nosso, a
 * fila da TV enche e metade das nossas imagens e recusada (0x80290012, Beat Saber). */
/* As trocas da TV, na ordem em que foram pedidas (as do jogo e as nossas): a saida mostra uma por batida, nessa
 * ordem. No modo hardware o quadro novo vai para a imagem da troca que esta para ir a tela, e nao para a proxima
 * do rodizio: assim ela nao chega a tela com um quadro velho (a fila da saida tinha ~2 trocas, ~17 ms). */
#define NTROCAS 64
static int s_trocas[NTROCAS];
static uint32_t s_ntrocas;
static void anotar_troca(int indice)
{
    const uint32_t n = __atomic_load_n(&s_ntrocas, __ATOMIC_RELAXED);
    s_trocas[n % NTROCAS] = indice;
    __atomic_store_n(&s_ntrocas, n + 1, __ATOMIC_RELEASE);
}

int esp_troca_tv(int indice)
{
    static int ditas;
    if (indice < 0 && ditas < 2) {
        ditas++;
        fan_host_log("espelho: o jogo manda a TV sem imagem (%d)", indice);
    }
    __atomic_store_n(&e.flip_do_jogo_us, fan_host_now_us(), __ATOMIC_RELAXED);
    const int p = __atomic_load_n(&e.pronta, __ATOMIC_ACQUIRE);
    const int r = p < 0 ? indice : p;
    anotar_troca(r);
    return r;
}

/* Medida do atraso da TV: quanto tempo do fim do nosso desenho ate a imagem ir para a tela, e quantas trocas
 * esperam na fila da saida. Le o estado das trocas (contador, imagem na tela, trocas pendentes). */
static uint64_t s_desenhado_us[16];
static uint64_t s_tela_soma, s_fila_soma;
static unsigned s_tela_n, s_fila_n, s_tela_max;
static int s_tela_ult = -1;
static void medir_tela(uint64_t agora)
{
    if (!r_sceVideoOutGetFlipStatus || e.tv < 0)
        return;
    struct { uint64_t n, tempo, tsc; int64_t arg; uint64_t submit, r0; int32_t gc, pendentes, atual; uint32_t r1; uint8_t folga[64]; } fs;
    memset(&fs, 0, sizeof fs);
    if (r_sceVideoOutGetFlipStatus(e.tv, &fs) != 0)
        return;
    s_fila_soma += (uint64_t)(fs.pendentes > 0 ? fs.pendentes : 0);
    s_fila_n++;
    if (fs.atual != s_tela_ult) {
        s_tela_ult = fs.atual;
        if (fs.atual >= 0 && fs.atual < 16 && s_desenhado_us[fs.atual]) {
            const uint64_t d = agora - s_desenhado_us[fs.atual];
            if (d < 1000000) {
                s_tela_soma += d;
                s_tela_n++;
                if (d > s_tela_max) s_tela_max = (unsigned)d;
            }
            s_desenhado_us[fs.atual] = 0;
        }
    }
}

/* O jogo sai do VR e vai soltar a memoria: a TV larga as nossas imagens, o codificador tambem, e so entao ela volta. */
static void largar_memoria(void)
{
    __atomic_store_n(&e.pronta, -1, __ATOMIC_RELEASE);
    if (e.mem && s_enviada) {
        volatile uint32_t *fim = (volatile uint32_t *)(e.mem + O_MARCAS + 4);
        for (int i = 0; i < 1000 && *fim != s_enviada; i++) {
            r_sceKernelUsleep(1000);
            limpar_cache((const void *)fim, 4);
        }
    }
#ifdef FAN_MEDIR_CODIFICADOR
    cod_esquecer();
#endif
    int rc = 0;
    if (e.reg1080 && e.tv >= 0 && r_sceVideoOutUnregisterBuffers) {
        r_sceVideoOutSubmitFlip(e.tv, -1, 1, 0);     /* sem imagem: a porta recusa soltar a que esta na tela */
        for (int i = 0; i < 100; i++) {
            r_sceKernelUsleep(5000);
            if ((rc = r_sceVideoOutUnregisterBuffers(e.tv, e.conj1080)) == 0)
                break;
        }
    }
    fan_host_log("espelho: memoria devolvida ao jogo (TV 0x%08x)", rc);
    for (int i = 0; i < NTV; i++)
        e.img1080[i] = e.imagem[i] = NULL;
    for (int i = 0; i < NSTREAM; i++)
        e.imagem[NTV + i] = NULL;
    e.registrado = e.reg1080 = e.cabe60 = 0;
    __atomic_store_n(&s_devolver, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&e.do_jogo, 0, __ATOMIC_RELEASE);
}

static void soltar_jogo(void);
static int quer_4k(void)
{
    if (!__atomic_load_n(&g_cod_hw, __ATOMIC_RELAXED) || e.sem4k)
        return 0;
    if (e.img4k[0])
        return 1;
    int64_t onde = 0;
    void *va = NULL;
    const size_t tam = (size_t)NTV * TAM_4K;
    int rc = r_sceKernelAllocateDirectMemory(0, (int64_t)16 << 30, tam, 0x200000, 12 /* WB_ONION */, &onde);
    if (rc == 0 && (rc = r_sceKernelMapDirectMemory(&va, tam, 0x33, 0, onde, 0x200000)) != 0)
        r_sceKernelReleaseDirectMemory(onde, tam);
    if (rc != 0 || !va) {
        fan_host_log("espelho: sem memoria para a TV em 4K (0x%08x); fica 1920x1080", rc);
        e.sem4k = 1;
        return 0;
    }
    for (int i = 0; i < NTV; i++)
        e.img4k[i] = (uint8_t *)va + (size_t)i * TAM_4K;
    fan_host_log("espelho: %u MiB para a TV em 4K", (unsigned)(tam >> 20));
    return 1;
}

static int preparar_tv(void)
{
    if (e.registrado)
        return 0;
    if (e.desistiu || !r_sceVideoOutOpen || !r_sceVideoOutRegisterBuffers2 || !r_sceVideoOutSetBufferAttribute2 ||
        !r_sceVideoOutSubmitFlip)
        return -1;
    if (e.tv < 0) {                  /* o jogo nao abriu a TV: abrimos nos */
        const int h = r_sceVideoOutOpen(0xff, 0, 0, NULL);
        fan_host_log("espelho: o jogo nao usa a TV; porta nossa 0x%x", h);
        if (h < 0) {
            e.desistiu = 1;
            return -1;
        }
        esp_abriu_tv(h);
        e.nossa = 1;
    }
de_novo:
    e.em4k = quer_4k();
    for (int i = 0; i < NTV; i++)
        e.imagem[i] = e.em4k ? e.img4k[i] : e.img1080[i];
    e.tl = e.em4k ? 2 * LARG : LARG;
    e.ta = e.em4k ? 2 * ALT : ALT;
    /* Trocar de tamanho nao desfaz o registro (a porta recusa enquanto a imagem esta na tela, 0x80290009):
     * cada tamanho tem as suas tres vagas e fica registrado; a troca so muda qual conjunto vai para a tela. */
    if (e.em4k ? e.reg4k : e.reg1080) {
        e.base = e.em4k ? 16 - 2 * NTV : 16 - NTV;
        e.registrado = 1;
        fan_host_log("espelho: TV %ux%u (ja registrada)", e.tl, e.ta);
        return 0;
    }
    struct { void *dados, *r[3]; } b[NTV];
    uint8_t attr[80];
    memset(b, 0, sizeof b);
    memset(attr, 0, sizeof attr);
    for (int i = 0; i < NTV; i++)
        b[i].dados = e.imagem[i];
    r_sceVideoOutSetBufferAttribute2(attr, 0x8000000000000000ull, 0, e.tl, e.ta, 0, 0, 0);
    /* as nossas ficam no fim da tabela de 16, longe das do jogo */
    const int inicio = e.em4k ? 16 - 2 * NTV : 16 - NTV, conjunto = e.conjunto;
    if (e.proximo > inicio) {
        fan_host_log("espelho: o jogo ja usa %d imagens de TV, nao sobra lugar", e.proximo);
        if (e.em4k) { e.sem4k = 1; goto de_novo; }
        e.desistiu = 1;
        return -1;
    }
    const int rc = r_sceVideoOutRegisterBuffers2(e.tv, conjunto, inicio, b, NTV, attr, 0, NULL);
    fan_host_log("espelho: imagens %d a %d na porta 0x%x, conjunto %d -> 0x%08x", inicio, inicio + NTV - 1, e.tv,
                 conjunto, rc);
    if (rc < 0) {
        if (e.em4k) { e.sem4k = 1; goto de_novo; }   /* 4K recusado: segue em 1080 */
        e.desistiu = 1;
        return -1;
    }
    if (conjunto >= e.conjunto)
        e.conjunto = conjunto + 1;
    if (e.em4k) e.reg4k = 1; else { e.reg1080 = 1; e.conj1080 = conjunto; }
    e.base = inicio;
    e.registrado = 1;
    fan_host_log("espelho: TV %ux%u%s", e.tl, e.ta, e.em4k ? " (modo hardware)" : "");
    if (r_sceVideoOutGetResolutionStatus) {   /* a saida de verdade (a captura pega dela) */
        struct { uint32_t lf, af, lp, ap; uint64_t hz; float pol; uint32_t r[4]; } st = {0};
        const int rs = r_sceVideoOutGetResolutionStatus(e.tv, &st);
        fan_host_log("espelho: saida %ux%u ritmo 0x%x (0x%08x)", st.lf, st.af, (unsigned)st.hz, rs);
    }
#ifdef FAN_TV120
    /* Teste: a saida da TV a 119,88 Hz, para a captura por hardware passar de 60. O modo 15 e o
     * "taxa alta" do PS5VR (eng_agc_runtime.c) e do VIVR (ps5vk_wsi.c); 1 volta ao padrao. */
    if (r_sceVideoOutConfigureOutput) {
        struct { uint32_t lf, af, lp, ap; uint64_t hz; float pol; uint32_t r[4]; } antes = {0}, depois = {0};
        if (r_sceVideoOutGetResolutionStatus) r_sceVideoOutGetResolutionStatus(e.tv, &antes);
        const int c = r_sceVideoOutConfigureOutput(e.tv, 15, NULL, NULL, 0);
        if (r_sceVideoOutGetResolutionStatus) r_sceVideoOutGetResolutionStatus(e.tv, &depois);
        fan_host_log("espelho: TV a 120 Hz -> 0x%08x; saida %ux%u ritmo 0x%x -> %ux%u ritmo 0x%x", c, antes.lf, antes.af,
                     (unsigned)antes.hz, depois.lf, depois.af, (unsigned)depois.hz);
        e.tv120 = c == 0;
    }
#endif
    return 0;
}

/* -- a lista da GPU ----------------------------------------------------------- */
static uint32_t *regs(uint32_t *a, uint32_t reg, uint32_t n, const uint32_t *v)
{
    *a++ = 0xc0007600u | n << 16;    /* SET_SH_REG */
    *a++ = (reg - 0xb000u) / 4u;
    memcpy(a, v, n * 4u);
    return a + n;
}

/* RELEASE_MEM: tudo antes termina, caches para a memoria, e so entao `valor` */
static uint32_t *marca(uint32_t *a, uint64_t onde, uint32_t valor)
{
    const uint32_t p[8] = {0xc0064900u, 0x30cu << 12 | 5u << 8 | 20u, 1u << 29, (uint32_t)onde,
                           (uint32_t)(onde >> 32), valor, 0, 0};
    memcpy(a, p, sizeof p);
    return a + 8;
}

/* DMA_DATA pelo cache da GPU: copia uma curva do jogo para a nossa memoria */
static uint32_t *copiar(uint32_t *a, uint64_t de, uint64_t para, uint32_t bytes)
{
    const uint32_t p[7] = {0xc0055000u, 1u << 31 | 3u << 29 | 3u << 20, (uint32_t)de, (uint32_t)(de >> 32),
                           (uint32_t)para, (uint32_t)(para >> 32), bytes};
    memcpy(a, p, sizeof p);
    return a + 7;
}

/* As curvas chegam como texturas de uma linha, 32 bits flutuante (Ghost VR, psvr2.c e warp.h). */
static int curva_vale(const uint32_t t[8]) { return t[0] && (t[1] >> 20 & 0x1ffu) == 22 && t[3] >> 28 == 8; }
static uint32_t curva_n(const uint32_t t[8]) { return ((t[1] >> 30) | (t[2] & 0xfffu) << 2) + 1; }

static int s_copia_para = -1;   /* modo hardware: na mesma lista, copia a imagem desenhada para essa outra da TV */
/* Modo software: >= 0 = a imagem da TV que e desenhada na mesma lista do streaming (tabela 2). Em duas listas a leitura
 * entrava duas vezes na fila da GPU, atras das listas do jogo: 9,5 ms o streaming + 7 ms a TV de 1080p (Synapse),
 * e a imagem so voltava ao jogo depois das duas. No modo hardware a TV em 4K inteira leva 7 ms. */
static int s_tv_junto = -1;
static uint32_t montar(uint32_t *l, uint64_t mem, uint32_t valor, uint32_t c[4][8], int copia, int stream, unsigned sl, unsigned sa)
{
    const uint64_t cod = mem + O_CODIGO + (stream ? 0x2000 : 0), tab = mem + O_TABELA, m = mem + O_MARCAS;
    uint32_t *a = marca(l, m, valor);
    const uint32_t espera[7] = {0xc0053c00u, 3u | 1u << 4, (uint32_t)m, (uint32_t)(m >> 32), valor, 0xffffffffu, 4};
    memcpy(a, espera, sizeof espera);
    a += 7;
    /* ACQUIRE_MEM: a tabela mudou; GLK, GLV e GL1 leem de novo */
    const uint32_t inval[8] = {0xc0065800u, 0, 0xffffffffu, 0xffffffu, 0, 0, 10, 7u << 7};
    memcpy(a, inval, sizeof inval);
    a += 8;
    const uint32_t zero[4] = {0}, todos[2] = {~0u, ~0u}, grupo[3] = {8, 8, 1};
    const uint32_t pgm[2] = {(uint32_t)(cod >> 8), (uint32_t)(cod >> 40)};
    /* o programa le a tabela em s2:s3, o grupo em s4 e s5 e o pixel em v0 e v1 */
    const uint32_t rsrc[2] = {stream ? ESP_RSRC1 : TV_RSRC1, 4u << 1 | 1u << 7 | 1u << 8 | 1u << 11};
    const uint32_t usu[4] = {0, 0, (uint32_t)tab, (uint32_t)(tab >> 32)};
    const uint32_t r3 = stream ? ESP_RSRC3 : TV_RSRC3;
    a = regs(a, 0xb810, 3, zero);    /* START */
    a = regs(a, 0xb81c, 3, grupo);   /* NUM_THREAD */
    a = regs(a, 0xb830, 2, pgm);
    a = regs(a, 0xb848, 2, rsrc);
    a = regs(a, 0xb854, 1, zero);    /* RESOURCE_LIMITS */
    a = regs(a, 0xb8a0, 1, &r3);
    a = regs(a, 0xb900, 4, usu);
    a = regs(a, 0xb858, 2, todos);   /* DESTINATION_EN_SE0/1 */
    a = regs(a, 0xb864, 2, zero);    /* _SE2/3 */
    a = regs(a, 0xb890, 4, zero);    /* USER_ACCUM */
    const uint32_t disp[7] = {0xc0031500u, ((stream ? sl : e.tl) + 7) / 8, ((stream ? sa : e.ta) + 7) / 8, 1, 0x1u | 0x40u | 0x8000u /* wave32 */,
                              0xc0004600u, 0x407u /* CS_PARTIAL_FLUSH */};
    memcpy(a, disp, sizeof disp);
    a += 7;
    if (!stream && s_copia_para >= 0) {   /* segunda passada na mesma lista: a tabela 2 copia a imagem para outra */
        const uint64_t tab2 = tab + 0x400;
        memcpy(a, inval, sizeof inval);   /* a imagem recem-escrita e lida de novo: caches limpos */
        a += 8;
        const uint32_t usu2[4] = {0, 0, (uint32_t)tab2, (uint32_t)(tab2 >> 32)};
        a = regs(a, 0xb900, 4, usu2);
        memcpy(a, disp, sizeof disp);
        a += 7;
    }
    if (stream && s_tv_junto >= 0) {      /* a TV logo depois do streaming: o programa da TV, a tabela 2, o tamanho da TV */
        const uint64_t cod_tv = mem + O_CODIGO, tab2 = tab + 0x400;
        const uint32_t pgm_tv[2] = {(uint32_t)(cod_tv >> 8), (uint32_t)(cod_tv >> 40)};
        const uint32_t rsrc_tv[2] = {TV_RSRC1, rsrc[1]}, r3_tv = TV_RSRC3;
        const uint32_t usu2[4] = {0, 0, (uint32_t)tab2, (uint32_t)(tab2 >> 32)};
        const uint32_t disp_tv[7] = {0xc0031500u, (e.tl + 7) / 8, (e.ta + 7) / 8, 1, disp[4], disp[5], disp[6]};
        memcpy(a, inval, sizeof inval);
        a += 8;
        a = regs(a, 0xb810, 3, zero);
        a = regs(a, 0xb81c, 3, grupo);
        a = regs(a, 0xb830, 2, pgm_tv);
        a = regs(a, 0xb848, 2, rsrc_tv);
        a = regs(a, 0xb854, 1, zero);
        a = regs(a, 0xb8a0, 1, &r3_tv);
        a = regs(a, 0xb900, 4, usu2);
        a = regs(a, 0xb858, 2, todos);
        a = regs(a, 0xb864, 2, zero);
        a = regs(a, 0xb890, 4, zero);
        memcpy(a, disp_tv, sizeof disp_tv);
        a += 7;
    }
    for (int k = 0; copia && k < 4; k++)
        if (curva_vale(c[k]))
            a = copiar(a, (uint64_t)c[k][0] << 8 | (uint64_t)(c[k][1] & 0xffu) << 40, mem + O_COPIA + (unsigned)k * 0x4000u,
                       curva_n(c[k]) > 4096 ? 0x4000u : curva_n(c[k]) * 4);
    a = marca(a, m + 4, valor);
    return (uint32_t)(a - l);
}

/* A ficha de uma imagem nossa: RGBA8 em blocos de 64 KiB (SW_64KB_R_X), como a das telas do PS5VR. */
static void ficha_tv(uint32_t t[8], uint64_t va, unsigned largura, unsigned altura)
{
    memset(t, 0, 32);
    t[0] = (uint32_t)(va >> 8);
    t[1] = (uint32_t)(va >> 40) | 56u << 20 | ((largura - 1) & 3u) << 30;
    t[2] = (largura - 1) >> 2 | (altura - 1) << 14;
    t[3] = 4u | 5u << 3 | 6u << 6 | 7u << 9 | 27u << 20 | 9u << 28;
    t[5] = 7u << 20;
}

static uint32_t casas(unsigned c)    /* branca, preta, 8 bits do maior ao menor, paridade, branca */
{
    uint32_t m = 1u | 1u << 11 | (uint32_t)__builtin_parity(c & 255u) << 10;
    for (int i = 0; i < 8; i++)
        m |= (c >> (7 - i) & 1u) << (2 + i);
    return m;
}

/* Um eixo de um olho: pede os lados la..lb (tangentes), o jogo desenhou ga..gb. */
static void eixo(float *o, float la, float lb, float ga, float gb, float k)
{
    const float soma = la + lb;
    o[0] = la / soma;
    o[1] = ga / (ga + gb);
    o[2] = soma / (ga + gb);
    o[3] = k * soma / la;
    o[4] = k * soma / lb;
}

/* So o que o Quest mostra, com mais pontos no centro. Deixa em q o que foi mandado. */
static int enquadrar(uint32_t *tab, fan_quadro *q)
{
    cab_visao v;
    cab_ver_visao(&v);
    const float um_k = 1 + v.centro;
    memcpy(tab + 30, &um_k, 4);
    float dito[2][4];
    memcpy(dito, q->tan, sizeof dito);
    for (int o = 0; o < 2; o++) {
        /* o mesmo que fan_sceHmd2GetFieldOfViewWithoutHandle diz ao jogo (src/fantasma.c) */
        float k[4];
        fan_campo(k);
        const float padrao[4] = {o ? k[1] : k[0], o ? k[0] : k[1], k[2], k[3]};
        const float *g = q->tan[o];
        float l[4], x[10];
        for (int i = 0; i < 4; i++)
            if (!(g[i] > 0.1f && g[i] < 10.0f)) {      /* o jogo nao disse de onde desenhou */
                g = padrao;
                break;
            }
        for (int i = 0; i < 4; i++) {
            const float quer = v.tan[o && i < 2 ? 1 - i : i];
            /* A tela plana vai desenhada dentro do mesmo campo do VR, com preto em volta: o app do Quest usa sempre o
             * ultimo campo que ouviu, e o video chega depois dele; na troca entre tela plana e VR a imagem de uma era
             * esticada no tamanho da outra (o carregamento do HITMAN enchia a vista, com o icone fora dela). */
            const float ate = q->plana ? padrao[i] : g[i];
            l[i] = quer < ate ? quer : ate;
        }
        eixo(x, l[0], l[1], g[0], g[1], v.centro);
        eixo(x + 5, l[2], l[3], g[2], g[3], v.centro);
        memcpy(tab + 32 + 10 * o, x, sizeof x);
        memcpy(tab + 52 + 4 * o, q->recorte[o], 16);
        memcpy(q->tan[o], l, sizeof l);
    }
    q->formato = (uint8_t)(1 + (int)(v.centro * 100 + 0.5f));
    {   /* diagnostico: o campo que o jogo diz ter desenhado e o que mandamos ao Quest */
        static unsigned vez;
        if (vez++ % 900 == 0)
            fan_host_log("campo: jogo olho0 %.3f %.3f %.3f %.3f olho1 %.3f %.3f %.3f %.3f; Quest %.3f %.3f %.3f %.3f; pose %.3f %.3f %.3f; recorte %.3f %.3f %.3f %.3f",
                         (double)dito[0][0], (double)dito[0][1], (double)dito[0][2], (double)dito[0][3],
                         (double)dito[1][0], (double)dito[1][1], (double)dito[1][2], (double)dito[1][3],
                         (double)v.tan[0], (double)v.tan[1], (double)v.tan[2], (double)v.tan[3],
                         (double)q->pos[0], (double)q->pos[1], (double)q->pos[2],
                         (double)q->recorte[0][0], (double)q->recorte[0][1], (double)q->recorte[0][2], (double)q->recorte[0][3]);
    }
    return (int)v.curva;
}

/* O jogo pode gravar a imagem deformada e entregar as curvas que o headset usa para desfazer.
 * modo 0: as do jogo; 1: nenhuma; 2: a nossa medida. */
static void curvas(uint32_t *tab, uint32_t c[4][8], int modo)
{
    static int antes = -1, ditos;
    tab[60] = 0;
    for (int k = 0; modo == 0 && k < 4; k++)
        if (curva_vale(c[k])) {
            memcpy(tab + 64 + 8 * k, c[k], 32);
            tab[60] |= 1u << k;
        }
    if (modo == 2) {
        const uint64_t va = (uint64_t)(uintptr_t)e.mem + O_MEDIDA;
        const uint32_t t[8] = {(uint32_t)(va >> 8), (uint32_t)(va >> 40) | 22u << 20 | (63u & 3u) << 30, 63u >> 2,
                               4u | 8u << 28, 0, 7u << 20, 0, 0};
        memcpy(tab + 64 + 8 * 2, t, 32);
        tab[60] = 1u << 2;
    }
    const int agora = modo << 4 | (int)tab[60];
    if (agora != antes && ditos++ < 12)
        fan_host_log("espelho: curva modo %d, eixos 0x%x", modo, tab[60]);
    antes = agora;
}

static void contar_curvas(uint32_t c[4][8], int falar)
{
    static int seguidas;
    float meio[4] = {0.5f, 0.5f, 0.5f, 0.5f};
    for (int k = 0; k < 4; k++) {
        if (!curva_vale(c[k]))
            continue;
        const float *v = (const float *)(e.mem + O_COPIA + (unsigned)k * 0x4000u);
        const uint32_t n = curva_n(c[k]) > 4096 ? 4096 : curva_n(c[k]);
        int x[9];
        limpar_cache(v, n * 4);
        meio[k] = v[(n - 1) / 2];
        if (!falar)
            continue;
        for (uint32_t i = 0; i < 9; i++) {
            const float f = v[i * (n - 1) / 8];
            x[i] = f > -9 && f < 9 ? (int)(f * 10000) : -99999;
        }
        fan_host_log("espelho: curva olho %d eixo %d, %u pontos: %d %d %d %d %d %d %d %d %d", k / 2, k % 2, curva_n(c[k]),
                     x[0], x[1], x[2], x[3], x[4], x[5], x[6], x[7], x[8]);
    }
    if (canto_olhar(&seguidas, meio))             /* so aviso no registro: algo do que respondemos levou o jogo a isso */
        fan_host_log("espelho: ATENCAO, a parte nitida esta presa num canto (%d %d %d %d)", (int)(meio[0] * 10000), (int)(meio[1] * 10000),
                     (int)(meio[2] * 10000), (int)(meio[3] * 10000));
}

/* A camada de cima do quadro que vai ser desenhado (copiada junto com os olhos). */
static uint32_t s_cima[2][8], s_cima_c[4][8];
static int s_tem_cima;
static uint32_t s_aviso[8];
static int s_tem_aviso;

static int s_dividir;    /* modo hardware: 1 = dois quadros por imagem da TV (jogo acima de 60); 0 = um, na altura toda */
static int s_ant = -1;   /* lousa: de qual imagem da TV vem a metade de baixo (-1 = a ultima desenhada) */
static int s_copiar = -1;   /* >= 0: em vez de desenhar, copia inteira essa imagem da TV (o mesmo quadro) */
static int desenhar(int k, uint32_t t[2][8], uint32_t c[4][8], fan_quadro *q, unsigned sl, unsigned sa)
{
    static uint32_t valor, vez;
    const int falar = vez % 1800 < 3;                  /* no log: tres seguidas, o jogo reveza as imagens */
    const int copia = falar || vez % 60 == 0;          /* uma vez por segundo: a parte nitida esta no meio? */
    vez++;
    uint32_t *tab = (uint32_t *)(e.mem + O_TABELA);
    int linear = 0;
    for (int o = 0; o < 2; o++) {
        const uint32_t f = t[o][1] >> 20 & 0x1ffu;
        linear |= f == 71 || f == 36;                  /* 16 bits flutuante, 11_11_10 flutuante */
        if (f == 0x82)                                 /* 8_8_8_8_SRGB: le como esta gravado */
            t[o][1] = (t[o][1] & ~(0x1ffu << 20)) | 56u << 20;
        memcpy(tab + 8 * o, t[o], 32);
    }
    /* A camada de cima (espelho.ll e espelho_tv.ll): 128 se ha; 132 + 8 * olho: A x, A y, B x, B y, a x, a y, b x, b y;
     * 152 e 160 os T# dos olhos. Cada camada tem o seu campo de visao: o ponto m (0..1 no campo do mundo) cai em
     * a + b*m no campo da de cima (fora de 0..1, nada dela ali) e em A + B*m na textura dela.
     * Gravada em sRGB e o mundo lido como esta gravado: le a de cima do mesmo jeito; mundo linear: a GPU converte. */
    tab[129] = fan_ao_vivo & 1;   /* 1 = diagnostico (espelho.ll): olho esquerdo so o mundo, direito so a camada de cima */
    tab[128] = 0;
    tab[130] = 0;
    tab[131] = s_tem_cima && q->painel ? (uint32_t)q->painel - 1u : 0;   /* a transparencia do painel plano */
    for (int k = 0; s_tem_cima && k < 4; k++)       /* as curvas da de cima: 176 + 8 * (olho * 2 + eixo) */
        if (curva_vale(s_cima_c[k])) {
            memcpy(tab + 176 + 8 * k, s_cima_c[k], 32);
            tab[130] |= 1u << k;
        }
    {
        static int antes = -1, ditos;
        if ((int)tab[130] != antes && ditos++ < 10)
            fan_host_log("espelho: camada de cima %s, curvas 0x%x", s_tem_cima ? "sim" : "nao", tab[130]);
        antes = (int)tab[130];
    }
    if (s_tem_cima)
        for (int o = 0; o < 2; o++) {
            const float *g = q->tan[o], *c = q->tan2[o], *r = q->recorte2[o];
            float m[8];
            int ok = 1;
            for (int i = 0; i < 4; i++)   /* o painel plano pode estar todo de um lado do centro: so a largura conta */
                ok &= g[i] > 0.01f && g[i] < 20.0f && c[i] < 20.0f && (q->painel ? c[i] > -20.0f : c[i] > 0.01f);
            ok &= c[0] + c[1] > 0.001f && c[2] + c[3] > 0.001f;
            if (!ok)
                break;
            for (int ei = 0; ei < 2; ei++) {     /* eixo: x (esquerda, direita), y (cima, baixo) */
                const float gl = g[2 * ei], gr = g[2 * ei + 1], cl = c[2 * ei], cr = c[2 * ei + 1];
                const float b = (gl + gr) / (cl + cr), a = (cl - gl) / (cl + cr);
                m[4 + ei] = a;
                m[6 + ei] = b;
                m[0 + ei] = r[ei];
                m[2 + ei] = r[2 + ei];
            }
            uint32_t w[8];
            memcpy(w, s_cima[o], 32);
            if ((w[1] >> 20 & 0x1ffu) == 0x82 && !linear)
                w[1] = (w[1] & ~(0x1ffu << 20)) | 56u << 20;
            memcpy(tab + 152 + 8 * o, w, 32);
            memcpy(tab + 132 + 8 * o, m, 32);
            tab[128] = o == 1;
        }
    /* O painel por cima de tudo (espelho.ll): 208 a ficha; 216 + 8 * olho: recorte x, y, l, a e a, b do lugar; 232 modo */
    tab[232] = 0;
    if (s_tem_aviso && q->aviso) {
        int ok = 1;
        for (int o = 0; o < 2; o++) {
            const float *g = q->tan[o], *c3 = q->tan3[o], *r = q->recorte3[o];
            const float lx = c3[0] + c3[1], ly = c3[2] + c3[3];
            ok &= lx > 0.001f && ly > 0.001f && lx < 40.0f && ly < 40.0f;
            for (int i = 0; i < 4; i++)
                ok &= g[i] > 0.01f && g[i] < 20.0f;
            if (!ok)
                break;
            const float m[8] = {r[0], r[1], r[2], r[3], (c3[0] - g[0]) / lx, (c3[2] - g[2]) / ly, (g[0] + g[1]) / lx, (g[2] + g[3]) / ly};
            memcpy(tab + 216 + 8 * o, m, sizeof m);
        }
        uint32_t w[8];
        memcpy(w, s_aviso, 32);
        if ((w[1] >> 20 & 0x1ffu) == 0x82 && !linear)
            w[1] = (w[1] & ~(0x1ffu << 20)) | 56u << 20;
        memcpy(tab + 208, w, 32);
        tab[232] = ok ? q->aviso : 0;
    }
    ficha_tv(tab + 16, (uint64_t)(uintptr_t)e.imagem[k], k >= NTV ? sl : e.tl, k >= NTV ? sa : e.ta);
    {   /* o tamanho da TV (espelho_tv.ll): faixa, olho, casa e meia altura (lousa) */
        const unsigned x = e.tl / LARG;
        tab[113] = 60u * x;
        tab[114] = 960u * x;
        tab[115] = e.ta - 60u * x;
        tab[116] = 60u * x;
        tab[117] = e.ta / 2u;
    }
    tab[24] = q->plana ? 6u | 6u << 3 | 6u << 6        /* tela plana: fora dela, preto */
                       : 2u | 2u << 3 | 2u << 6;       /* prende na borda */
    tab[25] = 0x00fff000u;
    tab[26] = 0x09500000u;                             /* bilinear */
    tab[27] = 0;
    tab[28] = casas((unsigned)(q->quadro & 255));
    tab[29] = (uint32_t)linear;
    tab[112] = 0;                                      /* lousa dividida (espelho_tv): no modo hardware */
#ifndef FAN_LOUSA2
    if (__atomic_load_n(&g_cod_hw, __ATOMIC_RELAXED))
#endif
    {   /* em cima o quadro atual, embaixo a metade de cima da imagem anterior da TV */
        /* a imagem anterior: a escolhida pela linha de trabalho (s_ant), ou a ultima desenhada */
        static int ult_tv = -1;
        if (k < NTV) {
            const int ant = s_ant >= 0 ? s_ant : ult_tv;
            if (s_copiar >= 0 && s_copiar != k) {
                ficha_tv(tab + 120, (uint64_t)(uintptr_t)e.imagem[s_copiar], e.tl, e.ta);
                tab[112] = 2;
            } else if (s_dividir && ant >= 0 && ant != k) {
                ficha_tv(tab + 120, (uint64_t)(uintptr_t)e.imagem[ant], e.tl, e.ta);
                tab[112] = 1;
            }
            if (s_copiar < 0)
                ult_tv = k;
        }
    }
    {   /* onde o shader do streaming grava o YUV */
        const uint64_t yuv = (uint64_t)(uintptr_t)e.imagem[k];
        tab[96] = (uint32_t)yuv;
        tab[97] = (uint32_t)(yuv >> 32);
        /* o tamanho da imagem do streaming (espelho.ll): faixa = 5% da altura, cada olho = meia largura x o resto */
        const uint32_t faixa = (sa * 5u + 50u) / 100u;
        tab[98] = sl;
        tab[99] = sa;
        tab[100] = faixa;
        tab[101] = sl / 2u;
        tab[102] = sa - faixa;
        tab[103] = sl / 2u;
        tab[104] = sl * sa;
        tab[105] = sl * sa + (sl / 2u) * (sa / 2u);
    }
    curvas(tab, c, enquadrar(tab, q));
    valor = valor == 0xffffffffu ? 1 : valor + 1;
    uint32_t *l = (uint32_t *)(e.mem + O_LISTA);
    if (k < NTV && s_copia_para >= 0 && s_copia_para < NTV && s_copia_para != k) {
        uint32_t *tab2 = tab + 0x100;                  /* O_TABELA + 0x400 */
        memcpy(tab2, tab, 240 * 4);
        ficha_tv(tab2 + 16, (uint64_t)(uintptr_t)e.imagem[s_copia_para], e.tl, e.ta);
        ficha_tv(tab2 + 120, (uint64_t)(uintptr_t)e.imagem[k], e.tl, e.ta);
        tab2[112] = 2;
        limpar_cache(tab2, 240 * 4);
    } else
        s_copia_para = -1;
    if (k >= NTV && s_tv_junto >= 0 && s_tv_junto < NTV) {   /* a TV na mesma lista: a mesma tabela, gravando na imagem da TV */
        uint32_t *tab2 = tab + 0x100;
        memcpy(tab2, tab, 240 * 4);
        ficha_tv(tab2 + 16, (uint64_t)(uintptr_t)e.imagem[s_tv_junto], e.tl, e.ta);
        tab2[112] = 0;
        limpar_cache(tab2, 240 * 4);
    } else
        s_tv_junto = -1;
    const uint32_t n = montar(l, (uint64_t)(uintptr_t)e.mem, valor, c, copia, k >= NTV, sl, sa);
    limpar_cache(tab, 240 * 4);
    limpar_cache(l, n * 4);
    struct { void *palavras; uint32_t n; uint8_t marca, r[3]; } envio = {l, n, 0, {0}};
    const int rc = r_sceAgcDriverSubmitDcb(&envio);
    if (rc != 0) {
        static int disse;
        if (!disse++)
            fan_host_log("espelho: SubmitDcb -> 0x%08x", rc);
        return -1;
    }
    s_enviada = valor;
    volatile uint32_t *fim = (volatile uint32_t *)(e.mem + O_MARCAS + 4);
    int soltou = 0;
    for (const uint64_t de = fan_host_now_us(); *fim != valor;) {
        const uint64_t passou = fan_host_now_us() - de;
        if (passou > ESPERA_US)
            return -2;
        /* O nosso desenho vai na mesma fila da GPU que as listas do jogo. Se uma lista do jogo esta la na frente
         * esperando justamente esta leitura (a espera da imagem), ninguem anda: o jogo espera a leitura e a leitura
         * espera o jogo. Aconteceu na largada do Synapse: 100 ms, e o espelho se desligava para sempre.
         * Passados 50 ms devolvemos as imagens ao jogo e seguimos esperando a nossa vez. */
        if (!soltou && passou > ESPERA_US / 2) {
            soltou = 1;
            soltar_jogo();
        }
        r_sceKernelUsleep(100);
        limpar_cache((const void *)fim, 4);
    }
    if (copia)
        contar_curvas(c, falar);
    return 0;
}

/* -- o jogo entrega um quadro ------------------------------------------------- */
void esp_registrar(int inicio, void *const *imagens, int n)
{
    pthread_mutex_lock(&s_trava);
    for (int i = 0; i < n && inicio + i < 16; i++)
        if (inicio + i >= 0) {
            /* {dados, 3 reservados}; dados = {camadas, quantas}. Copia ja: o Unity deixa isso na pilha. */
            const struct { const uint32_t *camada; uint32_t n; } *d = imagens[4 * i];
            e.olhos[inicio + i].n = 0;
            if (!d || !d->camada || !d->n)
                continue;
            /* a do mundo e a primeira de tipo 0x10; uma segunda de tipo 0x10 vai por cima dela (o Horizon Call of the
             * Mountain poe o menu nela, com o mundo preto atras). Vale para qualquer jogo. */
            uint32_t k = d->n, k2 = d->n;
            for (uint32_t j = 0; j < d->n && j < 8; j++)
                if ((d->camada[j * 0x130 / 4] & 0xff) == 0x10) {
                    if (k == d->n)
                        k = j;
                    else if (k2 == d->n)
                        k2 = j;
                }
            {
                static int ditas;
                for (uint32_t j = 0; d->n > 1 && j < d->n && j < 4 && ditas < 8; j++, ditas++) {
                    const uint32_t *cj = d->camada + j * 0x130 / 4;
                    fan_host_log("espelho: camada %u: tipo 0x%x, olhos %08x %08x / %08x %08x", j, cj[0], cj[1], cj[2], cj[9], cj[10]);
                }
            }
            static int ditos;
            if (ditos++ < 12)
                fan_host_log("espelho: imagem %d registrada, %u camadas, a do mundo e a %d, tipo 0x%x (segunda 0x%x)", inicio + i, d->n,
                             k < d->n && k < 8 ? (int)k : -1, d->camada[0], d->n > 1 ? d->camada[0x130 / 4] : 0u);
            e.olhos[inicio + i].plana = 0;
            if (k >= d->n || k >= 8) {
                /* Only a flat picture (After the Fall, at its first screen). Its pictures were not counted at all, and the
                 * game waited for ever for the third one to reach the screen. */
                if ((d->camada[0] & 0xff) != 0x12)
                    continue;
                k = 0;
                e.olhos[inicio + i].plana = 1;
                static int dita;
                if (dita++ < 2)
                    fan_host_log("espelho: tela plana registrada: %08x %08x %08x %08x %08x %08x %08x %08x / %08x %08x", d->camada[1], d->camada[2], d->camada[3],
                                 d->camada[4], d->camada[5], d->camada[6], d->camada[7], d->camada[8], d->camada[9], d->camada[10]);
            }
            memcpy(e.olhos[inicio + i].c, d->camada + k * 0x130 / 4, 0x130);
            (void)k2;
            e.olhos[inicio + i].ncam = d->n < 4 ? d->n : 4;
            for (uint32_t j = 0; j < e.olhos[inicio + i].ncam; j++)
                memcpy(e.olhos[inicio + i].cam[j], d->camada + j * 0x130 / 4, 0x130);
            e.olhos[inicio + i].n = d->n;
        }
    pthread_mutex_unlock(&s_trava);
}

static unsigned s_diag_pretos[2][2], s_diag_gpu, s_diag_troca_param, s_diag_quadro_arg;   /* diagnostico do pisca */
/* Cada troca que o jogo entregou, na ordem (a de numero n fica em n % NHIST): o estado das trocas anda uma de cada vez. */
#define NHIST 64
static struct { int64_t arg; int img; } s_hist[NHIST];
static uint32_t s_mostrada, s_vista, s_seguradas, s_sem_ler;
static int s_usa_vista;
static uint64_t s_andou_us;
void esp_quadro(int imagem, int64_t arg)
{
    fan_quadro q;
    fan_ultimo_quadro(&q);
    pthread_mutex_lock(&s_trava);
    if (imagem >= 0 && imagem < 16 && e.olhos[imagem].n) {
        const uint32_t *camada = e.olhos[imagem].c;
        static int disse;
        if (!disse++) {
            for (int o = 0; o < 2; o++) {
                const uint32_t *t = camada + 1 + 8 * o;
                fan_host_log("espelho: olho %d: %08x %08x %08x %08x %08x %08x %08x %08x recorte %.3f %.3f %.3f %.3f", o,
                             t[0], t[1], t[2], t[3], t[4], t[5], t[6], t[7], (double)q.recorte[o][0],
                             (double)q.recorte[o][1], (double)q.recorte[o][2], (double)q.recorte[o][3]);
            }
            fan_host_log("espelho: %u camadas, tipo 0x%x", e.olhos[imagem].n, camada[0]);
        }
        memcpy(e.t, camada + 1, sizeof e.t);
        /* A de cima so quando o jogo a manda neste quadro: fora disso a textura dela guarda o que sobrou (um
         * escurecimento preto cobria tudo). Cada camada do quadro diz qual registrada usa. */
        const unsigned nc = e.olhos[imagem].ncam;
        e.tem_cima = q.num_cima < nc && q.num_cima != q.num_mundo;
        memset(e.cima_c, 0, sizeof e.cima_c);
        if (e.tem_cima) {
            const uint32_t *cc = e.olhos[imagem].cam[q.num_cima];
            memcpy(e.cima, cc + 1, sizeof e.cima);
            if (q.painel)                           /* o painel plano tem uma textura so: a mesma nos dois olhos */
                memcpy(e.cima[1], cc + 1, sizeof e.cima[1]);
            else if (cc[17] & 0xff)                 /* a de cima tambem pode vir deformada, com curvas suas */
                for (int k = 0; k < 4; k++)
                    memcpy(e.cima_c[k], cc + 18 + 24 * (k / 2) + 8 * (k % 2), 32);
        }
        e.tem_aviso = q.aviso && q.num_aviso < nc;
        if (e.tem_aviso)
            memcpy(e.aviso, e.olhos[imagem].cam[q.num_aviso] + 1, sizeof e.aviso);
        if (q.num_mundo < nc)
            memcpy(e.t, e.olhos[imagem].cam[q.num_mundo] + 1, sizeof e.t);
        memset(e.c, 0, sizeof e.c);
        if (camada[17] & 0xff)                      /* +0x44: ha curvas, em +0x48 e +0xa8 (largura, altura) */
            for (int k = 0; k < 4; k++)
                memcpy(e.c[k], camada + 18 + 24 * (k / 2) + 8 * (k % 2), 32);
        if (q.plana) {                              /* tela plana: a mesma textura nos dois olhos, sem curvas */
            const uint32_t *so = e.olhos[imagem].plana ? camada + 1 : q.t_plana;   /* registered: the texture is there, the frame has only sizes */
            memcpy(e.t[0], so, 32);
            memcpy(e.t[1], so, 32);
            memset(e.c, 0, sizeof e.c);
            e.tem_cima = e.tem_aviso = 0;
        }
        e.q = q;
        e.arg = arg;
        e.chegou_us = fan_host_now_us();
        ritmo_quadro(arg);
        s_hist[e.pedidos % NHIST].arg = arg;
        s_hist[e.pedidos % NHIST].img = imagem;
        e.pedidos++;
        e.vistos_img[imagem]++;
        e.img_atual = imagem;
        s_diag_troca_param += q.imagem != imagem;
        s_diag_quadro_arg += q.arg != arg;
    } else if (imagem >= 0 && imagem < 16) {
        /* A picture we cannot draw still counts: a game that waits for it to be shown must not stand still. */
        static int dita;
        if (dita++ < 3)
            fan_host_log("espelho: imagem %d sem camada que saibamos desenhar; conta mesmo assim", imagem);
        ritmo_quadro(arg);
        s_hist[e.pedidos % NHIST].arg = arg;
        s_hist[e.pedidos % NHIST].img = imagem;
        e.arg = arg;
        e.img_atual = imagem;
        if (e.atendidos == e.pedidos)
            e.atendidos++;
        e.pedidos++;
        e.vistos_img[imagem]++;
    }
    pthread_mutex_unlock(&s_trava);
}

#ifdef FAN_LOUSA2
/* Prova: durante o VR a TV troca so quando nos trocamos (60 por segundo), nao quando o jogo troca
 * (~30 no Beat Saber). A troca do jogo pela GPU vira uma escrita numa marca nossa que ninguem le. */
/* calar a troca do jogo travou o Beat Saber no carregamento (a GPU dele ficou parada; "a GPU nao terminou
 * em 100 ms"). Agora a troca do jogo segue (com a nossa imagem) e as nossas entram nas batidas livres. */
int esp_assumiu_tv(void) { return 0; }
uint32_t *esp_flip_tv_nada(void *lista)
{
    static int dito;
    if (!dito++) fan_host_log("espelho: a TV agora troca so pelas nossas maos (prova da lousa dividida)");
    return r_sceAgcCbReleaseMem(lista, 40, 0x30c, 0, 0, e.mem + O_MARCAS + 0x80, 1, 1, 0, 0, 0, 0);
}
#else
int esp_assumiu_tv(void) { return 0; }
uint32_t *esp_flip_tv_nada(void *lista) { (void)lista; return NULL; }
#endif

/* Onde o jogo perde quadros (54 de 60 com a leitura em 1 ms e o freio em zero). De uma troca do jogo a
 * seguinte: quando ele comeca o quadro (pede a espera da imagem), quanto espera a GPU, quanto leva montando a lista, e
 * quanto a GPU leva para entregar a troca anterior. Separados os quadros normais dos que levaram mais de batida e meia. */
static uint64_t s_et_escrito[NFLIP], s_et_entregue[NFLIP], s_et_comeco, s_et_espera;
static void etapas(uint32_t n, uint64_t agora)
{
    static uint64_t ant, soma[2][4], disse;
    if (ant && agora - ant > 100000u && agora - ant < 2000000u) {
        static unsigned paradas;
        if (++paradas <= 200)
            fan_host_log("etapas: o jogo parou %u ms aos %llu s (%u)", (unsigned)((agora - ant) / 1000u),
                         (unsigned long long)(agora / 1000000u), paradas);
    }
    static unsigned qt[2], sem_entrega[2];
    if (ant && n) {
        const uint32_t ka = (n - 1) % NFLIP;
        const int lento = agora - ant > (uint64_t)FAN_FRAME_US * 3u / 2u;
        const uint64_t com = __atomic_load_n(&s_et_comeco, __ATOMIC_RELAXED), esp = __atomic_load_n(&s_et_espera, __ATOMIC_RELAXED);
        const uint64_t ent = __atomic_load_n(&s_et_entregue[ka], __ATOMIC_RELAXED), esc = s_et_escrito[ka];
        qt[lento]++;
        if (com > ant && com <= agora) {
            soma[lento][0] += com - ant;
            soma[lento][1] += esp;
            soma[lento][2] += agora - com > esp ? agora - com - esp : 0;
        }
        if (ent >= esc && esc)
            soma[lento][3] += ent - esc;
        else
            sem_entrega[lento]++;
    }
    ant = agora;
    if (agora - disse >= 10000000) {
        disse = agora;
        for (int i = 0; i < 2 && (qt[0] || qt[1]); i++)
            fan_host_log("etapas: %u quadros %s: comecou %.1f ms depois da troca anterior, esperou a GPU %.1f ms, montou a lista em %.1f ms; a GPU entregou a troca anterior em %.1f ms (%u ainda sem entrega)",
                         qt[i], i ? "lentos (mais de batida e meia)" : "normais", qt[i] ? (double)soma[i][0] / qt[i] / 1000.0 : 0.0,
                         qt[i] ? (double)soma[i][1] / qt[i] / 1000.0 : 0.0, qt[i] ? (double)soma[i][2] / qt[i] / 1000.0 : 0.0,
                         qt[i] > sem_entrega[i] ? (double)soma[i][3] / (qt[i] - sem_entrega[i]) / 1000.0 : 0.0, sem_entrega[i]);
        memset(soma, 0, sizeof soma);
        qt[0] = qt[1] = sem_entrega[0] = sem_entrega[1] = 0;
    }
}

uint32_t *esp_flip_gpu(void *lista, int imagem, int64_t arg)
{
    if (!r_sceAgcCbReleaseMem || garantir_controle() != 0) {
        static unsigned perdidas;
        if (perdidas++ < 5)
            fan_host_log("espelho: troca da imagem %d perdida, sem controle", imagem);
        return NULL;
    }
    pthread_mutex_lock(&s_trava);
    const uint32_t n = e.flip_escrito, k = n % NFLIP;
    {
        const uint64_t agora = fan_host_now_us();
        etapas(n, agora);
        s_et_escrito[k] = agora;
        __atomic_store_n(&s_et_entregue[k], 0, __ATOMIC_RELAXED);
    }
    e.flip[k].imagem = imagem;
    e.flip[k].arg = arg;
    e.flip[k].valor = n + 1;
    if (imagem >= 0 && imagem < 16)
        e.pedidos_img[imagem]++;
    __atomic_store_n(&e.flip_escrito, n + 1, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&s_trava);
    /* Antes da marca, a barreira das imagens de cor (evento 45, controle 12: esvazia o cache do desenho de cor para a
     * memoria), como faz a troca verdadeira e o vivr (ps5vk_queue.c). Sem ela a marca saia com o desenho do jogo ainda
     * no cache: liamos a imagem do olho vazia (o pisca e o preto do Horizon). */
    /* Marca de "a GPU chegou ao fim da lista deste quadro", antes da barreira: sai na mesma hora que as marcas que o
     * proprio jogo escreve no fim do quadro (ver esp_espera_gpu). */
    r_sceAgcCbReleaseMem(lista, 40, 0x30c, 0, 0, e.mem + O_MARCAS + 0x200 + k * 8, 1, n + 1, 0, 0, 0, 0);
    r_sceAgcCbReleaseMem(lista, 45, 12, 1, 0, NULL, 0, 0, 0, 1, 0, 0);
    return r_sceAgcCbReleaseMem(lista, 40, 0x30c, 0, 0, e.mem + O_MARCAS + 0x100 + k * 8, 1, n + 1, 0, 0, 0, 0);
}

/* O jogo vai comecar a lista do quadro seguinte (pede a espera da imagem do headset): segura esta linha ate a GPU ter
 * passado pelo fim da lista do quadro anterior.
 * Lido no Synapse (Unreal, camada OpenXR dentro do jogo): a cada quadro ele manda a GPU escrever um
 * contador numa marca de cada conjunto de imagens (xrReleaseSwapchainImage), e quando uma camada plana (tipo 0x11) some
 * ele devolve a memoria dessas marcas na hora, na linha que monta as listas. No PS VR2 a GPU ja passou pela ultima
 * escrita; conosco as vezes nao tinha passado, a GPU escrevia o contador em memoria devolvida e o jogo quebrava na
 * proxima reserva (sinal 11, endereco = numero de quadros que a camada existiu: 723 e 750 nas duas quedas).
 * A nossa marca fica logo depois das do jogo na mesma lista: vista a nossa, as dele ja foram escritas. */
void esp_espera_gpu(void)
{
    static int desligada, seguidas;
    static unsigned vezes, estouros, puladas;
    static uint64_t soma_us, pior_us, disse;
    if (!e.mem || desligada)
        return;
    /* So enquanto o jogo manda (ou mandou nos ultimos 8 quadros) mais de uma camada. A memoria que o jogo devolve na
     * hora e a das marcas de uma camada que some (o painel 0x11 do Synapse); com uma camada so, nada some. E a espera
     * custa: medido no Synapse, jogo e GPU andavam um depois do outro (a GPU entrega em 15,5 ms, o jogo
     * esperava 7,8 ms e montava a lista em 1,3 ms: 16,8 ms por quadro, mais que a batida) e 20 a 25 quadros a cada
     * 580 levavam uma batida a mais (57 quadros/s). Sem a espera a lista seguinte e montada enquanto a GPU trabalha. */
    {
        const uint32_t np = __atomic_load_n(&fan_params, __ATOMIC_RELAXED), nm = __atomic_load_n(&fan_param_multi, __ATOMIC_RELAXED);
        if (!nm || np - nm > 8) {
            puladas++;
            __atomic_store_n(&s_et_comeco, fan_host_now_us(), __ATOMIC_RELAXED);
            __atomic_store_n(&s_et_espera, 0, __ATOMIC_RELAXED);
            return;
        }
    }
    const uint32_t n = __atomic_load_n(&e.flip_escrito, __ATOMIC_ACQUIRE);
    if (!n)
        return;
    volatile uint32_t *m = (volatile uint32_t *)(e.mem + O_MARCAS + 0x200 + ((n - 1) % NFLIP) * 8);
    const uint64_t t0 = fan_host_now_us();
    uint64_t agora = t0;
    int chegou = 0;
    __atomic_store_n(&s_et_comeco, t0, __ATOMIC_RELAXED);
    __atomic_store_n(&s_et_espera, 0, __ATOMIC_RELAXED);
    for (;;) {
        limpar_cache((const void *)m, 4);
        if (*m == n) { chegou = 1; break; }
        if (agora - t0 > 40000) break;
        r_sceKernelUsleep(100);
        agora = fan_host_now_us();
    }
    agora = fan_host_now_us();
    __atomic_store_n(&s_et_espera, agora - t0, __ATOMIC_RELAXED);
    vezes++;
    soma_us += agora - t0;
    if (agora - t0 > pior_us) pior_us = agora - t0;
    if (chegou) seguidas = 0;
    else {
        estouros++;
        if (++seguidas >= 8) {       /* este jogo so envia a lista depois: esperar nao adianta, so atrasa */
            desligada = 1;
            fan_host_log("espelho: a GPU nao chega ao fim da lista anterior antes do quadro seguinte (8 esperas de 40 ms seguidas); espera desligada");
        }
    }
    if (agora - disse >= 10000000) {
        disse = agora;
        fan_host_log("espera da GPU antes do quadro seguinte: %u vezes, %.2f ms em media, pior %.2f ms, %u sem chegar; %u quadros sem espera (uma camada so)", vezes,
                     vezes ? (double)soma_us / vezes / 1000.0 : 0.0, (double)pior_us / 1000.0, estouros, puladas);
        vezes = estouros = puladas = 0;
        soma_us = pior_us = 0;
    }
}

static pthread_mutex_t s_trava_flips = PTHREAD_MUTEX_INITIALIZER;   /* chamada do espelho e do relogio */
static void flips_da_gpu_1(void);
static void flips_da_gpu(void)
{
    pthread_mutex_lock(&s_trava_flips);
    flips_da_gpu_1();
    pthread_mutex_unlock(&s_trava_flips);
}
static void flips_da_gpu_1(void)
{
    for (;;) {
        pthread_mutex_lock(&s_trava);
        if (e.flip_escrito - e.flip_lido > NFLIP)      /* listas que o jogo nunca enviou */
            e.flip_lido = e.flip_escrito - NFLIP;
        const int tem = e.flip_lido != e.flip_escrito;
        const uint32_t k = e.flip_lido % NFLIP, valor = e.flip[k].valor;
        const int imagem = e.flip[k].imagem;
        const int64_t arg = e.flip[k].arg;
        pthread_mutex_unlock(&s_trava);
        volatile uint32_t *m = (volatile uint32_t *)(e.mem + O_MARCAS + 0x100 + k * 8);
        limpar_cache((const void *)m, 4);
        if (!tem || *m != valor)
            return;
        __atomic_store_n(&s_et_entregue[k], fan_host_now_us(), __ATOMIC_RELAXED);
        e.flip_lido++;
        s_diag_gpu++;
        if (fan_sceVideoOutSubmitFlip(FAN_VO_HANDLE, imagem, 1, arg) == 0)
            esp_quadro(imagem, arg);
    }
}

/* diagnostico do pisca: quadros pretos por imagem do jogo, e por onde chegaram */
static void diag_preto(const uint8_t *rgba, unsigned w, unsigned h, int img)
{
    unsigned acesos = 0;
    for (unsigned j = 0; j < 16; j++)
        for (unsigned i = 0; i < 16; i++) {
            const uint8_t *p = rgba + ((size_t)(h / 4 + j * h / 32) * w + (w / 16 + i * w / 32));   /* so o brilho (YUV): 1 byte por ponto */
            limpar_cache(p, 1);   /* a GPU acabou de escrever: sem isto lia o cache velho */
            acesos += p[0] > 36;
        }
    const int k = img & 1;
    s_diag_pretos[k][0]++;
    s_diag_pretos[k][1] += acesos < 4;
    static uint64_t disse;
    const uint64_t agora = fan_host_now_us();
    if (agora - disse >= 10000000) {
        disse = agora;
        fan_host_log("pisca: pretos imagem 0 %u de %u, imagem 1 %u de %u; trocas pela GPU %u; imagem da troca != do SetParam %u, quadro != %u",
                     s_diag_pretos[0][1], s_diag_pretos[0][0], s_diag_pretos[1][1], s_diag_pretos[1][0], s_diag_gpu,
                     s_diag_troca_param, s_diag_quadro_arg);
        memset(s_diag_pretos, 0, sizeof s_diag_pretos);
        s_diag_gpu = s_diag_troca_param = s_diag_quadro_arg = 0;
    }
}
/* o quadro que esta sendo desenhado agora: vira o "na tela" quando a leitura acabar */
static uint32_t s_lido_total;
static int64_t s_lido_arg;
static int s_lido_img;
/* A imagem i esta livre para o jogo quando o valor aqui alcanca o pedido dele (a GPU do jogo espera). */
static void liberar(const uint32_t ate[16])
{
    if (!e.mem)
        return;
    pthread_mutex_lock(&s_trava);
    if ((int32_t)(s_lido_total - e.lido_total) > 0) {
        e.lido_total = s_lido_total;
        e.lido_arg = s_lido_arg;
        e.lido_img = s_lido_img;
    }
    pthread_mutex_unlock(&s_trava);
    volatile uint32_t *m = (volatile uint32_t *)(e.mem + O_MARCAS + 0x400);
    for (int i = 0; i < 16; i++)
        if ((int32_t)(ate[i] - m[i * 2]) > 0)
            m[i * 2] = ate[i];
    limpar_cache((const void *)m, 16 * 8);
    e.liberou_us = fan_host_now_us();
}
static void soltar_jogo(void)
{
    uint32_t p[16];
    pthread_mutex_lock(&s_trava);
    memcpy(p, e.pedidos_img, sizeof p);
    pthread_mutex_unlock(&s_trava);
    static unsigned ditas;
    if (ditas++ < 5)
        fan_host_log("espelho: a GPU esperava o jogo e o jogo esperava a leitura; imagens devolvidas ao jogo");
    liberar(p);
}
/* Seguranca: se nada foi desenhado ha 100 ms (fora do VR, sem TV, erro), tudo volta ao jogo: ele nunca fica preso. */
static void liberar_velhas(void)
{
    if (!e.mem || fan_host_now_us() - e.liberou_us < 100000)
        return;
    uint32_t p[16];
    pthread_mutex_lock(&s_trava);
    memcpy(p, e.pedidos_img, sizeof p);
    pthread_mutex_unlock(&s_trava);
    volatile uint32_t *m = (volatile uint32_t *)(e.mem + O_MARCAS + 0x400);
    int presa = 0;
    for (int i = 0; i < 16; i++)
        presa |= (int32_t)(p[i] - m[i * 2]) > 0;
    pthread_mutex_lock(&s_trava);
    presa |= e.lido_total != e.pedidos;
    s_lido_total = e.pedidos;
    s_lido_arg = e.arg;
    s_lido_img = e.img_atual;
    pthread_mutex_unlock(&s_trava);
    if (presa) {
        static unsigned ditas;
        if (ditas++ < 5)
            fan_host_log("espelho: imagens do jogo devolvidas sem ler (nada desenhado ha 100 ms)");
        liberar(p);
    } else
        e.liberou_us = fan_host_now_us();
}
/* O estado das trocas do headset como o PS VR2 diria: feitas = lidas por nos, pendentes = entregues e ainda nao lidas.
 * Antes diziamos "tudo ja na tela" no instante da troca, e o jogo redesenhava a imagem enquanto a liamos. */
int esp_estado_trocas(uint64_t *feitas, int64_t *arg, int *imagem, int *pendentes)
{
    if (!e.mem)
        return -1;
    pthread_mutex_lock(&s_trava);
    /* Uma troca de cada vez, como no PS VR2 (cada troca tem o seu aviso e o seu estado). Quando liamos duas trocas
     * entre uma batida e outra, ou devolviamos quadros sem ler, o estado pulava de uma imagem para a mesma imagem e o
     * jogo nunca via a do meio "sair da tela": o Synapse parava de novo, no quadro 13. esp_batida anda. */
    const uint32_t m = s_mostrada;
    *feitas = m;
    *arg = m ? s_hist[(m - 1) % NHIST].arg : e.lido_arg;
    *imagem = m ? s_hist[(m - 1) % NHIST].img : e.lido_img;
    /* Pendente e so a troca que a GPU ja nos entregou e ainda nao lemos. A troca que o jogo so montou na lista
     * (sceAgcDcbSetFlip) e ainda nao enviou NAO conta: o Synapse monta a troca, espera "nenhuma pendente" e so
     * entao envia a lista; contando a dele mesma, esperava para sempre (3 quadros e parava; rastro).
     * No PS VR2 a troca tambem so passa a existir quando a lista chega a GPU. */
    *pendentes = (int)(e.pedidos - m);
    pthread_mutex_unlock(&s_trava);
    return 0;
}
uint32_t esp_trocas_ate_agora(void)
{
    if (!e.mem)
        return 0;
    flips_da_gpu();
    return __atomic_load_n(&e.pedidos, __ATOMIC_RELAXED);
}
/* A cada batida do relogio do headset: a proxima troca ja lida (ou devolvida) passa a ser "a que esta na tela". */
void esp_batida(void)
{
    if (!e.mem)
        return;
    flips_da_gpu();                  /* o espelho pode estar no meio de uma leitura: a entrega da GPU nao espera por ele */
    pthread_mutex_lock(&s_trava);
    /* A troca n "vai para a tela" quando a GPU a entregou e todas as anteriores ja foram lidas. Nao espera a leitura
     * dela mesma: o jogo so desenha na OUTRA imagem, a da troca anterior, e essa ja lemos. Esperando a propria leitura,
     * jogo e leitura andavam um depois do outro e o Synapse ficava em 35 quadros/s; no PS VR2 sao 60. */
    const uint32_t limite = (int32_t)(e.pedidos - e.lido_total) > 0 ? e.lido_total + 1 : e.pedidos;
    if ((int32_t)(limite - s_mostrada) > NHIST)
        s_mostrada = limite - NHIST;
    /* So anda depois que a linha do jogo que recebe os avisos leu o estado atual. O aviso nao leva dado: o jogo le o
     * estado quando o atende, e se ela atrasava uma batida (o processador esta cheio) lia duas vezes o mesmo estado e
     * perdia a troca do meio; o Synapse parou assim no quadro 1851. 200 ms sem leitura: anda assim mesmo. */
    const uint64_t agora = fan_host_now_us();
    if ((int32_t)(limite - s_mostrada) > 0 &&
        (!s_usa_vista || s_vista == s_mostrada || agora - s_andou_us > 200000)) {
        if (s_usa_vista && s_vista != s_mostrada)
            s_sem_ler++;
        s_mostrada++;
        s_andou_us = agora;
    } else if ((int32_t)(limite - s_mostrada) > 0)
        s_seguradas++;
    pthread_mutex_unlock(&s_trava);
}
/* A linha do jogo que atende os avisos de troca leu o estado com este numero de trocas. */
void esp_troca_vista(uint64_t feitas)
{
    pthread_mutex_lock(&s_trava);
    s_usa_vista = 1;
    s_vista = (uint32_t)feitas;
    static uint64_t disse_us;
    const uint64_t agora = fan_host_now_us();
    if (agora - disse_us > 10000000 && (s_seguradas || s_sem_ler)) {
        disse_us = agora;
        fan_host_log("trocas: %u batidas seguradas ate o jogo ler o estado, %u andaram sem leitura", s_seguradas, s_sem_ler);
        s_seguradas = s_sem_ler = 0;
    }
    pthread_mutex_unlock(&s_trava);
}
uint64_t esp_imagem_lida(int imagem, uint32_t *pedido)
{
    if (!e.mem || imagem < 0 || imagem >= 16)
        return 0;
    pthread_mutex_lock(&s_trava);
    *pedido = e.pedidos_img[imagem];
    pthread_mutex_unlock(&s_trava);
    return (uint64_t)(uintptr_t)(e.mem + O_MARCAS + 0x400 + (unsigned)imagem * 8u);
}

static void *trabalho(void *x)
{
    (void)x;
    uint64_t conta_us = fan_host_now_us(), gpu_us = 0, gpu_max = 0, espera_us = 0, pronto_us = 0;
    unsigned feitos = 0, falhas = 0, k = 0;
    int vr = 0;
    for (;;) {
        if (__atomic_load_n(&s_devolver, __ATOMIC_ACQUIRE))
            largar_memoria();
        if (!e.img1080[0]) {         /* a memoria so quando o VR liga: antes o jogo ainda esta abrindo */
            fan_stats v;
            fan_get_stats(&v);
            if (v.vr_mode)
                esp_reservar();
        }
        if (!e.mem || !r_sceAgcDriverSubmitDcb) {
            r_sceKernelUsleep(100000);
            continue;
        }
        flips_da_gpu();
        liberar_velhas();
        uint32_t t[2][8], c[4][8], lidas[16];
        fan_quadro q;
        int64_t arg = 0;
        pthread_mutex_lock(&s_trava);
        const int tem = e.pedidos != e.atendidos;
        memcpy(lidas, e.vistos_img, sizeof lidas);   /* desenhado este, as anteriores de cada imagem ja nao servem */
        if (tem) {
            s_lido_total = e.pedidos;
            s_lido_arg = e.arg;
            s_lido_img = e.img_atual;
            e.atendidos = e.pedidos;
            memcpy(t, e.t, sizeof t);
            memcpy(c, e.c, sizeof c);
            memcpy(s_cima, e.cima, sizeof s_cima);
            memcpy(s_cima_c, e.cima_c, sizeof s_cima_c);
            s_tem_cima = e.tem_cima;
            memcpy(s_aviso, e.aviso, sizeof s_aviso);
            s_tem_aviso = e.tem_aviso;
            q = e.q;
            arg = e.arg;
            e.chegou_pego = e.chegou_us;
        }
        const uint64_t chegou = e.chegou_pego;
        pthread_mutex_unlock(&s_trava);
        const uint64_t agora = fan_host_now_us();
        fan_stats st;
        fan_get_stats(&st);
        if (st.vr_mode && !vr)                         /* o jogo comeca com a pessoa no centro */
            cab_centrar();
        vr = st.vr_mode;
        if (!st.vr_mode && e.pronta >= 0) {            /* saiu do VR: a TV volta a ser do jogo */
            __atomic_store_n(&e.pronta, -1, __ATOMIC_RELEASE);
            fan_host_log("espelho: o jogo saiu do VR");
            if (e.tv120 && e.tv >= 0) {                /* devolve a TV ao ritmo padrao */
                fan_host_log("espelho: TV volta ao padrao -> 0x%08x", r_sceVideoOutConfigureOutput(e.tv, 1, NULL, NULL, 0));
                e.tv120 = 0;
            }
        }
        medir_tela(agora);
        {   /* chaves de teste ao vivo (fantasma.h): um arquivo por chave, olhado uma vez por segundo */
            static uint64_t olhou;
            if (agora - olhou >= 1000000 && r_sceKernelOpen && r_sceKernelClose) {
                olhou = agora;
                unsigned v = 0;
                char nome[] = "/data/nexovr/v1";
                for (unsigned b = 1; b <= 8; b <<= 1) {
                    nome[14] = (char)('0' + b);
                    const int fd = r_sceKernelOpen(nome, 0, 0);
                    if (fd >= 0) {
                        r_sceKernelClose(fd);
                        v |= b;
                    }
                }
                if (v != fan_ao_vivo) {
                    fan_host_log("teste ao vivo: chaves 0x%x -> 0x%x", fan_ao_vivo, v);
                    fan_ao_vivo = v;
                }
            }
        }
        if (agora - conta_us >= 10000000) {
            if (s_tela_n || s_fila_n)
                fan_host_log("espelho: do desenho a tela %.1f ms (maior %.1f, %u vezes); trocas esperando na saida %.2f",
                             s_tela_n ? (double)s_tela_soma / s_tela_n / 1000 : 0.0, (double)s_tela_max / 1000, s_tela_n,
                             s_fila_n ? (double)s_fila_soma / s_fila_n : 0.0);
            s_tela_soma = s_fila_soma = 0;
            s_tela_n = s_fila_n = s_tela_max = 0;
            if (feitos || falhas)
                fan_host_log("espelho: %.1f quadros/s, GPU %.2f ms (maior %.2f), %u falhas; do jogo pronto: pego em %.2f ms, streaming pronto em %.2f ms",
                             (double)feitos * 1e6 / (double)(agora - conta_us),
                             feitos ? (double)gpu_us / feitos / 1000 : 0.0, (double)gpu_max / 1000, falhas,
                             feitos ? (double)espera_us / feitos / 1000 : 0.0, feitos ? (double)pronto_us / feitos / 1000 : 0.0);
            conta_us = agora;
            feitos = falhas = 0;
            gpu_us = gpu_max = espera_us = pronto_us = 0;
        }
        if (!tem) {
            r_sceKernelUsleep(st.vr_mode ? 500 : 20000);
            continue;
        }
        /* o Quest trocou o modo (software <-> hardware): as imagens da TV mudam de tamanho */
        if (st.vr_mode && e.registrado && e.em4k != (__atomic_load_n(&g_cod_hw, __ATOMIC_RELAXED) && !e.sem4k)) {
            __atomic_store_n(&e.pronta, -1, __ATOMIC_RELEASE);
            fan_host_log("espelho: modo %s", g_cod_hw ? "hardware" : "software");
            e.registrado = 0;
        }
        if (!st.vr_mode || !e.img1080[0] || preparar_tv() != 0) {
            cab_quadro(&q);                            /* sem TV, mas a vibracao continua */
            continue;
        }
        espera_us += agora - chegou;
        const int hw = __atomic_load_n(&g_cod_hw, __ATOMIC_RELAXED);
        static unsigned vez_tv;
        unsigned tv_cada = FAN_FRAME_US < 16667u ? 3u : 1u;   /* the TV gets one picture in this many */
        int tv_feita = 0;                              /* 1 = a TV ja foi desenhada junto com o streaming */
#ifdef FAN_MEDIR_CODIFICADOR
        /* O streaming primeiro: ele e o que a pessoa ve. A TV (quem assiste) vem logo depois.
         * No modo hardware nao ha streaming: o Quest ve a TV pela captura. */
        if (!hw) {
            static unsigned ks;                  /* a imagem do streaming tem rodizio proprio (NSTREAM) */
            const int is = NTV + (int)(ks++ % NSTREAM);
            /* O tamanho segue o ritmo: jogo a 60 tem mais tempo por quadro, entao mais pontos. */
            extern int g_cod_pequeno;
            const int g60 = e.cabe60 && !g_cod_pequeno && FAN_FRAME_US >= 16667u;
            unsigned sl = g60 ? STREAM60_LARG : STREAM_LARG, sa = g60 ? STREAM60_ALT : STREAM_ALT;
            chip_tamanho(&sl, &sa);              /* com o chip ligado, o tamanho e o dele */
            static unsigned antes_sl;
            if (sl != antes_sl) {
                fan_host_log("espelho: streaming %ux%u (ritmo %.0f Hz)", sl, sa, 1e6 / (double)FAN_FRAME_US);
                antes_sl = sl;
            }
#ifndef FAN_LOUSA2
            /* a TV vai na mesma lista quando este quadro e dela (a 60, todos; acima de 60, 1 a cada 3; a 60 com o chip ligado, 1 a
             * cada 2: FrameFive, para sobrar GPU para o jogo) */
            tv_cada = FAN_FRAME_US < 16667u ? 3u : chip_ligado() ? 2u : 1u;
            tv_cada = 8u;                        /* FrameFive: drawing the TV cost 2 to 3 ms of GPU per picture (Saints & Sinners went
                                                  * from 61 to 85 a second without it); the TV gets 7 to 11 a second */
            s_tv_junto = (vez_tv % tv_cada) == 0 ? (int)k : -1;
#endif
            if (desenhar(is, t, c, &q, sl, sa) == 0) {
                tv_feita = s_tv_junto >= 0;
                static int dito;
                if (tv_feita && !dito++)
                    fan_host_log("espelho: streaming e TV na mesma lista da GPU");
                pronto_us += fan_host_now_us() - chegou;
                cod_medir((const uint8_t *)e.imagem[is], sl, sa, chegou);
                diag_preto((const uint8_t *)e.imagem[is], sl, sa, s_lido_img);
            }
            s_tv_junto = -1;
        }
#endif
        /* Acima de 60, a TV (quem assiste) recebe so 1 a cada 3 quadros: a linha tem que caber na batida do headset. */
#ifdef FAN_LOUSA2
        const int lousa = 1;
#else
        const int lousa = hw;                          /* no modo hardware a TV recebe todos os quadros */
#endif
        if (!lousa && tv_cada > 1 && (vez_tv++ % tv_cada) != 0) {
            liberar(lidas);                            /* o streaming ja terminou de ler (desenhar espera a GPU) */
            cab_quadro(&q);
            feitos++;
            continue;
        }
        /* Modo hardware: alem da proxima do rodizio (para onde vao as trocas novas do jogo), o quadro novo tambem e
         * desenhado por cima da imagem da troca mais antiga que ainda espera na saida (nem na tela, nem a anterior).
         * Assim a TV mostra o quadro mais novo na batida seguinte, em vez de um de ~17 ms atras. Desenhar so nela
         * fazia as trocas seguintes do jogo apontarem para a mesma imagem e a TV a repetia. */
        static int ult_k = -1;
        static unsigned copias;
        int refrescar = -1;
        /* o segundo desenho completo levou a GPU a 12 ms (espelho a 72 quadros/s) e saia com o campo de
           visao cortado duas vezes ("zoom"). Agora o segundo e so uma copia da imagem recem-desenhada. */
        if (hw && r_sceVideoOutGetFlipStatus) {
            struct { uint64_t n, tempo, tsc; int64_t arg; uint64_t submit, r0; int32_t gc, pendentes, atual; uint32_t r1; uint8_t folga[64]; } fs;
            memset(&fs, 0, sizeof fs);
            if (r_sceVideoOutGetFlipStatus(e.tv, &fs) == 0) {
                const uint32_t n = __atomic_load_n(&s_ntrocas, __ATOMIC_ACQUIRE);
                const int esperam = (fs.pendentes > 0 ? fs.pendentes : 0) + (fs.gc > 0 ? fs.gc : 0);
                for (int j = esperam; j >= 1 && refrescar < 0; j--) {   /* da mais antiga para a mais nova */
                    if ((uint32_t)j > n || j > NTROCAS) continue;
                    const int ix = s_trocas[(n - (uint32_t)j) % NTROCAS] - e.base;
                    if (ix >= 0 && ix < NTV && ix + e.base != fs.atual && ix != ult_k && ix != (int)k)
                        refrescar = ix;
                }
                if ((int)k + e.base == fs.atual)                 /* a do rodizio nunca e a que esta na tela */
                    for (int j = 0; j < NTV; j++)
                        if (j + e.base != fs.atual && j != ult_k && j != refrescar) { k = (unsigned)j; break; }
            }
            static unsigned vezes, quadros;
            static uint64_t disse;
            quadros++;
            vezes += refrescar >= 0;
            if (agora - disse > 10000000) {
                fan_host_log("espelho: quadro novo tambem na troca que vai a tela em %u de %u quadros (copiado %u)", vezes, quadros, copias);
                copias = 0;
                vezes = quadros = 0;
                disse = agora;
            }
        }
        /* A imagem dividida (o quadro atual em cima, o anterior embaixo) existe para passar mais de 60 quadros por uma
         * captura de 60 imagens. Jogo a 60 (meia taxa, que o headset leva a 120 pela correcao do giro) nao precisa: cada
         * imagem da TV leva um quadro so, na altura toda, com o dobro de linhas por olho. */
#ifdef FAN_LOUSA2
        s_dividir = 1;
#else
        s_dividir = hw && FAN_FRAME_US < 16667u;
#endif
        {
            static int antes = -1;
            if (hw && s_dividir != antes) {
                fan_host_log("espelho: modo hardware com %s (ritmo %.0f Hz)", s_dividir ? "dois quadros por imagem da TV" : "um quadro por imagem da TV",
                             1e6 / (double)FAN_FRAME_US);
                antes = s_dividir;
            }
        }
        s_ant = hw && s_dividir ? ult_k : -1;
        fan_quadro quadro_tv = q;
        s_copia_para = refrescar;
        const int rc = tv_feita ? 0 : desenhar((int)k, t, c, &quadro_tv, e.tl, e.ta);
        if (rc != 0) {
            falhas++;
            if (rc == -2) {
                fan_host_log("espelho: a GPU nao terminou em %u ms; desligado", ESPERA_US / 1000);
                e.desistiu = 1;
                e.registrado = 0;
                __atomic_store_n(&e.pronta, -1, __ATOMIC_RELEASE);
            }
            continue;
        }
        liberar(lidas);                                /* streaming e TV ja leram: a imagem volta ao jogo */
        if (hw)                                        /* sem streaming, o que o Quest recebe e o enquadramento da TV */
            q = quadro_tv;
        q.inteira = hw && !s_dividir;
        if (refrescar >= 0 && s_copia_para == refrescar) {   /* a copia foi na mesma lista do desenho */
            s_desenhado_us[e.base + refrescar] = fan_host_now_us();
            copias++;
        }
        s_copia_para = -1;
        s_ant = -1;
        const uint64_t levou = fan_host_now_us() - agora;
        gpu_us += levou;
        if (levou > gpu_max)
            gpu_max = levou;
        const int indice = e.base + (int)k;
        ult_k = (int)k;
        k = (k + 1) % NTV;
        if ((int)k == refrescar)                       /* a refrescada ainda espera a tela: o rodizio pula ela */
            k = (k + 1) % NTV;
        __atomic_store_n(&e.pronta, indice, __ATOMIC_RELEASE);
        if (indice >= 0 && indice < 16)
            s_desenhado_us[indice] = fan_host_now_us();
        /* um jogo que tambem desenha na TV faz ele mesmo o flip, ja com a nossa imagem */
        /* lousa: troca sempre que nao ha outra troca esperando a batida (as que ficam de fora vao para a metade
         * de baixo da proxima); sem ela, so quando o jogo nao troca a TV */
        const int jogo_troca = agora - __atomic_load_n(&e.flip_do_jogo_us, __ATOMIC_RELAXED) <= 300000;
        if (hw ? !jogo_troca && !(r_sceVideoOutIsFlipPending && r_sceVideoOutIsFlipPending(e.tv) > 0)
               : lousa ? !(r_sceVideoOutIsFlipPending && r_sceVideoOutIsFlipPending(e.tv) > 0) : !jogo_troca) {
            anotar_troca(indice);
            const int rf = r_sceVideoOutSubmitFlip(e.tv, indice, 1, arg);
            if (rf != 0 && !falhas++)
                fan_host_log("espelho: flip -> 0x%08x", rf);
        }
        cab_quadro(&q);
        feitos++;
    }
    return NULL;
}

/* A linha de trabalho sobe no primeiro pedido de VR do jogo; a rede tambem; a memoria, quando o VR liga. */
void esp_ligar(void)
{
    static int ligado;
    if (__atomic_exchange_n(&ligado, 1, __ATOMIC_ACQ_REL))
        return;
    fan_set_cabeca(cab_pose);
    fan_set_controles(cab_controle_at);
    cab_rede_iniciar_ip(fan_cabecalho.pc_ip);
    pthread_t t;
    const int rc = pthread_create(&t, NULL, trabalho, NULL);
    if (rc == 0)
        pthread_detach(t);
    fan_host_log("modulo: o jogo pediu o headset; ligado (%d)", rc);
}
