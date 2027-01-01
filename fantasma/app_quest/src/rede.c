/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * A porta 47360 (o papel da ponte com o residente do PS5).
 * O PS5 nao pode escutar: ele liga para ca, primeiro por UDP, depois por TCP.
 * Do PS5 vem "FANH" (oi, 16), "FANR" (eco, 16) e "FANQ" (quadro, 64); daqui vai
 * "FANO" (resposta ao oi) e as poses, sempre 80 bytes (ver src/cabeca.h). */
#include "comum.h"

#include <arpa/inet.h>
#include <errno.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include <linux/sockios.h>

ps5_t g_ps5 = {.trava = PTHREAD_MUTEX_INITIALIZER,
               .tans = {1.84f * 1.15f, 0.95f * 1.15f, 1.33f * 1.15f, 1.33f * 1.15f}};
_Atomic uint32_t g_sessao;
medidas_t g_med = {.trava = PTHREAD_MUTEX_INITIALIZER};

uint64_t agora_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

void amostra(amostras_t *a, float v)
{
    if (a->n < MAX_AMOSTRAS) a->v[a->n++] = v;
}
static int menor(const void *a, const void *b)
{
    const float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}
float meio(amostras_t *a)
{
    if (!a->n) return 0.0f / 0.0f;
    qsort(a->v, (size_t)a->n, sizeof(float), menor);
    return a->v[a->n >> 1];
}
float pior(const amostras_t *a)
{
    float m = 0.0f / 0.0f;
    for (int i = 0; i < a->n; i++)
        if (!(a->v[i] <= m)) m = a->v[i];
    return m;
}

/* -- o endereco do PS5 -------------------------------------------------------------
 * ps5.txt na pasta do app (Android/data/<pacote>/files) fixa o IP e so aceita ele;
 * sem o arquivo, vale quem ligou por ultimo. */
static _Atomic uint32_t s_ip_fixo, s_ip_visto;

void rede_anotar_ps5(uint32_t ip) { atomic_store(&s_ip_visto, ip); }

uint32_t rede_ip_ps5(void)
{
    uint32_t ip = atomic_load(&s_ip_visto);
    if (ip == htonl(INADDR_LOOPBACK)) return ip;   /* no cabo: o som e a Tela do PS5 tambem vao por ele */
    if (atomic_load(&s_ip_fixo)) ip = atomic_load(&s_ip_fixo);
    return ip;
}

int rede_no_cabo(void) { return atomic_load(&s_ip_visto) == htonl(INADDR_LOOPBACK); }

int rede_aceito(uint32_t ip)
{
    const uint32_t f = atomic_load(&s_ip_fixo);
    return !f || f == ip || ip == htonl(INADDR_LOOPBACK);   /* 127.0.0.1: o cabo ligado no console */
}

int rede_meus_ips(char *o, size_t n)
{
    struct ifaddrs *l = NULL;
    int achou = 0;
    o[0] = 0;
    if (getifaddrs(&l) != 0) return 0;
    for (struct ifaddrs *a = l; a; a = a->ifa_next) {
        if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET) continue;
        const struct in_addr ia = ((struct sockaddr_in *)a->ifa_addr)->sin_addr;
        if ((ntohl(ia.s_addr) >> 24) == 127) continue;   /* o proprio aparelho (as marcas da interface podem faltar no Android 11+) */
        char t[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &ia, t, sizeof t);
        const size_t k = strlen(o);
        snprintf(o + k, n - k, "%s%s", achou++ ? " " : "", t);
    }
    freeifaddrs(l);
    return achou;
}

/* -- o que chega do PS5 ---------------------------------------------------------- */
static void anotar_quadro(const uint8_t *d)   /* anotarQuadro da pagina */
{
    uint32_t n, seq;
    float f[11];
    memcpy(&n, d + 4, 4);
    memcpy(&seq, d + 8, 4);
    memcpy(f, d + 16, sizeof f);   /* 16 pos, 28 giro, 44 tangentes */
    const int i = (int)(n & 31);
    pthread_mutex_lock(&g_ps5.trava);
    g_ps5.desenhos[i] = (desenho_t){.codigo = (int)(n & 255), .seq = seq, .tem = 1, .chegou = agora_ms()};
    memcpy(g_ps5.giros + 4 * i, f + 3, 16);
    g_ps5.vibra[0] = d[12];
    g_ps5.vibra[1] = d[13];
    g_ps5.fanq_n++;
    if (f[7] > 0.1f) {
        memcpy(g_ps5.tans, f + 7, 16);
        g_ps5.formato = d[14];
    }
    pthread_mutex_unlock(&g_ps5.trava);
}

static void anotar_eco(const uint8_t *d)       /* o onmessage da pagina para 16 bytes */
{
    uint32_t s, sessao;
    memcpy(&s, d + 4, 4);
    memcpy(&sessao, d + 8, 4);
    if (sessao != atomic_load(&g_sessao)) return;
    const double agora = agora_ms();
    pthread_mutex_lock(&g_ps5.trava);
    envio_t *e = &g_ps5.envios[s & 255];
    if (e->seq == s && !e->ecoado && e->t > 0) {
        e->ecoado = 1;
        g_ps5.eco_ms = agora;
        g_ps5.rtts[g_ps5.i_rtts] = (float)(agora - e->t);
        g_ps5.i_rtts = (g_ps5.i_rtts + 1) % 90;
        if (g_ps5.n_rtts < 90) g_ps5.n_rtts++;
    }
    pthread_mutex_unlock(&g_ps5.trava);
}

/* -- a ligacao de controle ------------------------------------------------------- */
static pthread_mutex_t s_envio = PTHREAD_MUTEX_INITIALIZER;
static int s_udp = -1, s_tcp = -1;            /* s_tcp = a ligacao TCP viva do PS5 */
static struct sockaddr_in s_udp_ps5;          /* de onde veio o ultimo UDP do PS5 */
static int s_tem_udp_ps5;
static int s_tcp_cabo;
static char s_caminho[4];
static _Atomic uint64_t s_ouvi_us;

int rede_ps5_ligado(void) { return agora_us() - atomic_load(&s_ouvi_us) < 2000000; }

void rede_para_ps5(const uint8_t m[80])
{
    pthread_mutex_lock(&s_envio);
    if (s_tcp >= 0) {
        int fila = 0;   /* atrasado: pula, a proxima e mais nova */
        if (ioctl(s_tcp, SIOCOUTQ, &fila) != 0 || fila < 1600)
            send(s_tcp, m, 80, MSG_DONTWAIT | MSG_NOSIGNAL);
    } else if (s_tem_udp_ps5 && s_udp >= 0) {
        sendto(s_udp, m, 80, MSG_DONTWAIT, (const struct sockaddr *)&s_udp_ps5, sizeof s_udp_ps5);
    }
    pthread_mutex_unlock(&s_envio);
}

void rede_largar_wifi(void)
{
    pthread_mutex_lock(&s_envio);
    if (s_tcp >= 0) {
        if (!s_tcp_cabo) shutdown(s_tcp, SHUT_RDWR);
    } else if (s_tem_udp_ps5 && s_udp >= 0) {
        /* pacote vazio: o jogo entende como fim da ligacao na hora (cabeca_rede.c), sem esperar 4 s de silencio */
        sendto(s_udp, "", 0, MSG_DONTWAIT, (const struct sockaddr *)&s_udp_ps5, sizeof s_udp_ps5);
        s_tem_udp_ps5 = 0;
        LOGI("PS5: do Wi-Fi para o cabo");
    }
    pthread_mutex_unlock(&s_envio);
}

static int tamanho(const uint8_t *m)
{
    if (!memcmp(m, "FANH", 4) || !memcmp(m, "FANR", 4)) return 16;
    if (!memcmp(m, "FANQ", 4)) return 64;
    return 0;
}

/* doPS5 da ponte; tcp = 1 responde pela ligacao TCP */
static void do_ps5(const uint8_t *m, int n, int tcp, const struct sockaddr_in *de)
{
    if (n < 4 || tamanho(m) != n) return;
    atomic_store(&s_ouvi_us, agora_us());
    const char *nome = tcp ? "TCP" : "UDP";
    if (strcmp(s_caminho, nome)) {
        snprintf(s_caminho, sizeof s_caminho, "%s", nome);
        LOGI("PS5 ligado por %s", nome);
    }
    if (m[3] == 'H') {
        uint8_t oi[80] = {'F', 'A', 'N', 'O'};
        pthread_mutex_lock(&s_envio);
        if (tcp && s_tcp >= 0) send(s_tcp, oi, sizeof oi, MSG_DONTWAIT | MSG_NOSIGNAL);
        else if (!tcp && s_udp >= 0) sendto(s_udp, oi, sizeof oi, MSG_DONTWAIT, (const struct sockaddr *)de, sizeof *de);
        pthread_mutex_unlock(&s_envio);
        return;
    }
    if (m[3] == 'R') {
        atomic_fetch_add(&g_med.ecos, 1);
        anotar_eco(m);
    } else {
        anotar_quadro(m);
    }
}

static int escutar(int tipo)
{
    const int fd = socket(AF_INET, tipo, 0);
    if (fd < 0) return -1;
    const int sim = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &sim, sizeof sim);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(PORTA_CONTROLE), .sin_addr.s_addr = INADDR_ANY};
    if (bind(fd, (struct sockaddr *)&a, sizeof a) != 0 || (tipo == SOCK_STREAM && listen(fd, 2) != 0)) {
        LOGW("porta %d (%s): erro %d", PORTA_CONTROLE, tipo == SOCK_STREAM ? "TCP" : "UDP", errno);
        close(fd);
        return -1;
    }
    return fd;
}

static void fechar_tcp(void)
{
    pthread_mutex_lock(&s_envio);
    if (s_tcp >= 0) {
        close(s_tcp);
        s_tcp = -1;
    }
    pthread_mutex_unlock(&s_envio);
    s_caminho[0] = 0;
    LOGI("PS5 saiu");
}

static void *controle(void *x)
{
    (void)x;
    int ouvinte = -1;
    uint8_t b[64 * 16];
    size_t tem = 0;
    uint64_t relato = agora_us();
    for (;;) {
        if (s_udp < 0) s_udp = escutar(SOCK_DGRAM);
        if (ouvinte < 0) ouvinte = escutar(SOCK_STREAM);
        if (s_udp < 0 || ouvinte < 0) {   /* porta ocupada ou sem rede: tenta de novo */
            sleep(2);
            continue;
        }
        struct pollfd p[3] = {{.fd = s_udp, .events = POLLIN}, {.fd = ouvinte, .events = POLLIN}, {.fd = s_tcp, .events = POLLIN}};
        const int rc = poll(p, s_tcp >= 0 ? 3 : 2, 500);
        const uint64_t agora = agora_us();
        if (agora - relato >= 5000000) {   /* o relato da ponte */
            const int n = atomic_exchange(&g_med.cabeca, 0), e = atomic_exchange(&g_med.ecos, 0);
            if (n || e) LOGI("cabeca: %d por s, respostas do PS5: %d por s", n / 5, e / 5);
            relato = agora;
        }
        if (rc <= 0) continue;
        if (p[0].revents & POLLIN) {
            struct sockaddr_in de;
            socklen_t k = sizeof de;
            const ssize_t n = recvfrom(s_udp, b, sizeof b, 0, (struct sockaddr *)&de, &k);
            if (n > 0 && rede_aceito(de.sin_addr.s_addr)) {
                pthread_mutex_lock(&s_envio);
                s_udp_ps5 = de;
                s_tem_udp_ps5 = 1;
                pthread_mutex_unlock(&s_envio);
                rede_anotar_ps5(de.sin_addr.s_addr);
                do_ps5(b, (int)n, 0, &de);
            }
        }
        if (p[1].revents & POLLIN) {
            struct sockaddr_in de;
            socklen_t k = sizeof de;
            const int fd = accept(ouvinte, (struct sockaddr *)&de, &k);
            if (fd >= 0 && !rede_aceito(de.sin_addr.s_addr)) close(fd);
            else if (fd >= 0) {
                const int sim = 1;
                setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &sim, sizeof sim);
                if (s_tcp >= 0) fechar_tcp();
                pthread_mutex_lock(&s_envio);
                s_tcp = fd;
                s_tcp_cabo = de.sin_addr.s_addr == htonl(INADDR_LOOPBACK);
                pthread_mutex_unlock(&s_envio);
                tem = 0;
                rede_anotar_ps5(de.sin_addr.s_addr);
                continue;   /* o p[2] era da ligacao antiga */
            }
        }
        if (s_tcp >= 0 && (p[2].revents & (POLLIN | POLLHUP | POLLERR))) {
            const ssize_t n = recv(s_tcp, b + tem, sizeof b - tem, 0);
            if (n <= 0) {
                fechar_tcp();
                continue;
            }
            tem += (size_t)n;
            size_t usado = 0;
            int ruim = 0;
            while (tem - usado >= 4) {
                const int t = tamanho(b + usado);
                if (!t) { ruim = 1; break; }
                if (tem - usado < (size_t)t) break;
                do_ps5(b + usado, t, 1, NULL);
                usado += (size_t)t;
            }
            if (ruim) { fechar_tcp(); continue; }
            tem -= usado;
            memmove(b, b + usado, tem);
        }
    }
    return NULL;
}

/* "Estou aqui": a cada 2 s, para a casa inteira, enquanto o PS5 nao fala com a gente. Assim ninguem digita endereco. */
static void *anunciar(void *x)
{
    (void)x;
    int fd = -1;
    for (;; sleep(2)) {
        if (biblio_no_cabo() || biblio_viva()) continue;
        if (fd < 0) {
            fd = socket(AF_INET, SOCK_DGRAM, 0);
            const int sim = 1;
            if (fd >= 0) setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &sim, sizeof sim);
        }
        struct ifaddrs *l = NULL;
        if (fd < 0 || getifaddrs(&l) != 0) continue;
        static const uint8_t m[8] = {'N', 'X', 'V', 'R', 1, 0, 0, 0};
        for (struct ifaddrs *a = l; a; a = a->ifa_next) {
            if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET || !a->ifa_netmask) continue;
            const uint32_t eu = ((struct sockaddr_in *)a->ifa_addr)->sin_addr.s_addr, r = ((struct sockaddr_in *)a->ifa_netmask)->sin_addr.s_addr;
            if ((ntohl(eu) >> 24) == 127 || !r || r == 0xffffffffu) continue;
            struct sockaddr_in p = {.sin_family = AF_INET, .sin_port = htons(PORTA_ACHAR), .sin_addr.s_addr = eu | ~r};
            sendto(fd, m, sizeof m, MSG_DONTWAIT, (struct sockaddr *)&p, sizeof p);
        }
        freeifaddrs(l);
    }
    return NULL;
}

void rede_iniciar(const char *pasta)
{
    if (pasta) {
        char arq[512], t[64] = {0};
        snprintf(arq, sizeof arq, "%s/ps5.txt", pasta);
        FILE *f = fopen(arq, "r");
        if (f) {
            if (fgets(t, sizeof t, f)) {
                t[strcspn(t, " \r\n")] = 0;
                uint32_t ip = 0;
                if (inet_pton(AF_INET, t, &ip) == 1) {
                    atomic_store(&s_ip_fixo, ip);
                    LOGI("PS5 fixo em %s (ps5.txt)", t);
                }
            }
            fclose(f);
        }
    }
    pthread_t t;
    if (pthread_create(&t, NULL, controle, NULL) == 0) pthread_detach(t);
    if (pthread_create(&t, NULL, anunciar, NULL) == 0) pthread_detach(t);
}
