/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * A biblioteca do NexoVR: o residente liga para o app do Quest (porta 47362) e conta
 * quais jogos de PS VR2 estao instalados, com o nome e a capa, e qual jogo esta aberto.
 * O Quest pode pedir para abrir um jogo (como a tela inicial faz).
 *
 * O PS5 nao escuta: ele liga para o Quest (o mesmo IP do pc.txt), como o modulo faz.
 * Cada mensagem: 4 letras + tamanho u32 + conteudo.
 *   do PS5:  "NXOI" versao u32 lingua[8]  oi (lingua do console, como no param.json: "pt-BR")
 *            "NXJG" id[16] nome[128] png  um jogo (png = icon0.png do PS5, 512x512)
 *            "NXJ1" id[16] nome[128] png  um jogo de PS VR1 (de PS4), experimental. Os apps antigos ignoram
 *            "NXFM" quantos u32           fim da lista
 *            "NXST" aberto[16] estado u32 resultado u32   a cada segundo
 *            "NXFD" id[16] png               a arte de fundo do jogo (pic0.png do PS5), quando o Quest pede
 *            "NXVA" codigo u32 versao[16]    o app novo que ha em /data/nexovr (0 = nenhum) e a versao daqui
 *            "NXFV" texto                FrameFive: the version of this program, as on the TV
 *            "NXMS" qual u32              FrameFive: why the game closed (1 a missing file, 2 a crash)
 *            "NXRL" texto                    o registro do PS5 (relatorio.h), quando o Quest pede
 *   do Quest: "NXAB" id[16]               abrir este jogo
 *             "NXLI"                      mandar a lista de novo
 *             "NXFD" id[16]               mandar a arte de fundo deste jogo
 *             "NXTE"                      medir a rede: 5 s de "NXTD" o mais rapido que der, e "NXTF" no fim
 *             "NXFE"                      fechar o jogo aberto
 *             "NXRL"                      mandar o registro, para o "Relatar um problema"
 *             "NXAT"                      instalar no Quest, pelo cabo, o app novo que esta no PS5
 * So le arquivos do sistema (/user/appmeta); nao escreve em nada. */
#include <arpa/inet.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "cabo.h"
#include "vr1.h"
#include "fichas.h"
#include "../src/prazo.h"
#include "relatorio.h"
#include "versao.h"

void diga(const char *f, ...) __attribute__((format(printf, 1, 2)));
uint32_t residente_ip_quest(void);   /* main.c: o Quest achado na rede (0 = sem) */
void aviso(const char *f, ...) __attribute__((format(printf, 1, 2)));
int g_pt;                            /* o console esta em portugues */
static volatile int s_no_quest;      /* ha uma ligacao viva com o app */
int biblioteca_ligada(void) { return s_no_quest; }

#define BIB_PORTA 47362
#define BIB_VERSAO 1
#define MARCA_VR2 0x400u
#define MAX_PNG (2u << 20)
#define MAX_FUNDO (24u << 20)    /* a arte de fundo vem em 4K: a do Synapse tem 10 MB */

/* ferramentas com a marca de PS VR2 que nao sao jogos */
static const char *const FORA[] = {"PPSA97350", "PPSA97360", NULL};

typedef struct { uint32_t tam, usuario, opcoes; uint64_t falha, marca; } lnc_param;
static struct {
    uint32_t (*grande)(void);
    int (*titulo)(uint32_t, char *);
    int (*abrir)(const char *, const char **, lnc_param *);
    int (*fechar)(uint32_t);
    int (*usuario)(int *);
    int (*parametro)(int, int *);
} L;

/* lingua do sistema (sceSystemServiceParamGetInt, id 1) -> chave do param.json */
static const char *const LINGUAS[] = {"ja-JP", "en-US", "fr-FR", "es-ES", "de-DE", "it-IT", "nl-NL", "pt-PT", "ru-RU",
                                      "ko-KR", "zh-Hant", "zh-Hans", "fi-FI", "sv-SE", "da-DK", "no-NO", "pl-PL", "pt-BR",
                                      "en-GB", "tr-TR", "es-419", "ar-AE", "fr-CA", "cs-CZ", "hu-HU", "el-GR", "ro-RO",
                                      "th-TH", "vi-VN", "id-ID", "uk-UA"};
static char s_lingua[8] = "en-US";

static int s_lingua_n = 1;
static volatile int s_estado;      /* 0 nada, 1 abrindo, 2 erro ao abrir */
static volatile uint32_t s_resultado;
static char s_pedido[16];
static volatile int s_tem_pedido, s_quer_fechar, s_quer_instalar;
static pthread_mutex_t s_trava = PTHREAD_MUTEX_INITIALIZER;

static uint64_t ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}

static void carregar_funcoes(void)
{
    void *s = dlopen("libSceSystemService.sprx", RTLD_NOW | RTLD_GLOBAL);
    void *u = dlopen("libSceUserService.sprx", RTLD_NOW | RTLD_GLOBAL);
    if (s) {
        L.grande = (uint32_t (*)(void))dlsym(s, "sceLncUtilGetAppIdOfRunningBigApp");
        L.titulo = (int (*)(uint32_t, char *))dlsym(s, "sceLncUtilGetAppTitleId");
        L.abrir = (int (*)(const char *, const char **, lnc_param *))dlsym(s, "sceLncUtilLaunchApp");
        L.fechar = (int (*)(uint32_t))dlsym(s, "sceLncUtilKillApp");
        L.parametro = (int (*)(int, int *))dlsym(s, "sceSystemServiceParamGetInt");
    }
    int l = -1;
    if (L.parametro && L.parametro(1, &l) == 0 && l >= 0 && l < (int)(sizeof LINGUAS / sizeof LINGUAS[0]))
        snprintf(s_lingua, sizeof s_lingua, "%s", LINGUAS[l]);
    g_pt = l == 6;                       /* FrameFive: the second language is Dutch */
    s_lingua_n = (int)l;
    diga("biblioteca: lingua do console %d (%s)", l, s_lingua);
    if (u) {
        int (*iniciar)(void *) = (int (*)(void *))dlsym(u, "sceUserServiceInitialize");
        L.usuario = (int (*)(int *))dlsym(u, "sceUserServiceGetForegroundUser");
        if (iniciar) iniciar(NULL);
    }
    diga("biblioteca: abrir jogos %s, saber o aberto %s", L.abrir ? "sim" : "NAO", L.grande && L.titulo ? "sim" : "NAO");
}

/* o jogo aberto agora ("" se nenhum); devolve o id do app */
static uint32_t aberto(char t[16])
{
    memset(t, 0, 16);
    if (!L.grande || !L.titulo) return 0;
    const uint32_t id = L.grande();
    if (!id || id == 0xffffffffu) return 0;
    char b[32] = {0};
    if (L.titulo(id, b) != 0) return 0;
    memcpy(t, b, 15);
    return id;
}

/* a pessoa pediu outra coisa enquanto o PS VR1 se prepara */
int e_vr1(const char *id, char nome[128]);
static int mudou_de_ideia(void) { return s_tem_pedido || s_quer_fechar; }

static void abrir_jogo(const char *tid)
{
    char agora[16];
    const uint32_t id = aberto(agora);
    if (id && !strncmp(agora, tid, 9)) {
        diga("biblioteca: %s ja esta aberto", tid);
        s_estado = 0;
        return;
    }
    if (!L.abrir) { s_estado = 2; s_resultado = 1; return; }
    s_estado = 1;
    if (id && L.fechar) {   /* outro jogo aberto: fecha antes, como a tela inicial pede */
        diga("biblioteca: fechando %s para abrir %s: 0x%x", agora, tid, (unsigned)L.fechar(id));
        for (int i = 0; i < 50; i++) {
            usleep(200000);
            char t[16];
            if (aberto(t) != id) break;
        }
        sleep(1);
    }
    char nome[128];
    if (!strncmp(tid, "CUSA", 4) && e_vr1(tid, nome)) {
        const int v = vr1_ligar(mudou_de_ideia);
        if (v == VR1_DESISTIU || v == VR1_FALHOU) {
            diga("biblioteca: %s nao foi aberto: %s", tid, v == VR1_FALHOU ? "o PS VR1 nao ligou" : "a pessoa pediu outra coisa");
            if (v == VR1_FALHOU)
                aviso(FALA("FrameFive: PS VR1 could not start. Close other games and try again", "FrameFive: PS VR1 startte niet. Sluit andere games en probeer het opnieuw"));
            s_resultado = 2;
            s_estado = 2;
            return;
        }
    }
    int usuario = -1;
    if (L.usuario) L.usuario(&usuario);
    lnc_param p;
    memset(&p, 0, sizeof p);
    p.tam = sizeof p;
    p.usuario = (uint32_t)usuario;
    const int rc = L.abrir(tid, NULL, &p);
    diga("biblioteca: abrir %s (usuario %d): 0x%x", tid, usuario, (unsigned)rc);
    s_resultado = (uint32_t)rc;
    s_estado = rc < 0 ? 2 : 0;
}

static void fechar_jogo(void)
{
    char t[16];
    const uint32_t id = aberto(t);
    if (id && L.fechar)
        diga("biblioteca: o Quest pediu para fechar %s: 0x%x", t, (unsigned)L.fechar(id));
}

/* -- atualizar o app do Quest pelo cabo, sem PC: o arquivo NexoVR-<codigo>.apk posto em /data/nexovr ------- */
#define ONDE_APP "/data/nexovr"
static uint32_t app_no_ps5(char c[160])
{
    uint32_t maior = 0;
    DIR *d = opendir(ONDE_APP);
    if (!d)
        return 0;
    for (struct dirent *e; (e = readdir(d));) {
        unsigned v = 0;
        int fim = 0;
        if (sscanf(e->d_name, "NexoVR-%u.apk%n", &v, &fim) == 1 && fim && !e->d_name[fim] && v > maior) {
            maior = v;
            snprintf(c, 160, ONDE_APP "/NexoVR-%u.apk", v);
        }
    }
    closedir(d);
    return maior;
}
static int ler_resposta(int fd, char *r, size_t cabe)
{
    size_t n = 0;
    for (;;) {
        struct pollfd p = {.fd = fd, .events = POLLIN};
        if (n + 1 >= cabe || poll(&p, 1, 90000) <= 0)
            break;
        const ssize_t k = recv(fd, r + n, cabe - 1 - n, 0);
        if (k <= 0)
            break;
        n += (size_t)k;
    }
    r[n] = 0;
    return (int)n;
}
static void instalar_app(void)
{
    char c[160] = "", s[160], r[512] = "";
    if (!app_no_ps5(c))
        return;
    FILE *f = fopen(c, "rb");
    if (!f)
        return;
    fseek(f, 0, SEEK_END);
    const long tam = ftell(f);
    rewind(f);
    snprintf(s, sizeof s, "exec:cmd package install -r -S %ld", tam);
    const int fd = tam > 0 ? cabo_servico(s) : -1;
    int ok = 0;
    if (fd >= 0) {
        aviso(FALA("FrameFive: updating the app...", "FrameFive: app bijwerken..."));
        static char b[65536];
        ok = 1;
        for (size_t n; ok && (n = fread(b, 1, sizeof b, f)) > 0;)
            for (size_t foi = 0; ok && foi < n;) {
                const ssize_t k = send(fd, b + foi, n - foi, MSG_NOSIGNAL);
                if (k <= 0) ok = 0;
                else foi += (size_t)k;
            }
        ler_resposta(fd, r, sizeof r);
        close(fd);
        ok = strstr(r, "Success") != NULL;
    }
    fclose(f);
    diga("app: instalar %s pelo cabo: %s", c, fd < 0 ? "sem cabo" : r[0] ? r : "sem resposta");
    aviso(ok ? FALA("FrameFive: app updated", "FrameFive: app bijgewerkt") :
               FALA("FrameFive: the app was not updated. Check the cable", "FrameFive: de app is niet bijgewerkt. Controleer de kabel"));
    if (ok) {
        const int a = cabo_servico("exec:am start -n com.nexovr.app/android.app.NativeActivity");
        if (a >= 0) {
            ler_resposta(a, r, sizeof r);
            close(a);
        }
    }
}

/* -- ler o param.json sem biblioteca de JSON: so os dois campos que importam ---------- */
static char *ler_tudo(const char *c, size_t max, size_t *n)
{
    FILE *f = fopen(c, "rb");
    if (!f) return NULL;
    char *b = malloc(max + 1);
    *n = b ? fread(b, 1, max, f) : 0;
    fclose(f);
    if (b) b[*n] = 0;
    return b;
}

static int numero(const char *j, const char *campo, unsigned long long *v)
{
    char k[48];
    snprintf(k, sizeof k, "\"%s\"", campo);
    const char *p = strstr(j, k);
    if (!p) return -1;
    p = strchr(p + strlen(k), ':');
    if (!p) return -1;
    *v = strtoull(p + 1, NULL, 10);
    return 0;
}

static void nome_do_jogo(const char *j, char nome[128])
{
    nome[0] = 0;
    const char *loc = strstr(j, "\"localizedParameters\"");
    if (!loc) return;
    char k0[16];
    snprintf(k0, sizeof k0, "\"%s\"", s_lingua);
    const char *meu = strstr(loc, k0), *tn = meu ? strstr(meu, "\"titleName\"") : NULL;
    if (tn && (tn = strchr(tn + 11, ':')) && (tn = strchr(tn, '"'))) {
        size_t i = 0;
        for (tn++; *tn && *tn != '"' && i < 127; tn++) {
            if (*tn == '\\' && tn[1]) tn++;
            nome[i++] = *tn;
        }
        nome[i] = 0;
        if (nome[0]) return;
    }
    char lingua[16] = "en-US";
    const char *d = strstr(loc, "\"defaultLanguage\"");
    if (d && (d = strchr(d + 17, '"'))) {
        size_t i = 0;
        for (d++; *d && *d != '"' && i < sizeof lingua - 1; d++) lingua[i++] = *d;
        lingua[i] = 0;
    }
    char k[32];
    snprintf(k, sizeof k, "\"%s\"", lingua);
    const char *bloco = strstr(loc, k);
    const char *t = strstr(bloco ? bloco : loc, "\"titleName\"");
    if (!t || !(t = strchr(t + 11, ':')) || !(t = strchr(t, '"'))) return;
    size_t i = 0;
    for (t++; *t && *t != '"' && i < 127; t++) {
        if (*t == '\\' && t[1]) t++;   /* \" e \\ */
        nome[i++] = *t;
    }
    nome[i] = 0;
}

/* -- mandar ------------------------------------------------------------------------- */
static int mandar(int fd, const char *tag, const void *a, uint32_t na, const void *b, uint32_t nb)
{
    uint8_t h[8];
    memcpy(h, tag, 4);
    const uint32_t n = na + nb;
    memcpy(h + 4, &n, 4);
    const struct { const void *p; size_t n; } partes[3] = {{h, 8}, {a, na}, {b, nb}};
    for (int k = 0; k < 3; k++) {
        const uint8_t *p = partes[k].p;
        size_t falta = partes[k].n;
        while (falta) {
            if (prazo_mandar(fd, p, falta, 4000)) return -1;   /* 4 s sem andar: o Quest sumiu */
            falta = 0;
        }
    }
    return 0;
}

/* um arquivo da ficha do jogo, na primeira pasta que o tiver */
static char *ler_ficha(const char *id, const char *arquivo, size_t max, size_t *n)
{
    for (int i = 0; i < FICHAS_N; i++) {
        char c[160];
        snprintf(c, sizeof c, "%s/%s/%s", k_fichas[i], id, arquivo);
        char *b = ler_tudo(c, max, n);
        if (b) return b;
    }
    *n = 0;
    return NULL;
}

/* param.sfo (jogos de PS4): cabecalho com magica, versao, onde ficam as chaves, onde ficam os dados e quantas entradas (u32);
 * cada entrada tem chave u16, formato u16, tamanho u32, espaco u32, dado u32. */
static const uint8_t *sfo(const uint8_t *b, size_t n, const char *chave, uint32_t *tam)
{
    uint32_t c[5];
    if (n < 20 || memcmp(b, "\0PSF", 4))
        return NULL;
    memcpy(c, b, 20);
    for (uint32_t i = 0; i < c[4] && i < 512 && 20 + (i + 1) * 16 <= n; i++) {
        uint16_t k;
        uint32_t t, d;
        memcpy(&k, b + 20 + i * 16, 2);
        memcpy(&t, b + 20 + i * 16 + 4, 4);
        memcpy(&d, b + 20 + i * 16 + 12, 4);
        const size_t onde = (size_t)c[2] + k, dado = (size_t)c[3] + d, nk = strlen(chave) + 1;
        if (onde + nk > n || dado + t > n || memcmp(b + onde, chave, nk))
            continue;
        *tam = t;
        return b + dado;
    }
    return NULL;
}
/* ATTRIBUTE: bit 14 = usa o PS VR, bit 26 = exige (elf_info.h do shadPS4 e ParamSfo.cs do LibOrbisPkg) */
#define MARCAS_VR1 (1u << 14 | 1u << 26)
int e_vr1(const char *id, char nome[128])
{
    for (int i = 0; i < FICHAS_N; i++) {
        char c[160], k[16];
        size_t n = 0;
        uint32_t t = 0, a = 0;
        snprintf(c, sizeof c, "%s/%s/param.sfo", k_fichas[i], id);
        uint8_t *b = (uint8_t *)ler_tudo(c, 256 * 1024, &n);
        if (!b)
            continue;
        const uint8_t *d = sfo(b, n, "ATTRIBUTE", &t);
        if (d && t >= 4)
            memcpy(&a, d, 4);
        snprintf(k, sizeof k, "TITLE_%02d", s_lingua_n);
        if (!(d = sfo(b, n, k, &t)))
            d = sfo(b, n, "TITLE", &t);
        if (d && t)
            snprintf(nome, 128, "%.*s", (int)t, (const char *)d);
        const int tem = sfo(b, n, "ATTRIBUTE", &t) != NULL;
        free(b);
        if (!tem) continue;
        return (a & MARCAS_VR1) != 0;
    }
    return 0;
}

static int mandar_lista(int fd)
{
    static char ids[FICHAS_MAX][10];
    const int total = fichas_listar(ids, FICHAS_MAX);
    if (total < 0) { diga("biblioteca: a lista de jogos do console nao abriu (%d)", errno); return mandar(fd, "NXFM", "\0\0\0\0", 4, NULL, 0); }
    uint32_t quantos = 0, ps4_fora = 0;
    for (int q = 0; q < total; q++) {
        const char *const id = ids[q];
        const int ps4 = !strncmp(id, "CUSA", 4);
        int fora = 0;
        for (int i = 0; FORA[i]; i++) fora |= !strcmp(id, FORA[i]);
        if (fora) continue;
        size_t n = 0;
        uint8_t cab[16 + 128];
        memset(cab, 0, sizeof cab);
        memcpy(cab, id, 9);
        char *j = NULL;
        if (ps4) {
            if (!e_vr1(id, (char *)cab + 16)) { ps4_fora++; continue; }
        } else {
            j = ler_ficha(id, "param.json", 256 * 1024, &n);
            unsigned long long a3 = 0;
            if (!j || numero(j, "attribute3", &a3) != 0 || !(a3 & MARCA_VR2)) { free(j); continue; }
            nome_do_jogo(j, (char *)cab + 16);
        }
        if (!cab[16]) memcpy(cab + 16, id, 9);
        free(j);
        char *png = ler_ficha(id, "icon0.png", MAX_PNG, &n);
        const int r = mandar(fd, ps4 ? "NXJ1" : "NXJG", cab, sizeof cab, png, png ? (uint32_t)n : 0);
        diga("biblioteca: %s%s \"%s\", capa %zu bytes", ps4 ? "(PS VR1) " : "", id, (char *)cab + 16, png ? n : 0);
        free(png);
        if (r) return -1;
        quantos++;
    }
    diga("biblioteca: %d jogos no console, %u na lista, %u de PS4 sem PS VR1", total, quantos, ps4_fora);
    return mandar(fd, "NXFM", &quantos, 4, NULL, 0);
}

/* A arte de fundo do jogo, para a tela de carregamento do Quest. So le /user/appmeta/<id>/pic*.png. */
static int mandar_fundo(int fd, const char *id)
{
    uint8_t cab[16];
    memset(cab, 0, sizeof cab);
    int ok = (!strncmp(id, "PPSA", 4) || !strncmp(id, "CUSA", 4)) && strlen(id) == 9;
    for (int i = 4; ok && i < 9; i++) ok = id[i] >= '0' && id[i] <= '9';
    if (!ok) return 0;
    memcpy(cab, id, 9);
    static const char *const nomes[] = {"pic0.png", "pic1.png", "pic2.png", NULL};
    char *png = NULL;
    size_t n = 0;
    for (int i = 0; nomes[i] && !png; i++) {
        png = ler_ficha(id, nomes[i], MAX_FUNDO, &n);
        if (png && (n < 64 || n >= MAX_FUNDO)) { free(png); png = NULL; }
    }
    const int r = mandar(fd, "NXFD", cab, sizeof cab, png, png ? (uint32_t)n : 0);
    diga("biblioteca: arte de fundo de %s, %zu bytes", id, png ? n : 0);
    free(png);
    return r;
}

volatile int biblioteca_recado;     /* main.c: 1 = a file of the game is missing, 2 = the game crashed; told to the app once */
static int mandar_estado(int fd)
{
    const uint32_t rec = (uint32_t)biblioteca_recado;
    if (rec) {
        biblioteca_recado = 0;
        if (mandar(fd, "NXMS", (const uint8_t *)&rec, sizeof rec, NULL, 0) != 0)
            return -1;
    }
    uint8_t m[24];
    memset(m, 0, sizeof m);
    aberto((char *)m);
    const uint32_t e = (uint32_t)s_estado, r = s_resultado;
    memcpy(m + 16, &e, 4);
    memcpy(m + 20, &r, 4);
    return mandar(fd, "NXST", m, sizeof m, NULL, 0);
}

/* -- a ligacao ---------------------------------------------------------------------- */
/* o teste de conexao do menu do Quest: enche o caminho por 5 s; quem mede e o app. Teto de 400 MB. */
static int medir_rede(int fd)
{
    static uint8_t lixo[65536];
    uint32_t s = 2463534242u;
    for (size_t i = 0; i + 4 <= sizeof lixo; i += 4) {
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        memcpy(lixo + i, &s, 4);
    }
    const uint64_t ate = ms() + 5000;
    unsigned n = 0;
    while (ms() < ate && n < 6400) {
        if (mandar(fd, "NXTD", lixo, sizeof lixo, NULL, 0)) return -1;
        n++;
    }
    diga("biblioteca: teste de conexao, %u MB em 5 s", n / 16);
    return mandar(fd, "NXTF", NULL, 0, NULL, 0);
}

#define SILENCIO_MS 6000             /* o app diz "NXVV" a cada 2 s; sem nada por este tempo, a ligacao morreu calada */
static void conversar(int fd, int cabo)
{
    const unsigned vezes = cabo_vezes();
    uint64_t ouvi = ms(), voltou = 0;
    int diz_vivo = 0;
    const uint32_t v = BIB_VERSAO;
    if (mandar(fd, "NXOI", &v, 4, s_lingua, 8) || mandar_lista(fd)) return;
    {
        uint8_t m[20] = {0};
        char c[160];
        const uint32_t a = app_no_ps5(c);
        memcpy(m, &a, 4);
        memcpy(m + 4, NEXO_VERSAO, sizeof NEXO_VERSAO);
        if (mandar(fd, "NXVA", m, sizeof m, NULL, 0)) return;
        if (mandar(fd, "NXFV", FF_VERSAO, sizeof FF_VERSAO, NULL, 0)) return;
    }
    uint8_t b[512];
    size_t tem = 0;
    uint64_t estado = 0;
    for (;;) {
        if (ms() - estado >= 1000) {
            estado = ms();
            if (mandar_estado(fd)) return;
        }
        struct pollfd p = {.fd = fd, .events = POLLIN};
        if (!cabo && !voltou && cabo_vezes() != vezes) voltou = ms();
        if (voltou && ms() - voltou > 1000) {
            diga("biblioteca: o cabo voltou; largo o Wi-Fi");
            return;
        }
        if (poll(&p, 1, 250) <= 0) {
            if (diz_vivo && ms() - ouvi > SILENCIO_MS) {
                diga("biblioteca: o Quest calou por %d s", SILENCIO_MS / 1000);
                return;
            }
            continue;
        }
        const ssize_t n = recv(fd, b + tem, sizeof b - tem, 0);
        if (n <= 0) return;
        ouvi = ms();
        tem += (size_t)n;
        while (tem >= 8) {
            uint32_t k;
            memcpy(&k, b + 4, 4);
            if (k > sizeof b - 8) return;   /* lixo: desliga */
            if (tem < 8 + k) break;
            if (!memcmp(b, "NXAB", 4) && k >= 16) {
                pthread_mutex_lock(&s_trava);
                memcpy(s_pedido, b + 8, 15);
                s_pedido[15] = 0;
                s_tem_pedido = 1;
                pthread_mutex_unlock(&s_trava);
                diga("biblioteca: o Quest pediu %s", s_pedido);
            } else if (!memcmp(b, "NXVV", 4)) {
                diz_vivo = 1;
            } else if (!memcmp(b, "NXTE", 4)) {
                if (medir_rede(fd)) return;
                estado = 0;
            } else if (!memcmp(b, "NXRL", 4)) {
                uint32_t nr = 0;
                char *r = rel_juntar("/data/nexovr", &nr);
                diga("biblioteca: o Quest pediu o registro para um relatorio (%u bytes)", nr);
                const int foi = r ? mandar(fd, "NXRL", r, nr, NULL, 0) : 0;
                free(r);
                if (foi) return;
            } else if (!memcmp(b, "NXFE", 4)) {
                s_quer_fechar = 1;
            } else if (!memcmp(b, "NXAT", 4)) {
                s_quer_instalar = 1;
            } else if (!memcmp(b, "NXLI", 4)) {
                if (mandar_lista(fd)) return;
            } else if (!memcmp(b, "NXFD", 4) && k >= 16) {
                char id[16];
                memcpy(id, b + 8, 15);
                id[15] = 0;
                if (mandar_fundo(fd, id)) return;
            }
            memmove(b, b + 8 + k, tem - 8 - k);
            tem -= 8 + k;
        }
    }
}

/* abrir um jogo leva segundos: fica numa linha propria para o estado seguir chegando */
static void *abridor(void *x)
{
    (void)x;
    for (;;) {
        char t[16] = {0};
        pthread_mutex_lock(&s_trava);
        if (s_tem_pedido) { memcpy(t, s_pedido, 16); s_tem_pedido = 0; }
        pthread_mutex_unlock(&s_trava);
        if (t[0]) abrir_jogo(t);
        else if (s_quer_fechar) { s_quer_fechar = 0; fechar_jogo(); }
        else if (s_quer_instalar) { s_quer_instalar = 0; instalar_app(); }
        else usleep(100000);
    }
    return NULL;
}

static void *ligador(void *x)
{
    (void)x;
    pthread_t a;
    if (pthread_create(&a, NULL, abridor, NULL) == 0) pthread_detach(a);
    int falhas = 0, vez_cabo = 1, no_cabo = 0;
    unsigned visto = 0;
    for (;;) {
        if (cabo_vezes() != visto) {     /* o cabo acabou de ligar: umas tentativas so nele, o Quest leva um instante */
            visto = cabo_vezes();
            no_cabo = 4;
        }
        if (no_cabo > 0) { no_cabo--; vez_cabo = 1; }
        const int cabo = vez_cabo;       /* o cabo primeiro (cabo.c atende aqui mesmo), depois a rede */
        vez_cabo = !vez_cabo;
        const uint32_t ip = cabo ? htonl(INADDR_LOOPBACK) : residente_ip_quest();
        if (!ip) { sleep(2); continue; }
        const int fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0) { sleep(2); continue; }
        struct sockaddr_in q = {.sin_family = AF_INET, .sin_port = htons(BIB_PORTA), .sin_addr.s_addr = ip};
        const int sim = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &sim, sizeof sim);
        int ligou = prazo_ligar(fd, (struct sockaddr *)&q, sizeof q, 1500) == 0;
        if (cabo && ligou) {             /* com o app do Quest fechado, o cabo aceita e solta logo */
            struct pollfd p = {.fd = fd, .events = POLLIN};
            char c;
            ligou = !(poll(&p, 1, 300) > 0 && recv(fd, &c, 1, MSG_PEEK) <= 0);
        }
        if (cabo && !ligou) { close(fd); if (no_cabo) usleep(400000); continue; }
        if (ligou) {
            diga("biblioteca: ligado ao Quest%s", cabo ? " pelo CABO" : "");
            vez_cabo = 1;
            falhas = 0;
            s_no_quest = 1;
            conversar(fd, cabo);
            s_no_quest = 0;
            diga("biblioteca: o Quest saiu");
        } else if (falhas++ == 0) {
            diga("biblioteca: o Quest nao atende (%d); tentando a cada 2 s", errno);
        }
        close(fd);
        sleep(1);
    }
    return NULL;
}

void biblioteca_preparar(void) { carregar_funcoes(); }

void biblioteca_iniciar(void)
{
    pthread_t t;
    if (pthread_create(&t, NULL, ligador, NULL) == 0) pthread_detach(t);
    else diga("biblioteca: a linha nao comecou");
}
