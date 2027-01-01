/* SPDX-License-Identifier: GPL-3.0-or-later
 * LD_PRELOAD: a pretend Iris decoder at /dev/video-dec0, strict about the order of calls. Pictures are grey with a moving
 * bar; the V4L2 rules it checks: formats before buffers, buffers queued once, nothing written while queued. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#define W 2560
#define H 1440
#define P 2560
#define TAM (P * 1440 * 3 / 2)
#define BAD(...) do { fprintf(stderr, "V4L2-FAKE VIOLATION: " __VA_ARGS__); fputc('\n', stderr); } while (0)
static pthread_mutex_t t = PTHREAD_MUTEX_INITIALIZER;
static struct { int on, fd, evento, visto, son, con, nout, ncap, oq[32], no, od[32], nd, estado_o[32], cq[32], nc, estado_c[32], pd[32], npd; struct timeval ts[32]; int k, abertos, drena, feito, vazio; } D;
static int sessao, _;
static int nosso(int fd) { char a[64], b[64]; snprintf(a, 64, "/proc/self/fd/%d", fd); const ssize_t n = readlink(a, b, 63); if (n < 0) return 0; b[n] = 0; return strstr(b, "v4l2falso") != NULL; }
int open(const char *p, int f, ...)
{
    static int (*r)(const char *, int, ...); if (!r) r = dlsym(RTLD_NEXT, "open");
    va_list a; va_start(a, f); int m = va_arg(a, int); va_end(a);
    if (strcmp(p, "/dev/video-dec0")) return r(p, f, m);
    const int fd = memfd_create("v4l2falso", 0); if (ftruncate(fd, (off_t)16 * (4 << 20) + (off_t)32 * TAM)) return -1;
    return fd;
}
static void decodificar(void)
{
    while (D.con && D.no && D.nc && !D.drena) {
        if (D.k == 40 && !D.feito) {   /* a change in the middle: event, empty last picture, then nothing until a restart */
            const int c = D.cq[0]; memmove(D.cq, D.cq + 1, sizeof(int) * (size_t)--D.nc);
            D.feito = 1; D.drena = 1; D.evento = 1; D.pd[D.npd++] = c; D.estado_c[c] = 2; D.vazio = c + 1; return;
        }
        const int o = D.oq[0], c = D.cq[0];
        memmove(D.oq, D.oq + 1, sizeof(int) * (size_t)--D.no); memmove(D.cq, D.cq + 1, sizeof(int) * (size_t)--D.nc);
        uint8_t *m = mmap(NULL, TAM, PROT_READ | PROT_WRITE, MAP_SHARED, D.fd, (off_t)16 * (4 << 20) + (off_t)c * TAM);
        memset(m, 126, P * H); memset(m + P * H, 128, P * H / 2);
        for (int y = 100; y < H; y++) memset(m + y * P + (D.k * 40) % W, 235, 40);
        munmap(m, TAM); D.k++;
        D.ts[c] = D.ts[c + 0]; D.od[D.nd++] = o; D.estado_o[o] = 2; D.pd[D.npd++] = c; D.estado_c[c] = 2;
    }
}
static struct timeval fila_ts[32];
static int faz(int fd, unsigned long r, void *a)
{
    if (r == VIDIOC_QUERYCAP) { struct v4l2_capability *c = a; memset(c, 0, sizeof *c); strcpy((char *)c->driver, "iris_driver"); c->capabilities = V4L2_CAP_DEVICE_CAPS; c->device_caps = V4L2_CAP_VIDEO_M2M_MPLANE | V4L2_CAP_STREAMING; return 0; }
    if (r == VIDIOC_ENUM_FMT) { struct v4l2_fmtdesc *d = a; const uint32_t f[2] = {V4L2_PIX_FMT_H264, V4L2_PIX_FMT_HEVC}; if (d->index > 1) { errno = EINVAL; return -1; } d->pixelformat = f[d->index]; return 0; }
    if (r == VIDIOC_S_FMT) { struct v4l2_format *f = a; if (f->type == V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE) { if (D.on) BAD("a second session while the first is open"); memset(&D, 0, sizeof D); D.on = 1; D.fd = fd; sessao++; } return 0; }
    if (r == VIDIOC_G_FMT) { struct v4l2_format *f = a; f->fmt.pix_mp.width = W; f->fmt.pix_mp.height = H; f->fmt.pix_mp.pixelformat = V4L2_PIX_FMT_NV12; f->fmt.pix_mp.num_planes = 1; f->fmt.pix_mp.plane_fmt[0].bytesperline = P; return 0; }
    if (r == VIDIOC_S_CTRL || r == VIDIOC_SUBSCRIBE_EVENT) return 0;
    if (r == VIDIOC_G_CTRL) { ((struct v4l2_control *)a)->value = 6; return 0; }
    if (r == VIDIOC_G_SELECTION) { struct v4l2_selection *s = a; if (s->type != V4L2_BUF_TYPE_VIDEO_CAPTURE) { errno = EINVAL; return -1; } s->r = (struct v4l2_rect){0, 0, W, H}; return 0; }
    if (r == VIDIOC_REQBUFS) { struct v4l2_requestbuffers *q = a; const int o = q->type == V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE; if (!q->count) return 0; if (!o && !D.visto) BAD("picture buffers before the headers"); if (o) D.nout = (int)q->count; else D.ncap = (int)q->count; return 0; }
    if (r == VIDIOC_QUERYBUF) { struct v4l2_buffer *b = a; const int o = b->type == V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE; b->m.planes[0].length = o ? 4 << 20 : TAM; b->m.planes[0].m.mem_offset = o ? b->index * (4u << 20) : 16u * (4u << 20) + b->index * TAM; return 0; }
    if (r == VIDIOC_EXPBUF) { errno = ENOTTY; return -1; }
    if (r == VIDIOC_STREAMON) { if (*(int *)a == V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE) D.son = 1; else D.con = 1; decodificar(); return 0; }
    if (r == VIDIOC_STREAMOFF) { if (*(int *)a == V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE) { D.son = 0; D.on = 0; fprintf(stderr, "V4L2-FAKE: session %d over, %d pictures\n", sessao, D.k); } else { D.con = 0; D.drena = 0; D.nc = D.npd = 0; memset(D.estado_c, 0, sizeof D.estado_c); fprintf(stderr, "V4L2-FAKE: pictures restarted at %d\n", D.k); } return 0; }
    if (r == VIDIOC_DQEVENT) { if (!D.evento) { errno = ENOENT; return -1; } D.evento = 0; struct v4l2_event *e = a; e->type = V4L2_EVENT_SOURCE_CHANGE; e->u.src_change.changes = V4L2_EVENT_SRC_CH_RESOLUTION; return 0; }
    if (r == VIDIOC_QBUF) {
        struct v4l2_buffer *b = a; const int i = (int)b->index;
        if (b->type == V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE) {
            if (D.estado_o[i]) BAD("input %d queued twice", i);
            uint8_t *m = mmap(NULL, 4 << 20, PROT_READ, MAP_SHARED, fd, (off_t)i * (4 << 20));
            if (m[0] || m[1] || (m[2] != 1 && m[3] != 1)) BAD("input does not start with a NAL");
            if (!D.visto) { const int h = (m[4] >> 1 & 63) == 35 || (m[4] >> 1 & 63) == 32, a4 = (m[4] & 31) == 9 || (m[4] & 31) == 7; if (!h && !a4) BAD("no headers in the first input (%02x)", m[4]); D.visto = D.evento = 1; }
            munmap(m, 4 << 20);
            D.estado_o[i] = 1; fila_ts[i] = b->timestamp; D.oq[D.no++] = i;
        } else { if (D.estado_c[i] == 1 || D.estado_c[i] == 2) BAD("picture %d queued twice", i); D.estado_c[i] = 1; D.cq[D.nc++] = i; }
        const int n = D.npd, o = D.no ? D.oq[0] : 0; decodificar(); for (int k = n; k < D.npd; k++) D.ts[D.pd[k]] = fila_ts[(o + k - n) % 32];
        return 0;
    }
    if (r == VIDIOC_DQBUF) {
        struct v4l2_buffer *b = a;
        if (b->type == V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE) { if (!D.nd) { errno = EAGAIN; return -1; } b->index = (uint32_t)D.od[0]; memmove(D.od, D.od + 1, sizeof(int) * (size_t)--D.nd); D.estado_o[b->index] = 0; return 0; }
        if (!D.npd) { errno = D.drena ? EPIPE : EAGAIN; return -1; }
        b->index = (uint32_t)D.pd[0]; memmove(D.pd, D.pd + 1, sizeof(int) * (size_t)--D.npd); D.estado_c[b->index] = 3; b->timestamp = D.ts[b->index]; b->m.planes[0].bytesused = TAM; if (D.vazio == (int)b->index + 1) { D.vazio = 0; b->m.planes[0].bytesused = 0; b->flags = V4L2_BUF_FLAG_LAST; } return 0;
    }
    BAD("unknown ioctl %lx", r); errno = ENOTTY; return -1;
}
int ioctl(int fd, unsigned long r, ...)
{
    static int (*v)(int, unsigned long, ...); if (!v) v = dlsym(RTLD_NEXT, "ioctl");
    va_list a; va_start(a, r); void *x = va_arg(a, void *); va_end(a);
    if ((r >> 8 & 255) != 'V' || !nosso(fd)) return v(fd, r, x);
    pthread_mutex_lock(&t); const int k = faz(fd, r, x), e = errno; pthread_mutex_unlock(&t); errno = e; return k;
}
