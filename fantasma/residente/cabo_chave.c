/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * A chave com que este console se apresenta ao Quest ("permitir depuracao USB?"). Criada aqui na primeira vez: cada
 * console tem a sua, e ela nunca sai dele. RSA 2048, e = 65537, escrita do zero. */
#include "cabo.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef unsigned __int128 u128;
#define E 65537u

static int maior_igual(const uint64_t *a, const uint64_t *b, int n)
{
    for (int i = n - 1; i >= 0; i--)
        if (a[i] != b[i])
            return a[i] > b[i];
    return 1;
}
static uint64_t menos(uint64_t *a, const uint64_t *b, int n)
{
    uint64_t v = 0;
    for (int i = 0; i < n; i++) {
        const u128 t = (u128)a[i] - b[i] - v;
        a[i] = (uint64_t)t;
        v = (uint64_t)(t >> 64) & 1;
    }
    return v;
}
static uint64_t inverso(uint64_t m)                  /* -1/m mod 2^64 */
{
    uint64_t x = m;
    for (int i = 0; i < 6; i++)
        x *= 2 - m * x;
    return 0 - x;
}
/* r = a * b / 2^(64n) mod m */
static void mont(uint64_t *r, const uint64_t *a, const uint64_t *b, const uint64_t *m, uint64_t inv, int n)
{
    uint64_t t[34] = {0};
    for (int i = 0; i < n; i++) {
        u128 c = 0;
        for (int j = 0; j < n; j++) {
            c += (u128)a[i] * b[j] + t[j];
            t[j] = (uint64_t)c;
            c >>= 64;
        }
        c += t[n];
        t[n] = (uint64_t)c;
        t[n + 1] = (uint64_t)(c >> 64);
        const uint64_t q = t[0] * inv;
        c = (u128)q * m[0] + t[0];
        c >>= 64;
        for (int j = 1; j < n; j++) {
            c += (u128)q * m[j] + t[j];
            t[j - 1] = (uint64_t)c;
            c >>= 64;
        }
        c += t[n];
        t[n - 1] = (uint64_t)c;
        t[n] = t[n + 1] + (uint64_t)(c >> 64);
    }
    if (t[n] || maior_igual(t, m, n))
        menos(t, m, n);
    memcpy(r, t, (size_t)n * 8);
}
static void quadrado_r(uint64_t *rr, const uint64_t *m, int n)       /* 2^(128n) mod m */
{
    memset(rr, 0, (size_t)n * 8);
    rr[0] = 1;
    for (int i = 0; i < 128 * n; i++) {
        const uint64_t alto = rr[n - 1] >> 63;
        for (int j = n - 1; j > 0; j--)
            rr[j] = rr[j] << 1 | rr[j - 1] >> 63;
        rr[0] <<= 1;
        if (alto || maior_igual(rr, m, n))
            menos(rr, m, n);
    }
}
static void elevar(uint64_t *r, const uint64_t *a, const uint64_t *e, const uint64_t *m, const uint64_t *rr, uint64_t inv, int n)
{
    uint64_t x[32], y[32], um[32] = {1};
    mont(x, a, rr, m, inv, n);
    mont(y, um, rr, m, inv, n);
    for (int i = 64 * n - 1; i >= 0; i--) {
        mont(y, y, y, m, inv, n);
        if (e[i / 64] >> (i % 64) & 1)
            mont(y, y, x, m, inv, n);
    }
    mont(r, y, um, m, inv, n);
}
static uint32_t resto(const uint64_t *a, int n, uint32_t d)
{
    uint64_t r = 0;
    for (int i = n - 1; i >= 0; i--) {
        r = (r << 32 | a[i] >> 32) % d;
        r = (r << 32 | (a[i] & 0xffffffffu)) % d;
    }
    return (uint32_t)r;
}
static int primo(const uint64_t *p)                  /* 1024 bits, impar */
{
    for (uint32_t d = 3; d < 4000; d += 2)
        if (resto(p, 16, d) == 0)
            return 0;
    if (resto(p, 16, E) == 1)                        /* p - 1 nao pode ter o 65537 */
        return 0;
    uint64_t rr[16], um[16] = {1}, m1[16], q[16], a[16];
    const uint64_t inv = inverso(p[0]);
    quadrado_r(rr, p, 16);
    memcpy(m1, p, 128);
    m1[0]--;
    memcpy(q, m1, 128);
    int s = 0;
    while (!(q[0] & 1)) {
        for (int i = 0; i < 16; i++)
            q[i] = q[i] >> 1 | (i < 15 ? q[i + 1] << 63 : 0);
        s++;
    }
    for (int volta = 0; volta < 12; volta++) {
        arc4random_buf(a, sizeof a);
        a[15] >>= 1;
        a[0] |= 2;
        uint64_t x[16];
        elevar(x, a, q, p, rr, inv, 16);
        if (!memcmp(x, um, 128) || !memcmp(x, m1, 128))
            continue;
        int bom = 0;
        for (int i = 1; i < s && !bom; i++) {
            uint64_t y[16];
            mont(y, x, x, p, inv, 16);
            mont(x, y, rr, p, inv, 16);
            bom = !memcmp(x, m1, 128);
        }
        if (!bom)
            return 0;
    }
    return 1;
}
static void sortear(uint64_t *p)
{
    do {
        arc4random_buf(p, 128);
        p[15] |= 3ull << 62;                         /* o produto fica com 2048 bits */
        p[0] |= 1;
    } while (!primo(p));
}
static void criar(cabo_chave *k)
{
    uint64_t p[16], q[16], fi[33] = {0};
    sortear(p);
    do
        sortear(q);
    while (!memcmp(p + 8, q + 8, 64));
    memset(k->n, 0, sizeof k->n);
    for (int i = 0; i < 16; i++) {
        u128 c = 0;
        for (int j = 0; j < 16; j++) {
            c += (u128)p[i] * q[j] + k->n[i + j];
            k->n[i + j] = (uint64_t)c;
            c >>= 64;
        }
        k->n[i + 16] = (uint64_t)c;
    }
    /* fi = n - p - q + 1;  d = (k fi + 1) / e, com k = -1/fi mod e */
    uint64_t x[32] = {0};
    memcpy(fi, k->n, 256);
    memcpy(x, p, 128);
    menos(fi, x, 32);
    memcpy(x, q, 128);
    menos(fi, x, 32);
    fi[0]++;                                         /* n impar, p + q par: nao passa para o de cima */
    const uint64_t f = resto(fi, 32, E);
    uint64_t v = 1, b = f;
    for (uint32_t e = E - 2; e; e >>= 1, b = b * b % E)
        if (e & 1)
            v = v * b % E;
    const uint64_t mult = E - v;
    u128 c = 1;
    for (int i = 0; i < 33; i++) {
        c += (u128)fi[i] * mult;
        fi[i] = (uint64_t)c;
        c >>= 64;
    }
    uint64_t r = 0;
    for (int i = 32; i >= 0; i--) {
        const u128 t = (u128)r << 64 | fi[i];
        const uint64_t alto = (r << 32 | fi[i] >> 32), qa = alto / E, baixo = ((alto % E) << 32 | (fi[i] & 0xffffffffu));
        (void)t;
        if (i < 32)
            k->d[i] = qa << 32 | baixo / E;
        r = baixo % E;
    }
    memset(p, 0, sizeof p);
    memset(q, 0, sizeof q);
}
int cabo_chave_abrir(cabo_chave *k, const char *arquivo)
{
    int fd = open(arquivo, O_RDONLY), ok = 0;
    if (fd >= 0) {
        ok = read(fd, (void *)k, 512) == 512 && k->n[31] >> 63 && k->n[0] & 1;
        close(fd);
    }
    if (!ok) {
        criar(k);
        char t[256];
        snprintf(t, sizeof t, "%s.novo", arquivo);
        fd = open(t, O_CREAT | O_TRUNC | O_WRONLY, 0600);
        ok = fd >= 0 && write(fd, (const void *)k, 512) == 512;
        if (fd >= 0)
            close(fd);
        if (!ok || rename(t, arquivo) != 0)
            unlink(t);                               /* sem guardar ainda serve, mas o Quest pergunta de novo */
    }
    k->inv = inverso(k->n[0]);
    quadrado_r(k->rr, k->n, 32);
    /* confere: abrir o que foi fechado */
    uint64_t a[32] = {0x1234567}, b[32], e[32] = {E};
    elevar(b, a, k->d, k->n, k->rr, k->inv, 32);
    elevar(b, b, e, k->n, k->rr, k->inv, 32);
    return memcmp(a, b, 256) ? -1 : 0;
}
void cabo_chave_assinar(const cabo_chave *k, const uint8_t token[20], uint8_t sai[256])
{
    static const uint8_t sha1[15] = {0x30, 0x21, 0x30, 0x09, 0x06, 0x05, 0x2b, 0x0e, 0x03, 0x02, 0x1a, 0x05, 0x00, 0x04, 0x14};
    uint8_t m[256];
    memset(m, 0xff, sizeof m);
    m[0] = 0;
    m[1] = 1;
    m[220] = 0;
    memcpy(m + 221, sha1, 15);
    memcpy(m + 236, token, 20);
    uint64_t a[32], r[32];
    for (int i = 0; i < 32; i++) {
        a[i] = 0;
        for (int j = 0; j < 8; j++)
            a[i] |= (uint64_t)m[255 - i * 8 - j] << (8 * j);
    }
    elevar(r, a, k->d, k->n, k->rr, k->inv, 32);
    for (int i = 0; i < 256; i++)
        sai[255 - i] = (uint8_t)(r[i / 8] >> (8 * (i % 8)));
}
int cabo_chave_publica(const cabo_chave *k, char *sai, int cap)
{
    static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    uint8_t b[525] = {0};
    const uint32_t pal = 64, inv = (uint32_t)k->inv, e = E;
    memcpy(b, &pal, 4);
    memcpy(b + 4, &inv, 4);
    memcpy(b + 8, k->n, 256);
    memcpy(b + 264, k->rr, 256);
    memcpy(b + 520, &e, 4);
    if (cap < 700 + 10)
        return 0;
    int o = 0;
    for (int i = 0; i < 524; i += 3) {
        const uint32_t v = (uint32_t)b[i] << 16 | (uint32_t)b[i + 1] << 8 | (i + 2 < 524 ? b[i + 2] : 0);
        sai[o++] = b64[v >> 18];
        sai[o++] = b64[v >> 12 & 63];
        sai[o++] = b64[v >> 6 & 63];
        sai[o++] = i + 2 < 524 ? b64[v & 63] : '=';
    }
    memcpy(sai + o, " nexo@ps5", 10);
    return o + 10;
}
