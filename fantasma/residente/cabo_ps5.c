/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
 * O cabo no PS5: acha o Quest entre os aparelhos USB (/dev/ugen*) e entrega a cabo.c uma leitura e uma escrita por vez.
 * O uso das transferencias "fs" do ugen no 13.60 segue o PS5VR (ble/hci_usb.c), que o adaptou do HearBridge-PS5, de
 * X-F1REBALL-X (GPL-3.0). So toca em aparelhos da Meta (2833); dos outros le apenas a ficha, uma vez.
 * /data/nexovr/sem_cabo desliga tudo isto. */
#include "cabo.h"
#include "cabo_pausa.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <dev/usb/usb.h>
#include <dev/usb/usb_ioctl.h>

void diga(const char *f, ...) __attribute__((format(printf, 1, 2)));
void aviso(const char *f, ...) __attribute__((format(printf, 1, 2)));
#define META 0x2833
enum { ENTRA, SAI };
static int s_fd = -1;
static struct usb_fs_endpoint s_ep[2];
static void *s_buf[2];
static uint32_t s_tam[2];
static uint8_t s_ocupado[2];

static int comecar(int i, void *b, uint32_t n, uint16_t opcoes)
{
    struct usb_fs_start st = {.ep_index = (uint8_t)i};
    s_buf[i] = b;
    s_tam[i] = n;
    s_ep[i].nFrames = 1;
    s_ep[i].aFrames = 0;
    s_ep[i].flags = opcoes;
    s_ep[i].timeout = USB_FS_TIMEOUT_NONE;
    s_ep[i].status = 0;
    if (ioctl(s_fd, USB_FS_START, &st) < 0) {
        cabo_diga("cabo: %s de %u bytes nao comecou (%d)", i == ENTRA ? "leitura" : "escrita", n, errno);
        return -1;
    }
    s_ocupado[i] = 1;
    return 0;
}
static int u_ler(void *b, uint32_t n) { return comecar(ENTRA, b, n, USB_FS_FLAG_SINGLE_SHORT_OK); }
static int u_escrever(const void *b, uint32_t n) { return comecar(SAI, (void *)(uintptr_t)b, n, USB_FS_FLAG_FORCE_SHORT); }
static int u_colher(uint32_t *leu)
{
    int r = 0;
    for (;;) {
        struct usb_fs_complete c = {0};
        if (ioctl(s_fd, USB_FS_COMPLETE, &c) < 0) {
            if (errno == EBUSY)
                return r;
            cabo_diga("cabo: a porta USB respondeu erro %d", errno);
            return -1;
        }
        if (c.ep_index > 1)
            continue;
        s_ocupado[c.ep_index] = 0;
        if (s_ep[c.ep_index].status) {
            cabo_diga("cabo: %s falhou (%d)", c.ep_index == ENTRA ? "leitura" : "escrita", s_ep[c.ep_index].status);
            return -1;
        }
        if (c.ep_index == ENTRA) {
            *leu = s_tam[ENTRA];
            r |= 1;
        } else
            r |= 2;
    }
}
static int u_fd(short *ev)
{
    *ev = POLLIN | POLLOUT | POLLRDNORM;
    return s_fd;
}

/* a interface do adb (ff/42/01) na ficha do aparelho: 1 = achou */
static int achar_adb(const uint8_t *d, int n, uint8_t *entra, uint8_t *sai, uint32_t *pacote)
{
    int dentro = 0;
    *entra = *sai = 0;
    for (int i = 0; i + 2 <= n && d[i] >= 2 && i + d[i] <= n; i += d[i]) {
        if (d[i + 1] == 4 && d[i] >= 9) {
            if (*entra && *sai)
                break;
            dentro = d[i + 5] == 0xff && d[i + 6] == 0x42 && d[i + 7] == 0x01;
        } else if (d[i + 1] == 5 && d[i] >= 7 && dentro && (d[i + 3] & 3) == 2) {
            if (d[i + 2] & 0x80) {
                *entra = d[i + 2];
                *pacote = (uint32_t)(d[i + 4] | d[i + 5] << 8) & 0x7ff;
            } else
                *sai = d[i + 2];
        }
    }
    return *entra && *sai && *pacote;
}

static void fechar(int abertos)
{
    for (int i = 0; i < abertos; i++) {
        struct usb_fs_stop p = {.ep_index = (uint8_t)i};
        struct usb_fs_close c = {.ep_index = (uint8_t)i};
        if (s_ocupado[i])
            ioctl(s_fd, USB_FS_STOP, &p);
        s_ocupado[i] = 0;
        ioctl(s_fd, USB_FS_CLOSE, &c);
    }
    struct usb_fs_uninit u;
    memset(&u, 0, sizeof u);
    ioctl(s_fd, USB_FS_UNINIT, &u);
}

/* 0 = nao e o Quest (nao olhar de novo); 1 = conversou e acabou; 2 = e o Quest, mas nao deu */
static int tentar(const char *no, const cabo_chave *k)
{
    static uint8_t ficha[1024];
    static int sem_adb;
    struct usb_device_descriptor dd;
    memset(&dd, 0, sizeof dd);
    int fd = open(no, O_RDONLY);
    if (fd < 0)
        return 0;
    const int rc = ioctl(fd, USB_GET_DEVICE_DESC, &dd);
    close(fd);
    if (rc < 0 || UGETW(dd.idVendor) != META)
        return 0;
    if ((s_fd = open(no, O_RDWR)) < 0) {
        cabo_diga("cabo: o Quest esta em %s, mas nao abre (%d)", no, errno);
        return 2;
    }
    struct usb_gen_descriptor g;
    memset(&g, 0, sizeof g);
    g.ugd_data = ficha;
    g.ugd_maxlen = sizeof ficha;
    g.ugd_config_index = 0;
    uint8_t entra = 0, sai = 0;
    uint32_t pacote = 0;
    int r = 2, abertos = 0;
    if (ioctl(s_fd, USB_GET_FULL_DESC, &g) < 0 || !achar_adb(ficha, g.ugd_actlen, &entra, &sai, &pacote)) {
        if (!sem_adb++) {
            cabo_diga("cabo: Quest %04x:%04x em %s sem o modo desenvolvedor (ficha de %u bytes, erro %d)", UGETW(dd.idVendor),
                      UGETW(dd.idProduct), no, g.ugd_actlen, errno);
            cabo_aviso(FALA("FrameFive: headset found on USB, but its developer mode is off", "FrameFive: headset gevonden via USB, maar de ontwikkelaarsmodus staat uit"));
        }
        close(s_fd);
        s_fd = -1;
        return 2;
    }
    sem_adb = 0;
    cabo_diga("cabo: Quest %04x:%04x em %s (USB %x.%02x, entrada %02x, saida %02x, pacote %u)", UGETW(dd.idVendor), UGETW(dd.idProduct),
              no, dd.bcdUSB[1], dd.bcdUSB[0], entra, sai, pacote);
    memset(s_ep, 0, sizeof s_ep);
    s_ocupado[0] = s_ocupado[1] = 0;
    struct usb_fs_init in;
    memset(&in, 0, sizeof in);
    in.pEndpoints = s_ep;
    in.ep_index_max = 2;
    if (ioctl(s_fd, USB_FS_INIT, &in) < 0) {
        cabo_diga("cabo: FS_INIT erro %d", errno);
        close(s_fd);
        s_fd = -1;
        return 2;
    }
    for (int i = 0; i < 2; i++) {
        struct usb_fs_open o;
        memset(&o, 0, sizeof o);
        o.ep_index = (uint8_t)i;
        o.ep_no = i == ENTRA ? entra : sai;
        o.max_bufsize = CABO_MAX;
        o.max_frames = 1;
        s_ep[i].ppBuffer = &s_buf[i];
        s_ep[i].pLength = &s_tam[i];
        s_ep[i].nFrames = 1;
        if (ioctl(s_fd, USB_FS_OPEN, &o) < 0) {
            cabo_diga("cabo: FS_OPEN %02x erro %d", o.ep_no, errno);
            break;
        }
        abertos++;
    }
    if (abertos == 2) {
        const cabo_fio t = {.fd = u_fd, .ler = u_ler, .escrever = u_escrever, .colher = u_colher, .pacote = pacote};
        cabo_conversar(&t, k, NULL);
        r = 1;
    }
    fechar(abertos);
    close(s_fd);
    s_fd = -1;
    return r;
}

static uint64_t relogio(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}
#define NOS 32
static void *vigiar(void *x)
{
    (void)x;
    static cabo_chave k;
    static char visto[NOS][24];
    static cabo_pausa pausa;
    uint64_t volta = 0;
    int tem_chave = 0;
    for (;; sleep(2)) {
        struct stat st;
        if (volta && relogio() < volta)
            continue;
        volta = 0;
        if (stat("/data/nexovr/sem_cabo", &st) == 0)
            continue;
        char agora[NOS][24];
        int n = 0, tentei = 0;
        DIR *d = opendir("/dev");
        if (!d)
            continue;
        for (struct dirent *e; (e = readdir(d)) && n < NOS;) {
            const size_t t = strlen(e->d_name);
            /* .1 e a raiz de cada porta; ugen0.2 e o Bluetooth do proprio console: nem olhar */
            if (strncmp(e->d_name, "ugen", 4) || t < 7 || t > 16 || !strcmp(e->d_name + t - 2, ".1") || !strcmp(e->d_name, "ugen0.2"))
                continue;
            snprintf(agora[n++], sizeof agora[0], "%s", e->d_name);
        }
        closedir(d);
        for (int i = 0; i < NOS; i++) {              /* saiu da porta: se voltar, olha de novo */
            int ainda = 0;
            for (int j = 0; j < n; j++)
                ainda |= !strcmp(visto[i], agora[j]);
            if (!ainda)
                visto[i][0] = 0;
        }
        for (int j = 0; j < n && !tentei; j++) {
            int conhecido = 0, vaga = -1;
            for (int i = 0; i < NOS; i++) {
                conhecido |= !strcmp(visto[i], agora[j]);
                if (!visto[i][0])
                    vaga = i;
            }
            if (conhecido)
                continue;
            if (!tem_chave) {
                if (cabo_chave_abrir(&k, "/data/nexovr/cabo.chave") != 0) {
                    cabo_diga("cabo: a chave nao ficou boa");
                    return NULL;
                }
                tem_chave = 1;
            }
            char no[40];
            snprintf(no, sizeof no, "/dev/%s", agora[j]);
            const unsigned antes = cabo_vezes();
            const uint64_t comecou = relogio();
            const int r = tentar(no, &k);
            if (cabo_vezes() != antes) {             /* chegou a ligar e caiu */
                const uint64_t agora_c = relogio();
                const uint32_t espera = pausa_caiu(&pausa, agora_c, agora_c - comecou);
                if (espera) {
                    volta = agora_c + espera;
                    cabo_diga("cabo: caiu %d vezes seguidas; fico no Wi-Fi por %u s", PAUSA_QUEDAS, espera / 1000);
                    cabo_aviso(FALA("FrameFive: the cable keeps dropping. Using Wi-Fi for now. Try a USB port on the back of the PS5",
                                    "FrameFive: de kabel valt steeds weg. Voorlopig via wifi. Probeer een USB-poort achter op de PS5"));
                }
            }
            if (r == 0 && vaga >= 0)
                snprintf(visto[vaga], sizeof visto[0], "%s", agora[j]);
            tentei = r != 0;
        }
    }
    return NULL;
}

void cabo_iniciar(void)
{
    cabo_diga = diga;
    cabo_aviso = aviso;
    pthread_t t;
    if (pthread_create(&t, NULL, vigiar, NULL) == 0)
        pthread_detach(t);
    else
        cabo_diga("cabo: a linha nao comecou");
}
