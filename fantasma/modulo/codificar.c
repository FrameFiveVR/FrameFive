/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * O codificador por programa, dentro do modulo do jogo. O espelho compoe a imagem em memoria que a CPU le direto
 * (WB_ONION); uma thread propria converte RGBA->YUV420 e codifica em H.264 com o minih264 (CC0, lieff/minih264).
 * A thread do jogo so entrega o ponteiro do quadro mais novo e segue. Outra thread liga para o Quest e manda o H.264
 * no protocolo da captura (cabecalho de 40 bytes).
 * O modulo nao tem libc; o minih264 so usa memcpy/memset/memmove (o mini.c tem) e assert (NDEBUG). */
#include "modulo.h"
#include "chip.h"
#include "../src/prazo.h"
#include "fila_envio.h"
void fan_video_diagnostico(void);
#include <emmintrin.h>
#define MINIH264_IMPLEMENTATION
#include "../externos/minih264/minih264e.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <unistd.h>

#define COD_PORTA 47361u       /* a ponte escuta aqui; o modulo disca */
#define COD_GOP   60           /* keyframe a cada 60 quadros (1 s) */
#define COD_MAGIA 0x31435647u  /* "GVC1", o mesmo da captura */
/* O maior tamanho que o espelho manda (STREAM60 em espelho.c, jogo a 60): a memoria do codificador
 * e reservada para ele, e trocar de tamanho no meio so reinicia o codificador no mesmo lugar. */
#define COD_MAX_L 3200u
#define COD_MAX_A 1824u

static struct {
    int pronto, desistiu, no_ar;
    unsigned w, h;        /* o que a gente le (1920x1080) */
    unsigned pw, ph;      /* o que o H.264 codifica: multiplo de 16 (1920x1088) */
    void *persist, *scratch;
    uint64_t tam_persist, tam_scratch;   /* o reservado (para o maior tamanho) */
    uint8_t *Y, *U, *V;   /* o quadro YUV da GPU que o codificador esta usando agora */
    uint8_t *saida;       /* copia do quadro codificado, pra mandar sem segurar o encode */
    unsigned saida_tam;
    /* entrega do quadro cru: a thread do jogo escreve, a do codificador le */
    const uint8_t *volatile fila_p[2];   /* os 2 ultimos quadros, por numero par/impar */
    volatile uint64_t fila_t[2];
    volatile unsigned fila_w[2], fila_h[2];   /* o tamanho de cada um (muda com o ritmo do jogo) */
    volatile uint64_t seq;
    uint64_t vista, seq0, cnt;
    /* rede */
    volatile int fd;          /* ligacao viva com a ponte; -1 = nenhuma */
    volatile int precisa_ready, forcar_key, dump;   /* dump: manda 1 quadro cru (embaralhado) pro PC */
    /* medida da janela de 10s */
    uint64_t soma_us, pior_us, bytes, conta_us;
    uint64_t conversao_us, envio_us;
    volatile uint64_t chegou;   /* quando o quadro do jogo ficou pronto */
    uint64_t total_us;          /* soma de (saiu na rede - jogo pronto) */
    unsigned n;
} c;
static pthread_mutex_t s_vtrava = PTHREAD_MUTEX_INITIALIZER;   /* send (encode) x close (rede) no mesmo fd */
static void enviar(uint8_t tipo, const uint8_t *dados, unsigned n, int chave, unsigned w, unsigned h, uint64_t t);


/* Tres trabalhadores persistentes processam fatias junto com a thread
 * do codificador (4 nucleos: o que fazia a conversao ficou livre quando ela foi para a GPU). O callback espera todas antes de liberar o resultado. */
static struct {
    int ativo, pronto;
    void (*funcao)(void *);
    void *dados;
} cod_pool[4];

static void *cod_trabalhador(void *arg)
{
    const unsigned i = (unsigned)(uintptr_t)arg;
    for (;;) {
        if (!__atomic_load_n(&cod_pool[i].ativo, __ATOMIC_ACQUIRE)) {
            usleep(100);
            continue;
        }
        cod_pool[i].funcao(cod_pool[i].dados);
        __atomic_store_n(&cod_pool[i].ativo, 0, __ATOMIC_RELEASE);
    }
    return NULL;
}

static void cod_dividir(void *token, void (*funcao)(void *), void *dados[], int n)
{
    (void)token;
    int paralelos = n - 1;
    if (paralelos > 4) paralelos = 4;
    int iniciados = 0;
    while (iniciados < paralelos && cod_pool[iniciados].pronto) {
        cod_pool[iniciados].funcao = funcao;
        cod_pool[iniciados].dados = dados[iniciados];
        __atomic_store_n(&cod_pool[iniciados].ativo, 1, __ATOMIC_RELEASE);
        iniciados++;
    }
    for (int i = iniciados; i < n; i++) funcao(dados[i]);
    for (int i = 0; i < iniciados; i++)
        while (__atomic_load_n(&cod_pool[i].ativo, __ATOMIC_ACQUIRE))
            usleep(100);
}

static unsigned cod_etapa;
static uint64_t cod_inicio_etapa;
static unsigned cod_kbps = 40000;
static void marcar_etapa(unsigned etapa) { __atomic_store_n(&cod_inicio_etapa, fan_host_now_us(), __ATOMIC_RELAXED); __atomic_store_n(&cod_etapa, etapa, __ATOMIC_RELEASE); }

static uint8_t *reservar(uint64_t n)
{
    n = (n + 0x1fffffull) & ~0x1fffffull;
    int64_t onde = 0;
    void *va = NULL;
    int rc = r_sceKernelAllocateDirectMemory(0, (int64_t)16 << 30, n, 0x200000, 12 /* WB_ONION */, &onde);
    if (rc == 0 && (rc = r_sceKernelMapDirectMemory(&va, n, 0x33, 0, onde, 0x200000)) != 0)
        r_sceKernelReleaseDirectMemory(onde, n);
    return (rc || !va) ? NULL : (uint8_t *)va;
}

/* O espelho da GPU ja entrega o quadro em YUV 4:2:0 linear (Y L x A, depois U e V L/2 x A/2):
 * o codificador le direto, sem converter (antes eram ~15 ms de CPU por quadro). */

/* -- rede: discar pro PC e mandar os quadros ---------------------------------- */

#define SEM_ANDAR_MS 1500            /* nem um byte aceito neste tempo: a ligacao morreu, a linha de rede liga de novo */
/* Em pedacos, com um respiro entre eles: o Wi-Fi perde o fim de uma rajada longa, e cada perda dessas custa um reenvio.
 * A ideia e as medidas sao do Othervisor (GPL-3.0, ps5/libraries/stream_net.c). No cabo sai tudo de uma vez. */
#define PEDACO 16384u
#define RESPIRO_US 200u
#define RESPIRO_MAX_US 1500u         /* o total por quadro: quadros grandes dividem isto */
static int s_no_cabo;
static int enviar_tudo(int fd, const uint8_t *b, unsigned n)
{
    const unsigned pausas = n ? (n - 1) / PEDACO : 0;
    if (!pausas || __atomic_load_n(&s_no_cabo, __ATOMIC_ACQUIRE)) return prazo_mandar(fd, b, n, SEM_ANDAR_MS);
    const unsigned us = pausas * RESPIRO_US > RESPIRO_MAX_US ? RESPIRO_MAX_US / pausas : RESPIRO_US;
    while (n) {
        const unsigned k = n > PEDACO ? PEDACO : n;
        if (prazo_mandar(fd, b, k, SEM_ANDAR_MS) != 0) return -1;
        b += k; n -= k;
        if (n && us >= 20) r_sceKernelUsleep(us);
    }
    return 0;
}

/* FrameFive: a picture of 20 to 45 KB leaves the console at 1 Gbit/s, all at once, and the router has to put it on slower
 * Wi-Fi: what does not fit in its queue is thrown away, and TCP then stands still for 0.3 s (seen 50 times in 4 minutes, while
 * the sound, small packets on the same Wi-Fi, went on). In pieces of 12 KB, 1 ms apart, 45 KB takes 3 ms longer and fits. */
#define PEDACO_WIFI 12288u           /* under PEDACO, so enviar_tudo adds no pause of its own */
static uint32_t s_pausas_us;              /* time slept in the last picture: not the network's fault */
static int enviar_aos_poucos(int fd, const uint8_t *b, unsigned n)
{
    s_pausas_us = 0;
    while (n > PEDACO_WIFI && !__atomic_load_n(&s_no_cabo, __ATOMIC_ACQUIRE)) {
        if (enviar_tudo(fd, b, PEDACO_WIFI) != 0)
            return -1;
        b += PEDACO_WIFI, n -= PEDACO_WIFI;
        const uint64_t de = fan_host_now_us();
        r_sceKernelUsleep(1000);
        s_pausas_us += (uint32_t)(fan_host_now_us() - de);
    }
    return enviar_tudo(fd, b, n);
}

/* um envio no protocolo da captura: 40 bytes de cabecalho + conteudo */
static void enviar(uint8_t tipo, const uint8_t *dados, unsigned n, int chave, unsigned w, unsigned h, uint64_t t)
{
    pthread_mutex_lock(&s_vtrava);
    const int fd = c.fd;
    if (fd >= 0) {
        uint8_t cab[40];
        memset(cab, 0, sizeof cab);
        *(uint32_t *)(cab + 0) = COD_MAGIA;
        cab[4] = tipo;
        cab[5] = (uint8_t)(chave ? 1 : 0);
        *(uint16_t *)(cab + 6) = (uint16_t)w;
        *(uint32_t *)(cab + 8) = n;
        *(uint16_t *)(cab + 12) = (uint16_t)h;
        *(uint64_t *)(cab + 16) = t;
        if (enviar_tudo(fd, cab, sizeof cab) != 0 || (n && enviar_aos_poucos(fd, dados, n) != 0)) {
            fan_host_log("codificar: o Quest parou de receber (erro %d); ligo de novo", errno);
            const struct linger ja = {.l_onoff = 1, .l_linger = 0};
            setsockopt(fd, SOL_SOCKET, SO_LINGER, &ja, sizeof ja);      /* o que ficou na fila nao serve mais */
            close(fd);
            c.fd = -1;   /* a thread de rede reconecta */
        }
    }
    pthread_mutex_unlock(&s_vtrava);
}

static fila_envio s_fe;
static unsigned s_ligacao;               /* sobe a cada ligacao nova: o que sobrou da antiga nao vai para a nova */
static uint32_t s_durou, s_media_envio;  /* o ultimo envio e a media movel, em us */
static uint32_t s_fe_cheias;
static void notar_preso(uint32_t durou)   /* a hitch the person sees: note when and how long */
{
    static unsigned presos;
    if (durou > 60000u && ++presos <= 200)
        fan_host_log("codificar: envio preso %u ms aos %llu s (%u)", (unsigned)(durou / 1000u),
                     (unsigned long long)(fan_host_now_us() / 1000000u), presos);
}
static void *cod_mandar(void *x)
{
    (void)x;
    for (;;) {
        if (fe_vazia(&s_fe)) { r_sceKernelUsleep(200); continue; }
        const unsigned i = s_fe.mandados % FE_VAGAS;
        const uint64_t t0 = fan_host_now_us();
        if (c.fd >= 0 && s_fe.v[i].ligacao == __atomic_load_n(&s_ligacao, __ATOMIC_ACQUIRE)) {
            const uint8_t *b = s_fe.mem + (size_t)i * FE_TAM;
            if (s_fe.v[i].cabecalho) enviar(1, b, s_fe.v[i].n, 1, s_fe.v[i].w, s_fe.v[i].h, s_fe.v[i].t);
            enviar(3, b, s_fe.v[i].n, s_fe.v[i].chave, s_fe.v[i].w, s_fe.v[i].h, s_fe.v[i].t);
        } else if (s_fe.v[i].cabecalho)      /* o cabecalho se perdeu com a ligacao antiga: outro, com um quadro inteiro */
            c.precisa_ready = c.forcar_key = 1;
        const uint64_t agora = fan_host_now_us();
        const uint32_t inteiro = (uint32_t)(agora - t0), durou = inteiro > s_pausas_us ? inteiro - s_pausas_us : 0;
        notar_preso(durou);
        const uint32_t vale = durou < FAN_FRAME_US * 4u ? durou : (uint32_t)FAN_FRAME_US * 4u;
        __atomic_store_n(&s_media_envio, (s_media_envio * 7u + vale) / 8u, __ATOMIC_RELEASE);
        if (durou > __atomic_load_n(&s_durou, __ATOMIC_RELAXED)) __atomic_store_n(&s_durou, durou, __ATOMIC_RELAXED);
        __atomic_add_fetch(&c.envio_us, durou, __ATOMIC_RELAXED);
        __atomic_add_fetch(&c.total_us, agora - s_fe.v[i].chegou, __ATOMIC_RELAXED);
        fe_tirar(&s_fe);
    }
    return NULL;
}

static void *cod_rede(void *x)
{
    (void)x;
    unsigned falou = 0;
    uint64_t diagnostico = 0;
    unsigned bytes_bitrate = 0, bitrate = 0;
    int vez_cabo = 1;
    int hw_vem = 0;                       /* "H": os 4 bytes que vem sao o modo hardware, nao o bitrate */
    while (!c.desistiu) {
        const uint64_t agora_diag = fan_host_now_us();
        if (agora_diag - diagnostico > 3000000) {
            diagnostico = agora_diag;
            fan_video_diagnostico();
            fan_host_log("diagnostico video: etapa %u ha %llu ms, quadros recebidos %llu, trabalhador %d",
                __atomic_load_n(&cod_etapa, __ATOMIC_ACQUIRE),
                (unsigned long long)((agora_diag - __atomic_load_n(&cod_inicio_etapa, __ATOMIC_RELAXED)) / 1000),
                (unsigned long long)__atomic_load_n(&c.seq, __ATOMIC_ACQUIRE),
                __atomic_load_n(&cod_pool[0].ativo, __ATOMIC_ACQUIRE) + __atomic_load_n(&cod_pool[1].ativo, __ATOMIC_ACQUIRE) +
                __atomic_load_n(&cod_pool[2].ativo, __ATOMIC_ACQUIRE));
        }
        if (c.fd >= 0) {   /* ja ligado: fica lendo pedidos de keyframe ('K') e detecta queda */
            struct pollfd p = {.fd = c.fd, .events = POLLIN};
            const int rc = poll(&p, 1, 500);
            if (rc > 0) {
                uint8_t b[32];
                const ssize_t n = recv(c.fd, b, sizeof b, 0);
                if (n <= 0) {
                    pthread_mutex_lock(&s_vtrava);
                    if (c.fd >= 0) { close(c.fd); c.fd = -1; }
                    pthread_mutex_unlock(&s_vtrava);
                } else {
                    for (ssize_t i = 0; i < n; i++) {
                        if (bytes_bitrate) {
                            bitrate |= (unsigned)b[i] << (8 * (4 - bytes_bitrate));
                            if (--bytes_bitrate == 0 && hw_vem == 2) {      /* "C": o que o app do Quest sabe abrir (1 = HEVC) e quer (2 = por programa) */
                                if (bitrate & 1) chip_quest_entende();
                                chip_preferir_programa((bitrate & 2) != 0);   /* 2 = a pessoa escolheu "Software" */
                            } else if (bytes_bitrate == 0 && hw_vem) {   /* modo hardware: 1 liga, 0 desliga */
                                extern int g_cod_hw;
                                if (__atomic_exchange_n(&g_cod_hw, bitrate ? 1 : 0, __ATOMIC_ACQ_REL) != (bitrate ? 1 : 0))
                                    fan_host_log("codificar: modo %s", bitrate ? "hardware (a captura do PS5)" : "software");
                            } else if (bytes_bitrate == 0) {
                                if (bitrate >= 5000 && bitrate <= 200000) {   /* o app oferece ate 100 no Wi-Fi e 200 no cabo */
                                    __atomic_store_n(&cod_kbps, bitrate, __ATOMIC_RELEASE);
                                    fan_host_log("codificar: qualidade %u kbps", bitrate);
                                }
                            }
                            continue;
                        }
                        if (b[i] == 'B') { bitrate = 0; bytes_bitrate = 4; hw_vem = 0; continue; }
                        if (b[i] == 'H') { bitrate = 0; bytes_bitrate = 4; hw_vem = 1; continue; }
                        if (b[i] == 'C') { bitrate = 0; bytes_bitrate = 4; hw_vem = 2; continue; }
                        if (b[i] == 'K') c.forcar_key = 1;
                        if (b[i] == 'D') c.dump = 1;
                    }
                }
            }
            continue;
        }
        /* o Quest no cabo: o residente atende em 127.0.0.1 (residente/cabo.c). Sem cabo a porta esta fechada, a recusa
         * vem na hora, e a vez e do Wi-Fi. */
        const int cabo = vez_cabo;
        vez_cabo = !cabo;
        const uint32_t ip = __atomic_load_n(&fan_cabecalho.pc_ip, __ATOMIC_RELAXED);   /* o residente troca se o Quest mudar de endereco */
        cab_rede_ip(ip);
        if (!cabo && !ip) { r_sceKernelUsleep(1000000); continue; }
        const int fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0) { r_sceKernelUsleep(500000); continue; }
        struct sockaddr_in a;
        memset(&a, 0, sizeof a);
        a.sin_family = AF_INET;
        a.sin_port = htons(COD_PORTA);
        a.sin_addr.s_addr = cabo ? htonl(INADDR_LOOPBACK) : ip;
        /* A fila de envio nasce com 32 KB no PS5 (medido no 14.23) e um quadro em 4K passa de 80. Com ela cheia, nada novo sai
         * depois de uma perda no fim dela: o Quest nao tem como avisar, e o PS5 so reenvia quando a espera de 230 ms vence.
         * 256 KB = uns tres quadros. No cabo fica como era. */
        const int cabem = 256 * 1024;
        if (!cabo && setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &cabem, sizeof cabem) != 0)
            fan_host_log("codificar: a fila de envio ficou como estava (erro %d)", errno);
        if (prazo_ligar(fd, (const struct sockaddr *)&a, sizeof a, 1500) != 0) {
            const int por = errno;
            static unsigned ditas;
            if (!cabo && ditas < 40 && ditas++ % 4 == 0)
                fan_host_log("codificar: o Quest nao atende pela rede (erro %d); volto a tentar o cabo", por);
            close(fd);
            if (!cabo) r_sceKernelUsleep(300000);
            continue;
        }
        const int sim = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &sim, sizeof sim);
        if (!cabo) {                     /* a fila de video do Wi-Fi (WMM), na frente dos downloads da casa */
            const int fila = 5 << 5;
            if (setsockopt(fd, IPPROTO_IP, IP_TOS, &fila, sizeof fila) != 0)
                fan_host_log("codificar: sem a fila de video do Wi-Fi (erro %d)", errno);
        }
        __atomic_store_n(&s_no_cabo, cabo, __ATOMIC_RELEASE);
        /* a ponte manda 32 bytes de ajuste (como pra captura); le e ignora, sem travar */
        uint8_t lixo[32];
        struct pollfd p = {.fd = fd, .events = POLLIN};
        const int veio = poll(&p, 1, cabo ? 1500 : 500) > 0 ? (int)recv(fd, lixo, sizeof lixo, 0) : -1;
        if (cabo && veio <= 0) { close(fd); continue; }       /* no cabo, mas com o app do Quest fechado */
        vez_cabo = 1;
        bytes_bitrate = 0;
        __atomic_add_fetch(&s_ligacao, 1, __ATOMIC_RELEASE);
        c.precisa_ready = 1;
        c.fd = fd;
        if (falou != 1u + (unsigned)cabo)
            fan_host_log("codificar: ligado ao Quest %s", cabo ? "pelo CABO" : "pela rede");
        falou = 1u + (unsigned)cabo;
    }
    return NULL;
}

static void parametros(H264E_create_param_t *cp, unsigned pw, unsigned ph)
{
    memset(cp, 0, sizeof *cp);
    cp->width = (int)pw; cp->height = (int)ph; cp->gop = COD_GOP; cp->const_input_flag = 0;
    cp->max_threads = 4;   /* 5 nucleos disputou com o jogo: 15 ms por quadro e so 65 quadros/s */
    cp->run_func_in_thread = cod_dividir;
}

/* O espelho trocou o tamanho (o jogo mudou de ritmo): o codificador recomeca no mesmo lugar, com chave e
 * cabecalho novos (o app do Quest refaz o decodificador quando o tamanho no cabecalho muda). 0 = pronto. */
static int trocar_tamanho(unsigned w, unsigned h)
{
    if ((w | h) & 15) return -1;
    H264E_create_param_t cp;
    parametros(&cp, w, h);
    int sp = 0, ss = 0;
    if (H264E_sizeof(&cp, &sp, &ss) || (uint64_t)sp > c.tam_persist || (uint64_t)ss > c.tam_scratch) {
        fan_host_log("codificar: %ux%u nao cabe no reservado; fica %ux%u", w, h, c.w, c.h);
        return -1;
    }
    if (H264E_init((H264E_persist_t *)c.persist, &cp)) {
        fan_host_log("codificar: init %ux%u falhou", w, h);
        c.desistiu = 1;
        return -1;
    }
    fan_host_log("codificar: tamanho %ux%u -> %ux%u", c.w, c.h, w, h);
    c.w = c.pw = w;
    c.h = c.ph = h;
    c.cnt = 0;               /* o proximo e chave */
    c.precisa_ready = 1;     /* e vai com o cabecalho (tipo 1) de novo */
    return 0;
}

/* -- a memoria da compressao por programa: 75 MB para 3200x1824, na memoria emprestada pelo jogo (chip.c) ou do sistema.
 * Sai quando o chip abre e volta quando ele fecha. So a thread do codificador mexe aqui. */
int g_cod_pequeno;                 /* 1 = nao coube a imagem maior: o espelho manda 2688x1536 */
static int s_do_jogo;              /* a memoria e a emprestada */
static void programa_largar(void)
{
    if (!c.persist || !s_do_jogo) return;
    c.persist = c.scratch = NULL;
    c.saida = NULL;
    chip_soltar_programa();
}
static int programa_montar(unsigned w, unsigned h)
{
    static uint64_t tentou;
    static int dita;
    if (c.persist) return 0;
    const uint64_t agora = fan_host_now_us();
    if (agora - tentou < 500000) return -1;
    tentou = agora;
    for (; g_cod_pequeno < 2; g_cod_pequeno++) {
        const unsigned mw = g_cod_pequeno ? 2688u : COD_MAX_L, mh = g_cod_pequeno ? 1536u : COD_MAX_A;
        H264E_create_param_t cp;
        int sp = 0, ss = 0;
        parametros(&cp, mw, mh);
        if (H264E_sizeof(&cp, &sp, &ss)) continue;
        const uint64_t a_sp = ((uint64_t)sp + 15) & ~15ull, a_ss = ((uint64_t)ss + 15) & ~15ull, saida = 2u * 1024u * 1024u;
        uint8_t *b = chip_guardar_programa(a_sp + a_ss + saida + 64);
        s_do_jogo = b != NULL;
        if (!b) b = reservar(a_sp + a_ss + saida + 64);
        if (!b) continue;
        if (!dita++ || g_cod_pequeno)
            fan_host_log("codificar: %llu MiB %s, ate %ux%u", (unsigned long long)((a_sp + a_ss + saida) >> 20),
                         s_do_jogo ? "na memoria do jogo" : "do sistema", mw, mh);
        c.scratch = b + a_sp;
        c.tam_persist = a_sp; c.tam_scratch = a_ss;
        c.saida = b + a_sp + a_ss;
        c.saida_tam = (unsigned)saida;
        c.persist = b;
        if (w > mw || h > mh) return -1;          /* o espelho ja vai mandar menor */
        c.w = c.h = 0;                            /* obriga a comecar de novo neste tamanho */
        return trocar_tamanho(w, h);
    }
    g_cod_pequeno = 0;
    fan_host_log("codificar: sem memoria agora; tento de novo");
    return -1;
}

/* a thread dedicada: pega o quadro mais novo, converte, codifica, mede e manda pela rede. */
static int s_lendo;                /* 1 = a thread do codificador pode estar lendo uma imagem do espelho */
void cod_esquecer(void)
{
    for (int i = 0; i < 2; i++)
        __atomic_store_n(&c.fila_p[i], NULL, __ATOMIC_SEQ_CST);
    for (int i = 0; i < 1000 && __atomic_load_n(&s_lendo, __ATOMIC_SEQ_CST); i++)
        r_sceKernelUsleep(1000);
}
static void *cod_laco(void *x)
{
    (void)x;
    while (!c.desistiu) {
        __atomic_store_n(&s_lendo, 0, __ATOMIC_SEQ_CST);
        chip_cuidar(__atomic_load_n(&cod_kbps, __ATOMIC_ACQUIRE), programa_largar);
        const uint64_t s = __atomic_load_n(&c.seq, __ATOMIC_ACQUIRE);
        chip_entrou(s);
        if (s == c.vista) { r_sceKernelUsleep(300); continue; }
        /* Fila de 2: um quadro que chega enquanto o anterior ainda comprime espera a vez, em vez de ser trocado pelo
           seguinte (perdiam-se ~5 por s nos quadros mais pesados). Mais de 2 atrasados: pula para o penultimo. */
        if (s - c.vista > 2) c.vista = s - 2;
        const unsigned v = (unsigned)(c.vista++ & 1);
        __atomic_store_n(&s_lendo, 1, __ATOMIC_SEQ_CST);
        const uint8_t *p = __atomic_load_n(&c.fila_p[v], __ATOMIC_SEQ_CST);
        if (!p) continue;
        const uint64_t chegou = __atomic_load_n(&c.fila_t[v], __ATOMIC_RELAXED);
        const unsigned fw = c.fila_w[v], fh = c.fila_h[v];
        /* o chip de video ou a compressao por programa: na troca, um quadro inteiro com os cabecalhos de novo */
        unsigned cw = 0, ch = 0;
        const int no_chip = chip_tamanho(&cw, &ch);
        static int era_chip;
        if (no_chip != era_chip) {
            era_chip = no_chip;
            c.precisa_ready = 1;
            c.forcar_key = 1;
        }
        if (no_chip ? fw != cw || fh != ch : fw > COD_MAX_L || fh > COD_MAX_A)
            continue;                                    /* ainda do tamanho antigo: o proximo ja vem certo */
        if (!no_chip && (chip_ocupa() || chip_esperar(c.fd >= 0) || programa_montar(fw, fh) != 0))
            continue;                                    /* a memoria esta com o chip abrindo, ou ainda nao ha */
        if (!no_chip && (fw != c.w || fh != c.h) && trocar_tamanho(fw, fh) != 0) {
            if (c.desistiu) return NULL;
            continue;        /* esse tamanho nao da: pula o quadro */
        }
        if (__atomic_exchange_n(&c.dump, 0, __ATOMIC_RELAXED) && c.fd >= 0) {
            enviar(9, p, fw * fh * 3u / 2u, 0, fw, fh, fan_host_now_us() * 1000u);   /* 1 quadro YUV cru */
            fan_host_log("codificar: mandei quadro cru (YUV %ux%u)", fw, fh);
        }
        marcar_etapa(1);
        c.Y = (uint8_t *)p;
        c.U = c.Y + (size_t)c.w * c.h;
        c.V = c.U + (size_t)(c.w / 2) * (c.h / 2);
        const int forcado = __atomic_exchange_n(&c.forcar_key, 0, __ATOMIC_RELAXED);
        int chave = forcado || (c.cnt % COD_GOP) == 0;
        H264E_io_yuv_t io;
        io.yuv[0] = c.Y; io.stride[0] = (int)c.pw;
        io.yuv[1] = c.U; io.stride[1] = (int)c.pw / 2;
        io.yuv[2] = c.V; io.stride[2] = (int)c.pw / 2;
        H264E_run_param_t rp;
        memset(&rp, 0, sizeof rp);
        rp.encode_speed = 7;   /* 10 desligava o filtro de bordas dos blocos e a busca fina de movimento; 2..7 tem os dois */
        rp.frame_type = chave ? H264E_FRAME_TYPE_KEY : H264E_FRAME_TYPE_DEFAULT;
        /* A qualidade cabe no tempo. Medido no Synapse (3200x1824): 33 a 50 KB por quadro levam 6 ms, 150 KB
         * levam 15 ms + 6 ms de envio; a 70000 kbps e 60 quadros/s sao 146 KB por quadro, mais que a batida de 16,7 ms, e
         * saiam 47 quadros de 54. A fracao dos bytes pedidos desce enquanto comprimir + enviar passa de 7/8 da batida
         * (media movel) e volta a subir quando sobra tempo. Com 3/4 a fracao ia ao piso (25%) e ficava la: no jogo o
         * quadro leva 12,3 ms mesmo com 33 KB, entao 12,5 ms nunca sobravam e a imagem perdia qualidade a toa. */
        static uint32_t fracao = 1024, media_us;         /* fracao em 1/1024 */
        static uint64_t fracao_soma, fracao_n;
        rp.desired_frame_bytes = (int)((uint64_t)__atomic_load_n(&cod_kbps, __ATOMIC_ACQUIRE) * 125u * FAN_FRAME_US / 1000000u * fracao / 1024u);   /* kbps -> bytes por batida do headset */
        rp.qp_min = 10;   /* 18 travava a qualidade antes de gastar os bits pedidos */ rp.qp_max = 51;
        unsigned char *out = NULL;
        int ns = 0;
        const uint64_t t0 = fan_host_now_us();
        marcar_etapa(2);
        static uint32_t chip_fracao = 1024, chip_envio;  /* 1/1024 da taxa pedida; o que a rede levou por quadro */
        static uint64_t copia_soma;
        int e = 0;
        if (no_chip) {
            unsigned n = 0;
            uint32_t copia = 0;
            e = chip_comprimir(p, forcado, (uint32_t)((uint64_t)__atomic_load_n(&cod_kbps, __ATOMIC_ACQUIRE) * chip_fracao / 1024u),
                               cod_dividir, &out, &n, &chave, &copia);
            if (e) { marcar_etapa(4); continue; }        /* chip_cuidar fecha, e o programa assume */
            ns = (int)n;
            copia_soma += copia;
        } else
            e = H264E_encode((H264E_persist_t *)c.persist, (H264E_scratch_t *)c.scratch, &rp, &io, &out, &ns);
        const uint64_t dt = fan_host_now_us() - t0;
        if (e) { fan_host_log("codificar: erro %d", e); c.desistiu = 1; return NULL; }
        c.cnt++;

        marcar_etapa(3);
        const uint64_t inicio_envio = fan_host_now_us();
        int na_fila = 0;
        if (no_chip && !s_fe.mem) {      /* uma vez: a fila e a linha que manda; sem memoria ou linha, manda daqui mesmo */
            static int tentou;
            pthread_t t;
            uint8_t *m = tentou++ || fan_cabecalho.opcoes & MOD_OP_POUPA ? NULL :   /* 6 MB: not for the games that run out of it */
                         reservar((uint64_t)FE_VAGAS * FE_TAM);
            if (m) {
                s_fe.mem = m;
                if (pthread_create(&t, NULL, cod_mandar, NULL) == 0) pthread_detach(t);
                else s_fe.mem = NULL;
            }
            if (tentou == 1) fan_host_log("codificar: envio %s", s_fe.mem ? "em linha separada" : "na mesma linha (sem memoria)");
        }
        /* manda pela rede (copia pra soltar o encode; o minih264 reusa o buffer no proximo quadro) */
        if (no_chip && s_fe.mem && c.fd >= 0 && ns > 0 && (unsigned)ns <= FE_TAM) {
            if (fe_cheia(&s_fe)) {
                s_fe_cheias++;
                while (fe_cheia(&s_fe)) r_sceKernelUsleep(200);      /* prazo_mandar desiste em 1,5 s: nunca e para sempre */
            }
            const unsigned lig = __atomic_load_n(&s_ligacao, __ATOMIC_ACQUIRE);
            const int cab = chave && c.precisa_ready;
            if (cab) c.precisa_ready = 0;
            fe_por(&s_fe, out, (unsigned)ns, chave, cab, fw, fh, fan_host_now_us() * 1000u, chegou, lig);
            na_fila = 1;
        } else if (s_fe.mem && ({ while (!fe_vazia(&s_fe)) r_sceKernelUsleep(200); 0; })) {     /* o que esta na fila sai antes */
        } else if (no_chip && c.fd >= 0 && ns > 0) {            /* a saida do chip vale ate o proximo quadro: vai direto */
            const uint64_t t = fan_host_now_us() * 1000u;
            if (chave && c.precisa_ready) { c.precisa_ready = 0; enviar(1, out, (unsigned)ns, 1, fw, fh, t); }
            enviar(3, out, (unsigned)ns, chave, fw, fh, t);
        } else if (c.fd >= 0 && ns > 0 && (unsigned)ns <= c.saida_tam) {
            memcpy(c.saida, out, (unsigned)ns);
            const uint64_t t = fan_host_now_us() * 1000u;
            if (chave && c.precisa_ready) { c.precisa_ready = 0; enviar(1, c.saida, (unsigned)ns, 1, c.pw, c.ph, t); }
            enviar(3, c.saida, (unsigned)ns, chave, c.pw, c.ph, t);
        }
        if (no_chip) {
            /* No chip o tamanho do quadro quase nao muda o tempo de comprimir: quem manda na taxa e a rede. Passou de
             * 1/3 da batida enviando (media movel), a taxa desce; sobrou, sobe devagar. */
            const uint32_t alvo = FAN_FRAME_US / 3u, inteiro = (uint32_t)(fan_host_now_us() - inicio_envio);
            const uint32_t durou = inteiro > s_pausas_us ? inteiro - s_pausas_us : 0;
            if (!na_fila)
                notar_preso(durou);
            const uint32_t envio = durou < FAN_FRAME_US * 4u ? durou : FAN_FRAME_US * 4u;   /* uma queda nao derruba a taxa por minutos */
            chip_envio = na_fila ? __atomic_load_n(&s_media_envio, __ATOMIC_ACQUIRE) : (chip_envio * 7u + envio) / 8u;
            if (chip_envio > alvo && chip_fracao > 146)
                chip_fracao = chip_fracao * 31u / 32u;
            else if (chip_envio < alvo * 3u / 4u && chip_fracao < 1024)
                chip_fracao = chip_fracao * 257u / 256u + 1u > 1024u ? 1024u : chip_fracao * 257u / 256u + 1u;
            fracao_soma += chip_fracao;
            fracao_n++;
        } else {
            const uint32_t gasto = (uint32_t)(dt + (fan_host_now_us() - inicio_envio)), alvo = FAN_FRAME_US * 7u / 8u;
            media_us = media_us ? (media_us * 7u + gasto) / 8u : gasto;
            if (media_us > alvo && fracao > 256)
                fracao = fracao * 31u / 32u;
            else if (media_us < alvo * 15u / 16u && fracao < 1024)
                fracao = fracao * 129u / 128u + 1u > 1024u ? 1024u : fracao * 129u / 128u + 1u;
            fracao_soma += fracao;
            fracao_n++;
        }

        if (!na_fila) {
            __atomic_add_fetch(&c.envio_us, fan_host_now_us() - inicio_envio, __ATOMIC_RELAXED);
            __atomic_add_fetch(&c.total_us, fan_host_now_us() - chegou, __ATOMIC_RELAXED);
        }
        marcar_etapa(4);
        c.soma_us += dt;
        if (dt > c.pior_us) c.pior_us = dt;
        c.bytes += (unsigned)ns;
        c.n++;
        const uint64_t agora = fan_host_now_us();
        if (agora - c.conta_us >= 10000000 && c.n) {
            const double seg = (double)(agora - c.conta_us) / 1e6;
            const uint64_t entraram = s - c.seq0;
            fan_host_log("codificar: entraram %.1f/s, codificados %.1f/s (medio %.2f ms, pior %.2f ms), %.1f KB/quadro, rede %s",
                         (double)entraram / seg, (double)c.n / seg, (double)c.soma_us / c.n / 1000.0,
                         (double)c.pior_us / 1000.0, (double)c.bytes / 1024.0 / c.n, c.fd >= 0 ? "ligada" : "sem PC");
            fan_host_log("tempos: envio %.2f ms; do quadro do jogo pronto ate sair na rede %.2f ms", (double)c.envio_us / c.n / 1000.0,
                         (double)c.total_us / c.n / 1000.0);
            if (no_chip)
                fan_host_log("chip: %ux%u, %.1f Mbps, copiar %.2f ms, comprimir %.2f ms, taxa %u%% do pedido", fw, fh,
                             (double)c.bytes * 8.0 / 1e6 / seg, (double)copia_soma / c.n / 1000.0,
                             (double)(c.soma_us - copia_soma) / c.n / 1000.0, chip_fracao * 100u / 1024u);
            if (s_fe.mem) {
                fan_host_log("fila de envio: pior envio %.1f ms, cheia %u vezes", (double)__atomic_exchange_n(&s_durou, 0, __ATOMIC_RELAXED) / 1000.0, s_fe_cheias);
                s_fe_cheias = 0;
#ifdef __FreeBSD__                           /* os campos sao do sistema do PS5: no PC (testes) nao existem */
                struct tcp_info ti;          /* o que a rede fez: reenvios desde que ligou, e quanto o PS5 espera para reenviar */
                socklen_t tk = sizeof ti;
                memset(&ti, 0, sizeof ti);
                const int tfd = c.fd;
                int fila_so = -1;
                socklen_t fk = sizeof fila_so;
                if (tfd >= 0) getsockopt(tfd, SOL_SOCKET, SO_SNDBUF, &fila_so, &fk);
                if (tfd >= 0 && getsockopt(tfd, IPPROTO_TCP, TCP_INFO, &ti, &tk) == 0)
                    fan_host_log("rede do video: %u reenvios, espera %u us, ida e volta %u us (varia %u), janela %u, do Quest %u, zerou %u, fila %d",
                                 ti.tcpi_snd_rexmitpack, ti.tcpi_rto, ti.tcpi_rtt, ti.tcpi_rttvar, ti.tcpi_snd_cwnd, ti.tcpi_snd_wnd, ti.tcpi_snd_zerowin, fila_so);
                else if (tfd >= 0) fan_host_log("rede do video: sem medida (erro %d)", errno);
#endif
            }
            copia_soma = 0;
            fan_host_log("codificar: qualidade usada %.0f%% do pedido (%u kbps) para caber em 7/8 da batida",
                         fracao_n ? (double)fracao_soma / (double)fracao_n * 100.0 / 1024.0 : 100.0, cod_kbps);
            fracao_soma = fracao_n = 0;
            c.total_us = 0;
            c.conversao_us = c.envio_us = 0;
            c.conta_us = agora; c.seq0 = s;
            c.n = 0; c.soma_us = c.pior_us = c.bytes = 0;
        }
    }
    return NULL;
}

/* chamada pela thread do jogo a cada quadro pronto: so entrega o ponteiro e volta. */
void cod_medir(const uint8_t *rgba, unsigned w, unsigned h, uint64_t chegou_us)
{
    if (c.desistiu)
        return;
    if (!c.pronto) {
        if ((w | h) & 15) { c.desistiu = 1; fan_host_log("codificar: %ux%u nao e multiplo de 16", w, h); return; }
        pthread_t trabalhador;
        for (unsigned i = 0; i < 3; i++) {
            cod_pool[i].pronto = pthread_create(&trabalhador, NULL, cod_trabalhador, (void *)(uintptr_t)i) == 0;
            if (cod_pool[i].pronto) pthread_detach(trabalhador);
        }
        fan_host_log("codificar: quatro fatias, trabalhadores %d %d %d", cod_pool[0].pronto, cod_pool[1].pronto, cod_pool[2].pronto);
        c.fd = -1;
        c.conta_us = fan_host_now_us();
        c.pronto = 1;

        pthread_t t;
        if (pthread_create(&t, NULL, cod_laco, NULL) != 0) { c.desistiu = 1; fan_host_log("codificar: sem thread"); return; }
        pthread_detach(t);
        if (pthread_create(&t, NULL, cod_rede, NULL) == 0)
            pthread_detach(t);
        c.no_ar = 1;
        fan_host_log("codificar: ligado %ux%u, thread dedicada + rede", w, h);
    }
    const unsigned v = (unsigned)(__atomic_load_n(&c.seq, __ATOMIC_ACQUIRE) & 1);
    c.fila_w[v] = w;
    c.fila_h[v] = h;
    __atomic_store_n(&c.fila_t[v], chegou_us, __ATOMIC_RELAXED);
    __atomic_store_n(&c.fila_p[v], rgba, __ATOMIC_RELEASE);
    __atomic_add_fetch(&c.seq, 1, __ATOMIC_RELEASE);
}
