/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * O chip e o porteiro de mentira, dentro do jogo falso: guarda as mesmas chamadas de modulo/chip.c e devolve a propria
 * imagem (NV12) com cara de HEVC, inteira uma vez em cada 15, para conferir.py ver se chegou no lugar. */
static struct { uint32_t w, h, passo; uint8_t *im; int espera, inteiro; unsigned n; uint32_t taxa, tipo; } v;
static void (*s_porteiro)(uint32_t, uint32_t, void *);
static int s_vaga_dada, s_chip_abertos, s_chip_quadros;
static int c_ouvir(uint32_t q, void (*f)(uint32_t, uint32_t, void *), void *u) { (void)q; (void)u; s_porteiro = f; return 0; }
static int c_calar(uint32_t q) { (void)q; s_porteiro = 0; return 0; }
static int c_mudar(uint32_t q, const char *e, uint64_t h, uint32_t p)
{
    (void)h; (void)p; static uint8_t d[256];
    memset(d, 0, sizeof d); d[0] = 1; d[4] = 1; strcpy((char *)d + 0x18, e); s_vaga_dada = !strcmp(e, "RUNNING"); s_porteiro(q, 1, d); return 0;
}
static int c_receita(void *r, void **c, void *s) { (void)s; const uint32_t *x = r; v.w = x[3], v.h = x[4]; ((uint32_t *)c[3])[5] = 14u << 20; return s_vaga_dada ? 0 : (int)0x80c78000; }
static int c_cab(void *c, uint8_t *h) { (void)c; for (int i = 0; i < 3; i++) { uint8_t *x = h + 8 + i * 0x88; memcpy(x, "\0\0\0\1", 4); x[4] = (32 + i) << 1; x[5] = 1; *(uint64_t *)(x + 0x80) = 12; } return 0; }
static int c_mem(void *c, void **m) { (void)c; ((uint64_t *)m[1])[1] = 256 << 10; ((uint64_t *)m[2])[1] = (uint64_t)v.w * v.h * 4096 / 1000; ((uint64_t *)m[3])[1] = (uint64_t)v.w * v.h * 3500 / 1000; return 0; }
static int c_criar(void *c, void **m, void **o)
{
    (void)c;
    for (int i = 1; i < 4; i++) { uint64_t *f = m[i]; memset((void *)f[2], 0x77, f[1]); }     /* usa a memoria toda que pediu */
    *o = &v; s_chip_abertos++; return 0;
}
static int c_nada(void) { return 0; }
static int c_apagar(void *x) { (void)x; s_chip_abertos--; return 0; }
static int c_por(void *x, void **i) { (void)x; const uint32_t *k = (void *)i; v.im = (void *)((uint64_t *)i[1])[2]; if (k[4] != v.w || k[6] != v.h || k[5] & 255) printf("ERRO: imagem %ux%u passo %u no chip\n", k[4], k[6], k[5]); v.passo = k[5]; v.espera = 3; return 0; }
static int c_tirar(void *x, void **s)
{
    (void)x; if (v.espera <= 0 || --v.espera) return (int)0x80c70101u;
    uint64_t *f = s[2]; uint8_t *d = (void *)f[2]; const uint64_t T = (uint64_t)v.passo * v.h * 3 / 2;
    memcpy(d, "\0\0\0\1", 4); d[4] = (v.inteiro ? 19 : 1) << 1; d[5] = 1; f[1] = 5000;
    memset(d + 6, 0x55, 4994);
    if (s_chip_quadros++ % 15 == 14 && T + 6 <= 14u << 20) { memcpy(d + 6, v.im, T); f[1] = T + 6; }
    v.inteiro = 0; return 0;
}
static int c_ler(void *x, void **p) { (void)x; uint32_t *t = p[3]; if (t) t[2] = v.taxa ? v.taxa : 20000000, t[3] = t[2] / 10 * 11, t[4] = 500000; return 0; }
static int c_gravar(void *x, void **p) { (void)x; uint32_t *t = p[3]; if (t) v.taxa = t[2]; if (p[2]) v.inteiro = 1; return 0; }
static int c_vq(const void *a, int f, void *m, size_t n) { (void)f; memset(m, 0, n); ((uint64_t *)m)[0] = (uint64_t)a; ((uint64_t *)m)[1] = (uint64_t)a + (96 << 20); ((int *)m)[6] = 0x33; ((int *)m)[7] = 0; return 0; }
