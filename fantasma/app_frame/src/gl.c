/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026-2027 FrameFiveVR (FrameFive). Additional terms under GPL section 7: see NOTICE.md
 * FrameFive: OpenGL ES calls of the NexoVR app on desktop OpenGL (see compat/frame_gl.h). Based on NexoVR by LPZ.
 * How a V4L2 picture becomes two textures (R8 + GR88 dmabuf planes, or an upload) follows OpenLink's
 * Steam Frame client (GPL-3.0, github.com/AleStoCactus/openlink-steamframe). */
#define FRAME_GL_REAL
#include "frame_gl.h"
#include "frame_imagem.h"
#include "comum.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define UNIDADE_UV 7        /* the texture unit that always holds the colour plane of the picture in use */
#define FOURCC(a, b, c, d) ((EGLint)((uint32_t)(a) | (uint32_t)(b) << 8 | (uint32_t)(c) << 16 | (uint32_t)(d) << 24))

typedef struct { AHardwareBuffer *hb; EGLImageKHR y, uv; } imagem_t;
/* the app only knows the luma texture; its partner is kept here */
#define MAX_PAR 96
static struct { GLuint y, uv; const imagem_t *posta; int w, h; } s_par[MAX_PAR];
static GLuint s_ligada;     /* the "external" texture bound last */
static int s_sem_dmabuf;
static PFNEGLCREATEIMAGEKHRPROC p_criar;
static PFNEGLDESTROYIMAGEKHRPROC p_apagar;
static PFNGLEGLIMAGETARGETTEXTURE2DOESPROC p_alvo;

static int par(GLuint y)
{
    int livre = -1;
    for (int i = 0; i < MAX_PAR; i++) {
        if (s_par[i].y == y) return i;
        if (!s_par[i].y && livre < 0) livre = i;
    }
    if (livre < 0) return -1;
    memset(&s_par[livre], 0, sizeof s_par[livre]);
    s_par[livre].y = y;
    glGenTextures(1, &s_par[livre].uv);
    return livre;
}
static void ligar_uv(GLuint uv)
{
    GLint antes = 0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &antes);
    glActiveTexture(GL_TEXTURE0 + UNIDADE_UV);
    glBindTexture(GL_TEXTURE_2D, uv);
    glActiveTexture((GLenum)antes);
}
void frame_glBindTexture(GLenum t, GLuint tex)
{
    if (t != GL_TEXTURE_EXTERNAL_OES) { glBindTexture(t, tex); return; }
    s_ligada = tex;
    glBindTexture(GL_TEXTURE_2D, tex);
    const int i = tex ? par(tex) : -1;
    ligar_uv(i >= 0 ? s_par[i].uv : 0);
}
void frame_glTexParameteri(GLenum t, GLenum n, GLint v)
{
    if (t != GL_TEXTURE_EXTERNAL_OES) { glTexParameteri(t, n, v); return; }
    glTexParameteri(GL_TEXTURE_2D, n, v);
    GLint antes = 0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &antes);
    glActiveTexture(GL_TEXTURE0 + UNIDADE_UV);
    glTexParameteri(GL_TEXTURE_2D, n, v);
    glActiveTexture((GLenum)antes);
}
void frame_glDeleteTextures(GLsizei n, const GLuint *t)
{
    for (GLsizei k = 0; k < n; k++)
        for (int i = 0; t[k] && i < MAX_PAR; i++)
            if (s_par[i].y == t[k]) { glDeleteTextures(1, &s_par[i].uv); memset(&s_par[i], 0, sizeof s_par[i]); }
    glDeleteTextures(n, t);
}

/* a core profile has no single extension string; both of these are part of desktop OpenGL 3.3 */
const GLubyte *frame_glGetString(GLenum n)
{
    return n == GL_EXTENSIONS ? (const GLubyte *)"GL_EXT_sRGB_write_control GL_EXT_disjoint_timer_query" : glGetString(n);
}

/* BT.709, limited range: what Android assumes for HD video that does not say otherwise */
static const char CAB[] = "#version 330 core\n";
static const char CAB_EXT[] =
    "#version 330 core\n"
    "uniform sampler2D frame_uv;\n"
    "float frame_y(sampler2D l,vec2 q){return clamp((texture(l,q).r*255.-16.)/219.,0.,1.);}\n"
    "vec3 frame_cor(float y,vec2 q){vec2 c=(texture(frame_uv,q).rg*255.-128.)/224.;\n"
    "  return clamp(vec3(y+1.5748*c.y,y-.18732*c.x-.46812*c.y,y+1.8556*c.x),0.,1.);}\n"
    "vec4 frame_yuv(sampler2D l,vec2 q){return vec4(frame_cor(frame_y(l,q),q),1.);}\n"
    "#define samplerExternalOES sampler2D\n"
    "#define texture(a,b) frame_yuv(a,b)\n";
void frame_glShaderSource(GLuint s, GLsizei n, const GLchar *const *p, const GLint *len)
{
    (void)len;
    static const char ES[] = "#version 300 es\n", EXT[] = "#extension GL_OES_EGL_image_external_essl3 : require\n";
    size_t t = 1;
    for (GLsizei i = 0; i < n; i++) t += strlen(p[i]);
    char *tudo = malloc(t);
    if (!tudo) return;
    tudo[0] = 0;
    for (GLsizei i = 0; i < n; i++) strcat(tudo, p[i]);
    const char *resto = strncmp(tudo, ES, sizeof ES - 1) ? tudo : tudo + sizeof ES - 1;
    const int ext = !strncmp(resto, EXT, sizeof EXT - 1);
    const char *partes[2] = {resto == tudo ? "" : ext ? CAB_EXT : CAB, resto + (ext ? sizeof EXT - 1 : 0)};
    glShaderSource(s, 2, partes, NULL);
    free(tudo);
}
void frame_glLinkProgram(GLuint p)
{
    glLinkProgram(p);
    GLint ok = 0, antes = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    const GLint u = ok ? glGetUniformLocation(p, "frame_uv") : -1;
    if (u < 0) return;
    glGetIntegerv(GL_CURRENT_PROGRAM, &antes);
    glUseProgram(p);
    glUniform1i(u, UNIDADE_UV);
    glUseProgram((GLuint)antes);
}

/* -- the EGL functions the app looks up -- */
static EGLClientBuffer EGLAPIENTRY cliente(const struct AHardwareBuffer *b) { return (EGLClientBuffer)(uintptr_t)b; }

static EGLImageKHR plano(EGLDisplay d, const frame_plano_t *p, EGLint fourcc, uint32_t w, uint32_t h)
{
    static int modificador = -1;
    if (modificador < 0) {
        const char *x = eglQueryString(d, EGL_EXTENSIONS);
        modificador = x && strstr(x, "EGL_EXT_image_dma_buf_import_modifiers") != NULL;
    }
    EGLint a[24] = {EGL_WIDTH, (EGLint)w, EGL_HEIGHT, (EGLint)h, EGL_LINUX_DRM_FOURCC_EXT, fourcc, EGL_DMA_BUF_PLANE0_FD_EXT, p->fd,
                    EGL_DMA_BUF_PLANE0_OFFSET_EXT, (EGLint)p->offset, EGL_DMA_BUF_PLANE0_PITCH_EXT, (EGLint)p->pitch};
    int k = 12;
    if (modificador) {      /* V4L2's NV12 is linear */
        a[k++] = EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT; a[k++] = 0;
        a[k++] = EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT; a[k++] = 0;
    }
    a[k] = EGL_NONE;
    return p_criar(d, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, NULL, a);
}
static EGLImageKHR EGLAPIENTRY criar(EGLDisplay d, EGLContext c, EGLenum t, EGLClientBuffer b, const EGLint *at)
{
    (void)c; (void)t; (void)at;
    imagem_t *m = calloc(1, sizeof *m);
    if (!m) return EGL_NO_IMAGE_KHR;
    m->hb = (AHardwareBuffer *)b;
    frame_imagem_t i;
    frame_imagem(m->hb, &i);
    if (!s_sem_dmabuf && i.y.fd >= 0 && i.uv.fd >= 0) {
        m->y = plano(d, &i.y, FOURCC('R', '8', ' ', ' '), i.w, i.h);
        m->uv = m->y ? plano(d, &i.uv, FOURCC('G', 'R', '8', '8'), i.w / 2, i.h / 2) : NULL;
        if (!m->uv) {
            LOGW("video: decoded pictures cannot be shared with the GPU (EGL 0x%x); copying them", eglGetError());
            if (m->y) p_apagar(d, m->y);
            m->y = NULL;
            s_sem_dmabuf = 1;
        }
    }
    static int disse;
    if (!disse++) LOGI("video: first picture %ux%u, pitch %u, %s", i.w, i.h, i.y.pitch, m->y ? "shared with the GPU" : "copied to the GPU");
    return (EGLImageKHR)m;
}
static EGLBoolean EGLAPIENTRY apagar(EGLDisplay d, EGLImageKHR x)
{
    imagem_t *m = x;
    if (!m) return EGL_FALSE;
    for (int i = 0; i < MAX_PAR; i++) if (s_par[i].posta == m) s_par[i].posta = NULL;
    if (m->y) p_apagar(d, m->y);
    if (m->uv) p_apagar(d, m->uv);
    free(m);
    return EGL_TRUE;
}
static void subir(const frame_plano_t *p, int novo, GLint interno, GLenum fmt, int bpp, int w, int h)
{
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, (GLint)p->pitch / bpp);
    if (novo) glTexImage2D(GL_TEXTURE_2D, 0, interno, w, h, 0, fmt, GL_UNSIGNED_BYTE, p->px + p->offset);
    else glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, fmt, GL_UNSIGNED_BYTE, p->px + p->offset);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
}
/* puts the picture in the two textures of the "external" texture that is bound (on the active unit) */
static void GL_APIENTRY alvo(GLenum t, GLeglImageOES x)
{
    (void)t;
    const imagem_t *m = x;
    const int k = m && s_ligada ? par(s_ligada) : -1;
    if (k < 0) return;
    GLint antes = 0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &antes);
    if (m->y) {
        if (s_par[k].posta == m) return;
        p_alvo(GL_TEXTURE_2D, m->y);
        glActiveTexture(GL_TEXTURE0 + UNIDADE_UV);
        p_alvo(GL_TEXTURE_2D, m->uv);
    } else {
        frame_imagem_t i;
        frame_imagem(m->hb, &i);
        if (!i.y.px || !i.uv.px) return;
        const int novo = s_par[k].w != (int)i.w || s_par[k].h != (int)i.h;
        subir(&i.y, novo, GL_R8, GL_RED, 1, (int)i.w, (int)i.h);
        glActiveTexture(GL_TEXTURE0 + UNIDADE_UV);
        subir(&i.uv, novo, GL_RG8, GL_RG, 2, (int)i.w / 2, (int)i.h / 2);
        s_par[k].w = (int)i.w;
        s_par[k].h = (int)i.h;
    }
    glActiveTexture((GLenum)antes);
    s_par[k].posta = m;
}
__eglMustCastToProperFunctionPointerType frame_eglGetProcAddress(const char *n)
{
    typedef __eglMustCastToProperFunctionPointerType f;
    if (!p_criar) {
        p_criar = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
        p_apagar = (PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
        p_alvo = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
        const char *x = eglQueryString(eglGetCurrentDisplay(), EGL_EXTENSIONS);
        if (!p_criar || !p_apagar || !p_alvo || !x || !strstr(x, "EGL_EXT_image_dma_buf_import")) s_sem_dmabuf = 1;
    }
    if (!strcmp(n, "eglGetNativeClientBufferANDROID")) return (f)cliente;
    if (!strcmp(n, "eglCreateImageKHR")) return (f)criar;
    if (!strcmp(n, "eglDestroyImageKHR")) return (f)apagar;
    if (!strcmp(n, "glEGLImageTargetTexture2DOES")) return (f)alvo;
    return eglGetProcAddress(n);
}
__eglMustCastToProperFunctionPointerType frame_gl_real(const char *n) { return eglGetProcAddress(n); }
