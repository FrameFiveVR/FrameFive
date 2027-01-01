/* SPDX-License-Identifier: GPL-3.0-or-later
 * sceHmd2ReprojectionSetParamWithBuffer: o jogo nunca registra as imagens do headset
 * (sceVideoOutRegisterBuffers2); cada camada ja traz as fichas de textura (T#). HITMAN World of Assassination
 * (eboot 01.038, 0x10cba90..0x10cc485) entrega tudo assim. Aqui a camada vira o que o resto do modulo ja conhece:
 * uma camada do SetParam (0x148 bytes) e uma imagem registrada (0x130 bytes).
 *
 * Camada com imagem, 0x1d8 bytes:
 *  0x10 (um olho cada): +0x08 T# esq, +0x28 T# dir, +0x48 S#, +0x58 curvas esq, +0xb8 curvas dir, e de +0x118 a +0x198
 *       o mesmo que o SetParam tem de +0x18 a +0x98; +0x198 prioridade, +0x1a0 ha curvas, +0x1a1 sem pose
 *  0x11 (painel): +0x08 T#, +0xa8 recorte l a x y, +0xb8 transparencia, +0xbc largura altura x y z giro
 *  0x12 (tela plana): +0x08 T#, +0x38 l a x y: igual ao que fantasma.c ja le */
#pragma once
#include <stdint.h>
#include <string.h>
#define CI_PASSO 0x1d8
#define CI_MAX 4
typedef struct {
    uint8_t cam[CI_MAX][0x148];
    uint32_t reg[CI_MAX][0x130 / 4];
    int n;
} ci_quadro;

static inline uint32_t ci_u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static inline void ci_ficha(uint32_t *o, const uint8_t *t)
{
    /* A ficha vai como veio. O HITMAN poe os dois olhos em duas fatias da mesma textura (tipo 13, 2D em fatias; a do olho
     * em BASE_ARRAY). Passada para o tipo 9 (2D), a GPU esquece a fatia e le sempre a primeira: os dois olhos recebiam a
     * imagem do esquerdo, e o mundo parecia enorme a 70 cm do rosto (medido). */
    memcpy(o, t, 32);
}
static inline void ci_tamanho(const uint32_t *t, uint32_t *l, uint32_t *a)
{
    *l = ((t[1] >> 30) | (t[2] & 0xfffu) << 2) + 1;
    *a = ((t[2] >> 14) & 0x3fffu) + 1;
}
/* Devolve quantas camadas ficaram; 0 = nada que saibamos desenhar. */
static inline int ci_traduzir(const uint8_t *b, int n, ci_quadro *o)
{
    memset(o, 0, sizeof *o);
    if (!b || n < 1)
        return 0;
    int serve = 0;
    for (int j = 0; j < n && j < CI_MAX; j++, b += CI_PASSO) {
        uint8_t *s = o->cam[j];
        uint32_t *r = o->reg[j];
        const uint32_t tipo = b[0], num = (uint32_t)j;
        uint32_t tam[4];
        o->n = j + 1;
        ci_ficha(r + 1, b + 0x08);
        ci_ficha(r + 9, b + 0x08);
        r[0] = tipo;
        if (tipo == 0x12) {
            memcpy(s, b, 0x148);
            r[0] = 0x10;             /* esp_registrar so guarda imagem com camada de mundo; q.plana poe a ficha certa */
            serve = 1;
        } else if (tipo == 0x10) {
            ci_ficha(r + 9, b + 0x28);
            r[17] = b[0x1a0] ? 1 : 0;
            memcpy(r + 18, b + 0x58, 0xc0);
            ci_tamanho(r + 1, &tam[0], &tam[1]);
            ci_tamanho(r + 9, &tam[2], &tam[3]);
            memcpy(s + 0x08, tam, 16);
            memcpy(s + 0x18, b + 0x118, 0x80);
            memcpy(s + 0x98, b + 0x198, 4);
            s[0x9c] = b[0x1a1];
            serve = 1;
        } else if (tipo == 0x11) {
            ci_tamanho(r + 1, &tam[0], &tam[1]);
            memcpy(s + 0x08, tam, 8);
            memcpy(s + 0x20, b + 0xa8, 16);
            memcpy(s + 0x30, b + 0xb8, 4);
            memcpy(s + 0x34, b + 0xbc, 36);
        }
        memcpy(s, &tipo, 4);
        memcpy(s + 4, &num, 4);
    }
    return serve ? o->n : 0;
}
/* O jogo marcou "sem pose" (camada presa ao rosto) ou nao preencheu o giro. */
static inline int ci_sem_pose(const uint8_t *s)
{
    float q[4];
    memcpy(q, s + 0x74, 16);
    const float m = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
    return s[0] == 0x10 && (s[0x9c] || !(m > 0.5f && m < 1.5f));
}
