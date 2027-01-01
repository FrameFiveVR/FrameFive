/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026-2027 FrameFiveVR (FrameFive). Additional terms under GPL section 7: see NOTICE.md
 * FrameFive: the menu's brush. The NexoVR app draws with Android's Canvas; here the same calls draw into memory.
 * Letters: stb_truetype with the Roboto font; pictures: stb_image. Based on NexoVR by LPZ. */
#include "nexo.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wextra"
#include <stb/stb_truetype.h>
#include <stb/stb_image.h>
#pragma GCC diagnostic pop

static uint8_t *s_px;       /* RGBA, premultiplied */
static int s_w, s_h;
static float s_k = 1;
static stbtt_fontinfo s_fonte[3];
static int s_sujo;          /* rows drawn on since the last clear */

static uint8_t *ler_arquivo(const char *nome)
{
    char c[480];
    snprintf(c, sizeof c, "%s/%s", frame_programa(), nome);
    FILE *f = fopen(c, "rb");
    if (!f) { LOGW("menu: font missing: %s", c); return NULL; }
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    rewind(f);
    uint8_t *b = n > 0 ? malloc((size_t)n) : NULL;
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); b = NULL; }
    fclose(f);
    return b;
}
int tela_iniciar(JavaVM *vm, int w, int h, float escala)
{
    (void)vm;
    static const char *nomes[3] = {"Roboto-Light.ttf", "Roboto-Regular.ttf", "Roboto-Medium.ttf"};
    s_w = (int)((float)w * escala);
    s_h = (int)((float)h * escala);
    s_k = escala;
    s_px = calloc((size_t)s_w * (size_t)s_h, 4);
    if (!s_px) return -1;
    for (int i = 0; i < 3; i++) {
        uint8_t *b = ler_arquivo(nomes[i]);
        if (!b || !stbtt_InitFont(&s_fonte[i], b, 0)) return -1;
    }
    return 0;
}
int tela_largura_px(void) { return s_w; }
int tela_altura_px(void) { return s_h; }
void tela_atividade(void *a) { (void)a; }
int tela_abrir_link(const char *u) { (void)u; return -1; }   /* the menu then says there is no browser */
void tela_limpar(void)
{
    memset(s_px, 0, (size_t)s_w * (size_t)s_sujo * 4);
    s_sujo = 0;
}

/* one point: colour not premultiplied, cob = how much of the point is covered */
static inline void ponto(int x, int y, uint32_t argb, float cob)
{
    const uint32_t a = (uint32_t)((float)(argb >> 24) * cob + 0.5f);
    if (!a) return;
    uint8_t *p = s_px + 4 * ((size_t)y * (size_t)s_w + (size_t)x);
    const uint32_t i = 255 - a;
    p[0] = (uint8_t)(((argb >> 16 & 255) * a + p[0] * i + 127) / 255);
    p[1] = (uint8_t)(((argb >> 8 & 255) * a + p[1] * i + 127) / 255);
    p[2] = (uint8_t)(((argb & 255) * a + p[2] * i + 127) / 255);
    p[3] = (uint8_t)((255 * a + p[3] * i + 127) / 255);
}
typedef struct { int x0, y0, x1, y1; } caixa_t;
static caixa_t caixa(float x0, float y0, float x1, float y1)
{
    caixa_t c = {(int)floorf(x0 - 1), (int)floorf(y0 - 1), (int)ceilf(x1 + 1), (int)ceilf(y1 + 1)};
    if (c.x0 < 0) c.x0 = 0;
    if (c.y0 < 0) c.y0 = 0;
    if (c.x1 > s_w) c.x1 = s_w;
    if (c.y1 > s_h) c.y1 = s_h;
    if (c.y1 > s_sujo) s_sujo = c.y1;
    return c;
}
static inline float cobre(float d) { return d <= -0.5f ? 1 : d >= 0.5f ? 0 : 0.5f - d; }   /* d: distance to the edge, inside < 0 */
static inline float d_ret(float px, float py, float cx, float cy, float mx, float my, float r)
{
    const float qx = fabsf(px - cx) - mx + r, qy = fabsf(py - cy) - my + r;
    if (qx > 0 && qy > 0) return sqrtf(qx * qx + qy * qy) - r;
    return (qx > qy ? qx : qy) - r;
}
static void ret(float x, float y, float w, float h, float r, float grossura, uint32_t argb)
{
    x *= s_k; y *= s_k; w *= s_k; h *= s_k; r *= s_k; grossura *= s_k;
    if (w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    const float g = grossura / 2;
    const caixa_t c = caixa(x - g, y - g, x + w + g, y + h + g);
    for (int j = c.y0; j < c.y1; j++)
        for (int i = c.x0; i < c.x1; i++) {
            float k;
            if (grossura <= 0 && r <= 0) {          /* exact cover: lines thinner than a point keep their weight */
                const float a = fminf((float)i + 1, x + w) - fmaxf((float)i, x), b = fminf((float)j + 1, y + h) - fmaxf((float)j, y);
                k = a > 0 && b > 0 ? a * b : 0;
            } else {
                const float d = d_ret((float)i + 0.5f, (float)j + 0.5f, x + w / 2, y + h / 2, w / 2, h / 2, r);
                k = cobre(grossura > 0 ? fabsf(d) - g : d);
            }
            if (k > 0) ponto(i, j, argb, k);
        }
}
void tela_retangulo(float x, float y, float w, float h, float r, uint32_t argb) { ret(x, y, w, h, r, 0, argb); }
void tela_contorno(float x, float y, float w, float h, float r, float g, uint32_t argb) { ret(x, y, w, h, r, g, argb); }
void tela_circulo(float x, float y, float r, uint32_t argb, float g)
{
    x *= s_k; y *= s_k; r *= s_k; g *= s_k / 2;
    const caixa_t c = caixa(x - r - g, y - r - g, x + r + g, y + r + g);
    for (int j = c.y0; j < c.y1; j++)
        for (int i = c.x0; i < c.x1; i++) {
            const float d = hypotf((float)i + 0.5f - x, (float)j + 0.5f - y) - r, k = cobre(g > 0 ? fabsf(d) - g : d);
            if (k > 0) ponto(i, j, argb, k);
        }
}
void tela_degrade(float x, float y, float w, float h, int em_pe, uint32_t de, uint32_t ate)
{
    x *= s_k; y *= s_k; w *= s_k; h *= s_k;
    caixa_t c = caixa(x + 1, y + 1, x + w - 1, y + h - 1);
    for (int j = c.y0; j < c.y1; j++)
        for (int i = c.x0; i < c.x1; i++) {
            float t = em_pe ? ((float)j + 0.5f - y) / h : ((float)i + 0.5f - x) / w;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            uint32_t cor = 0;
            for (int b = 0; b < 32; b += 8) cor |= (uint32_t)((float)(de >> b & 255) * (1 - t) + (float)(ate >> b & 255) * t + 0.5f) << b;
            ponto(i, j, cor, 1);
        }
}
void tela_linha(float x0, float y0, float x1, float y1, float g, uint32_t argb)   /* square, unextended ends, as Android */
{
    x0 *= s_k; y0 *= s_k; x1 *= s_k; y1 *= s_k; g *= s_k / 2;
    const float dx = x1 - x0, dy = y1 - y0, l = hypotf(dx, dy);
    if (l < 1e-3f) return;
    const caixa_t c = caixa(fminf(x0, x1) - g, fminf(y0, y1) - g, fmaxf(x0, x1) + g, fmaxf(y0, y1) + g);
    for (int j = c.y0; j < c.y1; j++)
        for (int i = c.x0; i < c.x1; i++) {
            const float px = (float)i + 0.5f - x0, py = (float)j + 0.5f - y0;
            const float ao = fabsf((px * dx + py * dy) / l - l / 2) - l / 2, lado = fabsf((px * dy - py * dx) / l) - g;
            const float k = cobre(ao) * (g < 0.5f ? fmaxf(0, 1 - fmaxf(0, lado + g)) * 2 * g : cobre(lado));
            if (k > 0) ponto(i, j, argb, k > 1 ? 1 : k);
        }
}
void tela_poligono(const float *xy, int n, uint32_t argb, float g)
{
    if (n < 2) return;
    g *= s_k / 2;
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (int i = 0; i < n; i++) {
        x0 = fminf(x0, xy[2 * i] * s_k); x1 = fmaxf(x1, xy[2 * i] * s_k);
        y0 = fminf(y0, xy[2 * i + 1] * s_k); y1 = fmaxf(y1, xy[2 * i + 1] * s_k);
    }
    const caixa_t c = caixa(x0 - g, y0 - g, x1 + g, y1 + g);
    for (int j = c.y0; j < c.y1; j++)
        for (int i = c.x0; i < c.x1; i++) {
            const float px = (float)i + 0.5f, py = (float)j + 0.5f;
            float m = 1e18f;
            int dentro = 0;
            for (int a = 0, b = n - 1; a < n; b = a++) {
                const float ax = xy[2 * a] * s_k, ay = xy[2 * a + 1] * s_k, bx = xy[2 * b] * s_k, by = xy[2 * b + 1] * s_k;
                const float ex = bx - ax, ey = by - ay, l = ex * ex + ey * ey;
                float t = l > 0 ? ((px - ax) * ex + (py - ay) * ey) / l : 0;
                t = t < 0 ? 0 : t > 1 ? 1 : t;
                const float qx = px - ax - t * ex, qy = py - ay - t * ey, d = qx * qx + qy * qy;
                if (d < m) m = d;
                if ((ay > py) != (by > py) && px < (bx - ax) * (py - ay) / (by - ay) + ax) dentro = !dentro;
            }
            m = sqrtf(m);
            const float k = cobre(g > 0 ? m - g : dentro ? -m : m);
            if (k > 0) ponto(i, j, argb, k);
        }
}

/* -- letters -- */
typedef struct { uint32_t chave; int w, h, dx, dy; uint8_t *b; } letra_t;
#define LETRAS 4096
static letra_t s_letras[LETRAS];
static int s_nletras;
static uint32_t proxima(const char **t)
{
    const uint8_t *p = (const uint8_t *)*t;
    int n = p[0] < 0x80 ? 1 : p[0] >> 5 == 6 ? 2 : p[0] >> 4 == 14 ? 3 : p[0] >> 3 == 30 ? 4 : 1;
    uint32_t c = n == 1 ? (p[0] < 0x80 ? p[0] : 0xfffd) : p[0] & (0x7fu >> n);
    for (int i = 1; i < n; i++) {
        if (p[i] >> 6 != 2) { n = i; c = 0xfffd; break; }
        c = c << 6 | (p[i] & 63u);
    }
    *t += n;
    return c;
}
static const letra_t *letra(int f, float px, int g, int sub)
{
    const uint32_t chave = (uint32_t)g << 16 | (uint32_t)f << 14 | (uint32_t)sub << 12 | ((uint32_t)(px * 8 + 0.5f) & 4095u);
    uint32_t i = chave * 2654435761u >> 20;
    for (; s_letras[i].chave; i = (i + 1) % LETRAS) if (s_letras[i].chave == chave) return &s_letras[i];
    if (s_nletras > LETRAS * 3 / 4) {       /* full: start over */
        for (int k = 0; k < LETRAS; k++) if (s_letras[k].b) stbtt_FreeBitmap(s_letras[k].b, NULL);
        memset(s_letras, 0, sizeof s_letras);
        s_nletras = 0;
        i = chave * 2654435761u >> 20;
    }
    letra_t *l = &s_letras[i];
    const float e = stbtt_ScaleForMappingEmToPixels(&s_fonte[f], px);
    l->b = stbtt_GetGlyphBitmapSubpixel(&s_fonte[f], e, e, (float)sub / 4, 0, g, &l->w, &l->h, &l->dx, &l->dy);
    l->chave = chave;
    s_nletras++;
    return l;
}
static float escrever(const char *t, float x, float y, float tam, int peso, uint32_t argb, int desenha)   /* in points; gives the width */
{
    const int f = peso < 0 ? 0 : peso > 2 ? 2 : peso;
    const float px = tam * s_k, e = stbtt_ScaleForMappingEmToPixels(&s_fonte[f], px);
    float a = 0;
    for (int antes = 0; *t;) {
        const uint32_t c = proxima(&t);
        const int g = stbtt_FindGlyphIndex(&s_fonte[f], (int)c);
        int av, lb;
        stbtt_GetGlyphHMetrics(&s_fonte[f], g, &av, &lb);
        if (antes) a += e * (float)stbtt_GetGlyphKernAdvance(&s_fonte[f], antes, g);
        if (desenha && !stbtt_IsGlyphEmpty(&s_fonte[f], g)) {
            const float gx = x + a;
            int ix = (int)floorf(gx), sub = (int)((gx - floorf(gx)) * 4 + 0.5f);
            if (sub == 4) { sub = 0; ix++; }
            const letra_t *l = letra(f, px, g, sub);
            const int iy = (int)floorf(y + 0.5f);
            const caixa_t k = caixa((float)(ix + l->dx + 1), (float)(iy + l->dy + 1), (float)(ix + l->dx + l->w - 1), (float)(iy + l->dy + l->h - 1));
            for (int j = k.y0; l->b && j < k.y1; j++)
                for (int i = k.x0; i < k.x1; i++) {
                    const int bx = i - ix - l->dx, by = j - iy - l->dy;
                    if (bx < 0 || by < 0 || bx >= l->w || by >= l->h) continue;
                    const uint8_t v = l->b[by * l->w + bx];
                    if (v) ponto(i, j, argb, (float)v / 255.0f);
                }
        }
        a += e * (float)av;
        antes = g;
    }
    return a;
}
float tela_medir(const char *t, float tam, int peso) { return t ? escrever(t, 0, 0, tam, peso, 0, 0) / s_k : 0; }
float tela_texto(const char *t, float x, float y, float tam, int peso, uint32_t argb, int al)
{
    if (!t || !*t) return 0;
    const float w = tela_medir(t, tam, peso), x0 = al == 1 ? x - w / 2 : al == 2 ? x - w : x;
    escrever(t, x0 * s_k, y * s_k, tam, peso, argb, 1);
    return w;
}

/* -- pictures: each keeps smaller copies, so a cover shown small stays smooth -- */
#define NIVEIS 8
typedef struct { int n, w[NIVEIS], h[NIVEIS]; uint8_t *px[NIVEIS]; } figura_t;   /* RGBA, premultiplied */
static uint8_t *metade(const uint8_t *p, int w, int h, int *nw, int *nh)
{
    *nw = w > 1 ? w / 2 : 1;
    *nh = h > 1 ? h / 2 : 1;
    uint8_t *o = malloc((size_t)*nw * (size_t)*nh * 4);
    for (int y = 0; o && y < *nh; y++)
        for (int x = 0; x < *nw; x++) {
            const int x1 = 2 * x + 1 < w ? 2 * x + 1 : w - 1, y1 = 2 * y + 1 < h ? 2 * y + 1 : h - 1;
            for (int c = 0; c < 4; c++)
                o[4 * (y * *nw + x) + c] = (uint8_t)((p[4 * (2 * y * w + 2 * x) + c] + p[4 * (2 * y * w + x1) + c] + p[4 * (y1 * w + 2 * x) + c] + p[4 * (y1 * w + x1) + c] + 2) / 4);
        }
    return o;
}
static void *abrir(const uint8_t *png, size_t n, int max)
{
    if (!png || n < 32 || n > 1u << 30) return NULL;
    int w, h, c;
    uint8_t *p = NULL;
    if (stbi_info_from_memory(png, (int)n, &w, &h, &c) && w > 0 && h > 0 && w <= 8192 && h <= 8192) p = stbi_load_from_memory(png, (int)n, &w, &h, &c, 4);
    if (!p) return NULL;
    for (size_t i = 0; i < (size_t)w * (size_t)h; i++)
        for (int k = 0; k < 3; k++) p[4 * i + (size_t)k] = (uint8_t)((p[4 * i + (size_t)k] * p[4 * i + 3] + 127) / 255);
    while (max > 0 && (w > max || h > max)) {
        int nw, nh;
        uint8_t *m = metade(p, w, h, &nw, &nh);
        free(p);
        if (!(p = m)) return NULL;
        w = nw;
        h = nh;
    }
    figura_t *f = calloc(1, sizeof *f);
    if (!f) { free(p); return NULL; }
    f->px[0] = p; f->w[0] = w; f->h[0] = h; f->n = 1;
    while (f->n < NIVEIS && (f->w[f->n - 1] > 32 && f->h[f->n - 1] > 32)) {
        const int i = f->n;
        if (!(f->px[i] = metade(f->px[i - 1], f->w[i - 1], f->h[i - 1], &f->w[i], &f->h[i]))) break;
        f->n++;
    }
    return f;
}
void *tela_abrir_png(const uint8_t *png, size_t n) { return abrir(png, n, 0); }
void *tela_abrir_png_fora(const uint8_t *png, size_t n, int max) { return abrir(png, n, max); }
void tela_soltar_fora(void *img)
{
    figura_t *f = img;
    if (!f) return;
    for (int i = 0; i < f->n; i++) free(f->px[i]);
    free(f);
}
/* d: where the picture goes; c: the rounded window it is seen through (in points) */
static void figura(const figura_t *f, const float d[4], const float c[4], float r, int opaco)
{
    int n = 0;
    while (n + 1 < f->n && (float)f->w[n + 1] >= d[2] && (float)f->h[n + 1] >= d[3]) n++;
    const int w = f->w[n], h = f->h[n];
    const uint8_t *p = f->px[n];
    const float al = (float)(opaco < 0 ? 0 : opaco > 255 ? 255 : opaco) / 255.0f, ex = (float)w / d[2], ey = (float)h / d[3];
    const caixa_t b = caixa(c[0], c[1], c[0] + c[2], c[1] + c[3]);
    for (int j = b.y0; j < b.y1; j++)
        for (int i = b.x0; i < b.x1; i++) {
            const float k = al * cobre(d_ret((float)i + 0.5f, (float)j + 0.5f, c[0] + c[2] / 2, c[1] + c[3] / 2, c[2] / 2, c[3] / 2, r));
            if (k <= 0) continue;
            float u = ((float)i + 0.5f - d[0]) * ex - 0.5f, v = ((float)j + 0.5f - d[1]) * ey - 0.5f;
            u = u < 0 ? 0 : u > (float)(w - 1) ? (float)(w - 1) : u;
            v = v < 0 ? 0 : v > (float)(h - 1) ? (float)(h - 1) : v;
            const int x0 = (int)u, y0 = (int)v, x1 = x0 + 1 < w ? x0 + 1 : x0, y1 = y0 + 1 < h ? y0 + 1 : y0;
            const float fu = u - (float)x0, fv = v - (float)y0;
            const uint8_t *a = p + 4 * (y0 * w + x0), *q = p + 4 * (y0 * w + x1), *e = p + 4 * (y1 * w + x0), *g = p + 4 * (y1 * w + x1);
            float o[4];
            for (int m = 0; m < 4; m++) o[m] = k * (((float)a[m] * (1 - fu) + (float)q[m] * fu) * (1 - fv) + ((float)e[m] * (1 - fu) + (float)g[m] * fu) * fv);
            uint8_t *t = s_px + 4 * ((size_t)j * (size_t)s_w + (size_t)i);
            const float resto = 1 - o[3] / 255.0f;
            for (int m = 0; m < 4; m++) { const float s = o[m] + (float)t[m] * resto + 0.5f; t[m] = s > 255 ? 255 : (uint8_t)s; }
        }
}
void tela_imagem(void *img, float x, float y, float w, float h, float r, int opaco)
{
    const float d[4] = {x * s_k, y * s_k, w * s_k, h * s_k};
    if (img && w > 0 && h > 0) figura(img, d, d, r * s_k, opaco);
}
void tela_imagem_cobrir(void *img, float x, float y, float w, float h, float r, int opaco)
{
    const figura_t *f = img;
    if (!f || w <= 0 || h <= 0) return;
    const float iw = (float)f->w[0], ih = (float)f->h[0], e = w / iw > h / ih ? w / iw : h / ih, dw = iw * e, dh = ih * e;
    const float d[4] = {(x + (w - dw) / 2) * s_k, (y + (h - dh) / 2) * s_k, dw * s_k, dh * s_k}, c[4] = {x * s_k, y * s_k, w * s_k, h * s_k};
    figura(f, d, c, r * s_k, opaco);
}
void tela_enviar(unsigned tex) { tela_subir_textura(tex, s_px, s_w, s_h); }
void tela_enviar_parte(unsigned tex, float w, float h) { tela_subir_parte(tex, s_px, s_w, (int)(w * s_k), (int)(h * s_k)); }
