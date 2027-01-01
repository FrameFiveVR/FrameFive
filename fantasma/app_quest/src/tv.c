/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * A Tela do PS5: a imagem da TV que a captura do PS5 ja grava (HEVC ou H.264, 1080p),
 * aberta por um segundo decodificador e mostrada numa tela grande no menu.
 * A rede e a do som (som.c, porta 9768): com a tela aberta, o pedido inclui video. */
#include "nexo.h"

#define EGL_EGLEXT_PROTOTYPES
#define GL_GLEXT_PROTOTYPES
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#ifdef NEXO_FRAME
#include <frame_gl.h>
#endif
#define TV_CACHE 32
#include <android/hardware_buffer.h>
#include <media/NdkImageReader.h>
#include <media/NdkMediaCodec.h>
#include <string.h>
#include <unistd.h>

_Atomic int g_tv_quer;            /* o menu quer a tela: o som pede video junto */
static AImageReader *s_leitor;
static ANativeWindow *s_janela;
static AMediaCodec *s_cod;
static _Atomic int s_rodando;
static _Atomic double s_ultimo_ms;
static int s_w, s_h;

static void *saida(void *x)
{
    AMediaCodec *c = x;
    while (atomic_load(&s_rodando)) {
        AMediaCodecBufferInfo info;
        const ssize_t i = AMediaCodec_dequeueOutputBuffer(c, &info, 20000);
        if (i >= 0) {
            AMediaCodec_releaseOutputBuffer(c, (size_t)i, info.size > 0);
            atomic_store(&s_ultimo_ms, agora_ms());
            if (info.size > 0) {               /* conta quadros por segundo da tela do PS5, para o log */
                static int n; static double t0, dec;
                const double t = agora_ms();
                if (!t0) t0 = t;
                dec += (double)(agora_us() - (int64_t)info.presentationTimeUs) / 1000.0;   /* da chegada a sair decodificada */
                if (++n, t - t0 >= 2000) { LOGI("tv: %.1f quadros/s (%dx%d), decodificar %.1f ms", n * 1000.0 / (t - t0), s_w, s_h, dec / n); n = 0; t0 = t; dec = 0; }
            }
        }
    }
    return NULL;
}

static void parar(void)
{
    if (!s_cod) return;
    atomic_store(&s_rodando, 0);
    usleep(50000);
    AMediaCodec_stop(s_cod);
    AMediaCodec_delete(s_cod);
    s_cod = NULL;
}

/* da rede (som.c): tipo 1 = pronto (conjuntos de parametros), 3 = um quadro */
void tv_receber(int tipo, const uint8_t *m, uint32_t n, int chave, int w, int h)
{
    if (!atomic_load(&g_tv_quer)) return;   /* so som: o "pronto" vem sem imagem */
    if (tipo == 1) {
        parar();
        if (w <= 0 || h <= 0) return;
        /* qual codec: o primeiro NAL depois do 00 00 01 */
        int hevc = 0;
        for (uint32_t i = 0; i + 4 < n; i++)
            if (m[i] == 0 && m[i + 1] == 0 && m[i + 2] == 1) { hevc = ((m[i + 3] >> 1) & 0x3f) == 32; break; }
        if (!s_leitor || w != s_w || h != s_h) {
            if (s_leitor) { AImageReader_delete(s_leitor); s_leitor = NULL; }
            if (AImageReader_newWithUsage(w, h, AIMAGE_FORMAT_PRIVATE, AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE, 10, &s_leitor) != AMEDIA_OK ||
                AImageReader_getWindow(s_leitor, &s_janela) != AMEDIA_OK) {
                LOGW("tv: leitor nao abriu");
                s_leitor = NULL;
                return;
            }
            s_w = w;
            s_h = h;
        }
        const char *mime = hevc ? "video/hevc" : "video/avc";
        AMediaCodec *c = AMediaCodec_createDecoderByType(mime);
        AMediaFormat *f = AMediaFormat_new();
        AMediaFormat_setString(f, "mime", mime);
        AMediaFormat_setInt32(f, "width", w);
        AMediaFormat_setInt32(f, "height", h);
        AMediaFormat_setInt32(f, "low-latency", 1);
        if (!c || AMediaCodec_configure(c, f, s_janela, NULL, 0) != AMEDIA_OK || AMediaCodec_start(c) != AMEDIA_OK) {
            LOGW("tv: decodificador %s nao abriu", mime);
            if (c) AMediaCodec_delete(c);
            AMediaFormat_delete(f);
            return;
        }
        AMediaFormat_delete(f);
        s_cod = c;
        atomic_store(&s_rodando, 1);
        pthread_t t;
        if (pthread_create(&t, NULL, saida, c) == 0) pthread_detach(t);
        LOGI("tv: tela do PS5 %dx%d em %s", w, h, hevc ? "HEVC" : "H.264");
        chave = 1;
        tipo = 3;   /* os conjuntos de parametros entram como configuracao */
        ssize_t i = AMediaCodec_dequeueInputBuffer(c, 20000);
        if (i >= 0) {
            size_t cap = 0;
            uint8_t *d = AMediaCodec_getInputBuffer(c, (size_t)i, &cap);
            if (d && n <= cap) {
                memcpy(d, m, n);
                AMediaCodec_queueInputBuffer(c, (size_t)i, 0, n, 0, AMEDIACODEC_BUFFER_FLAG_CODEC_CONFIG);
            } else AMediaCodec_queueInputBuffer(c, (size_t)i, 0, 0, 0, 0);
        }
        return;
    }
    if (tipo != 3 || !s_cod) return;
    (void)chave;
    const ssize_t i = AMediaCodec_dequeueInputBuffer(s_cod, 10000);
    if (i < 0) return;   /* cheio: pula, o proximo vem logo */
    size_t cap = 0;
    uint8_t *d = AMediaCodec_getInputBuffer(s_cod, (size_t)i, &cap);
    if (!d || n > cap) { AMediaCodec_queueInputBuffer(s_cod, (size_t)i, 0, 0, 0, 0); return; }
    memcpy(d, m, n);
    AMediaCodec_queueInputBuffer(s_cod, (size_t)i, 0, n, (uint64_t)(agora_us()), 0);
}

void tv_fechou(void) { parar(); }

/* -- lado do desenho: a imagem mais nova vira textura externa ------------------------- */
static PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC p_cliente;
static PFNEGLCREATEIMAGEKHRPROC p_criar;
static PFNEGLDESTROYIMAGEKHRPROC p_apagar;
static PFNGLEGLIMAGETARGETTEXTURE2DOESPROC p_alvo;
static struct { AHardwareBuffer *hb; EGLImageKHR img; } s_cache[TV_CACHE];
static int s_ncache;
static AImage *s_seg[3];
static int s_nseg;
static GLuint s_tex;
static int s_tem;
static float s_recorte[2] = {1, 1};

/* devolve a textura (GL_TEXTURE_EXTERNAL_OES) ou 0 se ainda nao ha imagem */
unsigned tv_textura(float recorte[2])
{
    if (!p_cliente) {
        p_cliente = (PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC)eglGetProcAddress("eglGetNativeClientBufferANDROID");
        p_criar = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
        p_apagar = (PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
        p_alvo = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
        glGenTextures(1, &s_tex);
        glBindTexture(GL_TEXTURE_EXTERNAL_OES, s_tex);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    AImage *im = NULL;
    if (s_leitor && AImageReader_acquireLatestImage(s_leitor, &im) == AMEDIA_OK && im) {
        AHardwareBuffer *hb = NULL;
        if (AImage_getHardwareBuffer(im, &hb) == AMEDIA_OK && hb) {
            int k = -1;
            for (int i = 0; i < s_ncache; i++) if (s_cache[i].hb == hb) k = i;
            if (k < 0) {
                if (s_ncache == TV_CACHE) {   /* troca a mais antiga */
                    p_apagar(eglGetCurrentDisplay(), s_cache[0].img);
                    AHardwareBuffer_release(s_cache[0].hb);
                    memmove(s_cache, s_cache + 1, (TV_CACHE - 1) * sizeof s_cache[0]);
                    s_ncache = TV_CACHE - 1;
                }
                const EGLint att[] = {EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE};
                EGLClientBuffer cb = p_cliente(hb);
                EGLImageKHR img = cb ? p_criar(eglGetCurrentDisplay(), EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, cb, att) : EGL_NO_IMAGE_KHR;
                if (img != EGL_NO_IMAGE_KHR) {
                    AHardwareBuffer_acquire(hb);
                    s_cache[s_ncache].hb = hb;
                    s_cache[s_ncache].img = img;
                    k = s_ncache++;
                }
            }
            if (k >= 0) {
                glBindTexture(GL_TEXTURE_EXTERNAL_OES, s_tex);
                p_alvo(GL_TEXTURE_EXTERNAL_OES, (GLeglImageOES)s_cache[k].img);
                AImageCropRect rc;
                AHardwareBuffer_Desc ds;
                AHardwareBuffer_describe(hb, &ds);
                if (AImage_getCropRect(im, &rc) == AMEDIA_OK && rc.right > 0 && ds.width && ds.height) {
                    s_recorte[0] = (float)rc.right / (float)ds.width;
                    s_recorte[1] = (float)rc.bottom / (float)ds.height;
                }
                s_tem = 1;
            }
        }
        if (s_nseg == 3) { AImage_delete(s_seg[0]); memmove(s_seg, s_seg + 1, 2 * sizeof(AImage *)); s_nseg = 2; }
        s_seg[s_nseg++] = im;
    }
    recorte[0] = s_recorte[0];
    recorte[1] = s_recorte[1];
    return s_tem && agora_ms() - atomic_load(&s_ultimo_ms) < 3000 ? s_tex : 0;
}
