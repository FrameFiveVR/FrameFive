/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
 * Os dois olhos ja montados pelo compositor do Ghost VR (2_10_10_10, valores de tela) viram a imagem que o app do Quest
 * espera: a faixa do codigo em cima e os olhos lado a lado, em YUV 4:2:0 linear, pronta para o codificador.
 * A mesma conta de modulo/espelho.ll. Placa do PS4 (gfx701); nos testes o mesmo codigo roda no PC. */
#include "medidas.h"
typedef float f4 __attribute__((ext_vector_type(4)));
typedef int i4 __attribute__((ext_vector_type(4)));
typedef int i8v __attribute__((ext_vector_type(8)));
struct yk {
    i8v olho[2];                     /* T# de cada olho */
    i4 saida;                        /* V# da memoria de saida, em bytes */
    unsigned casas, larg, alt, faixa;   /* a imagem: 2688x1536, ou o tamanho do chip de video */
};
#ifdef __AMDGPU__
#define KK __attribute__((address_space(4)))
f4 ler_img(int dmask, int x, int y, i8v t, int te, int cp) __asm("llvm.amdgcn.image.load.2d.v4f32.i32");
void por_byte(unsigned char v, i4 r, int desl, int s, int aux) __asm("llvm.amdgcn.raw.buffer.store.i8");
#define LER(t, x, y) ler_img(7, x, y, t, 0, 0)
#define POR(v, k, onde) por_byte((unsigned char)(v), (k)->saida, onde, 0, 0)
#else
#define KK
f4 pc_ler(i8v t, int x, int y);
void pc_por(unsigned v, int onde);
#define LER(t, x, y) pc_ler(t, x, y)
#define POR(v, k, onde) pc_por(v, onde)
#endif

static inline __attribute__((always_inline)) int oito(float v)
{
    v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
    return (int)(v * 255.0f + 0.5f);
}
/* imagem maior que os olhos montados: a media dos quatro pontos vizinhos */
static inline __attribute__((always_inline)) int preso(int v, int fim) { return v < 0 ? 0 : v > fim ? fim : v; }
static inline __attribute__((always_inline)) f4 olhar(const KK struct yk *k, int e, int x, int y, int ew, int eh)
{
    const float px = ((float)x + 0.5f) * (float)NX_OLHO_L / (float)ew - 0.5f, py = ((float)y + 0.5f) * (float)NX_OLHO_A / (float)eh - 0.5f;
    const int a = (int)(px + 1.0f) - 1, b = (int)(py + 1.0f) - 1;      /* para baixo, tambem em -0,5 */
    const float fx = px - (float)a, fy = py - (float)b;
    const int x0 = preso(a, NX_OLHO_L - 1), x1 = preso(a + 1, NX_OLHO_L - 1), y0 = preso(b, NX_OLHO_A - 1), y1 = preso(b + 1, NX_OLHO_A - 1);
    const i8v t = e ? k->olho[1] : k->olho[0];
    return (LER(t, x0, y0) * (1.0f - fx) + LER(t, x1, y0) * fx) * (1.0f - fy) + (LER(t, x0, y1) * (1.0f - fx) + LER(t, x1, y1) * fx) * fy;
}
static inline __attribute__((always_inline)) void ponto(const KK struct yk *k, int x, int y)
{
    const int L = (int)k->larg, A = (int)k->alt, F = (int)k->faixa;
    if (x >= L || y >= A)
        return;
    int r, g, b;
    if (y < F) {
        const unsigned casa = (unsigned)(((float)x + 0.5f) * 36.0f / (float)L);
        r = g = b = casa < 12u && (k->casas >> casa & 1u) ? 255 : 0;
    } else {
        const int ew = L >> 1, dir = x >= ew, ex = dir ? x - ew : x, ey = y - F;
        f4 c;
        if (L == NX_LARG && A == NX_ALT)
            c = dir ? LER(k->olho[1], ex, ey) : LER(k->olho[0], ex, ey);
        else
            c = olhar(k, dir, ex, ey, ew, A - F);
        r = oito(c.x), g = oito(c.y), b = oito(c.z);
    }
    POR(((66 * r + 129 * g + 25 * b + 128) >> 8) + 16, k, y * L + x);
    if ((x | y) & 1)
        return;
    const int c = (y >> 1) * (L >> 1) + (x >> 1);
    POR(((112 * b - 38 * r - 74 * g + 128) >> 8) + 128, k, L * A + c);
    POR(((112 * r - 94 * g - 18 * b + 128) >> 8) + 128, k, L * A + ((L * A) >> 2) + c);
}
#ifdef __AMDGPU__
__attribute__((always_inline)) void entrada(const KK struct yk *k, int gx, int gy, int tx, int ty) { ponto(k, gx * 8 + tx, gy * 8 + ty); }
#else
void pc_ponto(const struct yk *k, int x, int y) { ponto(k, x, y); }
#endif
