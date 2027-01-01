/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * chip.c no PC, com um chip e um porteiro de mentira: abrir, recusar tamanho e taxa, comprimir, perder a vez, travar e
 * fechar quando o jogo sai do VR. Nao prova o chip de verdade: so a nossa logica. */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <unistd.h>
#include "../modulo/modulo.h"
#include "../modulo/chip.h"
#define X(lib, ret, nome, args) ret (*r_##nome) args;
REAIS(X)
#undef X
int g_cod_hw; void cab_rede_ip(uint32_t ip) { (void)ip; }
volatile unsigned fan_frame_us = 16667;
static char s_log[1 << 16];
void fan_host_log(const char *f, ...)
{
    char l[600]; va_list a; va_start(a, f); vsnprintf(l, sizeof l, f, a); va_end(a);
    if (getenv("VER")) puts(l);
    strncat(s_log, l, sizeof s_log - strlen(s_log) - 2); strcat(s_log, "\n");
}
uint64_t fan_host_now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000ull + t.tv_nsec / 1000; }
static void (*s_cb)(uint32_t, uint32_t, void *);
static int nega130, nega4k, tetokbps = 1000000, trava, abertos, blocos;
static uint32_t s_h, s_alvo = 20000000, s_pendente, s_chave;
static uint8_t dado[0x100];
static int SetCb(uint32_t v, void (*f)(uint32_t, uint32_t, void *), void *u) { (void)v; (void)u; s_cb = f; return 0; }
static int ClrCb(uint32_t v) { (void)v; s_cb = NULL; return 0; }
static void avisa(uint32_t v, uint32_t tipo, const char *e, int ok) { memset(dado, 0, sizeof dado); dado[0] = ok; dado[4] = 1; strcpy((char *)dado + 0x18, e); s_cb(v, tipo, dado); }
static int Muda(uint32_t v, const char *e, uint64_t h, uint32_t p) { (void)h; (void)p; avisa(v, 1, e, !(nega130 && v == 130)); return 0; }
/* 0 = like 13.60. 1 = takes other sizes than ours. 2 = no H.265 at all, and no way to ask for the picture (as seen on 9.60) */
static int velho; static int presets;
static int QPreset(void *r, void *c, void *s) { presets++;
    if (velho && ((uint32_t *)r)[2] == 2) {
        const uint64_t *s1 = ((void **)s)[1], *c1 = ((void **)c)[1];
        if (velho == 2 || s1[0] != 0x18 || c1[0] != 0x30) return (int)0x80c70005;
    }
 s_h = ((uint32_t *)r)[4]; uint32_t *c3 = ((void **)c)[3]; c3[2 + 3] = 1 << 20; return 0; }
static int QHeader(void *c, void *h) { (void)c; uint8_t *d = (uint8_t *)h + 8; for (int i = 0; i < 3; i++) { uint8_t *x = d + i * 0x88; memcpy(x, "\0\0\0\1", 4); x[4] = (32 + i) << 1; x[5] = 1; *(uint64_t *)(x + 0x80) = 12; } return 0; }
static int QMem(void *c, void *m) { (void)c; void **p = (void **)m + 1; ((uint64_t *)p[0])[1] = 200000; ((uint64_t *)p[1])[1] = 10 << 20; ((uint64_t *)p[2])[1] = s_h > 2000 ? 60 << 20 : 30 << 20; return 0; }
static int Cria(void *c, void *m, void **v) { (void)c; (void)m; if (nega4k && s_h > 2000) return (int)0x80c78000; *v = &abertos; abertos++; return 0; }
static int Apaga(void *v) { (void)v; abertos--; return 0; }
static int Ok2(void *a, void *b) { (void)a; (void)b; return 0; }
static int nao_para;
static int Ok1(void *a) { (void)a; return nao_para ? -1 : 0; }
static int Get(void *v, void *p) { (void)v; uint32_t *t = ((void **)p)[3]; t[2] = s_alvo; t[3] = s_alvo + s_alvo / 10; t[4] = 500000; return 0; }
static int Set(void *v, void *p) { (void)v; uint32_t *t = ((void **)p)[3]; if (t) s_alvo = t[2]; if (((void **)p)[2]) s_chave = 1; return 0; }
static int s_dorme; void teste_lento(int us) { s_dorme = us; }
static int Poe(void *v, void *i) { if (s_dorme) usleep(s_dorme); (void)v; (void)i; if (s_alvo / 1000 > (uint32_t)tetokbps) return (int)0x80c70001; s_pendente = 3; return 0; }
static int Tira(void *v, void *s)
{
    (void)v;
    if (velho == 2) return (int)0x80c70011;
    if (velho == 1) {
        const uint64_t *in = ((void **)s)[3];
        if (!in || in[0] != 0x48 || !in[3] || *(uint64_t *)in[3] != 0x28) return (int)0x80c70011;
    }
    if (trava || !s_pendente || --s_pendente) return (int)0x80c70101u;
    uint64_t *f = ((void **)s)[2]; uint8_t *d = (uint8_t *)f[2];
    memset(d, 0x55, 5000); memcpy(d, "\0\0\0\1", 4); d[4] = (s_chave ? 19 : 1) << 1; s_chave = 0; f[1] = 5000;
    return 0;
}
static int Aloca(int64_t a, int64_t b, size_t n, size_t al, int t, int64_t *o) { (void)a; (void)b; (void)al; (void)t; *o = (int64_t)n; blocos++; return 0; }
static int Mapa(void **v, size_t n, int p, int f, int64_t o, size_t al) { (void)p; (void)f; (void)o; *v = aligned_alloc(al, n); return 0; }
static int Solta(int64_t o, size_t n) { (void)o; (void)n; blocos--; return 0; }
static int Desmapa(void *p, size_t n) { (void)n; free(p); return 0; }
static size_t s_livre = 1u << 30;
static int Livre(int64_t a, int64_t b, size_t c, int64_t *o, size_t *n) { (void)a; (void)b; (void)c; *o = 0; *n = s_livre; return 0; }
static int VQ(const void *a, int f, void *m, size_t n) { (void)f; memset(m, 0, n); ((uint64_t *)m)[0] = (uint64_t)a; ((uint64_t *)m)[1] = (uint64_t)a + (40 << 20); ((int *)m)[6] = 0x33; ((int *)m)[7] = 3; return 0; }
static int MT(const void *a, size_t n, int t, int p) { (void)a; (void)n; (void)t; (void)p; return 0; }
static int MP(const void *a, size_t n, int p) { (void)a; (void)n; (void)p; return 0; }
static int Dorme(unsigned u) { return usleep(u); }
static int Abre(const char *a, int b, uint16_t c) { (void)b; (void)c; return strstr(a, "chip_4k") ? 3 : -1; }
static int Fecha(int a) { (void)a; return 0; }
static int Carrega(const char *a, size_t b, const void *c, uint32_t d, void *e, int *f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; return 1; }
static const char *Pal(void) { return "abc"; }
static void dividir(void *t, void (*f)(void *), void **d, int n) { (void)t; for (int i = 0; i < n; i++) f(d[i]); }
static int erros, largou;
static void largar(void) { largou++; }
#define CERTO(c, t) do { const int ok_ = (c); printf("%s: %s\n", ok_ ? "certo" : "ERRO", t); erros += !ok_; } while (0)
static int esperar_ligar(int s) { for (int i = 0; i < s * 100; i++) { chip_cuidar(70000, largar); if (chip_ligado()) return 1; usleep(10000); } return 0; }
static volatile int cuidando;
static void *cuidar(void *x) { (void)x; while (cuidando) { chip_cuidar(70000, largar); usleep(300); } return NULL; }
int main(void)
{
    r_getpid = getpid; r_sceKernelUsleep = Dorme; r_sceKernelOpen = Abre; r_sceKernelClose = Fecha; r_sceKernelLoadStartModule = Carrega; r_sceKernelGetFsSandboxRandomWord = Pal;
    r_sceKernelAllocateDirectMemory = Aloca; r_sceKernelMapDirectMemory = Mapa; r_sceKernelReleaseDirectMemory = Solta; r_sceKernelMunmap = Desmapa;
    r_sceKernelAvailableDirectMemorySize = Livre; r_sceKernelVirtualQuery = VQ; r_sceKernelMtypeprotect = MT; r_sceKernelMprotect = MP;
    r_sceResourceArbitratorSetCallback = SetCb; r_sceResourceArbitratorClearCallback = ClrCb; r_sceResourceArbitratorChangeState = Muda;
    CERTO(chip_quanto_pedir() == 96u << 20, "pede ao jogo a memoria da reprojecao");
    uint8_t *mem = aligned_alloc(65536, 96u << 20);
    void *param[2] = {NULL, mem};
    chip_jogo_ligou(param);
    chip_cuidar(70000, largar); usleep(20000);
    CERTO(!chip_ligado(), "sem o aviso do Quest e sem as bibliotecas, nao abre");
    r_sceVencQueryPreset = QPreset; r_sceVencQueryHeader = QHeader; r_sceVencQueryMemorySize = QMem; r_sceVencCreateEncoder = Cria;
    r_sceVencDeleteEncoder = Apaga; r_sceVencStartEncode = Ok2; r_sceVencStopEncode = Ok1; r_sceVencMapMemory = Ok2; r_sceVencUnmapMemory = Ok2;
    r_sceVencSetDecodedFrame = Poe; r_sceVencGetCoded = Tira; r_sceVencGetConfig = Get; r_sceVencSetConfig = Set;
    chip_quest_entende(); chip_cabe(2);
    nega130 = 1; tetokbps = 40000;
    CERTO(esperar_ligar(3), "abre pela segunda vaga, descendo a taxa ate a aceita");
    unsigned w = 0, h = 0; chip_tamanho(&w, &h);
    CERTO(w == 3840 && h == 2160, "4K quando cabe e o jogo esta a 60");
    const size_t T = 3840u * 2160u;
    uint8_t *q = malloc(T * 3 / 2), *nv = malloc(T * 3 / 2);
    for (size_t i = 0; i < T * 3 / 2; i++) q[i] = (uint8_t)(i * 2654435761u >> 24);
    for (unsigned k = 0; k < 4; k++) chip_nv12(nv, 3840, q, 3840, 2160, k);
    int bate = !memcmp(nv, q, T);
    for (size_t i = 0; i < T / 4; i++) bate &= nv[T + 2 * i] == q[T + i] && nv[T + 2 * i + 1] == q[T + T / 4 + i];
    CERTO(bate, "a imagem chega inteira ao chip, com as cores no lugar");
    uint8_t *out; unsigned n; int chave; uint32_t copia;
    int rc = chip_comprimir(q, 1, 40000, dividir, &out, &n, &chave, &copia);
    CERTO(rc == 0 && chave && chip_olhar(out, n, 1) == 3, "quadro inteiro sai com os cabecalhos");
    rc = chip_comprimir(q, 0, 40000, dividir, &out, &n, &chave, &copia);
    CERTO(rc == 0 && !chave && n == 5000, "quadro comum sai sem cabecalhos");
    avisa(120, 2, "STOP", 1); chip_cuidar(70000, largar);
    CERTO(!chip_ligado() && !abertos, "o sistema pede o chip de volta: devolve");
    CERTO(blocos == 0, "nenhuma memoria do sistema ficou presa");
    chip_jogo_desligou(); chip_jogo_ligou(param);
    /* o jogo sai do VR com o chip ligado */
    extern void teste_agora(void); teste_agora();
    nega130 = 0; tetokbps = 1000000; nega4k = 1;
    CERTO(esperar_ligar(3) && chip_tamanho(&w, &h) && w == 3200 && h == 1792, "4K recusado: fica em 3200x1792");
    /* jogo a 90: 3200x1792; se o chip nao vence a batida, desce sozinho e sem espera */
    nega4k = 0; fan_frame_us = 11111; chip_cuidar(70000, largar); teste_agora();
    CERTO(esperar_ligar(3) && chip_tamanho(&w, &h) && w == 3200 && h == 1792, "a 90 quadros: 3200x1792");
    extern int teste_e_lento(void); teste_lento(13000);
    for (int i = 0; i < 1600 && !teste_e_lento(); i++) {      /* three slow averages take longer than the 5 s after which a new rate reopens the chip */
        chip_cuidar(70000, largar);
        if (chip_ligado()) chip_comprimir(q, 0, 40000, dividir, &out, &n, &chave, &copia);
        else usleep(5000);
    }
    CERTO(teste_e_lento(), "percebe que o tamanho nao cabe na batida"); teste_lento(0);
    chip_cuidar(70000, largar);
    CERTO(esperar_ligar(2) && chip_tamanho(&w, &h) && w == 2560, "e volta em 2560x1440 na hora");
    chip_preferir_programa(1); chip_cuidar(70000, largar);
    CERTO(!chip_ligado() && !abertos, "a pessoa escolhe Software: o chip fecha");
    chip_preferir_programa(0); teste_agora();
    CERTO(esperar_ligar(3), "escolhe Hardware de novo: o chip abre");
    fan_frame_us = 16667; chip_cuidar(70000, largar); teste_agora(); esperar_ligar(3);
    pthread_t t; cuidando = 1;
    pthread_create(&t, NULL, cuidar, NULL);
    chip_jogo_desligou();
    CERTO(!chip_ligado() && !abertos, "o jogo sai do VR: fecha antes de soltar a memoria");
    cuidando = 0; pthread_join(t, NULL);
    chip_jogo_ligou(param); teste_agora(); largou = 0;
    CERTO(esperar_ligar(3), "abre de novo quando o jogo volta ao VR");
    CERTO(largou == 1, "pede ao programa para sair da memoria antes de abrir");
    trava = nao_para = 1;
    rc = chip_comprimir(q, 0, 40000, dividir, &out, &n, &chave, &copia);
    chip_cuidar(70000, largar);
    CERTO(rc != 0 && !chip_ligado(), "o chip travou: larga e volta ao programa");
    CERTO(strstr(s_log, "a memoria fica com ele") != NULL, "e nao solta a memoria que ele pode estar usando");
    nao_para = 0;
    /* Horizon: o sistema nao tem os 75 MB da compressao por programa. codificar.c de verdade, chip de mentira. */
    extern void inteiro(void **); inteiro(param);
    printf(erros ? "ERRO em %d\n" : "OK\n", erros);
    return erros != 0;
}
#include "../modulo/chip.c"
void teste_agora(void) { s_de_novo = 0; }
int teste_e_lento(void) { return s_lento; }
mod_cabecalho fan_cabecalho;
void fan_video_diagnostico(void) {}
#define X(lib, ret, nome, args)
#include "../modulo/codificar.c"
#undef X
extern unsigned long s_n_log;
static uint8_t *quadro_t;
static void mandar(int n, int us)
{
    for (int i = 0; i < n; i++) {
        unsigned w = g_cod_pequeno ? 2688 : 3200, h = g_cod_pequeno ? 1536 : 1824;
        chip_tamanho(&w, &h);
        cod_medir(quadro_t, w, h, fan_host_now_us());
        usleep(us);
    }
}
static int s_par[2];
static void *beber(void *x) { static char b[1 << 16]; (void)x; while (read(s_par[1], b, sizeof b) > 0) {} return NULL; }
static int por_programa(void) { return strstr(s_log, "na memoria do jogo") != NULL; }
void inteiro(void **param)
{
    chip_soltar_programa(); s_emp.n = 0; s_perdidas = s_falhas = 0; s_de_novo = 0; trava = 0; nega4k = 0; s_livre = 20u << 20; s_quebrou = 0;
    quadro_t = calloc(1, 3840 * 2160 * 3 / 2); s_hevc_quest = 0;
    s_log[0] = 0;
    chip_jogo_ligou(param);
    mandar(8, 60000);
    CERTO(!c.persist && !c.cnt, "sem o Quest ligado, ninguem comprime a toa");
    socketpair(AF_UNIX, SOCK_STREAM, 0, s_par);
    pthread_t t; pthread_create(&t, NULL, beber, NULL);
    c.fd = s_par[0];
    s_hevc_quest = 1;
    for (int i = 0; i < 40 && !chip_ligado(); i++) mandar(1, 50000);
    uint64_t antes = c.cnt; mandar(6, 40000);
    CERTO(chip_ligado() && c.cnt > antes + 2 && !por_programa(), "comeca direto no chip: o processador nem entra");
    trava = 1; mandar(12, 60000); trava = 0;
    antes = c.cnt; mandar(10, 60000);
    CERTO(!chip_ligado() && c.persist && c.cnt > antes + 2, "o chip travou no meio do jogo: a reserva entra sozinha");
    printf("     (depois da trava: %llu quadros, memoria %s, pequeno %d)\n", (unsigned long long)(c.cnt - antes), c.persist ? "sim" : "nao", g_cod_pequeno);
    chip_jogo_desligou();
    CERTO(!s_prog_n, "o jogo sai do VR: ninguem fica na memoria dele");
    /* do comeco, agora com o chip recusando tudo */
    s_perdidas = s_falhas = 0; s_log[0] = 0; tetokbps = 0; g_cod_pequeno = 0;
    chip_jogo_ligou(param); mandar(30, 60000);
    antes = c.cnt; mandar(8, 60000);
    CERTO(!chip_ligado() && c.persist && c.cnt > antes + 2, "o chip recusa tudo: a reserva entra sozinha, mesmo com a memoria cheia");
    chip_jogo_desligou();
    /* FrameFive: older firmware with other sizes: finds them and runs on the chip, in H.265 */
    s_perdidas = s_falhas = 0; s_log[0] = 0; tetokbps = 1000000; g_cod_pequeno = 0; velho = 1; s_modo_certo = s_modo_procurou = 0;
    chip_jogo_ligou(param);
    for (int i = 0; i < 60 && !chip_ligado(); i++) mandar(1, 50000);
    antes = c.cnt; mandar(6, 40000);
    CERTO(chip_ligado() && g.hevc && c.cnt > antes + 2 && strstr(s_log, "ACHEI o H.265") && strstr(s_log, "ACHEI como pedir"), "firmware antigo com outros tamanhos: acha e comprime em H.265 no chip");
    chip_jogo_desligou();
    /* and the one that takes nothing and does not close: software must still find memory, with none in the system */
    s_perdidas = s_falhas = 0; s_log[0] = 0; velho = 2; nao_para = 1; s_modo_certo = s_modo_procurou = s_procurou = s_achou = 0;
    s_modo = (v_modo){0x28, 0x18, 0x50, 0x30, 0x10, 0}; s_jeito = (v_jeito){300, 0, 0x38, 0x28, 0x38, 0x20, 3, 1};
    s_livre = 0; presets = 0;
    chip_jogo_ligou(param); mandar(60, 60000);
    antes = c.cnt; mandar(10, 60000);
    CERTO(!chip_ligado() && c.persist && c.cnt > antes + 2, "o chip nao serve e nao fecha (9.60): o programa entra assim mesmo");
    printf("     (%d receitas, %llu quadros por programa, pequeno %d)\n", presets, (unsigned long long)(c.cnt - antes), g_cod_pequeno);
    chip_jogo_desligou();
    velho = nao_para = 0; s_livre = 20u << 20;
    /* without chip_4k: starts at 3200x1792; a game that stays at 40 of 60 goes to 2560x1440 by itself, a full pace does not */
    s_perdidas = s_falhas = s_procurou = 0; s_piso = 1; s_modo_certo = s_modo_procurou = 0;
    s_modo = (v_modo){0x28, 0x18, 0x50, 0x30, 0x10, 0}; s_jeito = (v_jeito){300, 0, 0x38, 0x28, 0x38, 0x20, 3, 1};
    chip_jogo_ligou(param);
    for (int i = 0; i < 60 && !chip_ligado(); i++) mandar(1, 50000);
    unsigned lw = 0, lh = 0;
    CERTO(chip_tamanho(&lw, &lh) && lw == 3200 && lh == 1792, "sem o arquivo chip_4k: comeca em 3200x1792");
    mandar(1050, 16667 - 900);
    CERTO(chip_tamanho(&lw, &lh) && lw == 3200, "jogo no ritmo: o tamanho fica");
    mandar(760, 25000);
    for (int i = 0; i < 40 && !chip_ligado(); i++) mandar(1, 25000);
    CERTO(chip_tamanho(&lw, &lh) && lw == 2560, "jogo a 40 de 60 por 15 s: imagem menor");
    chip_jogo_desligou();
    /* app antigo no Quest: nunca avisa que entende */
    s_perdidas = s_falhas = 0; s_hevc_quest = 0;
    chip_jogo_ligou(param); mandar(20, 50000);
    CERTO(!c.persist, "espera o chip por ate 8 s");
    s_desde -= 8000000; mandar(6, 60000); antes = c.cnt; mandar(6, 60000);
    CERTO(c.persist && c.cnt > antes + 2, "o chip nunca comeca a abrir: a reserva entra");
    chip_jogo_desligou();
}
