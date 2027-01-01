/* SPDX-License-Identifier: GPL-3.0-or-later
 * FrameFive: the sound player against a network with hiccups. Counts the gaps and looks for clicks. */
#include "../app_quest/src/som.c"
#include <stdio.h>
ajustes_t g_aj; _Atomic int g_tv_quer; medidas_t g_med;
float ajuste_volume(void) { return 1; }
uint32_t rede_ip_ps5(void) { return 0; }
int rede_no_cabo(void) { return 0; }
uint64_t agora_us(void) { return 0; }
void tv_receber(int a, const uint8_t *b, uint32_t c, int d, int e, int f) { (void)a;(void)b;(void)c;(void)d;(void)e;(void)f; }
void tv_fechou(void) {}
int __system_property_get(const char *n, char *v) { (void)n; v[0] = 0; return 0; }
void diario(int p, const char *f, ...) { (void)p; (void)f; }
AAudioStream *frame_som_abrir(frame_tocar_t t, frame_erro_t e) { (void)t; (void)e; return NULL; }
int main(int argc, char **argv)
{
    const double ppm = argc > 1 ? atof(argv[1]) : 100;     /* the PS5's clock against ours */
    const int seg = 600;
    srand(5);
    double chega = 0, fase = 0;                           /* arrival of the next packet, in our samples */
    uint64_t np = 0;
    int faltas = 0, pulos = 0; float salto = 0, ant = 0; long mudo = 0; double soma = 0; long k = 0;
    for (long t = 0; t < 48000L * seg; t += 240) {
        while (chega <= (double)t) {
            float f[2048];
            for (int i = 0; i < 1024; i++) { f[2 * i] = f[2 * i + 1] = 0.5f * (float)sin(fase); fase += 6.283185307 * 440 / 48000; }
            por_na_fila(f, 1024);
            np++;
            double pausa = (rand() % 100) / 100.0 * 15;    /* ms late */
            if (rand() % 500 == 0) pausa = 60 + rand() % 50;           /* now and then: a small hiccup */
            if (np == 9000 || np == 15000) pausa = 300;   /* twice a big one */
            const double certo = (double)np * 1024 / (1 + ppm * 1e-6) + pausa * 48;
            chega = certo > chega ? certo : chega;        /* TCP: late ones come together, in order */
        }
        float o[480];
        tocar(NULL, NULL, o, 240);
        for (int i = 0; i < 240; i++) { const float d = fabsf(o[2 * i] - ant); if (d > salto) salto = d; ant = o[2 * i]; mudo += o[2 * i] == 0 && t > 48000; }
        soma += (double)(atomic_load(&s_esc) - atomic_load(&s_lei)); k++;
        faltas += atomic_exchange(&s_faltas, 0);
#ifndef VELHO
        pulos += atomic_exchange(&s_pulos, 0);
#endif
    }
    printf("clock %+.0f ppm: %d gaps, %d skips, silent %.0f ms, average kept %.0f ms, largest step %.4f (the tone itself 0.0288)\n", ppm, faltas, pulos, mudo / 48.0, soma / k / 48, (double)salto);
    return 0;
}
