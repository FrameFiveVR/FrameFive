/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
 * O que entra no jogo: as respostas de fantasma.c ligadas aos nomes da Sony.
 * O residente troca enderecos na tabela de importacao do jogo; nenhum byte das
 * bibliotecas da Sony nem do codigo do jogo muda. Quem procura funcoes pelo nome
 * (sceKernelDlsym) tambem passa por aqui. */
#include "elastico.h"
#include "modulo.h"
#include "avisos.h"
#include "abertura.h"
#include "com_imagem.h"
#ifdef FAN_MEDIR_CODIFICADOR
#define OFERTA_SO_NUMEROS
#include "chip.h"
#include "oferta.h"
#endif
#include "../build/modulo/nids.h"

#define X(lib, ret, nome, args) ret (*r_##nome) args;
REAIS(X)
#undef X

mod_conversa g_conversa;

/* -- funcoes de VR que ainda nao conhecemos: recusadas, e anotadas uma vez ----- */
static int vazia(int i)
{
    static uint8_t disse[MOD_VAZIAS];
    if (!__atomic_exchange_n(&disse[i], 1, __ATOMIC_RELAXED))
        fan_host_log("[falta] o jogo chamou %s", g_conversa.vazia[i]);
    return FAN_ERROR;
}
#define V1(n) static int vazia_##n(void) { return vazia(0##n); }
#define V8(d) V1(d##0) V1(d##1) V1(d##2) V1(d##3) V1(d##4) V1(d##5) V1(d##6) V1(d##7)
V8(0) V8(1) V8(2) V8(3) V8(4) V8(5) V8(6) V8(7)
#define E1(n) vazia_##n,
#define E8(d) E1(d##0) E1(d##1) E1(d##2) E1(d##3) E1(d##4) E1(d##5) E1(d##6) E1(d##7)
static int (*const k_vazias[MOD_VAZIAS])(void) = {E8(0) E8(1) E8(2) E8(3) E8(4) E8(5) E8(6) E8(7)};

static void *vazia_para(const char *nome)
{
    for (;;) {
        uint32_t n = __atomic_load_n(&g_conversa.vazias, __ATOMIC_ACQUIRE);
        for (uint32_t i = 0; i < n && i < MOD_VAZIAS; i++)
            if (!strcmp(g_conversa.vazia[i], nome))
                return (void *)k_vazias[i];
        if (n >= MOD_VAZIAS)
            return (void *)k_vazias[MOD_VAZIAS - 1];
        if (!__atomic_compare_exchange_n(&g_conversa.vazias, &n, n + 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED))
            continue;
        size_t l = strlen(nome);
        if (l > sizeof g_conversa.vazia[0] - 1)
            l = sizeof g_conversa.vazia[0] - 1;
        memcpy(g_conversa.vazia[n], nome, l);
        return (void *)k_vazias[n];
    }
}

/* -- quando o jogo quebra: o residente anota onde foi, e a queda segue como seria sem nos ---
 * Daqui so se escreve em g_conversa.queda: a linha que quebrou pode estar com a trava do log. */
typedef struct { void *f; int32_t opcoes; uint32_t mascara[4]; } acao;   /* struct sigaction do FreeBSD */
static const int k_sinais[] = {11, 10, 4, 8, 5, 6};                       /* SEGV BUS ILL FPE TRAP ABRT */
#define NSINAIS (sizeof k_sinais / sizeof k_sinais[0])
static acao s_antiga[NSINAIS];
static void quebrou(int sinal, const uint64_t *info, const uint64_t *ctx)
{
    uint32_t era = 0;
    if (__atomic_compare_exchange_n(&g_conversa.queda_sinal, &era, (uint32_t)sinal, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        g_conversa.queda_end = info ? info[3] : 0;                        /* si_addr */
        /* o console tem espaco a mais antes dos registradores: acha pelos seletores, cs e ss */
        for (int i = 2; ctx && i <= 16; i++)
            if ((ctx[i + 21] & 0xffff) == 0x43 && (ctx[i + 24] & 0xffff) == 0x3b) {
                memcpy(g_conversa.queda_r, ctx + i, sizeof g_conversa.queda_r);
                break;
            }
        __atomic_store_n(&g_conversa.queda, 1, __ATOMIC_RELEASE);
    }
    for (int i = 0; i < 400 && __atomic_load_n(&g_conversa.queda, __ATOMIC_ACQUIRE) != 2; i++)
        r_sceKernelUsleep(10000);
    for (size_t i = 0; i < NSINAIS; i++)                                  /* a mesma instrucao quebra de novo, agora sem nos */
        if (k_sinais[i] == sinal)
            r_sigaction(sinal, &s_antiga[i], NULL);
    if (sinal == 5) {                                                     /* parada de aviso: o jogo costuma seguir; a queda de verdade ainda pode vir */
        __atomic_store_n(&g_conversa.queda, 0, __ATOMIC_RELEASE);
        __atomic_store_n(&g_conversa.queda_sinal, 0, __ATOMIC_RELEASE);
    }
}
static void vigiar_queda(void)
{
    if (!r_sigaction || __atomic_load_n(&g_conversa.queda_sinal, __ATOMIC_ACQUIRE))
        return;
    for (size_t i = 0; i < NSINAIS; i++) {
        const acao nova = {(void *)quebrou, 0x0050, {0}};                 /* SIGINFO | NODEFER */
        acao a = {0};
        if (r_sigaction(k_sinais[i], NULL, &a) != 0 || a.f == (void *)quebrou)
            continue;
        s_antiga[i] = a;
        const int rc = r_sigaction(k_sinais[i], &nova, NULL);
        if (rc != 0 || a.f)
            fan_host_log("modulo: sinal %d, o jogo tinha %p, vigiar -> %d", k_sinais[i], a.f, rc);
    }
}

/* O residente refaz as tabelas (bibliotecas novas). Espera a confirmacao. */
static void refazer(void)
{
    vigiar_queda();
    const uint32_t n = __atomic_add_fetch(&g_conversa.pedido, 1, __ATOMIC_ACQ_REL);
    for (int i = 0; i < 400; i++) {
        if ((int32_t)(__atomic_load_n(&g_conversa.feito, __ATOMIC_ACQUIRE) - n) >= 0)
            return;
        r_sceKernelUsleep(5000);
    }
    fan_host_log("modulo: o residente nao respondeu");
}

/* -- Hmd2: fantasma.c, mais o que so faz sentido num jogo de verdade ----------- */
static int h_sceHmd2Initialize(const void *p)
{
    if (fan_cabecalho.opcoes & MOD_OP_VR_RECUSA) {
        fan_host_log("modulo: teste: o headset recusou ligar");
        return FAN_ERROR;
    }
    esp_ligar();
    return fan_sceHmd2Initialize(p);
}
static int h_sceHmd2Open(int a, int b, int c, const void *d) { esp_ligar(); return fan_sceHmd2Open(a, b, c, d); }
#define CONTA(x) __atomic_add_fetch(&g_conversa.x, 1, __ATOMIC_RELAXED)

/* -- Rastro: onde o jogo esta parado -------------------------------------------------
 * Um jogo novo pode parar de entregar quadros sem erro nenhum (Synapse: 3 quadros e mais nada). Aqui fica
 * anotado, para cada pedido de VR e de tela: as primeiras 500 chamadas com hora e linha de execucao, e a cada 3 s
 * quantas vezes foi chamado e quantas chamadas estao la dentro agora (e ha quanto tempo). */
enum { R_BEGIN, R_PREV, R_PARAM, R_FLIPVR, R_ESTVR, R_DCBTV, R_DCBVR, R_FILA, R_VBLVR, R_VBLTV, R_POSE, R_FLIPTV,
       R_ESTTV, R_VBLEST, R_ESPERA, R_N };
static const char *const k_rastro[R_N] = {"BeginFrame", "PredictedDisplayTime", "SetParam", "SubmitFlip headset",
    "GetFlipStatus headset", "DcbSetFlip TV", "DcbSetFlip headset", "WaitEqueue (avisos do headset)", "WaitVblank headset",
    "WaitVblank TV", "VrTracker2GetResult", "SubmitFlip TV", "GetFlipStatus TV", "GetVblankStatus headset",
    "DcbWaitUntilSafeForRendering"};
static struct { unsigned chamadas, dentro; uint64_t entrou_us; } s_rastro[R_N];
static unsigned s_rastro_n;
static int s_rastro_ligado;
static void rastro_entra(int k)
{
    __atomic_add_fetch(&s_rastro[k].chamadas, 1, __ATOMIC_RELAXED);
    if (__atomic_add_fetch(&s_rastro[k].dentro, 1, __ATOMIC_RELAXED) == 1)
        s_rastro[k].entrou_us = fan_host_now_us();
}
static void rastro_sai(int k, uint64_t a, uint64_t b, int64_t rc)
{
    __atomic_sub_fetch(&s_rastro[k].dentro, 1, __ATOMIC_RELAXED);
    if (!s_rastro_ligado || __atomic_add_fetch(&s_rastro_n, 1, __ATOMIC_RELAXED) > 500)
        return;
    fan_host_log("rastro %llu us linha %llx: %s(0x%llx, 0x%llx) -> 0x%llx", (unsigned long long)fan_host_now_us(),
                 (unsigned long long)((uintptr_t)&k >> 16) & 0xffffff /* a pilha diz qual linha de execucao e */, k_rastro[k], (unsigned long long)a,
                 (unsigned long long)b, (unsigned long long)rc);
}
static void rastro_resumo(void)
{
    if (!s_rastro_ligado)
        return;
    const uint64_t agora = fan_host_now_us();
    int algum = 0;
    for (int k = 0; k < R_N; k++) {
        const unsigned c = __atomic_exchange_n(&s_rastro[k].chamadas, 0, __ATOMIC_RELAXED);
        const unsigned d = __atomic_load_n(&s_rastro[k].dentro, __ATOMIC_RELAXED);
        if (!c && !d)
            continue;
        algum = 1;
        fan_host_log("rastro em 3 s: %s %u vezes, %u la dentro agora (ha %llu ms)", k_rastro[k], c, d,
                     d ? (unsigned long long)((agora - s_rastro[k].entrou_us) / 1000) : 0ull);
    }
    if (!algum)
        fan_host_log("rastro em 3 s: nenhuma chamada de VR nem de tela");
}
static int h_sceHmd2GetDeviceInformation(void *o)
{
    CONTA(perguntas);
    const int rc = fan_sceHmd2GetDeviceInformation(o);
    if (rc == 0 && fan_cabecalho.opcoes & MOD_OP_SEM_HEADSET) {
        ((uint8_t *)o)[0] = 1;       /* qualquer coisa que nao seja 0 = pronto */
        ((uint8_t *)o)[20] = 0;
    }
    return rc;
}
static int h_sceHmd2GetDeviceInformationByHandle(int h, void *o)
{
    return h == FAN_HMD_HANDLE ? h_sceHmd2GetDeviceInformation(o) : fan_sceHmd2GetDeviceInformationByHandle(h, o);
}
#ifdef FAN_MEDIR_CODIFICADOR
static size_t s_tela_nossa, s_tela_extra;   /* da memoria de tela: a parte do chip e a das nossas imagens */
static int s_espelho_pedido;
#endif
static int h_sceHmd2ReprojectionEnableMirroring(const void *p)
{
    fan_sceHmd2ReprojectionEnableMirroring(p);
#ifdef FAN_MEDIR_CODIFICADOR
    if (p && s_espelho_pedido)       /* {area de trabalho, imagens da TV} */
        esp_oferecer(OF_DO_ESPELHO, ((void *const *)p)[1], OF_ESPELHO);
#endif
    return 0;                        /* dizemos sim: quem desenha a TV e o espelho.c */
}
static int h_sceHmd2ReprojectionSetRenderConfig(uint64_t a, uint64_t b, uint64_t c)
{
    fan_sceHmd2ReprojectionSetRenderConfig(a, b, c);
    return 0;                        /* qualquer taxa; o ritmo continua 60 */
}
/* Onde a pessoa olha, para a nitidez acompanhar: {tamanho 0x18, estado, ...}; estado 1 = nao sei, use o centro */
static void olhar_disse(int i, const char *nome, const void *p, const void *o)
{
    static uint8_t disse[4];
    if (!__atomic_exchange_n(&disse[i], 1, __ATOMIC_RELAXED))
        fan_host_log("olhar: o jogo usa %s (pedido tam 0x%x, resposta tam 0x%x)", nome,
                     p ? *(const uint32_t *)p : 0u, o ? *(const uint32_t *)o : 0u);
}
/* FrameFive: read in Horizon itself (the code right after its call): return code 0, and at +8 the direction, unit, in the
 * headset's space, -z = ahead. It asks before its first picture; left alone, the +1 it had put in z itself meant "behind you",
 * and the sharp part went to the top edge. */
static int h_olhar(const void *p, uint32_t *o)
{
    olhar_disse(0, "retc+-uRMhk", p, o);
    if (!o || o[0] != 0x18)
        return 0;
    if (!(fan_cabecalho.opcoes & MOD_OP_OLHAR)) {
        o[1] = 1;
        return 0;
    }
    float d[3] = {0, 0, -1};
    const int vistos = cab_gaze_dir(d);
    o[1] = 0;
    memcpy(o + 2, d, 12);
    static unsigned vezes, linhas;
    static uint64_t dito;
    const uint64_t agora = fan_host_now_us();
    vezes++;
    if (agora - __atomic_load_n(&dito, __ATOMIC_RELAXED) > 5000000 && linhas < 12) {
        __atomic_store_n(&dito, agora, __ATOMIC_RELAXED);
        linhas++;
        fan_host_log("olhar: nitidez: %u perguntas; agora %.2f %.2f %.2f%s", vezes, (double)d[0], (double)d[1], (double)d[2], vistos ? "" : " (reto)");
        vezes = 0;
    }
    return 0;
}
/* sceHmd2GazeGetResult(pedido {tam 0x10, aparelho}, resposta {tam 0x38, ...}): o rastreio dos olhos.
 * Sempre valido, com o olho reto em frente.
 * Trecho conhecido (PS5VR app_vr_gaze_dir e Ghost VR psvr2_gaze, lidos no
 * aparelho de verdade): +4 estado 0 = ok, +0x10 1 = valido, +0x14 direcao unitaria no espaco do headset
 * (-z = frente). +8 = instante em us: suposicao nossa. O resto (0x20..0x37) nao e conhecido: vai zero. */
static int h_sceHmd2GazeGetResult(const uint32_t *p, uint8_t *o)
{
    olhar_disse(1, "sceHmd2GazeGetResult (lAoFUedcfqA)", p, o);
    if (!o)
        return FAN_ERROR;
    uint32_t tam = *(const uint32_t *)o;
    if (tam < 0x20 || tam > 0x38)
        tam = 0x38;                  /* o tamanho da API; o jogo nao disse outro */
    memset(o + 4, 0, tam - 4);
    const uint64_t agora = fan_host_now_us();
    float frente[3] = {0.0f, 0.0f, -1.0f};   /* para quem le sem olhar o "valido" */
    const int vistos = fan_cabecalho.opcoes & MOD_OP_OLHAR ? cab_gaze_dir(frente) : 0;   /* FrameFive: the real eyes, in the games where that was tried */
    memcpy(o + 8, &agora, 8);
    *(uint32_t *)(o + 0x10) = 1;
    memcpy(o + 0x14, frente, sizeof frente);
    static uint64_t dito;
    static unsigned vezes, reais, linhas;
    vezes++;
    reais += vistos != 0;
    if (agora - __atomic_load_n(&dito, __ATOMIC_RELAXED) > 5000000 && linhas < 12) {
        __atomic_store_n(&dito, agora, __ATOMIC_RELAXED);
        linhas++;
        fan_host_log("olhar: %u respostas, %u com os olhos de verdade; agora %.2f %.2f %.2f (tam 0x%x)", vezes, reais, (double)frente[0],
                     (double)frente[1], (double)frente[2], tam);
        vezes = reais = 0;
    }
    return 0;
}
static int h_sceHmd2InternalGazeStart(void) { olhar_disse(2, "sceHmd2InternalGazeStart", 0, 0); return 0; }
static int h_sceHmd2InternalGazeStop(void) { olhar_disse(3, "sceHmd2InternalGazeStop", 0, 0); return 0; }
/* O jogo pede para centralizar (aparelho). Se pedisse sem parar, a cabeca ficaria presa: so o primeiro. */
static int h_centralizar(int aparelho)
{
    static uint64_t antes;
    const uint64_t agora = r_sceKernelGetProcessTime();
    if (agora - __atomic_exchange_n(&antes, agora, __ATOMIC_RELAXED) > 1000000) {
        fan_host_log("modulo: o jogo pediu para centralizar (0x%x)%s", (unsigned)aparelho, fan_ao_vivo & 4 ? ": ignorado (chave 4)" : "");
        if (!(fan_ao_vivo & 4))
            cab_centrar();
    }
    return 0;
}
/* O estado do jogo para o sistema. Sem um PS VR2 na porta dele, o PS5 pode dizer que o jogo esta em segundo plano
 * (byte 5) ou fora da area de jogo do VR (byte 8), e o jogo apaga a tela por causa disso. O significado dos bytes e o
 * conserto vem do Ghost VR (ps4/agent/system.c e ps5compat.c) e do PS5VR (app_vr.c), GPL-3.0. O byte 4 (o menu do PS5
 * por cima) fica como o sistema diz: e ele que pausa o jogo. */
/* No PS VR2, segurar Options centraliza pelo sistema e o jogo recebe o aviso 0x1000000A. No Nexo a pessoa centraliza no
 * menu do Quest: o jogo recebe o mesmo aviso, uma vez por pedido. O numero do aviso e a conta de avisos na palavra 0 do
 * estado vem do Othervisor, de bps2414 (GPL-3.0-or-later, github.com/bps2414/othervisor, ps5/libraries/hooks.c). */
#define AVISO_CENTRO 0x1000000Au
static int s_aviso_centro;
static int aviso_centro_espera(int vr)
{
    if (cab_avisar_centro() && vr)
        __atomic_store_n(&s_aviso_centro, 1, __ATOMIC_RELEASE);
    return __atomic_load_n(&s_aviso_centro, __ATOMIC_ACQUIRE);
}
static int h_sceSystemServiceGetStatus(uint8_t *o)
{
    const int rc = r_sceSystemServiceGetStatus(o);
    if (rc != 0 || !o)
        return rc;
    fan_stats st;
    fan_get_stats(&st);
    static uint32_t antes = 0xffffffffu;
    static unsigned ditos;
    const uint32_t agora = o[4] | (uint32_t)o[5] << 8 | (uint32_t)o[8] << 16 | (uint32_t)(st.vr_mode != 0) << 24;
    if (__atomic_exchange_n(&antes, agora, __ATOMIC_RELAXED) != agora && ditos++ < 100)
        fan_host_log("sistema: menu por cima %u, segundo plano %u, fora da area %u (VR %d)", o[4], o[5], o[8], st.vr_mode != 0);
    if (st.vr_mode)
        o[5] = o[8] = 0;
    /* FrameFive: the PS5 can say "menu on top" from the first question on and never take it back (seen on 9.60: all games
     * of one evening), and a game that pauses for it stays black. Only a menu that opens during the game counts. */
    static int menu_livre, menu_dito;
    if (!o[4])
        __atomic_store_n(&menu_livre, 1, __ATOMIC_RELAXED);
    else if (!__atomic_load_n(&menu_livre, __ATOMIC_RELAXED)) {
        o[4] = 0;
        if (!__atomic_exchange_n(&menu_dito, 1, __ATOMIC_RELAXED))
            fan_host_log("sistema: o menu ja estava por cima quando o jogo comecou: ignorado");
    }
    if (aviso_centro_espera(st.vr_mode != 0)) {   /* muitos jogos so buscam avisos quando a conta nao e zero */
        int32_t n;
        memcpy(&n, o, 4);
        n++;
        memcpy(o, &n, 4);
    }
    return rc;
}
static int h_sceSystemServiceReceiveEvent(uint32_t *ev)
{
    if (ev) {
        fan_stats st;
        fan_get_stats(&st);
        if (aviso_centro_espera(st.vr_mode != 0) && __atomic_exchange_n(&s_aviso_centro, 0, __ATOMIC_ACQ_REL)) {
            ev[0] = AVISO_CENTRO;             /* sem dados depois do tipo */
            fan_host_log("sistema: aviso de centralizado entregue ao jogo");
            return 0;
        }
    }
    const int rc = r_sceSystemServiceReceiveEvent(ev);
    static unsigned ditos;
    if (rc == 0 && ev && ditos++ < 100)
        fan_host_log("sistema: aviso 0x%x para o jogo", ev[0]);
    return rc;
}
#ifdef FAN_MEDIR_CODIFICADOR
/* A memoria "de tela" da reprojecao: no PS VR2 e da biblioteca da Sony; aqui e do chip de video (chip.c). */
static fan_size_align h_sceHmd2ReprojectionQueryDisplayBufferSizeAlign(void)
{
    fan_size_align r = fan_sceHmd2ReprojectionQueryDisplayBufferSizeAlign();
    r.size = chip_quanto_pedir();
    s_tela_nossa = s_tela_extra = 0;
    /* Um jogo sem espelho da TV (nao ha outra memoria dele para as nossas imagens) e o sistema quase sem nada: pede junto. */
    if (!__atomic_load_n(&g_conversa.tem_espelho, __ATOMIC_ACQUIRE) && esp_apertado(100)) {
        chip_aperto();
        s_tela_nossa = OF_64K(r.size);
        s_tela_extra = OF_TELA;
        r.size = s_tela_nossa + s_tela_extra;
    }
    return r;
}
/* O tamanho que o PS VR2 pede (o jogo conta com ele). Com 64 KiB, como era, um jogo que confia nesse tamanho escreveria
 * por cima da propria memoria. */
static fan_size_align h_sceHmd2ReprojectionGetMirroringDisplayBufferSizeAlign(void)
{
    s_espelho_pedido = 1;
    if (esp_apertado(512))
        esp_aguardar_oferta();
    return (fan_size_align){OF_ESPELHO, 0x10000};
}
static int h_sceHmd2ReprojectionDisableMirroring(void)
{
    esp_devolver_memoria(OF_DO_ESPELHO);
    return fan_sceHmd2ReprojectionDisableMirroring();
}
static int h_sceHmd2ReprojectionDisableVrMode(void)
{
    const int rc = fan_sceHmd2ReprojectionDisableVrMode();
    esp_devolver_memoria(OF_DO_ESPELHO);
    return rc;
}
static int h_sceHmd2ReprojectionInitialize(void *p, const void *r)
{
    const int rc = fan_sceHmd2ReprojectionInitialize(p, r);
    chip_jogo_ligou(p);
    if (p && s_tela_extra && ((void **)p)[1])
        esp_oferecer(OF_DA_TELA, ((uint8_t **)p)[1] + s_tela_nossa, s_tela_extra);
    refazer();                       /* as bibliotecas do chip acabaram de chegar: o residente liga as funcoes */
    return rc;
}
static int h_sceHmd2ReprojectionTerminate(void)
{
    chip_jogo_desligou();
    esp_devolver_memoria(OF_DO_ESPELHO);
    esp_devolver_memoria(OF_DA_TELA);
    return fan_sceHmd2ReprojectionTerminate();
}
#else
#define h_sceHmd2ReprojectionQueryDisplayBufferSizeAlign fan_sceHmd2ReprojectionQueryDisplayBufferSizeAlign
#define h_sceHmd2ReprojectionInitialize fan_sceHmd2ReprojectionInitialize
#define h_sceHmd2ReprojectionTerminate fan_sceHmd2ReprojectionTerminate
#define h_sceHmd2ReprojectionGetMirroringDisplayBufferSizeAlign fan_sceHmd2ReprojectionGetMirroringDisplayBufferSizeAlign
#define h_sceHmd2ReprojectionDisableMirroring fan_sceHmd2ReprojectionDisableMirroring
#define h_sceHmd2ReprojectionDisableVrMode fan_sceHmd2ReprojectionDisableVrMode
#endif
/* sceHmd2ReprojectionSetAllowPositionalReprojection: quem corrige a imagem e o Quest; so dizer sim */
static int h_posicional(void) { return 0; }
static int h_sceHmd2SetVibration(int h, int f) { (void)h; (void)f; return 0; }
/* sceHmd2ReprojectionSetTiming (FkQX7rjFomk): o Synapse chama logo depois de ligar o VR; recusada, ele desligava o
 * VR e desenhava so na TV (medido). O ritmo e nosso (cadencia): aceitamos e anotamos o que ele pede. */
static int h_ritmo_vr(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3)
{
    static unsigned ditos;
    if (ditos++ < 6)
        fan_host_log("[falso] ReprojectionSetTiming 0x%llx 0x%llx 0x%llx 0x%llx", (unsigned long long)a0, (unsigned long long)a1,
                     (unsigned long long)a2, (unsigned long long)a3);
    return 0;
}
/* sceHmd2ReprojectionSetParamWithBuffer (QxBJF-G2v5k): o Gran Turismo 7 entrega o quadro por aqui. Medido em
 * os 4 primeiros argumentos sao os do SetParam (imagem, quadro, parametro, rastro) e a camada e do tipo
 * 0x12, uma tela plana com a textura dentro (src/fantasma.c). */
static int s_jogo_registrou;         /* o jogo registrou ele mesmo as imagens do headset (sceVideoOutRegisterBuffers2) */
static int h_spb(uint32_t imagem, uint64_t quadro, const void *param, const void *rastro)
{
    /* O HITMAN nunca registra: cada camada traz a sua textura. Sem isto toda troca era recusada ("handle ou imagem"). */
    struct { const uint8_t *c; int32_t n, r; } p = {0};
    if (param)
        memcpy(&p, param, sizeof p);
    ci_quadro q;
    if (__atomic_load_n(&s_jogo_registrou, __ATOMIC_RELAXED) || !p.c || p.n < 1 || imagem >= 16 || !ci_traduzir(p.c, p.n, &q))
        return fan_sceHmd2ReprojectionSetParam(imagem, quadro, param, rastro);
    static int antes = -1, ditos;
    const int agora = p.c[0] | p.n << 8 | (p.n > 1 ? p.c[CI_PASSO] << 16 : 0);
    if (agora != antes && ditos < 8) {   /* o formato mudou (tela plana <-> VR): as camadas como o jogo as deu */
        ditos++;
        for (int j = 0; j < p.n && j < CI_MAX; j++)
            for (int i = 0; i < CI_PASSO; i += 32) {
                uint32_t w[8] = {0};
                memcpy(w, p.c + j * CI_PASSO + i, (size_t)(CI_PASSO - i < 32 ? CI_PASSO - i : 32));
                fan_host_log("com imagem: quadro %llu camada %d/%d +0x%03x: %08x %08x %08x %08x %08x %08x %08x %08x",
                             (unsigned long long)quadro, j, p.n, i, w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7]);
            }
    }
    antes = agora;
    for (int j = 0; j < q.n; j++)
        if (ci_sem_pose(q.cam[j])) {     /* presa ao rosto: vale a cabeca de agora */
            fan_pose c;
            fan_pose_at(0, &c);
            memcpy(q.cam[j] + 0x68, c.pos, 12);
            memcpy(q.cam[j] + 0x74, c.quat, 16);
        }
    const struct { const void *c; uint32_t n; } d = {q.reg, (uint32_t)q.n};
    void *b[4] = {(void *)&d, NULL, NULL, NULL};
    fan_sceVideoOutRegisterBuffers2(FAN_VO_HANDLE, 0, (int)imagem, b, 1, NULL, 0, NULL);
    esp_registrar((int)imagem, b, 1);
    const struct { const void *c; int32_t n, r; uint64_t z; } novo = {q.cam, q.n, 0, 0};
    return fan_sceHmd2ReprojectionSetParam(imagem, quadro, &novo, rastro);
}

/* -- Pad: so os controles 3 e 4 sao nossos --------------------------------------- */
static int nosso(int h) { return h == FAN_PAD_HANDLE || h == FAN_PAD_HANDLE + 1; }
static int s_usuario = -1;
static int s_dualsense = -1;   /* o DualSense, se fomos nos que o abrimos (dualsense()) */
#define PAD_JA_ABERTO ((int)0x80920004)
static int h_scePadOpen(int u, int t, int i, const void *p)
{
    static int ditos;
    int h;
    if (t != 3 && t != 4) {
        h = r_scePadOpen(u, t, i, p);
        /* O Horizon Call of the Mountain le o controle de VR antes de abrir o DualSense: nos o abrimos primeiro
         * (dualsense()) e o jogo levava "ja aberto", ficava sem controle e parado em tela preta. Ele recebe o
         * mesmo que abrimos. */
        if (h == PAD_JA_ABERTO && t == 0 && s_dualsense >= 0)
            h = s_dualsense;
    } else {
        s_usuario = u;
        esp_ligar();
        h = fan_scePadOpen(u, t, i, p);
    }
    if (__atomic_add_fetch(&ditos, 1, __ATOMIC_RELAXED) <= 20)
        fan_host_log("controle: abre tipo %d indice %d -> 0x%x", t, i, h);
    return h;
}
/* O jogo pode ler o controle de VR com as funcoes do controle comum: quem responde e o DualSense. */
static int dualsense(void)
{
    static int h = -1;
    if (h < 0 && s_usuario != -1 && r_scePadGetHandle && r_scePadOpen) {
        h = r_scePadGetHandle(s_usuario, 0, 0);
        if (h < 0) {
            h = r_scePadOpen(s_usuario, 0, 0, NULL);
            if (h >= 0)
                s_dualsense = h;
        }
        static int ditos;
        if (ditos++ < 5)
            fan_host_log("controle: o DualSense e 0x%x", h);
    }
    return h;
}
#define COMUM(nome)                                                                                       \
    static int h_##nome(uint64_t h, uint64_t b, uint64_t c, uint64_t d, uint64_t f, uint64_t g)            \
    {                                                                                                     \
        static int ditos;                                                                                 \
        const int falso = nosso((int)h);                                                                  \
        const int rc = r_##nome(falso ? (uint64_t)(uint32_t)dualsense() : h, b, c, d, f, g);              \
        if (__atomic_load_n(&ditos, __ATOMIC_RELAXED) < 4 && __atomic_fetch_add(&ditos, 1, __ATOMIC_RELAXED) < 4) \
            fan_host_log("controle: " #nome " 0x%x%s -> 0x%x", (unsigned)h, falso ? " (nosso)" : "", rc);  \
        return rc;                                                                                        \
    }
COMUM(scePadReadState)
COMUM(scePadRead)
COMUM(scePadReadStateExt)
COMUM(scePadReadExt)
/* FrameFive: for our controllers the answer comes from the DualSense, and with a PS5 menu on top the system says that one is
 * not there: After the Fall then never reads our controllers and the player has no hands. Ours are always there.
 * Layout: connection type u8 at 10, how many times connected u8 at 11, connected u8 at 12. */
static int h_scePadGetControllerInformation(uint64_t h, uint64_t b, uint64_t c, uint64_t d, uint64_t f, uint64_t g)
{
    static int ditos, corrigidos;
    const int falso = nosso((int)h);
    const int rc = r_scePadGetControllerInformation(falso ? (uint64_t)(uint32_t)dualsense() : h, b, c, d, f, g);
    uint8_t *o = (uint8_t *)b;
    if (__atomic_load_n(&ditos, __ATOMIC_RELAXED) < 6 && __atomic_fetch_add(&ditos, 1, __ATOMIC_RELAXED) < 6)
        fan_host_log("controle: scePadGetControllerInformation 0x%x%s -> 0x%x, tipo %d, vezes %d, ligado %d", (unsigned)h,
                     falso ? " (nosso)" : "", rc, rc == 0 && o ? o[10] : -1, rc == 0 && o ? o[11] : -1, rc == 0 && o ? o[12] : -1);
    if (falso && rc == 0 && o && (!o[12] || !o[11])) {
        o[12] = 1;
        if (!o[11])
            o[11] = 1;
        if (!__atomic_exchange_n(&corrigidos, 1, __ATOMIC_RELAXED))
            fan_host_log("controle: o sistema dizia que nao esta ligado; os nossos estao");
    }
    return rc;
}
COMUM(scePadGetExtControllerInformation)
COMUM(scePadDeviceClassGetExtendedInformation)
COMUM(scePadIsValidHandle)
COMUM(scePadSetVibration)
COMUM(scePadSetVibrationMode)
COMUM(scePadSetTriggerEffect)
COMUM(scePadGetTriggerEffectState)
COMUM(scePadSetLightBar)
COMUM(scePadResetLightBar)
COMUM(scePadSetMotionSensorState)
COMUM(scePadSetTiltCorrectionState)
COMUM(scePadSetAngularVelocityDeadbandState)
COMUM(scePadResetOrientation)
COMUM(scePadVrControllerRead)
/* -- Os gatilhos com resistencia -----------------------------------------------------
 * O jogo manda a resistencia e depois pergunta em que ponto o dedo esta; o HITMAN so estrangula com essa resposta (a pergunta
 * no plural, scePadVrControllerGetTriggerEffectStates, ficava com a funcao verdadeira, que recusa os nossos controles).
 * O Touch nao tem a resistencia, mas o ponto sai do curso do gatilho. Formato e respostas: Othervisor (GPL-3.0, hooks.c).
 * param: byte 0 = quais lados mudam (1 esquerdo, 2 direito); de 8 em diante, 56 bytes por lado: modo e valores. */
static struct { uint32_t modo; uint8_t de, ate; } s_efeito[2];
static void guardar_um(int m, const uint8_t *cmd)   /* cmd: modo em 0, valores de 8 em diante */
{
    static int ditos;
    {
        const uint8_t *v = cmd + 8;
        uint32_t modo;
        memcpy(&modo, cmd, 4);
        uint8_t de = v[0], ate = v[1];
        if (modo == 4 || modo == 6) {    /* uma forca para cada decimo do curso */
            v += modo == 6;
            for (de = 0; de < 9 && !v[de];)
                de++;
        }
        if ((s_efeito[m].modo != modo || s_efeito[m].de != de || s_efeito[m].ate != ate) && ditos++ < 60)
            fan_host_log("gatilho: resistencia do lado %d: modo %u, de %u a %u", m, modo, de, ate);
        s_efeito[m].modo = modo;
        s_efeito[m].de = de;
        s_efeito[m].ate = ate;
    }
}
static void guardar_efeito(const uint8_t *p)
{
    for (int m = 0; p && m < 2; m++)
        if (p[0] >> m & 1)
            guardar_um(m, p + 8 + m * 56);
}
/* 0 sem efeito; 1 e 2 resistencia (antes, dentro); 3 a 5 arma (antes, apertando, disparou); 6 e 7 vibracao */
static uint32_t estado_efeito(int m)
{
    static uint32_t antes[2];
    static int ditos;
    fan_controle c;
    fan_controle_at(m, 0, &c);
    const uint32_t em = c.gatilho * 10u / 256;
    const int chegou = c.gatilho && em >= s_efeito[m].de;
    uint32_t e = 0;
    switch (s_efeito[m].modo) {
    case 1: case 4: case 5: e = chegou ? 2 : 1; break;
    case 2: e = !chegou ? 3 : em < s_efeito[m].ate ? 4 : 5; break;
    case 3: case 6: e = chegou ? 7 : 6; break;
    }
    if (e != antes[m] && ditos++ < 100)
        fan_host_log("gatilho: lado %d, estado %u -> %u", m, antes[m], e);
    antes[m] = e;
    return e;
}
static int h_scePadVrControllerGetTriggerEffectStates(int esq, int dir, uint32_t *o)
{
    static int dito;
    if (!dito++)
        fan_host_log("gatilho: o jogo pergunta o estado dos dois (0x%x 0x%x)", (unsigned)esq, (unsigned)dir);
    if ((!nosso(esq) && !nosso(dir)) || !o)
        return FAN_ERROR;
    o[0] = estado_efeito(0);
    o[1] = estado_efeito(1);
    return 0;
}
/* a mesma pergunta pelo outro nome: ha jogo que a faz com os dois controles, ha jogo que a faz com um */
static int h_scePadVrControllerGetTriggerEffectState(uint64_t h, uint64_t b, uint64_t c, uint64_t d, uint64_t f, uint64_t g)
{
    if (nosso((int)h) && nosso((int)b) && c)
        return h_scePadVrControllerGetTriggerEffectStates((int)h, (int)b, (uint32_t *)c);
    if (nosso((int)h) && b > 0xffffffffu) {
        *(uint32_t *)b = estado_efeito((int)h - FAN_PAD_HANDLE);
        return 0;
    }
    return r_scePadVrControllerGetTriggerEffectState(h, b, c, d, f, g);
}
static int h_scePadVrControllerSetTriggerEffects(int esq, int dir, const void *p)
{
    if (!nosso(esq) && !nosso(dir))
        return FAN_ERROR;
    guardar_efeito(p);
    return 0;
}

/* -- FrameFive: a game that is missing sounds (Saints & Sinners) ----------------------
 * Only put in place with MOD_OP_POUPA (the resident skips these for every other game). They pass everything on, and note
 * the first two calls of each and what fails: memory refused, a read refused, the sound chip's answers. */
static void nota(const char *nome, int *n, int *ruins, int64_t rc, uint64_t a, uint64_t b, uint64_t c, uint64_t d)
{
    const int mau = (int32_t)rc < 0;
    if (mau ? __atomic_add_fetch(ruins, 1, __ATOMIC_RELAXED) <= 25 : __atomic_load_n(n, __ATOMIC_RELAXED) < 2 && __atomic_add_fetch(n, 1, __ATOMIC_RELAXED) <= 2)
        fan_host_log("poupa: %s%s 0x%llx 0x%llx 0x%llx 0x%llx -> 0x%08x", mau ? "FALHOU " : "", nome, (unsigned long long)a,
                     (unsigned long long)b, (unsigned long long)c, (unsigned long long)d, (unsigned)rc);
}
#define NOTA(nome) \
    static int64_t (*r_##nome)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t); \
    static int64_t h_##nome(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f) \
    { \
        static int n, ruins; \
        const int64_t rc = r_##nome(a, b, c, d, e, f); \
        nota(#nome, &n, &ruins, rc, a, b, c, d); \
        return rc; \
    }
NOTA(sceKernelAllocateMainDirectMemory)
NOTA(sceKernelMapNamedFlexibleMemory)
NOTA(sceKernelMapFlexibleMemory)
NOTA(sceKernelBatchMap)
NOTA(sceKernelAprSubmitCommandBuffer)
NOTA(sceKernelAprSubmitCommandBufferAndGetId)
NOTA(sceAjmInitialize)
NOTA(sceAjmModuleRegister)
NOTA(sceAjmMemoryRegister)
NOTA(sceAjmInstanceCreate)
NOTA(sceAjmBatchStartBuffer)
NOTA(sceAjmBatchWait)
static int h_sceKernelAllocateDirectMemory(int64_t ini, int64_t fim, size_t tam, size_t alinha, int tipo, int64_t *onde)
{
    static int n, ruins;
    const int rc = r_sceKernelAllocateDirectMemory(ini, fim, tam, alinha, tipo, onde);
    nota("sceKernelAllocateDirectMemory", &n, &ruins, rc, (uint64_t)ini, (uint64_t)fim, tam, alinha);
    return rc;
}
/* every 30 s, next to the sound lines: what the system still has */
static void nota_livre(void)
{
    static int vez;
    int64_t onde = 0;
    size_t livre = 0;
    if (!(fan_cabecalho.opcoes & MOD_OP_POUPA) || vez++ % 6 || !r_sceKernelAvailableDirectMemorySize)
        return;
    const int rc = r_sceKernelAvailableDirectMemorySize(0, (int64_t)16 << 30, 0x10000, &onde, &livre);
    fan_host_log("poupa: maior pedaco livre %llu MiB (0x%08x)", (unsigned long long)(livre >> 20), (unsigned)rc);
}

/* -- A vibracao do jogo como som ----------------------------------------------------
 * O Beat Saber nunca chama scePadVrControllerSetVibration: a vibracao rica dos controles do PS5 vai
 * como um "som" (sceAudioOut2, um porto de vibracao; o tipo do porto fica na metade de cima do numero,
 * achado do vivr (GPL-3.0) com o AnyPS5). Aqui cada pedaco de som de um porto de vibracao vira forca
 * 0..255 no controle; o PS5 continua recebendo tudo igual. Os portos de vibracao (tipo >= 6) recebem
 * lado pela ordem em que aparecem: o primeiro e o esquerdo. O log a cada 5 s mostra cada porto. */
struct ao2_atributo { uint32_t id; int32_t reservado; const void *valor; uint64_t tam; };
#define AO_PORTOS 12
static struct { uint64_t porto; int lado, s16, listado; uint32_t vezes, bufs; float pico, fase[4]; } s_ao[AO_PORTOS];
static int s_ao_n, s_ao_vib;
static pthread_mutex_t s_ao_trava = PTHREAD_MUTEX_INITIALIZER;

/* O porto de vibracao leva as duas maos juntas, amostras intercaladas (esquerda, direita, ...). fase[k] =
 * o pico das amostras de posicao k (mod 4): o log mostra quantos canais ha; a forca usa par/impar. */
static float ao_pico(const float *f, int *ruim, float fase[4])
{
    float m = 0.0f;
    fase[0] = fase[1] = fase[2] = fase[3] = 0.0f;
    for (int i = 0; i < 128; i++) {
        const float v = f[i];
        if (!(v > -64.0f && v < 64.0f)) { *ruim = 1; return 0.0f; }
        const float a = v < 0.0f ? -v : v;
        if (a > m) m = a;
        if (a > fase[i & 3]) fase[i & 3] = a;
    }
    return m;
}
/* O som de vibracao vem em numeros decimais (Beat Saber) ou em inteiros de 16 bits, esquerda e direita
 * intercaladas (Synapse: o proprio jogo zera o bloco de 2 em 2 bytes). Pelo conteudo: um decimal de som tem o
 * expoente entre 2^-47 e 2; dois inteiros de 16 bits lidos como um decimal quase nunca. Devolve +1, -1 ou 0. */
static int ao_formato(const void *buf)
{
    const uint32_t *w = buf;
    int dec = 0, i16 = 0;
    for (int i = 0; i < 128; i++) {
        if (!w[i]) continue;
        const uint32_t e = (w[i] >> 23) & 0xffu;
        if (e >= 0x50 && e <= 0x7f) dec++; else i16++;
    }
    return i16 > dec ? 1 : dec > i16 ? -1 : 0;
}
static void ao_pico16(const int16_t *s, float fase[4])
{
    int m[2] = {0, 0};
    for (int i = 0; i < 256; i++) {
        const int a = s[i] < 0 ? -s[i] : s[i];
        if (a > m[i & 1]) m[i & 1] = a;
    }
    fase[0] = (float)m[0] / 32768.0f;
    fase[1] = (float)m[1] / 32768.0f;
    fase[2] = fase[3] = 0.0f;
}
/* O numero do porto vai inteiro (64 bits) para a funcao verdadeira: o jogo o carrega com 64 bits, e com duas
 * saidas de som (Synapse: a do som e a da vibracao) repassar so a metade de baixo fazia o pedido da vibracao
 * cair na outra saida: a linha principal ficava presa atras da linha de som, dentro da biblioteca do PS5. */
static int h_sceAudioOut2PortSetAttributes(uint64_t porto, const void *atr, uint64_t n64)
{
    const uint32_t n = (uint32_t)n64;
    if (!(porto & 0x80000000u) && atr && n && n64 <= 16) {
        const struct ao2_atributo *a = atr;
        const void *buf = NULL;
        for (uint32_t k = 0; k < n; k++)
            if (a[k].id == 0 && a[k].tam >= 8 && a[k].valor)   /* ha jogo que diz o tamanho do som, nao o do endereco */
                buf = *(const void *const *)a[k].valor;
        r_pthread_mutex_lock(&s_ao_trava);
        int i = 0;
        while (i < s_ao_n && s_ao[i].porto != porto) i++;
        if (i == s_ao_n && i < AO_PORTOS) {
            s_ao[i].porto = porto;
            s_ao[i].lado = ((porto >> 16) & 0xffffu) >= 6 ? (s_ao_vib++ & 1) : -1;
            s_ao[i].s16 = 0;
            s_ao_n++;
            fan_host_log("som: porto novo 0x%llx (tipo %u)%s", (unsigned long long)porto, (unsigned)((porto >> 16) & 0xffffu),
                         s_ao[i].lado >= 0 ? (s_ao[i].lado ? " = vibracao direita" : " = vibracao esquerda") : "");
        }
        float pico = 0.0f, fase[4] = {0};
        int ruim = 0;
        if (buf && i < AO_PORTOS && s_ao[i].lado >= 0) {
            const int antes16 = s_ao[i].s16 > 0;
            s_ao[i].s16 += ao_formato(buf);
            if (s_ao[i].s16 > 8) s_ao[i].s16 = 8;
            if (s_ao[i].s16 < -8) s_ao[i].s16 = -8;
            if ((s_ao[i].s16 > 0) != antes16)
                fan_host_log("som: porto 0x%llx, vibracao em %s", (unsigned long long)porto,
                             s_ao[i].s16 > 0 ? "inteiros de 16 bits" : "numeros decimais");
        }
        if (buf && i < AO_PORTOS && s_ao[i].s16 > 0) {
            ao_pico16(buf, fase);
            pico = fase[0] > fase[1] ? fase[0] : fase[1];
        } else if (buf && i < AO_PORTOS)
            pico = ao_pico(buf, &ruim, fase);
        if (i < AO_PORTOS && s_ao[i].lado >= 0 && s_ao[i].s16 <= 0 && buf && !ruim && pico > 0.05f) {
            /* uma amostra do som de vibracao quando ha forca: mostra como as maos vem arrumadas */
            static int amostras;
            if (amostras < 6) {
                amostras++;
                const float *f = buf;
                float meia[2] = {0, 0};
                for (int k = 0; k < 128; k++) { const float v = f[k] < 0 ? -f[k] : f[k]; if (v > meia[k >= 64]) meia[k >= 64] = v; }
                fan_host_log("som: vibracao %d atributos, metades %.3f %.3f: %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f",
                             n, (double)meia[0], (double)meia[1], (double)f[0], (double)f[1], (double)f[2], (double)f[3], (double)f[4],
                             (double)f[5], (double)f[6], (double)f[7], (double)f[8], (double)f[9], (double)f[10], (double)f[11]);
            }
        }
        if (i < AO_PORTOS && !s_ao[i].listado) {
            s_ao[i].listado = 1;
                for (uint32_t k = 0; k < n; k++)
                    fan_host_log("som: porto 0x%llx atributo %u tamanho %llu valor %llx", (unsigned long long)porto, a[k].id, (unsigned long long)a[k].tam,
                                 a[k].valor && a[k].tam <= 8 && a[k].tam ? (unsigned long long)*(const uint64_t *)a[k].valor
                                 & (a[k].tam == 8 ? ~0ull : (1ull << (8 * a[k].tam)) - 1) : 0ull);
        }
        int lado = -1;
        if (i < AO_PORTOS) {
            s_ao[i].vezes++;
            if (buf && !ruim) {
                s_ao[i].bufs++;
                if (pico > s_ao[i].pico) s_ao[i].pico = pico;
                for (int k = 0; k < 4; k++) if (fase[k] > s_ao[i].fase[k]) s_ao[i].fase[k] = fase[k];
            }
            lado = s_ao[i].lado;
        }
        static uint64_t antes;
        const uint64_t agora = r_sceKernelGetProcessTime();
        if (agora - antes > 5000000) {
            antes = agora;
            nota_livre();
            for (int k = 0; k < s_ao_n; k++) {
                fan_host_log("som: porto 0x%llx lado %d: %u chamadas, %u com som, pico %.3f (posicoes %.3f %.3f %.3f %.3f)",
                             (unsigned long long)s_ao[k].porto, s_ao[k].lado, s_ao[k].vezes, s_ao[k].bufs, (double)s_ao[k].pico,
                             (double)s_ao[k].fase[0], (double)s_ao[k].fase[1], (double)s_ao[k].fase[2], (double)s_ao[k].fase[3]);
                s_ao[k].vezes = s_ao[k].bufs = 0;
                s_ao[k].pico = s_ao[k].fase[0] = s_ao[k].fase[1] = s_ao[k].fase[2] = s_ao[k].fase[3] = 0.0f;
            }
        }
        r_pthread_mutex_unlock(&s_ao_trava);
        if (lado >= 0 && buf && !ruim) {   /* par = esquerda, impar = direita */
            for (int m2 = 0; m2 < 2; m2++) {
                const float p2 = fase[m2] > fase[m2 + 2] ? fase[m2] : fase[m2 + 2], f = p2 * 255.0f;
                fan_scePadVrControllerSetVibration(FAN_PAD_HANDLE + m2, (uint8_t)(f > 255.0f ? 255.0f : f));
            }
        }
    }
    return r_sceAudioOut2PortSetAttributes(porto, atr, n64);
}
static int h_sceAudioOut2PortCreate(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f)
{
    const int rc = r_sceAudioOut2PortCreate(a, b, c, d, e, f);
    static int ditos;
    if (ditos++ < 16)
    {
        uint32_t f4[4] = {0};               /* o comeco da ficha: que tipo de saida o jogo pediu */
        if (b > 0x10000 && b < 0x800000000000ull) memcpy(f4, (const void *)b, sizeof f4);
        fan_host_log("som: PortCreate 0x%llx 0x%llx 0x%llx -> 0x%x, ficha %x %x %x %x", (unsigned long long)a, (unsigned long long)b,
                     (unsigned long long)c, rc, f4[0], f4[1], f4[2], f4[3]);
    }
    return rc;
}
static int h_sceAudioOutOpen(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f)
{
    const int rc = r_sceAudioOutOpen(a, b, c, d, e, f);
    static int ditos;
    if (ditos++ < 16)
        fan_host_log("som: AudioOutOpen usuario 0x%x tipo %d indice %d, %u amostras %u Hz formato 0x%x -> 0x%x", (unsigned)a,
                     (int)b, (int)c, (unsigned)d, (unsigned)e, (unsigned)f, rc);
    return rc;
}

static int h_scePadGetHandle(int u, int t, int i)
{
    return t == 3 || t == 4 ? FAN_PAD_HANDLE + t - 3 : r_scePadGetHandle(u, t, i);
}
static int h_scePadClose(int h) { return nosso(h) ? 0 : r_scePadClose(h); }
static int h_scePadVrControllerSetTriggerEffect(int h, uint64_t b, const void *c)
{
    static int dito;
    if (!nosso(h))
        return FAN_ERROR;
    const uint8_t *p = b > 0xffffffffu ? (const uint8_t *)b : nosso((int)b) ? c : NULL;
    if (p && dito < 6) {
        uint32_t w[6];
        memcpy(w, p, 8), memcpy(w + 2, p + 8, 8), memcpy(w + 4, p + 64, 8);
        fan_host_log("gatilho: SetTriggerEffect 0x%x (%d): %08x %08x %08x %08x %08x %08x", (unsigned)h, dito++, w[0], w[1], w[2], w[3], w[4], w[5]);
    }
    if (p)                               /* no singular vem so o comando, sem a mascara dos lados (medido no HITMAN) */
        guardar_um(h - FAN_PAD_HANDLE, p);
    return 0;
}

/* -- O relogio do headset ------------------------------------------------------------
 * O jogo segue os avisos "tela pronta" (vblank) e "imagem trocada" (flip) da porta do headset. Antes eles
 * vinham da TV, a 60 Hz, e prendiam o jogo em 60. Agora sao avisos nossos, no ritmo do headset (FAN_FRAME_US):
 * na fila do jogo entra um evento de usuario, disparado a cada batida por esta linha, e na saida de
 * sceKernelWaitEqueue ele vira o aviso de VideoOut que o jogo espera. A ideia e o formato do aviso sao do
 * Ghost VR (GPL-3.0, ps4/agent/system.c: ident bits 48-63 = 6 flip / 7 vblank, filtro -13, data = valor << 16
 * | quantas batidas << 12). */
#define RITMO_VBL 0x7a5b
#define RITMO_FLIP 0x7a5d
#define EVFILT_USER_ (-11)
#define EVFILT_VIDEO_OUT_ (-13)
/* Um jogo pode pedir o mesmo aviso em varias filas (o Beat Saber pede "imagem trocada" em tres): cada uma
 * precisa do seu, senao quem espera nela espera para sempre (Ghost VR diz o mesmo do Tetris Effect). */
#define RITMO_FILAS 8
static struct {
    void *eq[RITMO_FILAS], *udata[RITMO_FILAS];
} s_vbl, s_flip;
static pthread_mutex_t s_ritmo_trava = PTHREAD_MUTEX_INITIALIZER;
static int fila_de(void *const *eq, void *q) { for (int i = 0; i < RITMO_FILAS; i++) if (eq[i] == q) return i; return -1; }
static void fila_por(void **eq, void **ud, void *q, void *u)
{
    r_pthread_mutex_lock(&s_ritmo_trava);
    int i = fila_de(eq, q);
    if (i < 0) i = fila_de(eq, NULL);
    if (i >= 0) { ud[i] = u; eq[i] = q; }
    r_pthread_mutex_unlock(&s_ritmo_trava);
}
static void fila_tirar(void **eq, void *q)
{
    r_pthread_mutex_lock(&s_ritmo_trava);
    const int i = fila_de(eq, q);
    if (i >= 0) eq[i] = NULL;
    r_pthread_mutex_unlock(&s_ritmo_trava);
}
static struct {
    volatile uint64_t batidas, batida_us, batida_tsc;
    volatile uint64_t ant_us, ant_tsc;         /* a batida anterior: a hora que damos a uma troca (ver marca_da_troca) */
    volatile int64_t flip_arg;
    volatile int tem_quadro, ligado;
    unsigned vbl_dados, flip_dados, quadros;   /* na janela de 10 s */
} s_ritmo;
void ritmo_quadro(int64_t arg)
{
    s_ritmo.flip_arg = arg;
    s_ritmo.tem_quadro = 1;
    __atomic_add_fetch(&s_ritmo.quadros, 1, __ATOMIC_RELAXED);
}
static void *ritmo_linha(void *x)
{
    (void)x;
    uint64_t prox = fan_host_now_us() + FAN_FRAME_US, conta = prox;
    elastico_t el = {0};
    for (;;) {
        const uint64_t agora = fan_host_now_us();
        if (fan_cabecalho.opcoes & MOD_OP_ELASTICO && FAN_FRAME_US >= 16000u) {
            if (!el.prox) el.prox = agora + FAN_FRAME_US;
            if (!elastico_bate(&el, agora, esp_trocas_ate_agora(), FAN_FRAME_US)) {
                r_sceKernelUsleep(300);
                continue;
            }
            prox = agora;
        } else if (agora < prox) {
            r_sceKernelUsleep((unsigned)(prox - agora));
            continue;
        }
        prox += FAN_FRAME_US;
        if (prox < agora)                      /* ficou para tras (pausa): nao dispara em rajada */
            prox = agora + FAN_FRAME_US;
        esp_batida();                          /* antes dos avisos: o jogo ja le o estado novo */
        s_ritmo.ant_us = s_ritmo.batida_us;
        s_ritmo.ant_tsc = s_ritmo.batida_tsc;
        s_ritmo.batida_us = agora;
        s_ritmo.batida_tsc = __builtin_ia32_rdtsc();
        __atomic_add_fetch(&s_ritmo.batidas, 1, __ATOMIC_RELEASE);
        for (int i = 0; i < RITMO_FILAS; i++) {
            void *const v = s_vbl.eq[i], *const f = s_flip.eq[i];
            if (v)
                r_sceKernelTriggerUserEvent(v, RITMO_VBL, 0);
            if (f && s_ritmo.tem_quadro)
                r_sceKernelTriggerUserEvent(f, RITMO_FLIP, 0);
        }
        if (agora - conta >= 10000000) {
            const double seg = (double)(agora - conta) / 1e6;
            fan_host_log("ritmo: batidas a %.1f Hz; o jogo entregou %.1f quadros/s; avisos lidos pelo jogo: tela pronta %.1f/s, imagem trocada %.1f/s",
                         1e6 / FAN_FRAME_US, __atomic_exchange_n(&s_ritmo.quadros, 0, __ATOMIC_RELAXED) / seg,
                         __atomic_exchange_n(&s_ritmo.vbl_dados, 0, __ATOMIC_RELAXED) / seg,
                         __atomic_exchange_n(&s_ritmo.flip_dados, 0, __ATOMIC_RELAXED) / seg);
            if (fan_cabecalho.opcoes & MOD_OP_ELASTICO) {
                fan_host_log("ritmo: elastico, %u batidas esperaram pelo quadro, %u vieram com ele", el.esticadas, el.juntas);
                el.esticadas = el.juntas = 0;
            }
            {
                static uint64_t esp0, cheia0;
                fan_stats st;
                fan_get_stats(&st);
                static uint64_t et0, fs0, fn0;
                fan_host_log("ritmo: o jogo esperou a vez %.1f vezes/s (por quadros presos %.1f/s), fila cheia %llu; quadros entre comecar e ir pra tela %.1f (maior %llu)",
                             (st.esperas - esp0) / seg, (st.esperas_troca - et0) / seg, (unsigned long long)(st.queue_full - cheia0),
                             st.folga_n - fn0 ? (double)(st.folga_soma - fs0) / (double)(st.folga_n - fn0) : 0.0,
                             (unsigned long long)st.folga_maior);
                et0 = st.esperas_troca; fs0 = st.folga_soma; fn0 = st.folga_n;
                esp0 = st.esperas;
                cheia0 = st.queue_full;
            }
            conta = agora;
        }
    }
    return NULL;
}
static void ritmo_ligar(void)
{
    if (__atomic_exchange_n(&s_ritmo.ligado, 1, __ATOMIC_ACQ_REL))
        return;
    pthread_t t;
    const int rc = r_pthread_create(&t, NULL, ritmo_linha, NULL);
    if (rc == 0)
        r_pthread_detach(t);
    fan_host_log("ritmo: relogio do headset a %u us (%.1f Hz) -> %d", (unsigned)FAN_FRAME_US, 1e6 / FAN_FRAME_US, rc);
}
static avisos_t s_avisos;                 /* as linhas do jogo que atendem os avisos de troca */
static inline uintptr_t esta_linha(void)  /* o bloco proprio de cada linha de execucao (fs:0), unico por linha */
{
    uintptr_t v;
    __asm__("movq %%fs:0, %0" : "=r"(v));
    return v;
}
static int h_sceKernelWaitEqueue(void *eq, void *ev, int num, int *out, unsigned *timo)
{
    const int nossa_fila = eq && (fila_de(s_vbl.eq, eq) >= 0 || fila_de(s_flip.eq, eq) >= 0);
    if (nossa_fila)
        rastro_entra(R_FILA);
    const int rc = r_sceKernelWaitEqueue(eq, ev, num, out, timo);
    if (nossa_fila) {                /* quantos avisos sairam e o primeiro (ident antes de virar aviso de tela) */
        uint64_t id0 = 0;
        if (rc == 0 && ev && out && *out > 0) memcpy(&id0, ev, 8);
        rastro_sai(R_FILA, out ? (uint64_t)*out : 0, id0, rc);
    }
    if (rc != 0 || !ev || !out || !eq)
        return rc;
    const int iv = fila_de(s_vbl.eq, eq), iff = fila_de(s_flip.eq, eq);
    if (iv < 0 && iff < 0)
        return rc;
    if (iff >= 0 && *out > 0)
        avisos_recebeu(&s_avisos, esta_linha());
    for (int i = 0; i < *out; i++) {
        uint8_t *e = (uint8_t *)ev + (size_t)i * 32;   /* kevent: ident, filtro, flags, fflags, data, udata */
        int16_t filtro;
        uint64_t ident;
        memcpy(&filtro, e + 8, 2);
        memcpy(&ident, e, 8);
        if (filtro != EVFILT_USER_)
            continue;
        uint64_t novo, dados;
        void *udata;
        if (ident == RITMO_VBL && iv >= 0) {
            novo = 7ull << 48;
            dados = s_ritmo.batidas << 16 | 1u << 12;
            udata = s_vbl.udata[iv];
            __atomic_add_fetch(&s_ritmo.vbl_dados, 1, __ATOMIC_RELAXED);
        } else if (ident == RITMO_FLIP && iff >= 0) {
            novo = 6ull << 48;
            dados = (uint64_t)s_ritmo.flip_arg << 16 | 1u << 12;
            udata = s_flip.udata[iff];
            __atomic_add_fetch(&s_ritmo.flip_dados, 1, __ATOMIC_RELAXED);
        } else
            continue;
        const int16_t f = EVFILT_VIDEO_OUT_;
        memcpy(e, &novo, 8);
        memcpy(e + 8, &f, 2);
        memcpy(e + 16, &dados, 8);
        memcpy(e + 24, &udata, 8);
    }
    return rc;
}

/* -- VideoOut: a porta 32 e nossa; a da TV continua real -------------------------- */
#define VR(h) ((h) == FAN_VO_HANDLE)
static int h_sceVideoOutOpen(int u, int b, int i, const void *p)
{
    if (b == 32)
        return fan_sceVideoOutOpen(u, b, i, p);
    const int volta = b == 0 ? esp_devolver_tv() : -1;
    if (volta >= 0) {
        fan_host_log("modulo: o jogo reabriu a TV 0x%x", volta);
        return volta;
    }
    const int h = r_sceVideoOutOpen(u, b, i, p);
    if (b == 0 && h >= 0) {
        esp_abriu_tv(h);
        fan_host_log("modulo: TV do jogo na porta 0x%x", h);
    }
    return h;
}
static int h_sceVideoOutClose(int h)
{
    if (VR(h))
        return fan_sceVideoOutClose(h);
    if (esp_guardar_tv(h)) {
        fan_host_log("modulo: o jogo fechou a TV 0x%x e ficou so com o headset; ela segue conosco", h);
        return 0;
    }
    esp_fechou_tv(h);
    return r_sceVideoOutClose(h);
}
static int h_sceVideoOutRegisterBuffers2(int h, int c, int i, void *b, int n, void *a, int k, void *o)
{
    if (!VR(h)) {
        const int rc = r_sceVideoOutRegisterBuffers2(h, c, i, b, n, a, k, o);
        if (rc >= 0 && h == esp_tv())
            esp_registrou_tv(c, i, n);
        return rc;
    }
    const int rc = fan_sceVideoOutRegisterBuffers2(h, c, i, b, n, a, k, o);
    if (rc == 0) {
        __atomic_store_n(&s_jogo_registrou, 1, __ATOMIC_RELAXED);
        esp_registrar(i, b, n);
    }
    return rc;
}
static int h_sceVideoOutUnregisterBuffers(int h, int c)
{
    return VR(h) ? fan_sceVideoOutUnregisterBuffers(h, c) : r_sceVideoOutUnregisterBuffers(h, c);
}
static unsigned diag_flip, diag_vblank, ritmo_chamadas[2];
static uint64_t ritmo_us[2];
void fan_video_diagnostico(void) {
    for (int i = 0; i < 2; i++) {
        unsigned n = __atomic_exchange_n(&ritmo_chamadas[i], 0, __ATOMIC_RELAXED);
        uint64_t tempo = __atomic_exchange_n(&ritmo_us[i], 0, __ATOMIC_RELAXED);
        if (n) fan_host_log("cadencia: espera %s %u chamadas, %.2f ms por chamada", i ? "headset" : "TV", n, (double)tempo/n/1000);
    }
    fan_host_log("diagnostico apresentacao: flip pendente %u, vblank pendente %u",
        __atomic_load_n(&diag_flip, __ATOMIC_RELAXED), __atomic_load_n(&diag_vblank, __ATOMIC_RELAXED));
    rastro_resumo();
}
static int h_sceHmd2ReprojectionBeginFrame(uint64_t quadro)
{
    s_rastro_ligado = 1;
    rastro_entra(R_BEGIN);
    const int rc = fan_sceHmd2ReprojectionBeginFrame(quadro);
    rastro_sai(R_BEGIN, quadro, 0, rc);
    return rc;
}
static int h_sceHmd2ReprojectionGetPredictedDisplayTime(uint64_t quadro, uint64_t *t)
{
    rastro_entra(R_PREV);
    const int rc = fan_sceHmd2ReprojectionGetPredictedDisplayTime(quadro, t);
    rastro_sai(R_PREV, quadro, t ? *t : 0, rc);
    return rc;
}
static int h_sceHmd2ReprojectionSetParam(uint32_t imagem, uint64_t quadro, const void *param, const void *rastro)
{
    rastro_entra(R_PARAM);
    const int rc = fan_sceHmd2ReprojectionSetParam(imagem, quadro, param, rastro);
    rastro_sai(R_PARAM, imagem, quadro, rc);
    return rc;
}
static int h_sceVrTracker2GetResult(const void *p, void *r)
{
    rastro_entra(R_POSE);
    const int rc = fan_sceVrTracker2GetResult(p, r);
    uint32_t ap = 0;
    if (p) memcpy(&ap, (const uint8_t *)p + 4, 4);
    if (ap == 0xe020000)             /* so a cabeca vai para o rastro: as maos triplicariam as linhas */
        rastro_sai(R_POSE, ap, 0, rc);
    else
        __atomic_sub_fetch(&s_rastro[R_POSE].dentro, 1, __ATOMIC_RELAXED);
    return rc;
}
static int tv_troca(int i, int64_t a);
static int h_sceVideoOutSubmitFlip(int h, int i, int m, int64_t a)
{
    static unsigned tv_ditas;
    if (!VR(h) && tv_ditas++ < 6)
        fan_host_log("TV: SubmitFlip porta 0x%x, espelho 0x%x, indice %d", h, esp_tv(), i);
    if (VR(h))
        CONTA(quadros_vr);
    else
        CONTA(flips_tv);
    if (!VR(h) && h == esp_tv() && esp_assumiu_tv())
        return 0;                    /* prova LOUSA2: a TV troca so pelas nossas maos */
    if (!VR(h)) {
        __atomic_add_fetch(&diag_flip, 1, __ATOMIC_RELAXED);
        rastro_entra(R_FLIPTV);
        const int rc = r_sceVideoOutSubmitFlip(h, h == esp_tv() ? tv_troca(i, a) : i, m, a);
        rastro_sai(R_FLIPTV, (uint64_t)(uint32_t)i << 32 | (uint32_t)m, (uint64_t)a, rc);
        __atomic_sub_fetch(&diag_flip, 1, __ATOMIC_RELAXED);
        return rc;
    }
    rastro_entra(R_FLIPVR);
    const int rc = fan_sceVideoOutSubmitFlip(h, i, m, a);
    if (rc == 0)
        esp_quadro(i, a);
    rastro_sai(R_FLIPVR, (uint64_t)(uint32_t)i << 32 | (uint32_t)m, (uint64_t)a, rc);
    return rc;
}
static int h_sceVideoOutConfigureOutput(int h, uint64_t m, const void *o, const void *x, uint64_t y)
{
    return VR(h) ? fan_sceVideoOutConfigureOutput(h, m, o, x, y) : r_sceVideoOutConfigureOutput(h, m, o, x, y);
}
/* -- As duas horas que faltavam no estado da tela e da troca ------------------------------
 * No PS5 o estado da tela (sceVideoOutGetVblankStatus) traz em +0x18 a hora daquela batida, e o estado da troca
 * (sceVideoOutGetFlipStatus) traz em +0x40 a hora da troca. O Synapse (Unreal) junta as duas: para cada batida procura
 * a troca mais nova com hora MENOR que a da batida; e a "imagem na tela" dessa troca, e quando ela muda o jogo libera a
 * imagem anterior para desenhar de novo. Nos deixavamos os dois campos sem valor: nenhuma troca casava com nenhuma
 * batida, a imagem nunca era liberada e o jogo parava no quarto quadro (raio-X e leitura do jogo).
 * A unidade e a que a TV de verdade usa: medimos uma vez na porta da TV e copiamos. */
static int s_unid = -1;                  /* 0 = contador do processador, 1 = nanossegundos, 2 = microssegundos,
                                            3 = o mesmo contador, contado desde que o jogo abriu (medido no PS5:
                                            tela +0x18 e troca +0x40 andam ~1596 por microssegundo, como o contador) */
static uint64_t s_desvio;                /* unidade 3: contador do processador menos o do jogo */
static uint64_t marca_de(uint64_t us, uint64_t tsc)
{
    const int u = __atomic_load_n(&s_unid, __ATOMIC_RELAXED);
    return u == 1 ? us * 1000u : u == 2 ? us : u == 3 ? (tsc > s_desvio ? tsc - s_desvio : 0) : tsc;
}
static uint64_t longe(uint64_t a, uint64_t b) { return a > b ? a - b : b - a; }
static void medir_unidade(void)
{
    const int tv = esp_tv();
    if (tv < 0 || !r_sceVideoOutGetVblankStatus || !r_sceVideoOutGetFlipStatus)
        return;
    uint64_t v[16], f[16];
    memset(v, 0, sizeof v);
    memset(f, 0, sizeof f);
    const int rv = r_sceVideoOutGetVblankStatus(tv, v), rf = r_sceVideoOutGetFlipStatus(tv, f);
    const uint64_t tsc = __builtin_ia32_rdtsc(), us = fan_host_now_us();
    if (rv == 0 && __atomic_load_n(&s_unid, __ATOMIC_RELAXED) < 0) {
        int u = longe(v[3], v[2]) < 1ull << 34 ? 0 : longe(v[3], v[1] * 1000u) < 4000000000ull ? 1 :
                longe(v[3], v[1]) < 4000000 ? 2 : 0;
        if (u == 0 && v[1] > 1000000 && v[3] < v[2] && v[3] / v[1] >= 500 && v[3] / v[1] <= 5000) {
            s_desvio = v[2] - v[3];
            u = 3;
        }
        __atomic_store_n(&s_unid, u, __ATOMIC_RELAXED);
    }
    fan_host_log("relogio: TV de verdade, tela (0x%x): %llx %llx %llx %llx %llx; agora tsc %llx, %llu us; unidade %d", rv,
                 (unsigned long long)v[0], (unsigned long long)v[1], (unsigned long long)v[2], (unsigned long long)v[3],
                 (unsigned long long)v[4], (unsigned long long)tsc, (unsigned long long)us, s_unid);
    fan_host_log("relogio: TV de verdade, troca (0x%x): %llx %llx %llx %llx %llx %llx %llx %llx %llx %llx", rf,
                 (unsigned long long)f[0], (unsigned long long)f[1], (unsigned long long)f[2], (unsigned long long)f[3],
                 (unsigned long long)f[4], (unsigned long long)f[5], (unsigned long long)f[6], (unsigned long long)f[7],
                 (unsigned long long)f[8], (unsigned long long)f[9]);
}
/* A hora de uma troca: a da batida ANTERIOR a primeira vez que a contamos, menos 1. Assim ela e sempre menor que a
 * hora de qualquer batida que o jogo leia junto com ela, e fica igual enquanto a troca na tela for a mesma. */
static uint64_t marca_da_troca(uint64_t feitas)
{
    static pthread_mutex_t t = PTHREAD_MUTEX_INITIALIZER;
    static uint64_t de = ~0ull, us, tsc;
    r_pthread_mutex_lock(&t);
    if (feitas != de) {
        de = feitas;
        us = s_ritmo.ant_us;
        tsc = s_ritmo.ant_tsc;
    }
    const uint64_t m = marca_de(us, tsc);
    r_pthread_mutex_unlock(&t);
    return m ? m - 1 : 0;
}
/* A TV: quando pomos a nossa imagem no lugar da do jogo, o estado da troca de verdade diz "na tela esta a 11" (nossa).
 * O jogo tem que ler a imagem DELE que pediu naquela troca, como leria sem o NexoVR. */
static struct { int64_t arg; int32_t dele, nossa; } s_tv_trocas[64];
static uint32_t s_tv_ntrocas;
static int tv_troca(int i, int64_t a)
{
    const int r = esp_troca_tv(i);
    if (r != i) {
        const uint32_t n = __atomic_load_n(&s_tv_ntrocas, __ATOMIC_RELAXED), k = n % 64;
        s_tv_trocas[k].arg = a;
        s_tv_trocas[k].dele = i;
        s_tv_trocas[k].nossa = r;
        __atomic_store_n(&s_tv_ntrocas, n + 1, __ATOMIC_RELEASE);
    }
    return r;
}
static void tv_imagem_do_jogo(void *o)
{
    int64_t arg;
    int32_t atual;
    memcpy(&arg, (const uint8_t *)o + 0x18, 8);
    memcpy(&atual, (const uint8_t *)o + 0x38, 4);
    const uint32_t n = __atomic_load_n(&s_tv_ntrocas, __ATOMIC_ACQUIRE);
    for (uint32_t j = 0; j < 64 && j < n; j++) {
        const uint32_t k = (n - 1 - j) % 64;
        if (s_tv_trocas[k].arg == arg && s_tv_trocas[k].nossa == atual) {
            memcpy((uint8_t *)o + 0x38, &s_tv_trocas[k].dele, 4);
            return;
        }
    }
}
static int h_sceVideoOutGetFlipStatus(int h, void *o)
{
    if (!VR(h)) {
        rastro_entra(R_ESTTV);
        const int rc = r_sceVideoOutGetFlipStatus(h, o);
        if (rc == 0 && o && h == esp_tv())
            tv_imagem_do_jogo(o);
        uint64_t r[8] = {0};
        if (rc == 0 && o) memcpy(r, o, sizeof r);
        rastro_sai(R_ESTTV, r[0], r[3], (int64_t)(r[6] >> 32) << 8 | (rc != 0));   /* feitas, arg na tela, pendentes */
        return rc;
    }
    if (!o)
        return FAN_ERROR;
    rastro_entra(R_ESTVR);
    {
        uint64_t f = 0;
        int64_t ar = 0;
        int im = 0, pe = 0;
        esp_estado_trocas(&f, &ar, &im, &pe);
        rastro_sai(R_ESTVR, f, (uint64_t)ar, pe);                              /* feitas, arg na tela, pendentes */
    }
    static unsigned ditos;
    if (ditos < 3 || (ditos & 4095) == 0)
        fan_host_log("espelho: o jogo pergunta o estado das trocas do headset (%u vezes)", ditos + 1);
    ditos++;
    /* 0 trocas feitas, 8 hora, 0x10 tsc, 0x18 arg da ultima na tela, 0x30 na fila da GPU, 0x34 pendentes, 0x38 imagem na tela */
    uint64_t feitas;
    int64_t arg;
    int img, pend;
    if (esp_estado_trocas(&feitas, &arg, &img, &pend) == 0) {
        uint64_t r[9] = {feitas, fan_host_now_us(), __builtin_ia32_rdtsc(), (uint64_t)arg, 0, 0, 0, 0, 0};
        r[6] = (uint64_t)(uint32_t)(pend > 0 ? pend : 0) << 32;
        r[7] = (uint32_t)img;
        r[8] = marca_da_troca(feitas);                /* 0x40: a hora da troca (o PS5 preenche 0x80 bytes) */
        memcpy(o, r, sizeof r);
        if (avisos_atende(&s_avisos, esta_linha()))
            esp_troca_vista(feitas);
        return 0;
    }
    fan_stats st;
    fan_quadro q;
    fan_get_stats(&st);
    fan_ultimo_quadro(&q);
    uint64_t r[9] = {st.submitted, fan_host_now_us(), __builtin_ia32_rdtsc(), (uint64_t)q.arg, 0, 0, 0, 0, 0};
    r[7] = (uint32_t)st.last_buffer;                  /* 0x38: a imagem na tela */
    r[8] = marca_da_troca(st.submitted);              /* 0x40: a hora da troca */
    memcpy(o, r, sizeof r);
    return 0;
}
static int h_sceVideoOutIsFlipPending(int h)
{
    if (!VR(h))
        return r_sceVideoOutIsFlipPending(h);
    static unsigned ditos;
    if (ditos < 3 || (ditos & 4095) == 0)
        fan_host_log("espelho: o jogo pergunta se ha troca pendente no headset (%u vezes)", ditos + 1);
    ditos++;
    uint64_t feitas;
    int64_t arg;
    int img, pend;
    return esp_estado_trocas(&feitas, &arg, &img, &pend) == 0 && pend > 0;
}
static int h_sceVideoOutSetFlipRate(int h, int r) { return VR(h) ? 0 : r_sceVideoOutSetFlipRate(h, r); }
/* o ritmo da porta do headset e o da TV: e a TV que mostra os quadros dele */
static int porta(int h) { return VR(h) ? esp_tv() : h; }
static int h_sceVideoOutWaitVblank(int h)
{
    if (VR(h)) {                 /* a proxima batida do nosso relogio */
        ritmo_ligar();
        const uint64_t b = __atomic_load_n(&s_ritmo.batidas, __ATOMIC_ACQUIRE);
        for (int i = 0; i < 1000 && __atomic_load_n(&s_ritmo.batidas, __ATOMIC_ACQUIRE) == b; i++)
            r_sceKernelUsleep(200);
        __atomic_add_fetch(&ritmo_chamadas[1], 1, __ATOMIC_RELAXED);
        rastro_entra(R_VBLVR);
        rastro_sai(R_VBLVR, 0, 0, 0);
        return 0;
    }
    __atomic_add_fetch(&diag_vblank, 1, __ATOMIC_RELAXED);
    const uint64_t inicio = fan_host_now_us();
    rastro_entra(R_VBLTV);
    const int rc = r_sceVideoOutWaitVblank(porta(h));
    rastro_sai(R_VBLTV, 0, 0, rc);
    __atomic_add_fetch(&ritmo_chamadas[VR(h) != 0], 1, __ATOMIC_RELAXED);
    __atomic_add_fetch(&ritmo_us[VR(h) != 0], fan_host_now_us() - inicio, __ATOMIC_RELAXED);
    __atomic_sub_fetch(&diag_vblank, 1, __ATOMIC_RELAXED);
    return rc;
}
#define SEM_TV(h) (VR(h) && esp_tv() < 0)
static int h_sceVideoOutGetVblankStatus(int h, void *o)
{
    if (!VR(h))
        return r_sceVideoOutGetVblankStatus(h, o);
    if (!o)
        return FAN_ERROR;
    static unsigned pedidos;
    const unsigned np = __atomic_fetch_add(&pedidos, 1, __ATOMIC_RELAXED);
    if (np == 0 || np == 300 || np == 3000)
        medir_unidade();
    /* So perguntar tambem liga o relogio: o HITMAN nao espera batida nem pede aviso. Com a hora sempre em 0, o prazo dele
     * (hora da batida + 16,7 ms) ja nascia vencido, e ele pintava todo quadro de preto. */
    ritmo_ligar();
    const uint64_t us = s_ritmo.batida_us, tsc = s_ritmo.batida_tsc;
    const uint64_t r[4] = {s_ritmo.batidas, us, tsc, marca_de(us, tsc)};   /* contagem, hora, tsc, 0x18: a hora da batida */
    memcpy(o, r, sizeof r);
    rastro_entra(R_VBLEST);
    rastro_sai(R_VBLEST, r[0], 0, 0);
    return 0;
}
static int h_sceVideoOutGetOutputStatus(int h, void *o) { return SEM_TV(h) ? FAN_ERROR : r_sceVideoOutGetOutputStatus(porta(h), o); }
static int h_sceVideoOutGetResolutionStatus(int h, void *o) { return SEM_TV(h) ? FAN_ERROR : r_sceVideoOutGetResolutionStatus(porta(h), o); }
/* Os avisos da porta do headset sao do nosso relogio; os da TV continuam da TV. */
static int h_sceVideoOutAddFlipEvent(void *q, int h, void *x)
{
    if (!VR(h))
        return r_sceVideoOutAddFlipEvent(q, h, x);
    const int rc = r_sceKernelAddUserEventEdge(q, RITMO_FLIP);
    fila_por(s_flip.eq, s_flip.udata, q, x);
    ritmo_ligar();
    fan_host_log("ritmo: aviso de imagem trocada do headset -> relogio proprio (fila %p, 0x%x)", q, rc);
    return rc;
}
static int h_sceVideoOutAddVblankEvent(void *q, int h, void *x)
{
    if (!VR(h))
        return r_sceVideoOutAddVblankEvent(q, h, x);
    const int rc = r_sceKernelAddUserEventEdge(q, RITMO_VBL);
    fila_por(s_vbl.eq, s_vbl.udata, q, x);
    ritmo_ligar();
    fan_host_log("ritmo: aviso de tela pronta do headset -> relogio proprio (fila %p, 0x%x)", q, rc);
    return rc;
}
static int h_sceVideoOutDeleteFlipEvent(void *q, int h)
{
    if (!VR(h))
        return r_sceVideoOutDeleteFlipEvent(q, h);
    fila_tirar(s_flip.eq, q);
    return r_sceKernelDeleteUserEvent(q, RITMO_FLIP);
}
static int h_sceVideoOutDeleteVblankEvent(void *q, int h)
{
    if (!VR(h))
        return r_sceVideoOutDeleteVblankEvent(q, h);
    fila_tirar(s_vbl.eq, q);
    return r_sceKernelDeleteUserEvent(q, RITMO_VBL);
}

/* -- Agc: jogos que entregam a imagem pela GPU ------------------------------------ */
static uint32_t *h_sceAgcDcbSetFlip(void *l, uint32_t h, int32_t i, uint32_t m, int64_t a)
{
    static unsigned tv_ditas;
    if (!VR((int)h) && tv_ditas++ < 6)
        fan_host_log("TV: DcbSetFlip porta 0x%x, espelho 0x%x, indice %d", h, esp_tv(), i);
    if (VR((int)h)) {
        CONTA(quadros_vr);
        rastro_entra(R_DCBVR);
        rastro_sai(R_DCBVR, (uint64_t)(uint32_t)i << 32 | m, (uint64_t)a, 0);
        return esp_flip_gpu(l, i, a);
    }
    CONTA(flips_tv);
    rastro_entra(R_DCBTV);
    rastro_sai(R_DCBTV, (uint64_t)(uint32_t)i << 32 | m, (uint64_t)a, 0);
    if ((int)h == esp_tv() && esp_assumiu_tv()) {
        uint32_t *p = esp_flip_tv_nada(l);
        if (p) return p;
    }
    static unsigned modos_ditos;
    if (modos_ditos++ < 3)
        fan_host_log("ritmo: o jogo troca a TV pela GPU no modo %u", m);
    return r_sceAgcDcbSetFlip(l, h, (int)h == esp_tv() ? tv_troca(i, a) : i, m, a);
}
static uint32_t h_sceAgcDriverWaitUntilSafeForRendering(uint32_t **p, uint32_t n, uint32_t r, uint32_t h, int32_t i)
{
    if (!VR((int)h))
        return r_sceAgcDriverWaitUntilSafeForRendering(p, n, r, h, i);
    /* Como no PS VR2: o jogo so desenha de novo numa imagem depois que o NexoVR terminou de ler a troca anterior
     * dela. Antes era um NOP e o jogo apagava a imagem enquanto a liamos (Horizon: quadros inteiros pretos). */
    uint32_t pedido = 0;
    const uint64_t onde = n >= 7 && p && *p ? esp_imagem_lida(i, &pedido) : 0;
    {
        static unsigned ditos;
        if (ditos++ < 3)
            fan_host_log("espelho: o jogo espera a imagem %d (%u palavras): %s", i, n, onde ? "esperando a nossa leitura" : "sem espera");
    }
    if (onde) {
        uint32_t *w = *p;
        memset(w, 0, n * 4u);
        const uint32_t espera[7] = {0xc0053c00u, 5u | 1u << 4, (uint32_t)onde, (uint32_t)(onde >> 32), pedido, 0xffffffffu, 4};
        memcpy(w, espera, sizeof espera);
        if (n == 8)
            w[7] = 0x80000000u;                   /* uma palavra sobrando: preenchimento */
        else if (n > 8)
            w[7] = 0xc0001000u | (n - 9) << 16;   /* o resto vira NOP */
        *p += n;
        return 0;
    }
    if (n >= 2 && p && *p) {         /* sem a nossa memoria ainda: um NOP no lugar */
        memset(*p, 0, n * 4u);
        (*p)[0] = 0xc0001000u | (n - 2) << 16;
        *p += n;
    }
    return 0;
}
/* O mesmo pedido pela biblioteca de desenho (o Synapse, Unreal, chama esta e nao a do controlador). Sem este gancho o
 * pedido ia para o PS5 com a nossa porta do headset, que so existe para nos. A lista de comandos e a do AGC, como o
 * VIVR (ps5vk_private.h) e o PS5VR (sce_agc.h) declaram: fundo, topo, sobe (comandos), desce (dados), aviso de falta
 * de espaco, dado dele, palavras reservadas. Se nao couber (ou a lista nao tiver essa cara), fica sem a espera. */
typedef struct { uint32_t *fundo, *topo, *sobe, *desce; uintptr_t aviso; void *dado; uint32_t reserva, r; } lista_agc;
static uint32_t *h_sceAgcDcbWaitUntilSafeForRendering(void *l, uint32_t h, int32_t i)
{
    rastro_entra(R_ESPERA);
    if (!VR((int)h)) {
        uint32_t *const rr = r_sceAgcDcbWaitUntilSafeForRendering(l, h, i);
        rastro_sai(R_ESPERA, h, (uint64_t)(uint32_t)i, rr != NULL);
        return rr;
    }
    lista_agc *const c = l;
    uint32_t *const onde = c ? c->sobe : NULL;
    const int cabe = c && c->fundo && c->fundo <= c->sobe && c->sobe <= c->desce && c->desce <= c->topo &&
                     (size_t)(c->desce - c->sobe) >= 7u + (size_t)c->reserva;
    /* Nada escrito na lista. O jogo que usa esta espera (Synapse, Unreal) monta listas adiantado, e a GPU do PS5 atende
     * uma lista de cada vez: a nossa leitura da imagem entrava atras da lista que esperava por ela, e so andava pela
     * valvula de 50 ms (medido: leitura de 30 ms em media, picos de 86, jogo a 30 quadros/s). Quem segura
     * esse jogo e o estado das trocas: ele so desenha numa imagem depois de ver a outra na tela, e nos so mostramos uma
     * troca depois de le-la (esp_batida). */
    if (!cabe) {
        static unsigned ditas;
        if (ditas++ < 5)
            fan_host_log("espelho: a espera da imagem %d nao coube na lista do jogo (%p %p %p %p, reserva %u)", i,
                         c ? (void *)c->fundo : NULL, c ? (void *)c->topo : NULL, c ? (void *)c->sobe : NULL,
                         c ? (void *)c->desce : NULL, c ? c->reserva : 0);
    }
    esp_espera_gpu();
    rastro_sai(R_ESPERA, h, (uint64_t)(uint32_t)i, cabe);
    return onde;
}

/* -- as bibliotecas ---------------------------------------------------------------- */
#define LIB_FALSA 0x7f4d0000
static int h_sceSysmoduleLoadModule(uint32_t id)
{
    /* As de VR nao carregam: a cada biblioteca nova o sistema religa as funcoes verdadeiras por
     * uns 50 ms, e sem headset a do rastreador pode nunca voltar. Sem elas, nao ha o que religar. */
    if (id == 0x12a || id == 0x12b) {
        fan_host_log("modulo: biblioteca VR 0x%x: a nossa no lugar", id);
        refazer();
        return 0;
    }
    const int rc = r_sceSysmoduleLoadModule(id);
    fan_host_log("modulo: biblioteca 0x%x -> 0x%08x", id, rc);
    refazer();
    return rc;
}
static int h_sceSysmoduleIsLoaded(uint32_t id) { return id == 0x12a || id == 0x12b ? 0 : r_sceSysmoduleIsLoaded(id); }
static int h_sceSysmoduleUnloadModule(uint32_t id) { return id == 0x12a || id == 0x12b ? 0 : r_sceSysmoduleUnloadModule(id); }
/* O disco da copia pode recusar a lista de uma pasta se o jogo oferece menos espaco que um bloco dele
 * (0x80020016; visto no Beat Saber: 16 KB oferecidos, blocos de 64 KB). Sem a lista de
 * Media/UnitySubsystems o Unity recusa o proprio plugin de VR e quebra. Aqui o pedido vai com espaco
 * de sobra, e o jogo recebe em partes. O resto passa direto. */
#define LISTA_TAM (128u << 10)        /* multiplo do bloco; o byte a mais fecha o ultimo nome */
#define LISTA_INVALIDA ((int)0x80020016)
static struct { int fd, tem, foi; _Alignas(16) char b[LISTA_TAM + 16]; } s_lista[3];   /* tem > foi: ha o que entregar */
static pthread_mutex_t s_lista_trava;
#ifdef FAN_TV120
/* Teste: o jogo "declara" taxa alta (attribute3 0x80040, +0x4c da ficha), para a saida da TV aceitar
 * 119,88 Hz (sem isso: 0x80290016, VIVR ps5vk_wsi.c). O mesmo jeito do Ghost VR com 0x400 (ps5compat.c). */
static int h_sceKernelGetAppInfo(int pid, void *info)
{
    const int rc = r_sceKernelGetAppInfo(pid, info);
    if (rc == 0 && info)
        *(uint32_t *)((uint8_t *)info + 0x4c) |= 0x80040u;
    return rc;
}
#endif
static void anota_video(const char *nome, int rc);
static int h_sceKernelOpen(const char *c, int f, uint16_t m)
{
    const int fd = r_sceKernelOpen(c, f, m);
    anota_video(c, fd);
    if (fd < 0 && fan_cabecalho.opcoes & MOD_OP_POUPA && (uint64_t)c > 0x10000) {
        static int ruins;
        if (__atomic_add_fetch(&ruins, 1, __ATOMIC_RELAXED) <= 60)
            fan_host_log("poupa: nao abriu %s (0x%08x)", c, (unsigned)fd);
    }
    if (fd >= 0)                         /* numero reusado: a lista velha nao e desta pasta */
        for (int i = 0; i < 3; i++)
            if (__atomic_load_n(&s_lista[i].tem, __ATOMIC_ACQUIRE) && s_lista[i].fd == fd) {
                r_pthread_mutex_lock(&s_lista_trava);
                if (s_lista[i].fd == fd)
                    s_lista[i].tem = s_lista[i].foi = 0;
                r_pthread_mutex_unlock(&s_lista_trava);
            }
    return fd;
}
/* Linhas que cabem em n, cada uma so com o tamanho do nome: no disco a ultima vem esticada ate o fim do
 * bloco (uma pasta com 3 nomes da 64 KB). 0 = nao havia mais nenhum nome guardado. */
static int entrega(int i, char *b, int n)
{
    int k = 0;
    while (s_lista[i].foi + 8 < s_lista[i].tem) {
        const uint8_t *de = (const uint8_t *)s_lista[i].b + s_lista[i].foi;
        const int resta = s_lista[i].tem - s_lista[i].foi, letras = de[7], util = (8 + letras + 1 + 3) & ~3;
        int tam = de[4] | de[5] << 8;
        if (tam < 8 || tam > resta)
            tam = resta;
        if (letras && 8 + letras <= tam) {
            if (k + util > n) {
                if (!k)
                    k = LISTA_INVALIDA;
                return k;
            }
            memset(b + k, 0, (size_t)util);
            memcpy(b + k, de, (size_t)(8 + letras));
            b[k + 4] = (char)(util & 255), b[k + 5] = (char)(util >> 8);
            k += util;
        }
        s_lista[i].foi += tam;
    }
    s_lista[i].tem = s_lista[i].foi = 0;
    return k;
}
static void mostra_lista(int i, int fd, int n)
{
    static int ditas;
    if (ditas >= 6)
        return;
    ditas++;
    fan_host_log("pasta: 0x%x recusou %d bytes; com mais espaco -> 0x%x", (unsigned)fd, n, (unsigned)s_lista[i].tem);
    for (int k = 0, q = 0; k + 8 < s_lista[i].tem && q < 8; q++) {
        const uint8_t *de = (const uint8_t *)s_lista[i].b + k;
        const int tam = de[4] | de[5] << 8;
        fan_host_log("pasta:   linha de %d, tipo %d, %d letras: %s", tam, de[6], de[7], (const char *)de + 8);
        if (tam < 8)
            break;
        k += tam;
    }
}
static int h_sceKernelGetdents(int fd, char *b, int n)
{
    int rc = 0, vaga = -1;
    r_pthread_mutex_lock(&s_lista_trava);
    for (int i = 0; i < 3; i++)
        if (!s_lista[i].tem)
            vaga = i;
        else if (s_lista[i].fd == fd) {
            rc = entrega(i, b, n);
            vaga = i;
            break;
        }
    if (!rc) {
        rc = r_sceKernelGetdents(fd, b, n);
        if (rc == LISTA_INVALIDA && b && n > 0 && n < (int)LISTA_TAM && vaga >= 0)
            for (int vez = 0; vez < 64; vez++) {     /* um bloco sem nome nenhum nao e o fim da pasta */
                rc = r_sceKernelGetdents(fd, s_lista[vaga].b, (int)LISTA_TAM);
                if (rc <= 0 || rc > (int)LISTA_TAM)
                    break;
                s_lista[vaga].b[rc] = 0;
                s_lista[vaga].fd = fd, s_lista[vaga].foi = 0;
                __atomic_store_n(&s_lista[vaga].tem, rc, __ATOMIC_RELEASE);
                mostra_lista(vaga, fd, n);
                rc = entrega(vaga, b, n);
                if (rc)
                    break;
            }
    }
    r_pthread_mutex_unlock(&s_lista_trava);
    return rc;
}
static int h_sceKernelLoadStartModule(const char *c, size_t n, const void *a, uint32_t f, void *o, int *r)
{
    const int h = r_sceKernelLoadStartModule(c, n, a, f, o, r);
    const char *nome = c ? c : "";
    for (const char *p = nome; *p; p++)
        if (*p == '/')
            nome = p + 1;
    fan_host_log("modulo: o jogo carregou %s -> 0x%x", nome, h);
    if ((uint32_t)h == 0x80020002u && !strcmp(nome, "Il2CppUserAssemblies.prx"))   /* o codigo do jogo (Unity): sem ele o jogo sempre fecha */
        fan_host_log("falta no jogo: %s", nome);
    refazer();
    if (h < 0 && (!strncmp(nome, "libSceHmd2", 10) || !strncmp(nome, "libSceVrTracker2", 16))) {
        if (r)
            *r = 0;
        return LIB_FALSA;
    }
    return h;
}
int h_sceKernelDlsym(int h, const char *nome, void **onde);

/* -- as leituras do jogo (APR): so anota as primeiras, para achar travamentos --------- */
static int anota(void)
{
    static int n;
    return __atomic_load_n(&n, __ATOMIC_RELAXED) < 150 && __atomic_add_fetch(&n, 1, __ATOMIC_RELAXED) <= 150;
}
static int ponteiro(uint64_t p) { return p > 0x10000 && p < 0x800000000000ull && !(p & 3); }
/* Os videos que o jogo abre (Bink .bk2/.bik, .mp4), com a hora: no Horizon a abertura da Sony, o logo, os
 * tutoriais e as quedas sao videos em arquivo, e os momentos de tela preta batem com eles. Ate 300 linhas. */
static void anota_video(const char *nome, int rc)
{
    static int n;
    if (!nome || (uint64_t)nome < 0x10000)
        return;
    const char *fim = nome;
    while (*fim && fim - nome < 400)
        fim++;
    if (fim - nome < 5 || (strcmp(fim - 4, ".bk2") && strcmp(fim - 4, ".bik") && strcmp(fim - 4, ".mp4")))
        return;
    if (__atomic_add_fetch(&n, 1, __ATOMIC_RELAXED) <= 300)
        fan_host_log("video: aos %llu s o jogo procurou %s -> 0x%08x", (unsigned long long)(r_sceKernelGetProcessTime() / 1000000u), nome,
                     (unsigned)rc);
}
static int h_sceKernelAprResolveFilepathsToIdsAndFileSizes(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t f, uint64_t g)
{
    const int rc = r_sceKernelAprResolveFilepathsToIdsAndFileSizes(a, b, c, d, f, g);
    for (uint64_t i = 0; ponteiro(a) && i < b && i < 16; i++)
        anota_video(((const char *const *)a)[i], rc);
    static int ruins;
    if (anota() || (rc < 0 && fan_cabecalho.opcoes & MOD_OP_POUPA && __atomic_add_fetch(&ruins, 1, __ATOMIC_RELAXED) <= 150)) {
        const char *nome = ponteiro(a) ? *(const char *const *)a : NULL;
        fan_host_log("apr: procura %s (%u) -> 0x%08x, id 0x%x", (uint64_t)nome > 0x10000 ? nome : "?", (unsigned)b, rc,
                     ponteiro(c) ? *(const uint32_t *)c : 0);
    }
    return rc;
}
static int h_sceKernelAprSubmitCommandBufferAndGetResult(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t f, uint64_t g)
{
    const int rc = r_sceKernelAprSubmitCommandBufferAndGetResult(a, b, c, d, f, g);
    if (anota())
        fan_host_log("apr: pede 0x%llx prio %u -> 0x%08x, id 0x%x", (unsigned long long)a, (unsigned)b, rc,
                     ponteiro(d) ? *(const uint32_t *)d : 0);
    return rc;
}
static int h_sceKernelAprWaitCommandBuffer(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t f, uint64_t g)
{
    const int diz = anota();
    if (diz)
        fan_host_log("apr: espera 0x%x", (unsigned)a);
    const int rc = r_sceKernelAprWaitCommandBuffer(a, b, c, d, f, g);
    if (diz)
        fan_host_log("apr: terminou 0x%x -> 0x%08x", (unsigned)a, rc);
    return rc;
}

/* -- a tabela ------------------------------------------------------------------------ */
#define T(nome, f)  {NID_##nome, #nome, (void *)f, 0}
#define H(nome)     {NID_##nome, #nome, (void *)h_##nome, (void **)&r_##nome}
#define HV(nome)    T(nome, h_##nome)
#define F(nome)     T(nome, fan_##nome)
static const struct { const char *nid, *nome; void *f; void **real; } k_trocas[] = {
    HV(sceHmd2Initialize), F(sceHmd2Terminate), HV(sceHmd2Open), F(sceHmd2Close), HV(sceHmd2GetDeviceInformation),
    F(sceHmd2GetFieldOfViewWithoutHandle), F(sceHmd2GetFieldOfView), HV(sceHmd2SetVibration), HV(sceHmd2GetDeviceInformationByHandle),
    F(sceVrTracker2SetCoordinateSystem), F(sceVrTracker2GetCoordinateSystem), F(sceVrTracker2LocateCoordinateSystem),
    F(sceVrTracker2GetPlayAreaBoundaryGeometry), F(sceVrTracker2GetPlayAreaOrientedBoundingBox),
    /* pelo NID: o nome da Sony ainda nao sabemos */
    {"retc+-uRMhk", "olhar (retc+-uRMhk)", (void *)h_olhar, 0}, {"IdI2f+xHIeA", "centralizar (IdI2f+xHIeA)", (void *)h_centralizar, 0},
    {"uv0Ae+jCeWY", "sceHmd2ReprojectionSetAllowPositionalReprojection", (void *)h_posicional, 0},
    {"QxBJF-G2v5k", "sceHmd2ReprojectionSetParamWithBuffer", (void *)h_spb, 0},
    {"FkQX7rjFomk", "sceHmd2ReprojectionSetTiming", (void *)h_ritmo_vr, 0},
    H(sceSystemServiceGetStatus), H(sceSystemServiceReceiveEvent),
    HV(sceHmd2GazeGetResult), HV(sceHmd2InternalGazeStart), HV(sceHmd2InternalGazeStop),
    F(sceVrSetupDialogInitialize), F(sceVrSetupDialogTerminate), F(sceVrSetupDialogOpen), F(sceVrSetupDialogClose),
    F(sceVrSetupDialogUpdateStatus), F(sceVrSetupDialogGetStatus), F(sceVrSetupDialogGetResult),
    F(sceHmd2ReprojectionQuerySeeThroughBufferSizeAlign), F(sceHmd2ReprojectionGetStatus),
    F(sceHmd2ReprojectionQueryBufferSizeAlign), HV(sceHmd2ReprojectionQueryDisplayBufferSizeAlign),
    HV(sceHmd2ReprojectionInitialize), HV(sceHmd2ReprojectionTerminate), F(sceHmd2ReprojectionEnableVrMode),
    HV(sceHmd2ReprojectionDisableVrMode), HV(sceHmd2ReprojectionBeginFrame), HV(sceHmd2ReprojectionGetPredictedDisplayTime),
    HV(sceHmd2ReprojectionSetParam), HV(sceHmd2ReprojectionSetRenderConfig),
    F(sceHmd2ReprojectionGetMirroringWorkMemorySizeAlign), HV(sceHmd2ReprojectionGetMirroringDisplayBufferSizeAlign),
    F(sceHmd2ReprojectionSetMirroringOption), HV(sceHmd2ReprojectionEnableMirroring), HV(sceHmd2ReprojectionDisableMirroring),
    F(sceVrTracker2QueryMemory), F(sceVrTracker2Initialize), F(sceVrTracker2RegisterDevice), HV(sceVrTracker2GetResult),
    F(sceVrTracker2UnregisterDevice), F(sceVrTracker2Finalize),
    H(scePadReadState), H(scePadRead), H(scePadReadStateExt), H(scePadReadExt),
    H(scePadGetControllerInformation), H(scePadGetExtControllerInformation), H(scePadDeviceClassGetExtendedInformation), H(scePadIsValidHandle),
    H(scePadSetVibration), H(scePadSetVibrationMode), H(scePadSetTriggerEffect), H(scePadGetTriggerEffectState),
    H(scePadSetLightBar), H(scePadResetLightBar), H(scePadSetMotionSensorState), H(scePadSetTiltCorrectionState),
    H(scePadSetAngularVelocityDeadbandState), H(scePadResetOrientation), H(scePadVrControllerRead), F(scePadVrControllerReadCombinedState),
    F(scePadVrControllerGetDeviceInformation), H(scePadVrControllerGetTriggerEffectState),
    H(scePadOpen), H(scePadGetHandle), H(scePadClose), F(scePadVrControllerReadState),
    H(sceAudioOutOpen), H(sceAudioOut2PortCreate), H(sceAudioOut2PortSetAttributes),
    F(scePadVrControllerSetVibrationMode), F(scePadVrControllerSetVibration), HV(scePadVrControllerSetTriggerEffect),
    HV(scePadVrControllerSetTriggerEffects), HV(scePadVrControllerGetTriggerEffectStates),
    H(sceVideoOutOpen), H(sceVideoOutClose), H(sceVideoOutRegisterBuffers2), H(sceVideoOutUnregisterBuffers),
    H(sceVideoOutSubmitFlip), H(sceVideoOutConfigureOutput), H(sceVideoOutGetFlipStatus), H(sceVideoOutIsFlipPending),
    H(sceVideoOutSetFlipRate), H(sceVideoOutWaitVblank), H(sceVideoOutGetVblankStatus), H(sceVideoOutGetOutputStatus),
    H(sceVideoOutGetResolutionStatus), H(sceVideoOutAddFlipEvent), H(sceVideoOutAddVblankEvent),
    H(sceVideoOutDeleteFlipEvent), H(sceVideoOutDeleteVblankEvent), H(sceKernelWaitEqueue),
    H(sceKernelAprResolveFilepathsToIdsAndFileSizes), H(sceKernelAprSubmitCommandBufferAndGetResult),
    H(sceKernelAprWaitCommandBuffer),
    H(sceAgcDcbSetFlip), H(sceAgcDriverWaitUntilSafeForRendering), H(sceAgcDcbWaitUntilSafeForRendering),
    H(sceSysmoduleLoadModule), H(sceSysmoduleIsLoaded), H(sceSysmoduleUnloadModule), H(sceKernelLoadStartModule), H(sceKernelDlsym),
    H(sceKernelOpen), H(sceKernelGetdents),
    H(sceKernelAllocateDirectMemory), H(sceKernelAllocateMainDirectMemory), H(sceKernelMapNamedFlexibleMemory), H(sceKernelMapFlexibleMemory), H(sceKernelBatchMap), H(sceKernelAprSubmitCommandBuffer), H(sceKernelAprSubmitCommandBufferAndGetId), H(sceAjmInitialize), H(sceAjmModuleRegister), H(sceAjmMemoryRegister), H(sceAjmInstanceCreate), H(sceAjmBatchStartBuffer), H(sceAjmBatchWait),
#ifdef FAN_TV120
    H(sceKernelGetAppInfo),
#endif
};
#define NTROCAS (sizeof k_trocas / sizeof k_trocas[0])
_Static_assert(sizeof k_trocas[0] == sizeof(mod_troca), "a tabela que o residente le");

/* O jogo procura uma funcao pelo nome. 1 = respondido, o resultado em *rc; 0 = e com o sistema. */
__attribute__((used)) static int procura(int h, const char *nome, void **onde, int64_t *rc)
{
    *rc = FAN_ERROR;
    if (!nome || !onde)
        return h == LIB_FALSA;
    if (!strcmp(nome, "UnityPluginLoad") || !strcmp(nome, "SetStereoRenderingMode"))
        fan_host_log("unity: o jogo procura %s em 0x%x", nome, (unsigned)h);
    for (size_t i = 0; i < NTROCAS; i++) {
        if (strcmp(nome, k_trocas[i].nome))
            continue;
        if (!(fan_cabecalho.opcoes & MOD_OP_POUPA) && (!strncmp(nome, "sceAjm", 6) || !strncmp(nome, "sceKernelAllocate", 17) ||
            !strncmp(nome, "sceKernelMap", 12) || !strcmp(nome, "sceKernelBatchMap") || !strncmp(nome, "sceKernelAprSubmitCommandBuffer", 31)) &&
            strcmp(nome, "sceKernelAprSubmitCommandBufferAndGetResult"))
            return h == LIB_FALSA;       /* FrameFive: only noted in the game that needs it */
        if (k_trocas[i].real && !*k_trocas[i].real)
            refazer();                   /* a biblioteca acabou de chegar: o residente acha a verdadeira */
        if (k_trocas[i].real && !*k_trocas[i].real)
            return h == LIB_FALSA;
        *onde = k_trocas[i].f;
        *rc = 0;
        return 1;
    }
    if (!strncmp(nome, "sceHmd2", 7) || !strncmp(nome, "sceVrTracker2", 13)) {
        *onde = vazia_para(nome);
        *rc = 0;
        return 1;
    }
    return h == LIB_FALSA;
}
/* O sistema olha de quem e a chamada, pelo endereco de volta: vinda de nos, diz que nada existe (visto
 * no Beat Saber). Por isso o que nao e nosso segue por salto, com a pilha do jogo intacta. */
int h_sceKernelDlsym(int h, const char *nome, void **onde);
__asm__(".text\n.hidden h_sceKernelDlsym\n.globl h_sceKernelDlsym\nh_sceKernelDlsym:\n"
        "  pushq %rdi\n  pushq %rsi\n  pushq %rdx\n  subq $16, %rsp\n  movq %rsp, %rcx\n"
        "  call procura\n  movl %eax, %ecx\n  movq (%rsp), %rax\n  addq $16, %rsp\n"
        "  popq %rdx\n  popq %rsi\n  popq %rdi\n  testl %ecx, %ecx\n  jz 1f\n  retq\n"
        "1: jmpq *r_sceKernelDlsym(%rip)\n");

#define X(lib, ret, nome, args) {"lib" #lib ".sprx", #nome, (void **)&r_##nome},
static const struct { const char *lib, *nome; void **vaga; } k_importa[] = {REAIS(X)};
#undef X
_Static_assert(sizeof k_importa[0] == sizeof(mod_importa), "a tabela que o residente le");

/* O fim da porta (residente/porta.h): espera o comeco do jogo voltar ao lugar e segue dele. */
__attribute__((used)) volatile uint32_t mod_livre;
void mod_retomar(void *pilha);
__asm__(".text\n.hidden mod_retomar\n.globl mod_retomar\nmod_retomar:\n"
        "1: pause\n  cmpl $0, mod_livre(%rip)\n  je 1b\n"
        "  movq %rdi, %rsp\n  popfq\n"
        "  popq %r15\n  popq %r14\n  popq %r13\n  popq %r12\n  popq %r11\n  popq %r10\n  popq %r9\n  popq %r8\n"
        "  popq %rdi\n  popq %rsi\n  popq %rbp\n  popq %rbx\n  popq %rdx\n  popq %rcx\n  popq %rax\n"
        "  retq\n");

/* Na linha principal do jogo, antes da primeira instrucao dele. */
static void iniciar(void)
{
    if (fan_cabecalho.opcoes & MOD_OP_OLHAR)
        fan_baixo_max = 1.65f;   /* Horizon: 59 degrees down instead of 65: the same dots over less picture, so sharper */
    fan_host_log("modulo: dentro do jogo");
    vigiar_queda();
    /* fan_sempre_60 was tried in Saints & Sinners (test 5): it makes 54 to 61 a second, so it misses beats of 60, and each miss
     * costs 17 ms instead of 11. More judder. Left off. */
    if (fan_cabecalho.opcoes & MOD_OP_MEMORIA_ANTES)
        esp_reservar();
}

/* "Existe jogo salvo?" (abertura.h): a verdade sempre, menos quando a pergunta decide se os logos aparecem. */
static void (*r_abertura)(void *, uint8_t *, uint8_t *);
static void h_abertura(void *de, uint8_t *quadro, uint8_t *resposta)
{
    const int logos = abertura_dos_logos(quadro);
    r_abertura(de, quadro, resposta);
    if (logos) {
        fan_host_log("abertura: o jogo ia pular os logos (jogo salvo %d); mandei mostrar", *resposta);
        *resposta = 0;
    }
}

__attribute__((used)) mod_cabecalho fan_cabecalho = {
    .magica = MOD_MAGICA,
    .importa = (uint64_t)k_importa,
    .trocas = (uint64_t)k_trocas,
    .conversa = (uint64_t)&g_conversa,
    .iniciar = (uint64_t)iniciar,
    .retomar = (uint64_t)mod_retomar,
    .livre = (uint64_t)&mod_livre,
    .vazias = (uint64_t)k_vazias,
    .abertura = (uint64_t)h_abertura,
    .abertura_real = (uint64_t)&r_abertura,
    .nimporta = sizeof k_importa / sizeof k_importa[0],
    .ntrocas = NTROCAS,
};
