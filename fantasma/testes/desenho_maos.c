/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * Desenha no PC as maos de main.c (as mesmas funcoes) num PPM e confere a mira. */
#define main app_main
#include "../src/main.c"
#undef main
#include <stdarg.h>
#define L 900
static uint8_t im[L * L][3];
static int cursor_em = -1, pulsos, fails;
static float cu, cv;
static fan_controle ctl[2];
#define CHECK(c) do { if (!(c)) { fails++; printf("FALHOU linha %d: %s\n", __LINE__, #c); } } while (0)
static uint64_t relogio = 5000000;
uint64_t fan_host_now_us(void) { return relogio; }
void fan_host_log(const char *f, ...) { (void)f; }
void eng_boot_log(const char *f, ...) { (void)f; }
void eng_boot_log_flush(void) {}
int fan_log_aberto(void) { return 1; }
int app_import_count(void) { return 0; }
const char *app_import_null(int i) { (void)i; return 0; }
int app_vr_controller(int s, float p[3], float q[4], uint32_t *b, float st[2])
{
    memcpy(p, ctl[s].pos, 12); memcpy(q, ctl[s].quat, 16); *b = ctl[s].botoes;
    st[0] = (ctl[s].stick[0] - 128) / 127.0f; st[1] = (ctl[s].stick[1] - 128) / 127.0f;
    return ctl[s].rastreado;
}
static int fonte(int s, uint64_t t, fan_controle *o) { (void)t; *o = ctl[s]; return 1; }
void app_vr_controller_pulse(int s, float f, float d) { (void)s; (void)f; (void)d; pulsos++; }
void app_vr_to_view(const float p[3], float o[3]) { memcpy(o, p, 12); }
void eng_agc_vr_overlay_clear(void) {}
static void proj(const float v[3], float *x, float *y) { *x = L / 2 + v[0] / -v[2] * L * .55f; *y = L / 2 - v[1] / -v[2] * L * .55f; }
static void tri(const float a[2], const float b[2], const float c[2], uint32_t k)
{
    const float ar = (b[0]-a[0])*(c[1]-a[1]) - (b[1]-a[1])*(c[0]-a[0]);
    if (fabsf(ar) < 1e-6f) return;
    for (int y = 0; y < L; y++) for (int x = 0; x < L; x++) {
        const float u = ((b[0]-x)*(c[1]-y) - (b[1]-y)*(c[0]-x)) / ar, v = ((c[0]-x)*(a[1]-y) - (c[1]-y)*(a[0]-x)) / ar;
        if (u >= 0 && v >= 0 && u + v <= 1) { im[y*L+x][0] = k; im[y*L+x][1] = k >> 8; im[y*L+x][2] = k >> 16; }
    }
}
void eng_agc_vr_overlay_quad(const float p[4][3], const uint32_t c[4])
{
    float q[4][2];
    for (int i = 0; i < 4; i++) { if (p[i][2] > -0.02f) return; proj(p[i], &q[i][0], &q[i][1]); }
    tri(q[0], q[1], q[2], c[0]); tri(q[0], q[2], q[3], c[0]);
}
void eng_agc_vr_panel_cursor_ex(int id, int s, float u, float v, int p) { (void)p; if (s) cursor_em = id, cu = u, cv = v; }
void eng_agc_vr_panel_at(int a, const uint32_t *b, int c, int d, int e, int f, float g, float h, float i, float j, float k, float l, float m)
{ (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)h;(void)i;(void)j;(void)k;(void)l;(void)m; }
/* o resto so serve para main(), que aqui nao roda */
#define NADA(f) int f() { return 0; }
#pragma GCC diagnostic ignored "-Wold-style-definition"
int eng_agc_vr_tv_espelho(int b, unsigned c) { (void)b; (void)c; return 0; }
int sceUserServiceInitialize(void *p) { (void)p; return 0; }
int sceUserServiceGetLoginUserIdList(int u[4]) { (void)u; return 0; }
int sceSystemServiceHideSplashScreen(void) { return 0; }
int sceKernelSendNotificationRequest(int a, void *b, unsigned long c, int d) { (void)a; (void)b; (void)c; (void)d; return 0; }

static void mirar(int s, float x, float y, float z, const float alvo[3])
{
    const float d[3] = {alvo[0]-x, alvo[1]-y, alvo[2]-z}, r = sqrtf(d[0]*d[0]+d[1]*d[1]+d[2]*d[2]);
    const float yaw = atan2f(-d[0], -d[2]), pit = asinf(d[1]/r) - FAN_SENSE_GRAUS * 3.14159265f / 180;
    const float a[4] = {0, sinf(yaw/2), 0, cosf(yaw/2)}, b[4] = {sinf(pit/2), 0, 0, cosf(pit/2)};
    fan_qmul(a, b, ctl[s].quat);
    ctl[s].pos[0] = x; ctl[s].pos[1] = y; ctl[s].pos[2] = z;
    ctl[s].rastreado = ctl[s].conectado = 1; ctl[s].stick[0] = ctl[s].stick[1] = 128;
}
int main(void)
{
    fan_set_controles(fonte);
    const float a[3][3] = {{-0.25f, 0, -0.8f}, {0, 0.45f, -1.5f}, {0.8f, 0, -3}};
    memcpy(s_alvo, a, sizeof a);
    for (int k = 0; k < 3; k++) {          /* mira no meio de cada alvo */
        ctl[0].rastreado = 0; mirar(1, 0.15f, -0.2f, -0.35f, a[k]);
        cursor_em = -1; maos();
        CHECK(cursor_em == k && fabsf(cu - .5f) < .01f && fabsf(cv - .5f) < .01f);
        float canto[3]; memcpy(canto, a[k], 12); canto[1] += s_largura[k] * .3f;
        mirar(1, 0.15f, -0.2f, -0.35f, canto); maos(); CHECK(cv < .3f && fabsf(cu - .5f) < .05f);
        canto[1] += s_largura[k]; mirar(1, 0.15f, -0.2f, -0.35f, canto); cursor_em = -1; maos(); CHECK(cursor_em == -1);
    }
    memset(im, 40, sizeof im);
    mirar(0, -0.10f, -0.12f, -0.35f, a[0]); mirar(1, 0.12f, -0.12f, -0.35f, a[1]);
    ctl[1].botoes = FAN_BT_R2 | FAN_BT_XIS; ctl[1].gatilho = 255; ctl[1].stick[0] = 255;
    maos(); CHECK(pulsos == 1 && s_some[1] > relogio && s_acertos == 1);
    FILE *f = fopen("../build/maos.ppm", "wb");
    fprintf(f, "P6 %d %d 255\n", L, L); fwrite(im, 3, L * L, f); fclose(f);
    printf("%s: maos e mira\n", fails ? "FALHOU" : "OK");
    return fails != 0;
}
