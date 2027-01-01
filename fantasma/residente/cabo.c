/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * A conversa com o Quest pelo cabo, no protocolo aberto do adb (o "modo desenvolvedor" que o app ja exige). O console faz
 * o papel do computador: se apresenta, o dono autoriza uma vez no Quest, e cada ligacao que o jogo faz em 127.0.0.1 numa
 * das portas do app sai do outro lado do cabo. O caminho contrario (som e Tela do PS5, porta 9768) e o "reverse" do adb.
 * Uma linha so, sem travas: nada aqui espera por nada, a nao ser no poll. Escrito a partir da descricao do protocolo
 * (protocol.txt do Android). */
#include "cabo.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#define CNXN 0x4e584e43u
#define AUTH 0x48545541u
#define OPEN 0x4e45504fu
#define OKAY 0x59414b4fu
#define CLSE 0x45534c43u
#define WRTE 0x45545257u
#define VERSAO 0x01000001u

typedef struct { uint32_t cmd, a0, a1, n, soma, magia; } cab;
enum { LIVRE, ABRINDO, ABERTO };
#define LINHAS 12
typedef struct {
    int estado, fd, porta;
    uint32_t meu, dele;
    int pode;                        /* o Quest ja confirmou o pedaco anterior */
    uint8_t *sai, *entra;
    uint32_t n_sai, n_entra, foi;    /* a sair pelo cabo; a entregar no console */
    int acabou;
} linha;
#define FILA 64
typedef struct { cab c; uint8_t d[800]; } curto;

#ifndef CABO_PORTAS
#define CABO_PORTAS 47360, 47361, 47362      /* cabeca e maos, video, biblioteca */
#endif
static const int k_portas[3] = {CABO_PORTAS};
#define PORTA_CAPTURA 9768
static linha s_l[LINHAS];
static curto s_fila[FILA], s_curto;
static unsigned s_fi, s_fn;
static uint32_t s_geracao, s_max;
static int s_ligado, s_sem_soma, s_ouve[3] = {-1, -1, -1};
void (*cabo_diga)(const char *f, ...);
void (*cabo_aviso)(const char *f, ...);

/* outra linha do programa pede um servico (instalar o app, abrir o app): a do cabo o abre na volta seguinte do poll */
static pthread_mutex_t s_ped_trava = PTHREAD_MUTEX_INITIALIZER;
static char s_ped[160];
static int s_ped_fd = -1;
static volatile int s_ped_tem, s_no_ar;
static unsigned s_vezes;
unsigned cabo_vezes(void) { return __atomic_load_n(&s_vezes, __ATOMIC_ACQUIRE); }
int cabo_servico(const char *nome)
{
    int p[2];
    if (!s_no_ar || strlen(nome) >= sizeof s_ped || socketpair(AF_UNIX, SOCK_STREAM, 0, p) != 0)
        return -1;
    pthread_mutex_lock(&s_ped_trava);
    const int livre = !s_ped_tem;
    if (livre) {
        snprintf(s_ped, sizeof s_ped, "%s", nome);
        s_ped_fd = p[0];
        s_ped_tem = 1;
    }
    pthread_mutex_unlock(&s_ped_trava);
    if (!livre) {
        close(p[0]);
        close(p[1]);
        return -1;
    }
    return p[1];
}

static uint64_t ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}
static cab cabecalho(uint32_t cmd, uint32_t a0, uint32_t a1, const uint8_t *d, uint32_t n)
{
    cab c = {cmd, a0, a1, n, 0, cmd ^ 0xffffffffu};
    if (!s_sem_soma)
        for (uint32_t i = 0; i < n; i++)
            c.soma += d[i];
    return c;
}
static int mandar(uint32_t cmd, uint32_t a0, uint32_t a1, const void *d, uint32_t n)
{
    if (s_fn == FILA || n > sizeof s_fila[0].d)
        return -1;                   /* nao acontece com 12 linhas; se acontecer, a ligacao recomeca */
    curto *x = &s_fila[(s_fi + s_fn++) % FILA];
    if (n)
        memcpy(x->d, d, n);
    x->c = cabecalho(cmd, a0, a1, x->d, n);
    return 0;
}
static void nao_travar(int fd)
{
    const int sim = 1;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &sim, sizeof sim);
}
static struct sockaddr_in aqui(int porta)
{
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)porta);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return a;
}
static void ouvir(void)
{
    for (int i = 0; i < 3; i++) {
        const int fd = socket(AF_INET, SOCK_STREAM, 0), sim = 1;
        if (fd < 0)
            continue;
        const struct sockaddr_in a = aqui(k_portas[i]);
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &sim, sizeof sim);
        if (bind(fd, (const struct sockaddr *)&a, sizeof a) != 0 || listen(fd, 4) != 0) {
            cabo_diga("cabo: a porta %d nao abriu (%d)", k_portas[i], errno);
            close(fd);
            continue;
        }
        nao_travar(fd);
        s_ouve[i] = fd;
    }
}
static linha *nova(int porta, int fd, int ocupada)
{
    for (int i = 0; i < LINHAS; i++) {
        linha *l = &s_l[i];
        if (l->estado != LIVRE || i == ocupada || !l->sai)
            continue;
        uint8_t *a = l->sai, *b = l->entra;
        memset(l, 0, sizeof *l);
        l->sai = a;
        l->entra = b;
        l->fd = fd;
        l->porta = porta;
        l->meu = (uint32_t)i + 1 + (++s_geracao & 0xffffff) * 32;
        l->estado = ABRINDO;
        return l;
    }
    return NULL;
}
static linha *achar(uint32_t meu)
{
    const uint32_t i = (meu & 31) - 1;
    return i < LINHAS && s_l[i].estado != LIVRE && s_l[i].meu == meu ? &s_l[i] : NULL;
}
static void soltar(linha *l)
{
    if (l->fd >= 0)
        close(l->fd);
    l->fd = -1;
    l->estado = LIVRE;
    l->n_sai = 0;
}
/* pedaco que chegou do Quest -> o jogo; so depois de entregue vai o "ok" */
static int entregar(linha *l)
{
    while (l->fd >= 0 && l->foi < l->n_entra) {
        const ssize_t k = send(l->fd, l->entra + l->foi, l->n_entra - l->foi, MSG_NOSIGNAL);
        if (k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
            return 0;
        if (k <= 0) {
            if (!l->acabou && mandar(CLSE, l->meu, l->dele, NULL, 0) != 0)
                return -1;
            soltar(l);
            return 0;
        }
        l->foi += (uint32_t)k;
    }
    l->n_entra = l->foi = 0;
    if (l->acabou) {
        soltar(l);
        return 0;
    }
    return mandar(OKAY, l->meu, l->dele, NULL, 0);
}

static int atender_pedido(int ocupada)
{
    if (!s_ped_tem)
        return 0;
    pthread_mutex_lock(&s_ped_trava);
    const int fd = s_ped_fd;
    char nome[sizeof s_ped];
    memcpy(nome, s_ped, sizeof nome);
    s_ped_fd = -1;
    s_ped_tem = 0;
    pthread_mutex_unlock(&s_ped_trava);
    if (fd < 0)
        return 0;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    linha *l = s_ligado ? nova(-1, fd, ocupada) : NULL;
    if (!l) {
        close(fd);
        return 0;
    }
    return mandar(OPEN, l->meu, 0, nome, (uint32_t)strlen(nome) + 1);
}

/* uma mensagem inteira do Quest */
static int chegou(const cab *c, uint8_t *d, const cabo_chave *k, int *assinei, int ocupada)
{
    if (c->cmd == AUTH && c->a0 == 1 && c->n == 20) {
        if (*assinei != 1) {
            uint8_t s[256];
            cabo_chave_assinar(k, d, s);
            *assinei = 1;
            return mandar(AUTH, 2, 0, s, 256);
        }
        char p[800];
        const int n = cabo_chave_publica(k, p, sizeof p);
        *assinei = 2;                /* esperando a pessoa tocar em Permitir */
        cabo_diga("cabo: o Quest ainda nao conhece este console; pedi a autorizacao");
        cabo_aviso(FALA("FrameFive: put on your headset and allow USB debugging", "FrameFive: zet de headset op en sta USB-debugging toe"));
        return mandar(AUTH, 3, 0, p, (uint32_t)n);
    }
    if (c->cmd == CNXN) {
        for (int i = 0; i < LINHAS; i++)
            if (s_l[i].estado != LIVRE)
                soltar(&s_l[i]);
        s_max = c->a1 < CABO_MAX ? c->a1 : CABO_MAX;
        s_sem_soma = c->a0 >= VERSAO;
        if (!s_ligado)
            ouvir();
        s_ligado = s_no_ar = 1;
        __atomic_add_fetch(&s_vezes, 1, __ATOMIC_RELEASE);
        cabo_diga("cabo: LIGADO ao Quest (versao %08x, pedacos de ate %u)", c->a0, s_max);
        cabo_aviso(FALA("FrameFive: headset connected by cable", "FrameFive: headset verbonden met de kabel"));
        static const char r[] = "reverse:forward:tcp:9768;tcp:9768";
        linha *l = nova(0, -1, ocupada);
        return l ? mandar(OPEN, l->meu, 0, r, sizeof r) : -1;
    }
    if (!s_ligado)
        return 0;
    if (c->cmd == OPEN) {            /* so o que pedimos no reverse: o som e a Tela do PS5 */
        int fd = -1;
        linha *l = NULL;
        d[c->n < CABO_MAX ? c->n : CABO_MAX - 1] = 0;
        if (!strcmp((const char *)d, "tcp:9768") && (fd = socket(AF_INET, SOCK_STREAM, 0)) >= 0) {
            const struct sockaddr_in a = aqui(PORTA_CAPTURA);
            if (connect(fd, (const struct sockaddr *)&a, sizeof a) == 0 && (l = nova(PORTA_CAPTURA, fd, ocupada))) {
                nao_travar(fd);
                l->dele = c->a0;
                l->estado = ABERTO;
                l->pode = 1;
                return mandar(OKAY, l->meu, l->dele, NULL, 0);
            }
            close(fd);
        }
        return mandar(CLSE, 0, c->a0, NULL, 0);
    }
    linha *l = achar(c->a1);
    if (!l)
        return c->cmd == WRTE ? mandar(CLSE, 0, c->a0, NULL, 0) : 0;
    if (c->cmd == OKAY) {
        if (l->estado == ABRINDO) {
            l->dele = c->a0;
            l->estado = ABERTO;
        }
        l->pode = 1;
    } else if (c->cmd == CLSE) {
        l->acabou = 1;
        if (!l->n_entra)
            soltar(l);
    } else if (c->cmd == WRTE && l->estado == ABERTO) {
        if (l->fd < 0) {             /* a resposta do reverse */
            if (c->n >= 4 && !memcmp(d, "FAIL", 4))
                cabo_diga("cabo: o Quest recusou o caminho do som");
            return mandar(OKAY, l->meu, l->dele, NULL, 0);
        }
        if (l->n_entra)
            return -1;               /* mandou sem esperar o ok: fora do combinado */
        memcpy(l->entra, d, c->n);
        l->n_entra = c->n;
        l->foi = 0;
        return entregar(l);
    }
    return 0;
}

int cabo_conversar(const cabo_fio *t, const cabo_chave *k, const volatile int *sair)
{
    static uint8_t *cx;
    if (!cx && !(cx = malloc(CABO_MAX + 1024)))
        return -1;
    for (int i = 0; i < LINHAS; i++) {
        if (!s_l[i].sai)
            s_l[i].sai = malloc(CABO_MAX);
        if (!s_l[i].entra)
            s_l[i].entra = malloc(CABO_MAX);
        if (!s_l[i].entra) {
            free(s_l[i].sai);
            s_l[i].sai = NULL;
        }
        s_l[i].estado = LIVRE;
        s_l[i].fd = -1;
    }
    s_fi = s_fn = 0;
    s_ligado = s_sem_soma = 0;
    s_max = 4096;
    cab ch = {0}, saindo = {0};
    const uint8_t *corpo = NULL;
    int lendo = 0, no_corpo = 0, escrevendo = 0, resta_corpo = 0, ocupada = -1, assinei = 0, rc = -1, vez = 0;
    const uint64_t comecou = ms();
    uint64_t falou = comecou, contou = comecou;
    uint64_t foram = 0, vieram = 0;
    static const char eu[] = "host::";
    mandar(CNXN, VERSAO, CABO_MAX, eu, sizeof eu);
    while (!(sair && *sair)) {
        /* o cabo: entrada */
        uint32_t leu = 0;
        const int p = t->colher(&leu);
        if (p < 0)
            break;
        if (p & 1) {
            lendo = 0;
            falou = ms();
            if (no_corpo) {
                no_corpo = 0;
                if (leu != ch.n) {
                    cabo_diga("cabo: vieram %u de %u bytes; recomeco", leu, ch.n);
                    break;
                }
                vieram += leu;
                if (chegou(&ch, cx, k, &assinei, ocupada) != 0)
                    break;
            } else if (leu == sizeof ch) {
                memcpy(&ch, cx, sizeof ch);
                if ((ch.cmd ^ 0xffffffffu) != ch.magia || ch.n > CABO_MAX)
                    ch.n = 0;                        /* resto de uma conversa anterior */
                else if (ch.n)
                    no_corpo = 1;
                else if (chegou(&ch, cx, k, &assinei, ocupada) != 0)
                    break;
            }
        }
        if (!lendo) {
            if (t->ler(cx, no_corpo ? ch.n : t->pacote) != 0)
                break;
            lendo = 1;
        }
        if (atender_pedido(ocupada) != 0)
            break;
        /* do jogo para o cabo */
        for (int i = 0; i < LINHAS; i++) {
            linha *l = &s_l[i];
            if (l->estado != ABERTO || l->fd < 0)
                continue;
            if (l->n_entra && entregar(l) != 0)
                goto fim;
            if (l->estado != ABERTO || !l->pode || l->n_sai || l->acabou || i == ocupada)
                continue;
            const ssize_t n = recv(l->fd, l->sai, s_max, 0);
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
                continue;
            if (n <= 0) {
                if (mandar(CLSE, l->meu, l->dele, NULL, 0) != 0)
                    goto fim;
                soltar(l);
                continue;
            }
            l->n_sai = (uint32_t)n;
        }
        /* o cabo: saida. Recados curtos primeiro; depois cabeca e maos (a porta menor), depois video e som */
        if (p & 2) {
            escrevendo = 0;
            if (resta_corpo) {
                resta_corpo = 0;
                if (t->escrever(corpo, saindo.n) != 0)
                    break;
                escrevendo = 1;
            } else
                ocupada = -1;
        }
        if (!escrevendo) {
            linha *m = NULL;
            saindo.cmd = 0;
            if (s_fn) {
                s_curto = s_fila[s_fi];
                s_fi = (s_fi + 1) % FILA;
                s_fn--;
                saindo = s_curto.c;
                corpo = s_curto.d;
            } else {
                for (int j = 0; j < LINHAS; j++) {
                    linha *l = &s_l[(vez + j) % LINHAS];
                    if (l->estado == ABERTO && l->n_sai && l->pode && (!m || (l->porta == k_portas[0] && m->porta != k_portas[0])))
                        m = l;
                }
                if (m) {
                    ocupada = (int)(m - s_l);
                    vez = ocupada + 1;
                    saindo = cabecalho(WRTE, m->meu, m->dele, m->sai, m->n_sai);
                    corpo = m->sai;
                    foram += m->n_sai;
                    m->n_sai = 0;
                    m->pode = 0;
                }
            }
            if (saindo.cmd) {
                if (t->escrever(&saindo, sizeof saindo) != 0)
                    break;
                escrevendo = 1;
                resta_corpo = saindo.n != 0;
            }
        }

        /* esperar */
        const uint64_t agora = ms();
        if (!s_ligado && agora - falou > 10000 && agora - comecou > 10000 && !assinei) {
            static int dita;
            if (!dita++)
                cabo_diga("cabo: o Quest ainda nao respondeu; continuo tentando");
            if (agora - falou > 60000)
                break;
        }
        if (s_ligado && agora - contou > 10000) {
            if (foram + vieram > 100000)
                cabo_diga("cabo: %.1f Mbps para o Quest, %.2f de volta", (double)foram * 8 / 1000 / (double)(agora - contou),
                          (double)vieram * 8 / 1000 / (double)(agora - contou));
            foram = vieram = 0;
            contou = agora;
        }
        struct pollfd f[1 + 3 + LINHAS];
        int nf = 1;
        f[0].fd = t->fd(&f[0].events);
        f[0].revents = 0;
        for (int i = 0; i < 3; i++)
            f[nf++] = (struct pollfd){.fd = s_ouve[i], .events = POLLIN};
        for (int i = 0; i < LINHAS; i++) {
            const linha *l = &s_l[i];
            if (l->estado != ABERTO || l->fd < 0)
                continue;
            const short ev = (short)((l->n_entra ? POLLOUT : 0) | (l->pode && !l->n_sai && !l->acabou && i != ocupada ? POLLIN : 0));
            if (ev)
                f[nf++] = (struct pollfd){.fd = l->fd, .events = ev};
        }
        if (poll(f, (nfds_t)nf, 250) < 0 && errno != EINTR)
            break;
        if (f[0].revents & (POLLERR | POLLHUP | POLLNVAL))
            break;
        for (int i = 0; i < 3; i++) {
            if (s_ouve[i] < 0 || !(f[1 + i].revents & POLLIN))
                continue;
            const int fd = accept(s_ouve[i], NULL, NULL);
            if (fd < 0)
                continue;
            nao_travar(fd);
            linha *l = nova(k_portas[i], fd, ocupada);
            char nome[24];
            const int n = snprintf(nome, sizeof nome, "tcp:%d", k_portas[i]) + 1;
            if (!l || mandar(OPEN, l->meu, 0, nome, (uint32_t)n) != 0) {
                if (l)
                    soltar(l);
                else
                    close(fd);
            }
        }
    }
    if (sair && *sair)
        rc = 0;
fim:
    for (int i = 0; i < 3; i++) {
        if (s_ouve[i] >= 0)
            close(s_ouve[i]);
        s_ouve[i] = -1;
    }
    for (int i = 0; i < LINHAS; i++)
        if (s_l[i].estado != LIVRE)
            soltar(&s_l[i]);
    if (s_ligado)
        cabo_diga("cabo: desligado");
    s_ligado = s_no_ar = 0;
    return rc;
}
