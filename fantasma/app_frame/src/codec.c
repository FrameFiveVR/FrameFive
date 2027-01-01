/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026-2027 FrameFiveVR (FrameFive). Additional terms under GPL section 7: see NOTICE.md
 * FrameFive: the video decoder of the Steam Frame behind the MediaCodec calls the NexoVR app makes.
 * On the Frame: a V4L2 stateful decoder (Qualcomm Iris, /dev/video-dec0). The order of the V4L2 steps and the Iris
 * details (32-row luma alignment, NV12 request, display delay) follow OpenLink's Steam Frame client
 * (GPL-3.0, github.com/AleStoCactus/openlink-steamframe). Based on NexoVR by LPZ.
 * With -DFRAME_FFMPEG a software decoder is added, only for testing on a PC. */
#include <media/NdkMediaCodec.h>
#include "frame_imagem.h"
#include "comum.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#ifdef FRAME_FFMPEG
#include <libavcodec/avcodec.h>
#endif

#ifndef V4L2_CID_MPEG_VIDEO_DEC_DISPLAY_DELAY
#define V4L2_CID_MPEG_VIDEO_DEC_DISPLAY_DELAY (V4L2_CID_CODEC_BASE + 653)
#define V4L2_CID_MPEG_VIDEO_DEC_DISPLAY_DELAY_ENABLE (V4L2_CID_CODEC_BASE + 654)
#endif
#define OUT V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE       /* compressed, to the decoder */
#define CAP V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE      /* pictures, from the decoder */
#define ENTRADAS 16
#define ENTRADA_MAX (4u << 20)
#define FOLGA 9                                     /* pictures the app may hold, above the decoder's own minimum */
#define MAX_BUF 32

/* -- a picture and the pool it belongs to. The pool lives until the last picture of it is let go -- */
typedef struct pool pool_t;
struct AHardwareBuffer { pool_t *pool; int i, nmap; struct { uint8_t *p; size_t n; int fd; } m[2]; };
struct pool {
    _Atomic int refs;
    pthread_mutex_t trava;
    int fd, vivo, planos, n;                        /* vivo: the decoder still takes buffers back */
    uint32_t w, h, vis_w, vis_h, passo_y, passo_uv, desl_uv;
    int uv_no_plano;
    struct AHardwareBuffer b[MAX_BUF];
    uint8_t fora[MAX_BUF];                          /* 1 = the app holds it, 0 = the decoder has it */
};
static int ctl(int fd, unsigned long r, void *a)
{
    int x;
    do x = ioctl(fd, r, a); while (x < 0 && errno == EINTR);
    return x;
}
static void pool_soltar(pool_t *p)
{
    if (!p || atomic_fetch_sub(&p->refs, 1) != 1) return;
    for (int i = 0; i < p->n; i++)
        for (int k = 0; k < p->b[i].nmap; k++) {
            if (p->b[i].m[k].fd >= 0) close(p->b[i].m[k].fd);
            if (p->fd >= 0) munmap(p->b[i].m[k].p, p->b[i].m[k].n);
            else free(p->b[i].m[k].p);
        }
    if (p->fd >= 0) close(p->fd);
    pthread_mutex_destroy(&p->trava);
    free(p);
}
#ifdef FRAME_FFMPEG
static uint32_t s_ff_uso;                           /* pictures in use, one bit each (under the pool's lock) */
#endif
static int devolver(pool_t *p, int i)               /* the picture goes back to the decoder */
{
    int r = 0;
    pthread_mutex_lock(&p->trava);
    if (p->vivo && p->fd >= 0) {
        struct v4l2_plane pl[VIDEO_MAX_PLANES] = {0};
        struct v4l2_buffer b = {.index = (uint32_t)i, .type = CAP, .memory = V4L2_MEMORY_MMAP, .length = (uint32_t)p->planos};
        b.m.planes = pl;
        r = ctl(p->fd, VIDIOC_QBUF, &b);
        if (r == 0) p->fora[i] = 0;
    }
#ifdef FRAME_FFMPEG
    if (p->fd < 0) s_ff_uso &= ~(1u << i);
#endif
    pthread_mutex_unlock(&p->trava);
    return r;
}
void AHardwareBuffer_acquire(AHardwareBuffer *b) { atomic_fetch_add(&b->pool->refs, 1); }
void AHardwareBuffer_release(AHardwareBuffer *b) { pool_soltar(b->pool); }
void AHardwareBuffer_describe(const AHardwareBuffer *b, AHardwareBuffer_Desc *d) { d->width = b->pool->w; d->height = b->pool->h; }
void frame_imagem(const AHardwareBuffer *b, frame_imagem_t *o)
{
    const pool_t *p = b->pool;
    const int k = p->uv_no_plano;
    *o = (frame_imagem_t){.w = p->w, .h = p->h, .y = {b->m[0].fd, b->m[0].p, 0, p->passo_y}, .uv = {b->m[k].fd, b->m[k].p, p->desl_uv, p->passo_uv}};
}

/* -- AImageReader: a short queue of finished pictures -- */
struct AImage { AHardwareBuffer *b; };
struct AImageReader { pthread_mutex_t trava; AImage *f[4]; int n; AImageReader_ImageListener ouve; };
media_status_t AImageReader_newWithUsage(int32_t w, int32_t h, int32_t fmt, uint64_t uso, int32_t max, AImageReader **r)
{
    (void)w; (void)h; (void)fmt; (void)uso; (void)max;
    *r = calloc(1, sizeof **r);
    if (!*r) return AMEDIA_ERROR_UNKNOWN;
    pthread_mutex_init(&(*r)->trava, NULL);
    return AMEDIA_OK;
}
void AImage_delete(AImage *i)
{
    if (!i) return;
    if (devolver(i->b->pool, i->b->i) != 0) LOGW("video: buffer %d did not go back (%s)", i->b->i, strerror(errno));
    pool_soltar(i->b->pool);
    free(i);
}
void AImageReader_delete(AImageReader *r)
{
    if (!r) return;
    for (int i = 0; i < r->n; i++) AImage_delete(r->f[i]);
    pthread_mutex_destroy(&r->trava);
    free(r);
}
media_status_t AImageReader_getWindow(AImageReader *r, ANativeWindow **w) { *w = r; return AMEDIA_OK; }
media_status_t AImageReader_setImageListener(AImageReader *r, AImageReader_ImageListener *l) { r->ouve = *l; return AMEDIA_OK; }
media_status_t AImageReader_acquireNextImage(AImageReader *r, AImage **o)
{
    pthread_mutex_lock(&r->trava);
    *o = r->n ? r->f[0] : NULL;
    if (r->n) memmove(r->f, r->f + 1, (size_t)--r->n * sizeof *r->f);
    pthread_mutex_unlock(&r->trava);
    return *o ? AMEDIA_OK : AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE;
}
media_status_t AImageReader_acquireLatestImage(AImageReader *r, AImage **o)
{
    AImage *a = NULL, *b;
    while (AImageReader_acquireNextImage(r, &b) == AMEDIA_OK) { AImage_delete(a); a = b; }
    *o = a;
    return a ? AMEDIA_OK : AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE;
}
media_status_t AImage_getHardwareBuffer(const AImage *i, AHardwareBuffer **b) { *b = i->b; return AMEDIA_OK; }
media_status_t AImage_getCropRect(const AImage *i, AImageCropRect *r)
{
    *r = (AImageCropRect){0, 0, (int32_t)i->b->pool->vis_w, (int32_t)i->b->pool->vis_h};
    return AMEDIA_OK;
}
static void leitor_por(AImageReader *r, AHardwareBuffer *b)
{
    AImage *i = malloc(sizeof *i), *velha = NULL;
    if (!i) { devolver(b->pool, b->i); return; }
    i->b = b;
    AHardwareBuffer_acquire(b);
    pthread_mutex_lock(&r->trava);
    if (r->n == 4) { velha = r->f[0]; memmove(r->f, r->f + 1, 3 * sizeof *r->f); r->n = 3; }
    r->f[r->n++] = i;
    pthread_mutex_unlock(&r->trava);
    AImage_delete(velha);
    if (r->ouve.onImageAvailable) r->ouve.onImageAvailable(r->ouve.context, r);
}

/* -- AMediaFormat: only what the app sets -- */
struct AMediaFormat { int hevc, w, h; uint8_t csd[1024]; size_t ncsd; char texto[96]; };
AMediaFormat *AMediaFormat_new(void) { return calloc(1, sizeof(AMediaFormat)); }
void AMediaFormat_delete(AMediaFormat *f) { free(f); }
void AMediaFormat_setString(AMediaFormat *f, const char *k, const char *v) { if (!strcmp(k, "mime")) f->hevc = !strcmp(v, "video/hevc"); }
void AMediaFormat_setInt32(AMediaFormat *f, const char *k, int32_t v)
{
    if (!strcmp(k, "width")) f->w = v;
    else if (!strcmp(k, "height")) f->h = v;
}
void AMediaFormat_setBuffer(AMediaFormat *f, const char *k, const void *d, size_t n)   /* csd-0, then csd-1 */
{
    if (strncmp(k, "csd-", 4) || f->ncsd + n > sizeof f->csd) return;
    memcpy(f->csd + f->ncsd, d, n);
    f->ncsd += n;
}
const char *AMediaFormat_toString(AMediaFormat *f) { return f->texto; }

/* -- AMediaCodec -- */
struct AMediaCodec {
    int hevc, w, h, fd;
    char nome[96];
    ANativeWindow *janela;
    uint8_t csd[4096];                              /* parameter sets still to go in front of a picture */
    size_t ncsd;
    pthread_mutex_t trava;                          /* the free inputs */
    struct { uint8_t *p; size_t n; } in[ENTRADAS];
    int nin, livre[ENTRADAS], nlivre;
    pool_t *pool;
    int avisou_formato, erro, ruins, reinicios;
    unsigned entraram;
#ifdef FRAME_FFMPEG
    AVCodecContext *ff;
    pthread_mutex_t ff_trava;
#endif
};
AMediaCodec *AMediaCodec_createCodecByName(const char *n) { (void)n; return NULL; }   /* Android's names */

static int aceita(int fd, uint32_t fmt)
{
    struct v4l2_capability c = {0};
    if (ctl(fd, VIDIOC_QUERYCAP, &c) != 0) return 0;
    const uint32_t k = c.capabilities & V4L2_CAP_DEVICE_CAPS ? c.device_caps : c.capabilities;
    if (!(k & V4L2_CAP_VIDEO_M2M_MPLANE) || !(k & V4L2_CAP_STREAMING)) return 0;
    for (uint32_t i = 0; i < 64; i++) {
        struct v4l2_fmtdesc d = {.index = i, .type = OUT};
        if (ctl(fd, VIDIOC_ENUM_FMT, &d) != 0) return 0;
        if (d.pixelformat == fmt) return 1;
    }
    return 0;
}
static int achar(uint32_t fmt, char *nome, size_t n)
{
    const char *pedido = getenv("FRAMEBRUG_DECODER");
    for (int i = -1; i < (pedido ? 0 : 64); i++) {
        if (pedido) snprintf(nome, n, "%s", pedido);
        else if (i < 0) snprintf(nome, n, "/dev/video-dec0");
        else snprintf(nome, n, "/dev/video%d", i);
        const int fd = open(nome, O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        if (aceita(fd, fmt)) return fd;
        close(fd);
    }
    return -1;
}
AMediaCodec *AMediaCodec_createDecoderByType(const char *mime)
{
    AMediaCodec *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->hevc = !strcmp(mime, "video/hevc");
    pthread_mutex_init(&c->trava, NULL);
    c->fd = achar(c->hevc ? V4L2_PIX_FMT_HEVC : V4L2_PIX_FMT_H264, c->nome, sizeof c->nome);
#ifdef FRAME_FFMPEG
    pthread_mutex_init(&c->ff_trava, NULL);
    if (c->fd < 0) {
        const AVCodec *k = avcodec_find_decoder(c->hevc ? AV_CODEC_ID_HEVC : AV_CODEC_ID_H264);
        c->ff = k ? avcodec_alloc_context3(k) : NULL;
        if (c->ff) {
            c->ff->flags |= AV_CODEC_FLAG_LOW_DELAY;
            c->ff->thread_type = FF_THREAD_SLICE;
            if (avcodec_open2(c->ff, k, NULL) == 0) { snprintf(c->nome, sizeof c->nome, "test decoder (FFmpeg, software)"); return c; }
            avcodec_free_context(&c->ff);
        }
    }
#endif
    if (c->fd < 0) {
        LOGW("video: no hardware decoder for %s (looked for /dev/video-dec0 and /dev/videoN)", c->hevc ? "HEVC" : "H.264");
        pthread_mutex_destroy(&c->trava);
        free(c);
        return NULL;
    }
    return c;
}
media_status_t AMediaCodec_configure(AMediaCodec *c, const AMediaFormat *f, ANativeWindow *w, void *x, uint32_t fl)
{
    (void)x; (void)fl;
    c->janela = w;
    c->w = f->w;
    c->h = f->h;
    memcpy(c->csd, f->csd, f->ncsd);
    c->ncsd = f->ncsd;
    return AMEDIA_OK;
}
/* who has a video decoder open: for the log, when it turns us down. Only our own person's programs can be seen. */
static void quem_tem(void)
{
    static time_t disse;
    if (time(NULL) - disse < 10) return;
    disse = time(NULL);
    DIR *d = opendir("/proc");
    int n = 0;
    for (struct dirent *e; d && (e = readdir(d));) {
        char p[300], alvo[64], nome[32] = "?";
        if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
        snprintf(p, sizeof p, "/proc/%s/fd", e->d_name);
        DIR *f = opendir(p);
        int tem = 0;
        for (struct dirent *g; f && (g = readdir(f));) {
            snprintf(p, sizeof p, "/proc/%s/fd/%s", e->d_name, g->d_name);
            const ssize_t k = readlink(p, alvo, sizeof alvo - 1);
            if (k > 0) { alvo[k] = 0; tem += !strncmp(alvo, "/dev/video", 10); }
        }
        if (f) closedir(f);
        if (!tem) continue;
        snprintf(p, sizeof p, "/proc/%s/comm", e->d_name);
        FILE *c = fopen(p, "r");
        if (c) { if (fgets(nome, sizeof nome, c)) nome[strcspn(nome, "\n")] = 0; fclose(c); }
        LOGW("video: %s (%s%s) has a video device open %d times", nome, e->d_name, atoi(e->d_name) == getpid() ? ", us" : "", tem);
        n++;
    }
    if (d) closedir(d);
    if (!n) LOGW("video: nobody we can see has a video device open");
}
static int falha(const char *o) { LOGW("video: decoder: %s: %s", o, strerror(errno)); return AMEDIA_ERROR_UNKNOWN; }
static void ajustar(int fd, uint32_t id, int v)
{
    struct v4l2_control k = {.id = id, .value = v};
    ctl(fd, VIDIOC_S_CTRL, &k);                     /* not every driver has it */
}
media_status_t AMediaCodec_start(AMediaCodec *c)
{
    if (c->fd < 0) {                                /* the test decoder: plain memory */
        const char *nao = getenv("FRAMEBRUG_TEST_STUCK");   /* turns us down for so many seconds, as the real one can */
        static time_t de;
        if (!de) de = time(NULL);
        if (nao && time(NULL) - de < atoi(nao)) { errno = EINVAL; const media_status_t e = falha("test: input buffers"); quem_tem(); return e; }
        c->nin = 4;
        for (int i = 0; i < c->nin; i++) { c->in[i].p = malloc(ENTRADA_MAX); c->in[i].n = ENTRADA_MAX - 64; c->livre[c->nlivre++] = i; }
        return AMEDIA_OK;
    }
    struct v4l2_format f = {.type = OUT};
    f.fmt.pix_mp.width = (uint32_t)c->w;
    f.fmt.pix_mp.height = (uint32_t)c->h;
    f.fmt.pix_mp.pixelformat = c->hevc ? V4L2_PIX_FMT_HEVC : V4L2_PIX_FMT_H264;
    f.fmt.pix_mp.field = V4L2_FIELD_NONE;
    f.fmt.pix_mp.num_planes = 1;
    f.fmt.pix_mp.plane_fmt[0].sizeimage = ENTRADA_MAX;
    if (ctl(c->fd, VIDIOC_S_FMT, &f) != 0) return falha("input format");
    struct v4l2_format g = {.type = CAP};           /* NV12 now; checked again once the headers are read */
    g.fmt.pix_mp.width = (uint32_t)c->w;
    g.fmt.pix_mp.height = (uint32_t)c->h;
    g.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_NV12;
    g.fmt.pix_mp.num_planes = 1;
    ctl(c->fd, VIDIOC_S_FMT, &g);
    ajustar(c->fd, V4L2_CID_MPEG_VIDEO_DEC_DISPLAY_DELAY_ENABLE, 1);   /* every picture at once: the stream has no reordering */
    ajustar(c->fd, V4L2_CID_MPEG_VIDEO_DEC_DISPLAY_DELAY, 0);
    struct v4l2_event_subscription s = {.type = V4L2_EVENT_SOURCE_CHANGE};
    if (ctl(c->fd, VIDIOC_SUBSCRIBE_EVENT, &s) != 0) return falha("events");
    struct v4l2_requestbuffers r = {.count = ENTRADAS, .type = OUT, .memory = V4L2_MEMORY_MMAP};
    if (ctl(c->fd, VIDIOC_REQBUFS, &r) != 0 || !r.count) { const media_status_t e = falha("input buffers"); quem_tem(); return e; }
    for (uint32_t i = 0; i < r.count && i < ENTRADAS; i++) {
        struct v4l2_plane pl = {0};
        struct v4l2_buffer b = {.index = i, .type = OUT, .memory = V4L2_MEMORY_MMAP, .length = 1};
        b.m.planes = &pl;
        if (ctl(c->fd, VIDIOC_QUERYBUF, &b) != 0) return falha("input buffer");
        uint8_t *p = mmap(NULL, pl.length, PROT_READ | PROT_WRITE, MAP_SHARED, c->fd, (off_t)pl.m.mem_offset);
        if (p == MAP_FAILED) return falha("input memory");
        c->in[i].p = p;
        c->in[i].n = pl.length;
        c->nin = (int)i + 1;
        c->livre[c->nlivre++] = (int)i;
    }
    int t = OUT;
    if (ctl(c->fd, VIDIOC_STREAMON, &t) != 0) return falha("start");
    return AMEDIA_OK;
}

/* the decoder has read the stream's headers: now the size of the pictures is known */
static int preparar_imagens(AMediaCodec *c)
{
    struct v4l2_format f = {.type = CAP};
    struct v4l2_pix_format_mplane *m = &f.fmt.pix_mp;
    if (ctl(c->fd, VIDIOC_G_FMT, &f) != 0) return falha("picture format");
    if (m->pixelformat != V4L2_PIX_FMT_NV12 && m->pixelformat != V4L2_PIX_FMT_NV12M) {
        m->pixelformat = V4L2_PIX_FMT_NV12;
        if (ctl(c->fd, VIDIOC_S_FMT, &f) != 0 || ctl(c->fd, VIDIOC_G_FMT, &f) != 0) return falha("NV12 pictures");
    }
    if ((m->pixelformat != V4L2_PIX_FMT_NV12 && m->pixelformat != V4L2_PIX_FMT_NV12M) || !m->num_planes || m->num_planes > 2) {
        LOGW("video: the decoder gives %.4s, not NV12", (const char *)&m->pixelformat);
        return -1;
    }
    struct v4l2_capability q = {0};
    ctl(c->fd, VIDIOC_QUERYCAP, &q);
    const int qualcomm = strstr((const char *)q.driver, "iris") || strstr((const char *)q.driver, "venus");
    pool_t *p = calloc(1, sizeof *p);
    if (!p) return -1;
    atomic_store(&p->refs, 1);
    pthread_mutex_init(&p->trava, NULL);
    p->fd = dup(c->fd);                             /* its own handle: pictures may outlive the decoder */
    p->vivo = 1;
    p->planos = m->num_planes;
    p->w = p->vis_w = m->width;
    p->h = p->vis_h = m->height;
    p->passo_y = m->plane_fmt[0].bytesperline;
    if (m->pixelformat == V4L2_PIX_FMT_NV12M && m->num_planes == 2) {
        p->uv_no_plano = 1;
        p->passo_uv = m->plane_fmt[1].bytesperline;
    } else {                                        /* Qualcomm rounds the luma height to 32 rows without saying so */
        p->passo_uv = p->passo_y;
        p->desl_uv = p->passo_y * (qualcomm ? (p->h + 31) & ~31u : p->h);
    }
    static const uint32_t tipos[2] = {V4L2_BUF_TYPE_VIDEO_CAPTURE, CAP};
    for (int i = 0; i < 2; i++) {
        struct v4l2_selection s = {.type = tipos[i], .target = V4L2_SEL_TGT_COMPOSE};
        if (ctl(c->fd, VIDIOC_G_SELECTION, &s) == 0 && s.r.width && s.r.height && s.r.width <= p->w && s.r.height <= p->h) {
            p->vis_w = s.r.width;
            p->vis_h = s.r.height;
            break;
        }
    }
    struct v4l2_control k = {.id = V4L2_CID_MIN_BUFFERS_FOR_CAPTURE};
    const int min = ctl(c->fd, VIDIOC_G_CTRL, &k) == 0 && k.value > 0 ? k.value : 4;
    struct v4l2_requestbuffers r = {.count = (uint32_t)(min + FOLGA < MAX_BUF ? min + FOLGA : MAX_BUF), .type = CAP, .memory = V4L2_MEMORY_MMAP};
    if (p->passo_y < p->w || ctl(c->fd, VIDIOC_REQBUFS, &r) != 0 || !r.count || r.count > MAX_BUF) { falha("picture buffers"); pool_soltar(p); return -1; }
    int partilha = 1;
    for (uint32_t i = 0; i < r.count; i++) {
        struct v4l2_plane pl[VIDEO_MAX_PLANES] = {0};
        struct v4l2_buffer b = {.index = i, .type = CAP, .memory = V4L2_MEMORY_MMAP, .length = (uint32_t)p->planos};
        b.m.planes = pl;
        AHardwareBuffer *h = &p->b[i];
        h->pool = p;
        h->i = (int)i;
        p->n = (int)i + 1;
        if (ctl(c->fd, VIDIOC_QUERYBUF, &b) != 0) { falha("picture buffer"); pool_soltar(p); return -1; }
        for (int j = 0; j < p->planos; j++) {
            uint8_t *mem = mmap(NULL, pl[j].length, PROT_READ | PROT_WRITE, MAP_SHARED, c->fd, (off_t)pl[j].m.mem_offset);
            if (mem == MAP_FAILED) { falha("picture memory"); pool_soltar(p); return -1; }
            h->m[j].p = mem;
            h->m[j].n = pl[j].length;
            struct v4l2_exportbuffer e = {.type = CAP, .index = i, .plane = (uint32_t)j, .flags = O_RDONLY | O_CLOEXEC};
            h->m[j].fd = ctl(c->fd, VIDIOC_EXPBUF, &e) == 0 ? e.fd : -1;
            partilha &= h->m[j].fd >= 0;
            h->nmap = j + 1;
        }
        if (devolver(p, (int)i) != 0) { falha("queue picture"); pool_soltar(p); return -1; }
    }
    int t = CAP;
    if (ctl(c->fd, VIDIOC_STREAMON, &t) != 0) { falha("start pictures"); pool_soltar(p); return -1; }
    c->pool = p;
    LOGI("video: pictures %ux%u (visible %ux%u), pitch %u, %u buffers (decoder needs %d)%s, driver %s", p->w, p->h, p->vis_w, p->vis_h,
         p->passo_y, r.count, min, partilha ? "" : ", not shareable", q.driver);
    return 0;
}

media_status_t AMediaCodec_stop(AMediaCodec *c)
{
    if (c->fd >= 0) {
        if (c->pool) {
            pthread_mutex_lock(&c->pool->trava);    /* from here nothing goes back to the decoder */
            c->pool->vivo = 0;
            pthread_mutex_unlock(&c->pool->trava);
        }
        int t = CAP;
        ctl(c->fd, VIDIOC_STREAMOFF, &t);
        t = OUT;
        ctl(c->fd, VIDIOC_STREAMOFF, &t);
    }
    return AMEDIA_OK;
}
media_status_t AMediaCodec_delete(AMediaCodec *c)
{
    if (!c) return AMEDIA_OK;
    for (int i = 0; i < c->nin; i++) {
        if (c->fd >= 0) munmap(c->in[i].p, c->in[i].n);
        else free(c->in[i].p);
    }
    /* A V4L2 device frees its session when the last handle closes. The Frame's decoder allows few sessions at once,
     * and the app may keep pictures of this one a while: give the buffers back now where the driver can. */
    if (c->fd >= 0) {
        struct v4l2_requestbuffers r = {.count = 0, .type = OUT, .memory = V4L2_MEMORY_MMAP};
        ctl(c->fd, VIDIOC_REQBUFS, &r);
        r.type = CAP;
        ctl(c->fd, VIDIOC_REQBUFS, &r);             /* works with V4L2_BUF_CAP_SUPPORTS_ORPHANED_BUFS; else harmless */
        if (c->pool) {
            pthread_mutex_lock(&c->pool->trava);
            close(c->pool->fd);
            c->pool->fd = open("/dev/null", O_RDONLY | O_CLOEXEC);   /* the maps and dmabufs keep the memory alive */
            pthread_mutex_unlock(&c->pool->trava);
        }
        close(c->fd);
    }
#ifdef FRAME_FFMPEG
    if (c->ff) avcodec_free_context(&c->ff);
    pthread_mutex_destroy(&c->ff_trava);
#endif
    pool_soltar(c->pool);
    pthread_mutex_destroy(&c->trava);
    free(c);
    return AMEDIA_OK;
}

/* does this picture carry its own parameter sets? */
static int tem_cabecalho(const uint8_t *p, size_t n, int hevc)
{
    for (size_t i = 0; i + 3 < n && i < 4096; i++) {
        if (p[i] || p[i + 1] || p[i + 2] != 1) continue;
        const int t = hevc ? p[i + 3] >> 1 & 63 : p[i + 3] & 31;
        if (t == (hevc ? 33 : 7)) return 1;
        if (hevc ? t < 32 : t >= 1 && t <= 5) return 0;     /* the picture itself */
    }
    return 0;
}
/* The start of the first stream of each kind goes to a file beside the log: with it a decoder problem can be repeated. */
static void amostra_video(const AMediaCodec *cc, const uint8_t *p, size_t n)
{
    AMediaCodec *c = (AMediaCodec *)cc;
    static int feito[2];
    static size_t total;
    if (c->entraram == 0 && n < 65536) {            /* one line with what the first picture is made of */
        LOGI("video: first input %zu bytes, starts %02x %02x %02x %02x %02x %02x", n, p[0], p[1], p[2], p[3], p[4], p[5]);
    } else if (c->entraram == 0) LOGI("video: first input %zu bytes", n);
    const unsigned k = c->entraram++;
    if (feito[c->hevc] || k >= 30) { if (k >= 30) feito[c->hevc] = 1; return; }
    if (!k) total = 0;
    char f[420];
    snprintf(f, sizeof f, "%s/" MARCA "-logs/video-start.%s", getenv("HOME") ? getenv("HOME") : "/tmp", c->hevc ? "h265" : "h264");
    FILE *a = total + n < 8u << 20 ? fopen(f, k ? "ab" : "wb") : NULL;
    if (!a) return;
    if (!k && c->ncsd) fwrite(c->csd, 1, c->ncsd, a);
    fwrite(p, 1, n, a);
    total += n;
    fclose(a);
}
/* The stream asked for a restart (a SOURCE_CHANGE, then an empty last buffer or EPIPE). Same size: stop and start the
 * picture side with the same buffers; what the app still holds goes back by itself. Order as in Moonlight XR for Frame (GPL-3.0). */
static int reiniciar_imagens(AMediaCodec *c)
{
    pool_t *p = c->pool;
    struct v4l2_format f = {.type = CAP};
    if (ctl(c->fd, VIDIOC_G_FMT, &f) != 0 || f.fmt.pix_mp.width != p->w || f.fmt.pix_mp.height != p->h || f.fmt.pix_mp.plane_fmt[0].bytesperline != p->passo_y) {
        LOGI("video: the pictures change to %ux%u: new decoder", f.fmt.pix_mp.width, f.fmt.pix_mp.height);
        return -1;
    }
    if (c->reinicios++ < 20) LOGI("video: decoder restarts its pictures, same size (%d)", c->reinicios);
    int t = CAP, r;
    pthread_mutex_lock(&p->trava);
    r = ctl(c->fd, VIDIOC_STREAMOFF, &t);
    for (int i = 0; r == 0 && i < p->n; i++) {
        if (p->fora[i]) continue;
        struct v4l2_plane pl[VIDEO_MAX_PLANES] = {0};
        struct v4l2_buffer b = {.index = (uint32_t)i, .type = CAP, .memory = V4L2_MEMORY_MMAP, .length = (uint32_t)p->planos};
        b.m.planes = pl;
        r = ctl(p->fd, VIDIOC_QBUF, &b);
    }
    if (r == 0) r = ctl(c->fd, VIDIOC_STREAMON, &t);
    pthread_mutex_unlock(&p->trava);
    return r == 0 ? 0 : falha("restart pictures");
}

static void recolher(AMediaCodec *c)                /* inputs the decoder has read (under trava) */
{
    while (c->fd >= 0) {
        struct v4l2_plane pl = {0};
        struct v4l2_buffer b = {.type = OUT, .memory = V4L2_MEMORY_MMAP, .length = 1};
        b.m.planes = &pl;
        if (ctl(c->fd, VIDIOC_DQBUF, &b) != 0) return;
        if (c->nlivre < ENTRADAS) c->livre[c->nlivre++] = (int)b.index;
    }
}
ssize_t AMediaCodec_dequeueInputBuffer(AMediaCodec *c, int64_t us)
{
    const uint64_t fim = agora_us() + (uint64_t)(us > 0 ? us : 0);
    for (;;) {
        pthread_mutex_lock(&c->trava);
        recolher(c);
        const int i = c->nlivre ? c->livre[--c->nlivre] : -1;
        pthread_mutex_unlock(&c->trava);
        if (i >= 0) return i;
        if (agora_us() >= fim) return AMEDIACODEC_INFO_TRY_AGAIN_LATER;
        usleep(500);
    }
}
uint8_t *AMediaCodec_getInputBuffer(AMediaCodec *c, size_t i, size_t *cap)
{
    if (i >= (size_t)c->nin) return NULL;
    *cap = c->in[i].n;
    return c->in[i].p;
}
static void largar(AMediaCodec *c, size_t i)
{
    pthread_mutex_lock(&c->trava);
    c->livre[c->nlivre++] = (int)i;
    pthread_mutex_unlock(&c->trava);
}
media_status_t AMediaCodec_queueInputBuffer(AMediaCodec *c, size_t i, off_t off, size_t n, uint64_t pts, uint32_t fl)
{
    (void)off;
    if (!n) { largar(c, i); return AMEDIA_OK; }
    uint8_t *p = c->in[i].p;
    if (fl & AMEDIACODEC_BUFFER_FLAG_CODEC_CONFIG) {    /* keep it for the next picture */
        if (c->ncsd + n <= sizeof c->csd) { memcpy(c->csd + c->ncsd, p, n); c->ncsd += n; }
        largar(c, i);
        return AMEDIA_OK;
    }
    if (c->ncsd && tem_cabecalho(p, n, c->hevc)) c->ncsd = 0;   /* a second copy in front would start a picture of its own */
    amostra_video(c, p, n);
    if (c->ncsd && c->ncsd + n <= c->in[i].n) {
        memmove(p + c->ncsd, p, n);
        memcpy(p, c->csd, c->ncsd);
        n += c->ncsd;
        c->ncsd = 0;
    }
#ifdef FRAME_FFMPEG
    if (c->ff) {
        memset(p + n, 0, 64);
        AVPacket *k = av_packet_alloc();
        k->data = p;
        k->size = (int)n;
        k->pts = (int64_t)pts;
        pthread_mutex_lock(&c->ff_trava);
        const int r = avcodec_send_packet(c->ff, k);
        pthread_mutex_unlock(&c->ff_trava);
        av_packet_free(&k);
        largar(c, i);
        return r == 0 ? AMEDIA_OK : AMEDIA_ERROR_UNKNOWN;
    }
#endif
    struct v4l2_plane pl = {.bytesused = (uint32_t)n, .length = (uint32_t)c->in[i].n};
    struct v4l2_buffer b = {.index = (uint32_t)i, .type = OUT, .memory = V4L2_MEMORY_MMAP, .length = 1, .field = V4L2_FIELD_NONE};
    b.timestamp.tv_sec = (time_t)(pts / 1000000u);
    b.timestamp.tv_usec = (suseconds_t)(pts % 1000000u);
    b.m.planes = &pl;
    if (ctl(c->fd, VIDIOC_QBUF, &b) != 0) { falha("queue input"); largar(c, i); return AMEDIA_ERROR_UNKNOWN; }
    return AMEDIA_OK;
}

#ifdef FRAME_FFMPEG
static ssize_t ff_saida(AMediaCodec *c, AMediaCodecBufferInfo *info)
{
    AVFrame *f = av_frame_alloc();
    pthread_mutex_lock(&c->ff_trava);
    const int r = avcodec_receive_frame(c->ff, f);
    pthread_mutex_unlock(&c->ff_trava);
    ssize_t o = AMEDIACODEC_INFO_TRY_AGAIN_LATER;
    if (r == 0) {
        pool_t *p = c->pool;
        if (!p) {
            p = calloc(1, sizeof *p);
            atomic_store(&p->refs, 1);
            pthread_mutex_init(&p->trava, NULL);
            p->fd = -1;
            p->n = 14;
            p->vis_w = (uint32_t)f->width;
            p->vis_h = (uint32_t)f->height;
            p->w = (p->vis_w + 1) & ~1u;
            p->h = (p->vis_h + 31) & ~31u;          /* padded, as on the Frame */
            p->passo_y = p->passo_uv = (p->w + 255) & ~255u;
            p->desl_uv = p->passo_y * p->h;
            for (int i = 0; i < p->n; i++) {
                p->b[i] = (AHardwareBuffer){.pool = p, .i = i, .nmap = 1};
                p->b[i].m[0].n = (size_t)p->desl_uv * 3 / 2;
                p->b[i].m[0].p = calloc(1, p->b[i].m[0].n);
                p->b[i].m[0].fd = -1;
            }
            s_ff_uso = 0;
            c->pool = p;
        }
        int i = -1;
        pthread_mutex_lock(&p->trava);
        for (int k = 0; k < p->n && i < 0; k++) if (!(s_ff_uso >> k & 1)) i = k;
        if (i >= 0) s_ff_uso |= 1u << i;
        pthread_mutex_unlock(&p->trava);
        if (i >= 0) {
            uint8_t *d = p->b[i].m[0].p;
            for (int y = 0; y < f->height; y++) memcpy(d + (size_t)y * p->passo_y, f->data[0] + y * f->linesize[0], (size_t)f->width);
            for (int y = 0; y < f->height / 2; y++) {
                uint8_t *l = d + p->desl_uv + (size_t)y * p->passo_uv;
                for (int x = 0; x < f->width / 2; x++) { l[2 * x] = f->data[1][y * f->linesize[1] + x]; l[2 * x + 1] = f->data[2][y * f->linesize[2] + x]; }
            }
            *info = (AMediaCodecBufferInfo){.size = 1, .presentationTimeUs = f->pts};
            o = i;
        }
    }
    av_frame_free(&f);
    return o;
}
#endif
ssize_t AMediaCodec_dequeueOutputBuffer(AMediaCodec *c, AMediaCodecBufferInfo *info, int64_t us)
{
    const uint64_t fim = agora_us() + (uint64_t)(us > 0 ? us : 0);
    for (;;) {
#ifdef FRAME_FFMPEG
        if (c->ff) {
            const ssize_t r = ff_saida(c, info);
            if (r != AMEDIACODEC_INFO_TRY_AGAIN_LATER || agora_us() >= fim) return r;
            usleep(500);
            continue;
        }
#endif
        if (c->erro) return AMEDIA_ERROR_UNKNOWN;
        struct v4l2_event e = {0};
        while (ctl(c->fd, VIDIOC_DQEVENT, &e) == 0) {
            LOGI("video: decoder event %u, changes 0x%x%s", e.type, e.type == V4L2_EVENT_SOURCE_CHANGE ? e.u.src_change.changes : 0u, c->pool ? ", with pictures set up" : "");
            if (e.type != V4L2_EVENT_SOURCE_CHANGE || !(e.u.src_change.changes & V4L2_EVENT_SRC_CH_RESOLUTION)) continue;
            /* a second size in the same session: the app makes a new decoder */
            if (c->pool) continue;                  /* the decoder first hands over what it has, then says "last" */
            if (preparar_imagens(c) != 0) { c->erro = 1; return AMEDIA_ERROR_UNKNOWN; }
        }
        if (c->pool) {
            if (!c->avisou_formato++) return AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED;
            struct v4l2_plane pl[VIDEO_MAX_PLANES] = {0};
            struct v4l2_buffer b = {.type = CAP, .memory = V4L2_MEMORY_MMAP, .length = (uint32_t)c->pool->planos};
            b.m.planes = pl;
            if (ctl(c->fd, VIDIOC_DQBUF, &b) == 0) {
                pthread_mutex_lock(&c->pool->trava);
                c->pool->fora[b.index] = 1;
                pthread_mutex_unlock(&c->pool->trava);
                if (b.flags & V4L2_BUF_FLAG_LAST && !pl[0].bytesused) {
                    c->pool->fora[b.index] = 0;
                    if (reiniciar_imagens(c) != 0) { c->erro = 1; return AMEDIA_ERROR_UNKNOWN; }
                    continue;
                }
                if (b.flags & V4L2_BUF_FLAG_ERROR || !pl[0].bytesused) {
                    if (c->ruins++ % 30 == 0) LOGW("video: decoder gave a bad picture (flags 0x%x, %u bytes, %d so far)", b.flags, pl[0].bytesused, c->ruins);
                    devolver(c->pool, (int)b.index);
                    info->size = 0;
                    continue;
                }
                *info = (AMediaCodecBufferInfo){.size = (int32_t)pl[0].bytesused,
                                                .presentationTimeUs = (int64_t)b.timestamp.tv_sec * 1000000 + b.timestamp.tv_usec};
                return (ssize_t)b.index;
            }
            if (errno == EPIPE) {                   /* the last one was already taken */
                if (reiniciar_imagens(c) != 0) { c->erro = 1; return AMEDIA_ERROR_UNKNOWN; }
                continue;
            }
            if (errno != EAGAIN) { falha("picture"); c->erro = 1; return AMEDIA_ERROR_UNKNOWN; }
        }
        const uint64_t agora = agora_us();
        if (agora >= fim) return AMEDIACODEC_INFO_TRY_AGAIN_LATER;
        /* before the first picture the driver reports an error on every poll: then just wait a moment */
        struct pollfd p = {.fd = c->fd, .events = (short)(c->pool ? POLLIN | POLLPRI : POLLPRI)};
        const int ms = (int)((fim - agora) / 1000u);
        if (poll(&p, 1, ms < 1 ? 1 : ms > 4 ? 4 : ms) > 0 && p.revents & (POLLERR | POLLHUP)) usleep(1000);
    }
}
media_status_t AMediaCodec_releaseOutputBuffer(AMediaCodec *c, size_t i, int mostrar)
{
    if (!c->pool || i >= (size_t)c->pool->n) return AMEDIA_ERROR_UNKNOWN;
    if (mostrar && c->janela) leitor_por(c->janela, &c->pool->b[i]);
    else devolver(c->pool, (int)i);
    return AMEDIA_OK;
}
AMediaFormat *AMediaCodec_getOutputFormat(AMediaCodec *c)
{
    AMediaFormat *f = AMediaFormat_new();
    if (f && c->pool) snprintf(f->texto, sizeof f->texto, "NV12 %ux%u", c->pool->vis_w, c->pool->vis_h);
    return f;
}
media_status_t AMediaCodec_getName(AMediaCodec *c, char **n) { *n = c->nome; return AMEDIA_OK; }
void AMediaCodec_releaseName(AMediaCodec *c, char *n) { (void)c; (void)n; }
