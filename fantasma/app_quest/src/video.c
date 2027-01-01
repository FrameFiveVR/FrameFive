/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * A porta 47361: o modulo do jogo liga e manda o H.264 (cabecalho de 40 bytes,
 * o mesmo da captura: ver captura/gv_capture_proto.h e modulo/codificar.c).
 * Daqui vai o ajuste de 32 bytes, a qualidade ('B' + kbps u32) e o pedido de
 * quadro inteiro ('K'). O decodificador do Quest (MediaCodec) desenha num
 * AImageReader; a thread de desenho pega sempre a imagem mais nova. */
#include "comum.h"
#include "nexo.h"

_Atomic uint32_t g_prontos;   /* imagens entregues ao leitor, desde sempre (o desenho conta quantas ja pegou) */

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <media/NdkImageReader.h>
#include <media/NdkMediaCodec.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

/* A fila entre o decodificador e o leitor descarta a imagem que ainda nao foi pega quando chega outra (o MediaCodec
   a poe em modo "nao bloquear"): dois quadros que chegam juntos perdiam um (~8 por s). Entao pegamos cada imagem no
   instante em que ela chega e guardamos numa fila nossa; o desenho tira dela, o mais antigo primeiro. */
#define FILA_IMG 4
static void perdeu(void) { atomic_fetch_add(&g_med.pulados, 1); atomic_fetch_add(&g_med.t_perdidos, 1); }
static pthread_mutex_t s_fila_trava = PTHREAD_MUTEX_INITIALIZER;
static AImage *s_fila[FILA_IMG];
static int s_nfila;
#ifdef NEXO_FRAME
#define PULA_ACIMA 3                    /* one more may wait: ritmo.h gives each its moment */
/* how evenly pictures come out of the decoder and go to the display: under 12, to 21, to 29, over 29 ms */
_Atomic int g_vaos[2][4];
void video_vao(int qual, double ms) { if (ms < 300) atomic_fetch_add(&g_vaos[qual][ms < 12 ? 0 : ms < 21 ? 1 : ms < 29 ? 2 : 3], 1); }
int video_esperando(void)
{
    pthread_mutex_lock(&s_fila_trava);
    const int n = s_nfila;
    pthread_mutex_unlock(&s_fila_trava);
    return n;
}
#else
#define PULA_ACIMA 2
#endif
static void chegou_imagem(void *c, AImageReader *r)
{
    (void)c;
    AImage *im = NULL;
    if (AImageReader_acquireNextImage(r, &im) != AMEDIA_OK || !im) return;
    atomic_fetch_add(&g_prontos, 1);
#ifdef NEXO_FRAME
    static double antes;
    const double agora = agora_ms();
    video_vao(0, agora - antes);
    antes = agora;
#endif
    pthread_mutex_lock(&s_fila_trava);
    if (s_nfila == FILA_IMG) {           /* atrasou demais: solta o mais velho */
        AImage_delete(s_fila[0]);
        memmove(s_fila, s_fila + 1, (FILA_IMG - 1) * sizeof *s_fila);
        s_nfila--;
        perdeu();
    }
    s_fila[s_nfila++] = im;
    pthread_mutex_unlock(&s_fila_trava);
}
/* O desenho tira a proxima imagem (a mais antiga); se ha mais de 2 esperando, pula para a mais nova. */
AImage *video_proxima_imagem(void)
{
    pthread_mutex_lock(&s_fila_trava);
    while (s_nfila > PULA_ACIMA) {
        AImage_delete(s_fila[0]);
        memmove(s_fila, s_fila + 1, (FILA_IMG - 1) * sizeof *s_fila);
        s_nfila--;
        perdeu();
    }
    AImage *im = NULL;
    if (s_nfila) {
        im = s_fila[0];
        memmove(s_fila, s_fila + 1, (FILA_IMG - 1) * sizeof *s_fila);
        s_nfila--;
    }
    pthread_mutex_unlock(&s_fila_trava);
    return im;
}
static void esvaziar_fila(void)
{
    pthread_mutex_lock(&s_fila_trava);
    while (s_nfila) AImage_delete(s_fila[--s_nfila]);
    pthread_mutex_unlock(&s_fila_trava);
}

/* -- o leitor de imagens: so a thread de desenho cria e apaga (ela segura as imagens) -- */
static pthread_mutex_t s_lt = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_lc = PTHREAD_COND_INITIALIZER;
static int s_pedido_w, s_pedido_h, s_feito_w, s_feito_h;
static AImageReader *s_leitor;
static ANativeWindow *s_janela;
static _Atomic uint32_t s_geracao;
void desenho_soltar_imagens(void);   /* desenho.c: solta tudo o que veio do leitor antigo */

void video_cuidar_leitor(void)
{
    pthread_mutex_lock(&s_lt);
    if (s_pedido_w != s_feito_w || s_pedido_h != s_feito_h) {
        if (s_leitor) {
            desenho_soltar_imagens();
            esvaziar_fila();
            AImageReader_delete(s_leitor);
            s_leitor = NULL;
            s_janela = NULL;
        }
        atomic_fetch_add(&s_geracao, 1);
        if (s_pedido_w && s_pedido_h) {
            AImageReader *r = NULL;
            const media_status_t e = AImageReader_newWithUsage(s_pedido_w, s_pedido_h, AIMAGE_FORMAT_PRIVATE,
                                                               AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE, 8, &r);   /* 3 presas no desenho + fila */
            if (e == AMEDIA_OK && AImageReader_getWindow(r, &s_janela) == AMEDIA_OK) {
                s_leitor = r;
                /* conta so as imagens que de fato chegaram ao leitor (o decodificador pode soltar uma que a fila descarta) */
                AImageReader_ImageListener ouvinte = {.context = NULL, .onImageAvailable = chegou_imagem};
                AImageReader_setImageListener(r, &ouvinte);
            } else {
                LOGW("video: leitor de imagens nao abriu (%d)", e);
                if (r) AImageReader_delete(r);
                s_janela = NULL;
            }
        }
        s_feito_w = s_pedido_w;
        s_feito_h = s_pedido_h;
        pthread_cond_broadcast(&s_lc);
    }
    pthread_mutex_unlock(&s_lt);
}

AImageReader *video_leitor(void) { return s_leitor; }   /* so a thread de desenho chama */
uint32_t video_geracao_leitor(void) { return atomic_load(&s_geracao); }

static ANativeWindow *pedir_janela(int w, int h)
{
    pthread_mutex_lock(&s_lt);
    s_pedido_w = w;
    s_pedido_h = h;
    struct timespec ate;
    clock_gettime(CLOCK_REALTIME, &ate);
    ate.tv_sec += 3;
    while ((s_feito_w != w || s_feito_h != h) && pthread_cond_timedwait(&s_lc, &s_lt, &ate) == 0) {}
    ANativeWindow *j = (s_feito_w == w && s_feito_h == h) ? s_janela : NULL;
    pthread_mutex_unlock(&s_lt);
    return j;
}

/* -- o decodificador ---------------------------------------------------------------- */
static struct {
    AMediaCodec *c;
    pthread_t saida;
    int tem_saida;
    _Atomic int parar, erro;
    _Atomic uint32_t entradas, saidas;
    int w, h;
    uint8_t sps[512], pps[256];   /* no HEVC, sps guarda os tres cabecalhos juntos (VPS, SPS, PPS) */
    size_t nsps, npps;
    int hevc;                     /* o chip do PS5 manda HEVC; a compressao por programa, H.264 */
} D;
static struct { int64_t pts; double t; } s_chegou[64];   /* quando cada quadro entrou, para medir o "abrir" */
static _Atomic int s_vw, s_vh;
static const char *_Atomic s_erro = "WAITING FOR THE PS5 IMAGE";

const char *video_erro(void) { return atomic_load(&s_erro); }
int video_largura(void) { return atomic_load(&s_vw); }
int video_altura(void) { return atomic_load(&s_vh); }
int video_e_hevc(void) { return D.hevc; }

static void *saida(void *x)
{
    (void)x;
    while (!atomic_load(&D.parar)) {
        AMediaCodecBufferInfo info;
        const ssize_t i = AMediaCodec_dequeueOutputBuffer(D.c, &info, 10000);
        if (i >= 0) {
            const double agora = agora_ms();
            for (int k = 0; k < 64; k++)
                if (s_chegou[k].pts == info.presentationTimeUs && s_chegou[k].t > 0) {
                    pthread_mutex_lock(&g_med.trava);
                    amostra(&g_med.dec, (float)(agora - s_chegou[k].t));
                    pthread_mutex_unlock(&g_med.trava);
                    s_chegou[k].t = 0;
                    break;
                }
            atomic_fetch_add(&D.saidas, 1);
            atomic_fetch_add(&g_med.saidas, 1);
            AMediaCodec_releaseOutputBuffer(D.c, (size_t)i, !(info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM));   /* na janela o tamanho pode vir 0 */
        } else if (i == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
            AMediaFormat *f = AMediaCodec_getOutputFormat(D.c);
            if (f) {
                LOGI("video: formato de saida %s", AMediaFormat_toString(f));
                AMediaFormat_delete(f);
            }
        } else if (i != AMEDIACODEC_INFO_TRY_AGAIN_LATER && i != AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) {
            LOGW("video: erro na saida do decodificador (%zd)", i);
            atomic_store(&D.erro, 1);
            break;
        }
    }
    return NULL;
}

static void parar_decodificador(void)
{
    if (!D.c) return;
    atomic_store(&D.parar, 1);
    if (D.tem_saida) pthread_join(D.saida, NULL);
    D.tem_saida = 0;
    AMediaCodec_stop(D.c);
    AMediaCodec_delete(D.c);
    D.c = NULL;
}

static AMediaFormat *formato(int w, int h, int extras)
{
    AMediaFormat *f = AMediaFormat_new();
    AMediaFormat_setString(f, "mime", D.hevc ? "video/hevc" : "video/avc");
    AMediaFormat_setInt32(f, "width", w);
    AMediaFormat_setInt32(f, "height", h);
    AMediaFormat_setInt32(f, "max-input-size", 4 << 20);
    if (D.nsps) AMediaFormat_setBuffer(f, "csd-0", D.sps, D.nsps);
    if (D.npps) AMediaFormat_setBuffer(f, "csd-1", D.pps, D.npps);
    if (extras) {   /* baixo atraso: as chaves que o Quest (Qualcomm) entende; as outras ele ignora */
        AMediaFormat_setInt32(f, "low-latency", 1);
        AMediaFormat_setInt32(f, "vendor.qti-ext-dec-low-latency.enable", 1);
        AMediaFormat_setInt32(f, "vendor.qti-ext-dec-picture-order.enable", 1);
        AMediaFormat_setInt32(f, "priority", 0);
        AMediaFormat_setInt32(f, "operating-rate", 32767);
    }
    return f;
}

/* FrameFive: the Frame's decoder sometimes turns every new session down (seen: "input buffers: Invalid argument") until the
 * headset restarts. The size is kept to try again while pictures come in, and after 4 s the menu says what to do. */
static int s_quer_w, s_quer_h;
static double s_recusou_ms, s_tentou_ms;
static _Atomic int s_preso;
int video_preso(void) { return atomic_load(&s_preso); }
/* 0 = pronto */
static int criar_decodificador(int w, int h)
{
    s_quer_w = w, s_quer_h = h;
    s_tentou_ms = agora_ms();
    parar_decodificador();
    ANativeWindow *j = pedir_janela(w, h);
    if (!j) {
        LOGW("video: sem janela para %dx%d", w, h);
        return -1;
    }
    const char *nomes[] = {D.hevc ? "c2.qti.hevc.decoder.low_latency" : "c2.qti.avc.decoder.low_latency", NULL};
    for (int extras = 1; extras >= 0; extras--)
        for (int k = 0; k < 2; k++) {
            AMediaCodec *c = nomes[k] ? AMediaCodec_createCodecByName(nomes[k]) : AMediaCodec_createDecoderByType(D.hevc ? "video/hevc" : "video/avc");
            if (!c) continue;
            AMediaFormat *f = formato(w, h, extras);
            media_status_t e = AMediaCodec_configure(c, f, j, NULL, 0);
            AMediaFormat_delete(f);
            if (e == AMEDIA_OK) e = AMediaCodec_start(c);
            if (e != AMEDIA_OK) {
                LOGW("video: decodificador %s (extras %d) recusou: %d", nomes[k] ? nomes[k] : "padrao", extras, e);
                AMediaCodec_delete(c);
                continue;
            }
            char *nome = NULL;
            if (AMediaCodec_getName(c, &nome) == AMEDIA_OK && nome) {
                LOGI("video: decodificador %s, %dx%d, baixo atraso %s", nome, w, h, extras ? "pedido" : "nao");
                AMediaCodec_releaseName(c, nome);
            }
            D.c = c;
            D.w = w;
            D.h = h;
            atomic_store(&D.parar, 0);
            atomic_store(&D.erro, 0);
            atomic_store(&D.entradas, 0);
            atomic_store(&D.saidas, 0);
            D.tem_saida = pthread_create(&D.saida, NULL, saida, NULL) == 0;
            atomic_store(&s_vw, w);
            atomic_store(&s_vh, h);
            atomic_store(&s_erro, "WAITING FOR THE PS5 IMAGE");
            if (s_recusou_ms > 0) LOGI("video: the decoder works again after %.1f s", (agora_ms() - s_recusou_ms) / 1000);
            s_recusou_ms = 0;
            atomic_store(&s_preso, 0);
            return 0;
        }
    atomic_store(&s_erro, "THIS QUEST CANNOT OPEN THE VIDEO");
    if (s_recusou_ms <= 0) s_recusou_ms = agora_ms();
    else if (agora_ms() - s_recusou_ms > 4000 && !atomic_exchange(&s_preso, 1)) LOGW("video: the decoder stays shut; the headset has to restart");
    return -1;
}

/* SPS (7) e PPS (8), com o 00 00 00 01 na frente, para o csd-0/csd-1 */
static void ajustes(const uint8_t *b, size_t n)
{
    size_t ini[16], k = 0;
    for (size_t i = 0; i + 3 < n && k < 16; i++)
        if (!b[i] && !b[i + 1] && b[i + 2] == 1) { ini[k++] = i + 3; i += 2; }
    char nals[128] = {0};
    D.hevc = 0;
    for (size_t i = 0; i < k; i++)
        if (((b[ini[i]] >> 1) & 63) == 32 && (b[ini[i]] & 0x81) == 0 && (b[ini[i]] & 31) != 7) { D.hevc = 1; break; }
    if (D.hevc) D.nsps = D.npps = 0;
    for (size_t i = 0; i < k; i++) {
        const size_t fim = i + 1 < k ? ini[i + 1] - 3 : n;
        size_t m = fim - ini[i];
        while (m && !b[ini[i] + m - 1]) m--;   /* zero de sobra do proximo 00 00 00 01 */
        const int tipo = D.hevc ? (b[ini[i]] >> 1) & 63 : b[ini[i]] & 31;
        const size_t usado = strlen(nals);
        snprintf(nals + usado, sizeof nals - usado, "%d@%zu ", tipo, ini[i]);
        if (D.hevc) {
            if (tipo >= 32 && tipo <= 34 && D.nsps + m + 4 <= sizeof D.sps) {
                memcpy(D.sps + D.nsps, "\0\0\0\1", 4);
                memcpy(D.sps + D.nsps + 4, b + ini[i], m);
                D.nsps += m + 4;
            }
            continue;
        }
        uint8_t *dst = tipo == 7 ? D.sps : tipo == 8 ? D.pps : NULL;
        if (dst && m + 4 <= sizeof D.pps) {
            memcpy(dst, "\0\0\0\1", 4);
            memcpy(dst + 4, b + ini[i], m);
            *(tipo == 7 ? &D.nsps : &D.npps) = m + 4;
        }
    }
    LOGI("modulo tipo1: %zu bytes; NALs tipo@pos: %s", n, nals);
}

/* -- a ligacao com o modulo --------------------------------------------------------- */
static int s_fd = -1;
static _Atomic int s_fd_cabo;
static int s_folga_kbps;   /* taxa que o Quest aguentou abrir nesta ligacao; 0 = a escolhida */
static int s_esperar_chave = 1;

void video_mandar_kbps(int kbps)   /* o menu mudou o bitrate: vale ja, sem reabrir o jogo */
{
    uint8_t m[5] = {'B'};
    const uint32_t k = (uint32_t)kbps;
    memcpy(m + 1, &k, 4);
    s_folga_kbps = 0;   /* a escolha da pessoa vale; video_folga anota de novo depois */
    if (s_fd >= 0) send(s_fd, m, sizeof m, MSG_NOSIGNAL | MSG_DONTWAIT);
    LOGI("video: bitrate %d kbps", kbps);
}

int video_kbps(void) { return s_folga_kbps ? s_folga_kbps : ajuste_kbps(); }

void video_folga(double ms_abrir, double por_s)
{
    static int seguidas;
    const int agora = s_folga_kbps ? s_folga_kbps : ajuste_kbps();
    if (!rede_no_cabo() || por_s < 30 || agora <= KBPS_PADRAO || !(ms_abrir > 900.0 / por_s)) { seguidas = 0; return; }
    if (++seguidas < 2) return;     /* 10 s abrindo cada quadro em quase uma batida inteira: ia acumular atraso */
    seguidas = 0;
    const int nova = agora > 100000 ? 100000 : KBPS_PADRAO;
    LOGW("video: abrir leva %.1f ms a %d kbps; desce para %d", ms_abrir, agora, nova);
    video_mandar_kbps(nova);
    s_folga_kbps = nova;
}

_Atomic int g_pedido_vr1;
int video_por_programa(void)
{
    if (g_aj.programa) return 1;
    int vr1 = -1;
    pthread_mutex_lock(&g_bib.trava);
    if (g_bib.aberto[0]) {
        vr1 = !strncmp(g_bib.aberto, "CUSA", 4);
        for (int i = 0; i < g_bib.n; i++) if (!strcmp(g_bib.jogos[i].id, g_bib.aberto)) vr1 = g_bib.jogos[i].vr1;
    }
    pthread_mutex_unlock(&g_bib.trava);
    return vr1 >= 0 ? vr1 : atomic_load(&g_pedido_vr1);
}

void video_mandar_codec(int programa)   /* o menu trocou: 1 = HEVC eu sei abrir, 2 = quero por programa */
{
    uint8_t m[5] = {'C'};
    const uint32_t k = 1u | (programa ? 2u : 0u);
    memcpy(m + 1, &k, 4);
    if (s_fd >= 0) send(s_fd, m, sizeof m, MSG_NOSIGNAL | MSG_DONTWAIT);
    LOGI("video: compressao %s", programa ? "por programa" : "pelo chip");
}

void video_conferir_codec(void)
{
    static int disse = -1;
    if (s_fd < 0) { disse = -1; return; }
    const int v = video_por_programa();
    if (disse == v || (disse < 0 && !v)) { disse = v; return; }
    disse = v;
    video_mandar_codec(v);
}

static void pedir_chave(void)
{
    if (s_fd >= 0) send(s_fd, "K", 1, MSG_NOSIGNAL | MSG_DONTWAIT);
    s_esperar_chave = 1;
}

static void quadro(const uint8_t *m, uint32_t n, int chave, uint64_t t_ns)
{
    atomic_fetch_add(&g_med.recebidos, 1);
    atomic_fetch_add(&g_med.bytes, (int)n);
    atomic_fetch_add(&g_med.t_bytes, (uint32_t)n);
    if (D.c && atomic_load(&D.erro)) {   /* o decodificador quebrou: outro igual, e um quadro inteiro */
        LOGW("video: decodificador com erro, recomeca");
        if (criar_decodificador(D.w, D.h) == 0) pedir_chave();
    }
#ifdef NEXO_FRAME
    if (!D.c && s_quer_w && agora_ms() - s_tentou_ms > 1500 && criar_decodificador(s_quer_w, s_quer_h) == 0) { s_esperar_chave = 1; pedir_chave(); }
#endif
    if (!D.c || (s_esperar_chave && !chave)) {
        perdeu();
        return;
    }
#ifdef NEXO_FRAME
    /* The Frame's decoder reserves its picture memory (4K: over 200 MB) after the first pictures are in: up to 3 s for the
     * first one to come out. Starting over at 8, as on a Quest, would never let it finish at 90 pictures per second. */
    static double abriu_ms;
    static uint32_t entradas_antes;
    const uint32_t en = atomic_load(&D.entradas), sa = atomic_load(&D.saidas);
    if (en < entradas_antes || !en) abriu_ms = agora_ms();
    entradas_antes = en;
    /* after a hitch on Wi-Fi many pictures come in at once; that is no fault of the decoder. Only when it stays behind. */
    static double atras_ms;
    if (!sa || en - sa <= 12) atras_ms = 0;
    else if (!atras_ms) atras_ms = agora_ms();
    const int atrasado = sa ? atras_ms && agora_ms() - atras_ms > 500 : en && agora_ms() - abriu_ms > 3000;
    if (atrasado) atras_ms = 0;
    if (atrasado) LOGW("video: decoder is behind: %u in, %u out, %s %dx%d", en, sa, D.hevc ? "HEVC" : "H.264", D.w, D.h);
    if (atrasado) {
#else
    if (atomic_load(&D.entradas) - atomic_load(&D.saidas) > 8) {   /* a decodeQueueSize > 8 da pagina */
#endif
        LOGW("video: decodificador atrasado, recomeca");
        criar_decodificador(D.w, D.h);
        pedir_chave();
        perdeu();
        return;
    }
    ssize_t i = AMediaCodec_dequeueInputBuffer(D.c, 4000);
    if (i < 0) {   /* sem lugar: joga fora ate o proximo quadro inteiro, sem acumular atraso */
        perdeu();
        pedir_chave();
        return;
    }
    size_t cap = 0;
    uint8_t *dst = AMediaCodec_getInputBuffer(D.c, (size_t)i, &cap);
    if (!dst || cap < n) {
        AMediaCodec_queueInputBuffer(D.c, (size_t)i, 0, 0, 0, 0);
        LOGW("video: quadro de %u bytes nao coube (%zu)", n, cap);
        pedir_chave();
        return;
    }
    memcpy(dst, m, n);
    const int64_t pts = (int64_t)(t_ns / 1000u);
    static unsigned k;
    s_chegou[k & 63].pts = pts;
    s_chegou[k & 63].t = agora_ms();
    k++;
    if (AMediaCodec_queueInputBuffer(D.c, (size_t)i, 0, n, (uint64_t)pts, 0) != AMEDIA_OK) {
        atomic_store(&D.erro, 1);
        return;
    }
    atomic_fetch_add(&D.entradas, 1);
    s_esperar_chave = 0;
}

static void tratar(uint8_t tipo, int chave, int w, int h, uint64_t t, const uint8_t *m, uint32_t n)
{
    if (tipo == 5) {
        LOGI("modulo: %.*s", (int)(n > 900 ? 900 : n), (const char *)m);
    } else if (tipo == 9) {
        LOGI("modulo: quadro cru de %u bytes (ignorado)", n);
    } else if (tipo == 1) {
        const size_t a = D.nsps, b = D.npps;
        static uint8_t sps[sizeof D.sps];
        const int era = D.hevc;
        memcpy(sps, D.sps, sizeof sps);
        ajustes(m, n);
        const int igual = D.c && !atomic_load(&D.erro) && D.w == w && D.h == h && era == D.hevc && a == D.nsps && b == D.npps &&
                          !memcmp(sps, D.sps, a);
        if (!igual && w > 0 && h > 0) {
            if (criar_decodificador(w, h) == 0) pedir_chave();
        }
        s_esperar_chave = 1;
    } else if (tipo == 3) {
        quadro(m, n, chave, t);
    }
}

#ifdef NEXO_FRAME
/* The port the PS5 brings the pictures to can be in the hands of another program: ports this high are also handed out at
 * random. Then no game shows anything. First say who it is, for the log. Then try the port on the addresses of the network
 * alone: that works when the other one only has it inside the headset. */
static _Atomic int s_porta_presa;
int video_porta_presa(void) { return atomic_load(&s_porta_presa); }
static void quem_tem_porta(void)
{
    static const char *const listas[] = {"/proc/net/tcp", "/proc/net/tcp6"};
    char l[512], prog[32], p[300], alvo[64], quer[64];
    for (int i = 0; i < 2; i++) {
        FILE *f = fopen(listas[i], "r");
        while (f && fgets(l, sizeof l, f)) {
            unsigned porta, estado;
            unsigned long inode;
            if (sscanf(l, " %*d: %*[0-9A-Fa-f]:%x %*[0-9A-Fa-f]:%*x %x %*x:%*x %*x:%*x %*x %*u %*d %lu", &porta, &estado, &inode) != 3 || porta != PORTA_VIDEO) continue;
            snprintf(quer, sizeof quer, "socket:[%lu]", inode);
            snprintf(prog, sizeof prog, "a program we cannot see");
            int pid = 0;
            DIR *d = opendir("/proc");
            for (struct dirent *e; d && !pid && (e = readdir(d));) {
                if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
                snprintf(p, sizeof p, "/proc/%s/fd", e->d_name);
                DIR *q = opendir(p);
                for (struct dirent *g; q && !pid && (g = readdir(q));) {
                    snprintf(p, sizeof p, "/proc/%.20s/fd/%.20s", e->d_name, g->d_name);
                    const ssize_t k = readlink(p, alvo, sizeof alvo - 1);
                    if (k > 0) { alvo[k] = 0; if (!strcmp(alvo, quer)) pid = atoi(e->d_name); }
                }
                if (q) closedir(q);
            }
            if (d) closedir(d);
            if (pid) {
                snprintf(p, sizeof p, "/proc/%d/comm", pid);
                FILE *c = fopen(p, "r");
                if (c) { if (fgets(prog, sizeof prog, c)) prog[strcspn(prog, "\n")] = 0; fclose(c); }
            }
            LOGW("video: port %d is used by %s (%d%s), state %u, %s", PORTA_VIDEO, prog, pid, pid == getpid() ? ", us" : "", estado, i ? "ipv6" : "ipv4");
        }
        if (f) fclose(f);
    }
}
static int na_rede(int fd)
{
    struct ifaddrs *r = NULL;
    int ok = -1;
    if (getifaddrs(&r) != 0) return -1;
    const in_addr_t ps5 = rede_ip_ps5();
    for (int volta = 0; volta < 2 && ok != 0; volta++)
        for (struct ifaddrs *i = r; i && ok != 0; i = i->ifa_next) {
            if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !i->ifa_netmask) continue;
            struct sockaddr_in a = *(struct sockaddr_in *)i->ifa_addr;
            const in_addr_t m = ((struct sockaddr_in *)i->ifa_netmask)->sin_addr.s_addr;
            if (ntohl(a.sin_addr.s_addr) >> 24 == 127) continue;
            if (!volta && ((a.sin_addr.s_addr ^ ps5) & m)) continue;     /* the network the PS5 is on goes first */
            a.sin_port = htons(PORTA_VIDEO);
            ok = bind(fd, (struct sockaddr *)&a, sizeof a);
            if (ok == 0) LOGW("video: port %d taken on %s only; pictures can come in", PORTA_VIDEO, i->ifa_name);
        }
    freeifaddrs(r);
    return ok;
}
#endif
static void *servidor(void *x)
{
    (void)x;
    int ouvinte = -1;
    size_t cap = 1 << 20, tem = 0;
    uint8_t *b = malloc(cap);
    for (;;) {
        if (ouvinte < 0) {
            ouvinte = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
            const int sim = 1;
            setsockopt(ouvinte, SOL_SOCKET, SO_REUSEADDR, &sim, sizeof sim);
            struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(PORTA_VIDEO), .sin_addr.s_addr = INADDR_ANY};
            int preso = ouvinte < 0 || bind(ouvinte, (struct sockaddr *)&a, sizeof a) != 0;
#ifdef NEXO_FRAME
            static int vezes;
            if (preso && ouvinte >= 0) {
                if (vezes++ % 15 == 0) quem_tem_porta();
                preso = na_rede(ouvinte) != 0;
            }
            atomic_store(&s_porta_presa, preso && vezes > 2);
#endif
            if (preso || listen(ouvinte, 2) != 0) {
                LOGW("porta video-modulo: erro %d", errno);
                if (ouvinte >= 0) close(ouvinte);
                ouvinte = -1;
                sleep(2);
                continue;
            }
        }
        struct pollfd p[2] = {{.fd = ouvinte, .events = POLLIN}, {.fd = s_fd, .events = POLLIN}};
        if (poll(p, s_fd >= 0 ? 2 : 1, 500) <= 0) continue;
        if (p[0].revents & POLLIN) {
            struct sockaddr_in de;
            socklen_t k = sizeof de;
            const int fd = accept(ouvinte, (struct sockaddr *)&de, &k);
            if (fd >= 0 && !rede_aceito(de.sin_addr.s_addr)) close(fd);
            else if (fd >= 0) {
                if (s_fd >= 0) close(s_fd);
                s_fd = fd;
                atomic_store(&s_fd_cabo, de.sin_addr.s_addr == htonl(INADDR_LOOPBACK));
                tem = 0;
                const int sim = 1, grande = 4 << 20;
                setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &sim, sizeof sim);
                setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &grande, sizeof grande);
                char ip[INET_ADDRSTRLEN];
                inet_ntop(AF_INET, &de.sin_addr, ip, sizeof ip);
                LOGI("video-modulo: PS5 conectou %s", ip);
                rede_anotar_ps5(de.sin_addr.s_addr);
                uint8_t h[32 + 5 + 5 + 5 + 1] = {0};   /* ajuste inicial (como a ponte), a qualidade e um quadro inteiro */
                const uint32_t magia = MAGIA_GVC1, um = 1, kbps = (uint32_t)ajuste_kbps();
                s_folga_kbps = 0;
                memcpy(h, &magia, 4);
                memcpy(h + 4, &um, 4);
                h[32] = 'B';
                memcpy(h + 33, &kbps, 4);
                const uint32_t hw = 0, sei = 1u | (video_por_programa() ? 2u : 0u);
                LOGI("video: asking for %s", sei & 2u ? g_aj.programa ? "software (chosen)" : "software (PS VR1 game)" : "hardware");
                h[37] = 'H';
                memcpy(h + 38, &hw, 4);
                h[42] = 'C';   /* o que este app sabe abrir: 1 = HEVC (o chip do PS5); 2 = a pessoa quer por programa */
                memcpy(h + 43, &sei, 4);
                h[47] = 'K';
                send(fd, h, sizeof h, MSG_NOSIGNAL);
                s_esperar_chave = 1;
                continue;
            }
        }
        if (s_fd < 0 || !(p[1].revents & (POLLIN | POLLHUP | POLLERR))) continue;
        const ssize_t n = recv(s_fd, b + tem, cap - tem, 0);
        if (n <= 0) {
            LOGI("video-modulo: caiu");
            close(s_fd);
            s_fd = -1;
            s_esperar_chave = 1;
            continue;
        }
        tem += (size_t)n;
        size_t usado = 0;
        int ruim = 0;
        while (tem - usado >= 40) {
            const uint8_t *c = b + usado;
            uint32_t magia, bytes;
            uint16_t w, h;
            uint64_t t;
            memcpy(&magia, c, 4);
            memcpy(&w, c + 6, 2);
            memcpy(&bytes, c + 8, 4);
            memcpy(&h, c + 12, 2);
            memcpy(&t, c + 16, 8);
            if (magia != MAGIA_GVC1 || bytes > 16u << 20) { ruim = 1; break; }
            if (tem - usado < 40u + bytes) {
                if (40u + bytes > cap) {   /* quadro maior que a caixa: aumenta */
                    memmove(b, b + usado, tem - usado);
                    tem -= usado;
                    usado = 0;
                    size_t novo = cap;
                    while (novo < 40u + bytes) novo *= 2;
                    uint8_t *nb = realloc(b, novo);
                    if (!nb) { ruim = 1; break; }
                    b = nb;
                    cap = novo;
                }
                break;
            }
            tratar(c[4], c[5] & 1, w, h, t, c + 40, bytes);
            usado += 40u + bytes;
        }
        if (ruim) {
            LOGW("video-modulo: fluxo estranho");
            close(s_fd);
            s_fd = -1;
            tem = 0;
            continue;
        }
        tem -= usado;
        if (usado && tem) memmove(b, b + usado, tem);
    }
    return NULL;
}

void video_largar_wifi(void)   /* a thread do servidor ve o fim e fecha */
{
    if (s_fd < 0 || atomic_load(&s_fd_cabo)) return;
    LOGI("video-modulo: do Wi-Fi para o cabo");
    shutdown(s_fd, SHUT_RDWR);
}

void video_iniciar(void)
{
    pthread_t t;
    if (pthread_create(&t, NULL, servidor, NULL) == 0) pthread_detach(t);
}
