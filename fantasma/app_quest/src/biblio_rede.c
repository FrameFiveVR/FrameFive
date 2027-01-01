/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * A porta 47362: o residente do PS5 liga e conta os jogos de PS VR2 (nome e capa) e qual
 * esta aberto; daqui vai o pedido de abrir um jogo. Formato em fantasma/residente/biblioteca.c. */
#include "nexo.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

biblioteca_t g_bib = {.trava = PTHREAD_MUTEX_INITIALIZER};
static pthread_mutex_t s_envio = PTHREAD_MUTEX_INITIALIZER;
static int s_fd = -1;
static _Atomic int s_cabo;   /* a ligacao de agora veio pelo cabo do PS5 */

int biblio_viva(void) { return s_fd >= 0; }

int biblio_ligada(void)
{
    pthread_mutex_lock(&g_bib.trava);
    const int v = s_fd >= 0 && agora_ms() - g_bib.visto_ms < 4000;
    pthread_mutex_unlock(&g_bib.trava);
    return v;
}

void biblio_abrir(const char *id)
{
    uint8_t m[8 + 16] = {'N', 'X', 'A', 'B', 16, 0, 0, 0};
    strncpy((char *)m + 8, id, 15);
    pthread_mutex_lock(&s_envio);
    if (s_fd >= 0) send(s_fd, m, sizeof m, MSG_NOSIGNAL | MSG_DONTWAIT);
    pthread_mutex_unlock(&s_envio);
    pthread_mutex_lock(&g_bib.trava);
    g_bib.estado = 1;
    pthread_mutex_unlock(&g_bib.trava);
    LOGI("biblioteca: pedi para abrir %s", id);
#ifdef NEXO_FRAME
    diario_outro_jogo();
#endif
}

static int pedir(const char *tag)
{
    uint8_t m[8] = {0};
    memcpy(m, tag, 4);
    pthread_mutex_lock(&s_envio);
    const int ok = s_fd >= 0 && send(s_fd, m, sizeof m, MSG_NOSIGNAL | MSG_DONTWAIT) == (ssize_t)sizeof m;
    pthread_mutex_unlock(&s_envio);
    return ok;
}
void biblio_fechar_jogo(void) { if (pedir("NXFE")) LOGI("biblioteca: pedi para fechar o jogo"); }
int biblio_pedir_registro(void) { return pedir("NXRL"); }
#ifdef NEXO_FRAME
/* The PS5's own log beside ours (FrameFive-logs/ps5-<time>.log): shortly after connecting, 25 s into a game, and then
 * once a minute for as long as no picture comes. With a picture there is nothing to ask, so it costs the game nothing. */
#define LOG_PS5_VEZES 12
int desenho_tem_video(double agora);
static double s_log_em, s_jogo_em;
static int s_log_n;
static void log_ps5_ligou(void) { s_log_em = agora_ms() + 4000; s_log_n = 0; s_jogo_em = 0; }
static void log_ps5_cuidar(double agora)
{
    const int jogo = g_bib.aberto[0] != 0;
    if (!jogo) {
        if (s_jogo_em) { s_log_em = agora + 3000; s_log_n = 0; }   /* the game just closed: the whole session is in the log now */
        s_jogo_em = 0;
    }
    else if (!s_jogo_em) { s_jogo_em = agora; s_log_em = agora + 25000; s_log_n = 0; }
    if (!s_log_em || agora < s_log_em) return;
    s_log_em = jogo && ++s_log_n < LOG_PS5_VEZES ? agora + 60000 : 0;
    if (jogo && s_log_n > 1 && desenho_tem_video(agora)) return;
    if (pedir("NXRL")) LOGI("PS5 log: asked for it");
}
#endif
void biblio_atualizar_app(void) { if (pedir("NXAT")) LOGI("app: pedi a versao nova ao PS5"); }

/* o teste de conexao: o PS5 manda o mais rapido que consegue por 5 s; aqui contamos, e guardamos o maior silencio */
teste_t g_teste;
void biblio_testar(void)
{
    if (g_teste.estado == 1) return;
    g_teste = (teste_t){.estado = 1, .ini = agora_ms()};
    if (!pedir("NXTE")) g_teste.estado = 3;
}
static void teste_chegou(uint32_t n)
{
    const double t = agora_ms();
    if (!g_teste.de) g_teste.de = t;
    else if (t - g_teste.ult > g_teste.buraco) g_teste.buraco = t - g_teste.ult;
    g_teste.ult = t;
    g_teste.bytes += n;
}
static void teste_fim(void)
{
    const double s = (g_teste.ult - g_teste.de) / 1000.0;
    g_teste.mbps = s > 0.5 ? (float)(g_teste.bytes * 8.0 / 1e6 / s) : 0;
    g_teste.cabo = atomic_load(&s_cabo);
    g_teste.estado = g_teste.mbps > 0 ? 2 : 3;
    LOGI("teste de conexao: %.0f Mbps, maior pausa %.0f ms, %s", (double)g_teste.mbps, g_teste.buraco, g_teste.cabo ? "cabo" : "Wi-Fi");
}

/* pede a arte de fundo de um jogo (uma vez por jogo; o residente antigo ignora o pedido) */
static char s_fundo_pedido[16];
void biblio_pedir_fundo(const char *id)
{
    if (!id || !id[0]) return;
    pthread_mutex_lock(&s_envio);
    if (s_fd >= 0 && strcmp(s_fundo_pedido, id)) {
        uint8_t m[8 + 16] = {'N', 'X', 'F', 'D', 16, 0, 0, 0};
        strncpy((char *)m + 8, id, 15);
        if (send(s_fd, m, sizeof m, MSG_NOSIGNAL | MSG_DONTWAIT) == (ssize_t)sizeof m) {
            snprintf(s_fundo_pedido, sizeof s_fundo_pedido, "%s", id);
            LOGI("biblioteca: pedi a arte de fundo de %s", id);
        }
    }
    pthread_mutex_unlock(&s_envio);
}

/* a arte chegou: abre aqui (linha da rede), e so entao troca a que o menu ve */
static void fundo_chegou(const uint8_t *d, uint32_t n)
{
    char id[16] = {0};
    memcpy(id, d, 15);
    void *img = n > 16 ? tela_abrir_png_fora(d + 16, n - 16, 2048) : NULL;
    pthread_mutex_lock(&g_bib.trava);
    g_bib.visto_ms = agora_ms();
    void *velha = g_bib.fundo_img;
    g_bib.fundo_img = img;
    snprintf(g_bib.fundo_id, sizeof g_bib.fundo_id, "%s", img ? id : "");
    g_bib.fundo_versao++;
    pthread_mutex_unlock(&g_bib.trava);
    tela_soltar_fora(velha);
    LOGI("biblioteca: arte de fundo de %s, %u bytes: %s", id, n - 16, img ? "pronta" : "sem arte");
}

static void mensagem(const char *tag, const uint8_t *d, uint32_t n)
{
    if (!memcmp(tag, "NXFD", 4)) {
        if (n >= 16) fundo_chegou(d, n);
        return;
    }
    if (!memcmp(tag, "NXRL", 4)) {
#ifdef NEXO_FRAME
        diario_ps5(d, n);
#endif
        diario_anexar(d, n);
        LOGI("relatorio: chegou o registro do PS5, %u bytes", n);
        return;
    }
    pthread_mutex_lock(&g_bib.trava);
    g_bib.visto_ms = agora_ms();
    if (!memcmp(tag, "NXTD", 4)) teste_chegou(n + 8);
    else if (!memcmp(tag, "NXTF", 4)) teste_fim();
    else if (!memcmp(tag, "NXVA", 4) && n >= 20) {
        memcpy(&g_bib.app_novo, d, 4);
        memcpy(g_bib.versao_ps5, d + 4, 15);
        g_bib.versao_ff[0] = 0;          /* its own number, if it has one, comes right after */
    } else if (!memcmp(tag, "NXFV", 4) && n) {
        snprintf(g_bib.versao_ff, sizeof g_bib.versao_ff, "%.*s", (int)(n < 15 ? n : 15), (const char *)d);
        LOGI("biblioteca: the ELF on the PS5 is FrameFive %s%s", g_bib.versao_ff, strcmp(g_bib.versao_ff, FRAMEBRUG_VERSAO) ? "; this app is " FRAMEBRUG_VERSAO : "");
    } else if (!memcmp(tag, "NXOI", 4)) {
        /* lista nova: a antiga fica ate chegar o fim (sem piscar) */
        g_bib.completa = 0;
        if (n >= 12) {
            memcpy(g_bib.lingua_ps5, d + 4, 7);
            g_bib.lingua_ps5[7] = 0;
        }
        g_bib.n = -g_bib.n - 1;   /* marca: a proxima NXJG zera */
    } else if ((!memcmp(tag, "NXJG", 4) || !memcmp(tag, "NXJ1", 4)) && n >= 144) {
        if (g_bib.n < 0) {
            for (int i = 0; i < -g_bib.n - 1; i++) free(g_bib.jogos[i].png);   /* img: o menu solta ao ver a versao */
            g_bib.n = 0;
        }
        if (g_bib.n < MAX_JOGOS) {
            jogo_t *j = &g_bib.jogos[g_bib.n++];
            memset(j, 0, sizeof *j);
            memcpy(j->id, d, 15);
            memcpy(j->nome, d + 16, 127);
            j->vr1 = tag[3] == '1';
            j->npng = n - 144;
            j->png = j->npng ? malloc(j->npng) : NULL;
            if (j->png) memcpy(j->png, d + 144, j->npng);
        }
    } else if (!memcmp(tag, "NXFM", 4)) {
        if (g_bib.n < 0) {   /* lista vazia */
            for (int i = 0; i < -g_bib.n - 1; i++) free(g_bib.jogos[i].png);
            g_bib.n = 0;
        }
        g_bib.completa = 1;
        g_bib.versao_lista++;
        LOGI("biblioteca: %d jogos de VR (lingua do PS5 %s)", g_bib.n, g_bib.lingua_ps5);
    } else if (!memcmp(tag, "NXMS", 4) && n >= 4) {
        memcpy(&g_bib.recado, d, 4);
        LOGI("biblioteca: the PS5 says why the game closed: %d", g_bib.recado);
    } else if (!memcmp(tag, "NXST", 4) && n >= 24) {
        memcpy(g_bib.aberto, d, 15);
        g_bib.aberto[15] = 0;
        uint32_t e, r;
        memcpy(&e, d + 16, 4);
        memcpy(&r, d + 20, 4);
        if (g_bib.estado != 1 || e != 0 || g_bib.aberto[0]) g_bib.estado = (int)e;
        g_bib.resultado = r;
    }
    pthread_mutex_unlock(&g_bib.trava);
    if (!memcmp(tag, "NXST", 4)) video_conferir_codec();   /* now we know which game it is */
}

static void *servir(void *x)
{
    (void)x;
    int ouvinte = -1;
    const size_t cap = 26u << 20;   /* cabe a arte de fundo de um jogo (ate 24 MB) */
    uint8_t *b = malloc(cap);
    size_t tem = 0;
    double ouviu = 0, disse = 0;
    for (;;) {
        if (ouvinte < 0) {
            ouvinte = socket(AF_INET, SOCK_STREAM, 0);
            const int sim = 1;
            setsockopt(ouvinte, SOL_SOCKET, SO_REUSEADDR, &sim, sizeof sim);
            struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(PORTA_BIBLIOTECA), .sin_addr.s_addr = INADDR_ANY};
            if (bind(ouvinte, (struct sockaddr *)&a, sizeof a) != 0 || listen(ouvinte, 2) != 0) {
                LOGW("biblioteca: porta %d erro %d", PORTA_BIBLIOTECA, errno);
                close(ouvinte);
                ouvinte = -1;
                sleep(2);
                continue;
            }
        }
        if (g_teste.estado == 1 && agora_ms() - (g_teste.ult > 0 ? g_teste.ult : g_teste.ini) > 5000) g_teste.estado = 3;   /* sem resposta */
        /* o PS5 manda o estado todo segundo: 6 s sem nada = morreu calada; larga, e o "estou aqui" volta a tocar */
        const double agora = agora_ms();
        if (s_fd >= 0 && agora - ouviu > 6000) {
            LOGI("biblioteca: o PS5 calou; largo a ligacao");
            pthread_mutex_lock(&s_envio);
            close(s_fd);
            s_fd = -1;
            atomic_store(&s_cabo, 0);
            pthread_mutex_unlock(&s_envio);
            tem = 0;
        } else if (s_fd >= 0 && agora - disse > 2000) {
            disse = agora;
            pedir("NXVV");
        }
#ifdef NEXO_FRAME
        if (s_fd >= 0) log_ps5_cuidar(agora);
#endif
        struct pollfd p[2] = {{.fd = ouvinte, .events = POLLIN}, {.fd = s_fd, .events = POLLIN}};
        if (poll(p, s_fd >= 0 ? 2 : 1, 1000) <= 0) continue;
        if (p[0].revents & POLLIN) {
            struct sockaddr_in de;
            socklen_t k = sizeof de;
            const int fd = accept(ouvinte, (struct sockaddr *)&de, &k);
            if (fd >= 0 && !rede_aceito(de.sin_addr.s_addr)) close(fd);
            else if (fd >= 0) {
                const int sim = 1;
                setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &sim, sizeof sim);
                pthread_mutex_lock(&s_envio);
                if (s_fd >= 0) close(s_fd);
                s_fd = fd;
                s_fundo_pedido[0] = 0;
                pthread_mutex_unlock(&s_envio);
                tem = 0;
                ouviu = agora_ms();
                rede_anotar_ps5(de.sin_addr.s_addr);
#ifdef NEXO_FRAME
                log_ps5_ligou();
#endif
                const int cabo = de.sin_addr.s_addr == htonl(INADDR_LOOPBACK);
                atomic_store(&s_cabo, cabo);
                LOGI("biblioteca: o residente do PS5 ligou%s", cabo ? " pelo cabo" : "");
                if (cabo) {   /* o cabo esta de pe: o que ainda estiver no Wi-Fi passa para ele */
                    video_largar_wifi();
                    rede_largar_wifi();
                }
                continue;
            }
        }
        if (s_fd < 0 || !(p[1].revents & (POLLIN | POLLHUP | POLLERR))) continue;
        const ssize_t n = b ? recv(s_fd, b + tem, cap - tem, 0) : -1;
        int ruim = n <= 0;
        if (!ruim) {
            ouviu = agora_ms();
            tem += (size_t)n;
            size_t usado = 0;
            while (tem - usado >= 8) {
                uint32_t k;
                memcpy(&k, b + usado + 4, 4);
                if (k > cap - 8 || memcmp(b + usado, "NX", 2)) { ruim = 1; break; }
                if (tem - usado < 8 + k) break;
                mensagem((const char *)b + usado, b + usado + 8, k);
                usado += 8 + k;
            }
            memmove(b, b + usado, tem - usado);
            tem -= usado;
        }
        if (ruim) {
            pthread_mutex_lock(&s_envio);
            close(s_fd);
            s_fd = -1;
            atomic_store(&s_cabo, 0);
            pthread_mutex_unlock(&s_envio);
            tem = 0;
            LOGI("biblioteca: o residente saiu");
        }
    }
    return NULL;
}

/* O residente procura o cabo so quando liga de novo. A biblioteca e a ligacao que pode cair sem ninguem notar: serve de teste. */
int biblio_no_cabo(void) { return atomic_load(&s_cabo); }
int biblio_tentar_cabo(void)
{
    if (atomic_load(&s_cabo)) return 1;
    pthread_mutex_lock(&s_envio);
    if (s_fd >= 0) shutdown(s_fd, SHUT_RDWR);
    pthread_mutex_unlock(&s_envio);
    return 0;
}

void biblio_iniciar(void)
{
    pthread_t t;
    if (pthread_create(&t, NULL, servir, NULL) == 0) pthread_detach(t);
}
