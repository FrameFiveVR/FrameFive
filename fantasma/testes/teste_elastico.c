/* SPDX-License-Identifier: GPL-3.0-or-later
 * FrameFive: a game that starts a picture at the beat that shows the last one; pictures a second, fixed beat against one that gives. */
#include "../modulo/elastico.h"
#include <stdio.h>
#include <stdlib.h>
static double roda(int el, int de, int ate, int cada, double *bat)
{
    elastico_t x = {.prox = 16667};
    uint64_t fixo = 16667, pronto = 0, beats = 0;
    uint32_t trocas = 0, vistos = 0;
    const uint64_t fim = 60000000;
    int fazendo = 0;
    srand(3);
    for (uint64_t t = 0; t < fim; t += 100) {
        if (fazendo && t >= pronto) { trocas++; fazendo = 0; }
        int b;
        if (el) b = t % 300 == 0 && elastico_bate(&x, t, trocas, 16667);
        else if ((b = t >= fixo)) fixo += 16667;
        if (!b) continue;
        beats++;
        if (!fazendo) { vistos = trocas; fazendo = 1; pronto = t + (uint64_t)(rand() % 100 < cada ? de + rand() % (ate - de + 1) : 13000); }
    }
    *bat = (double)beats / 60;
    (void)vistos;
    return trocas / 60.0;
}
int main(void)
{
    static const int c[][3] = {{12000, 15000, 100}, {15000, 19000, 100}, {17000, 22000, 50}, {18000, 24000, 100}, {26000, 31000, 40}, {100000, 200000, 3}};
    int ruim = 0;
    for (unsigned i = 0; i < sizeof c / sizeof *c; i++) {
        double b0, b1;
        const double a = roda(0, c[i][0], c[i][1], c[i][2], &b0), e = roda(1, c[i][0], c[i][1], c[i][2], &b1);
        printf("%3d%% of the pictures %3d to %3d ms, the rest 13: fixed %.1f a second, giving %.1f (beats %.1f)\n", c[i][2], c[i][0] / 1000, c[i][1] / 1000, a, e, b1);
        ruim |= e < a - 1.0;
    }
    return ruim;
}
