/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * Um app de VR que acha que tem um PS VR2, mostrado na TV. A cabeca e uma onda
 * ate o Quest aparecer na rede; dai em diante e a do Quest. */
#include "app_vr.h"
#include "cabeca.h"
#include "eng_agc_runtime.h"
#include "eng_boot_log.h"
#include "eng_vr_sky.h"
#include "fantasma.h"

#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

int sceUserServiceInitialize(void *params);
int sceUserServiceGetLoginUserIdList(int users[4]);
int sceSystemServiceHideSplashScreen(void);
int sceKernelSendNotificationRequest(int, void *, unsigned long, int);
int eng_agc_vr_tv_espelho(int buf, unsigned codigo);
int fan_log_aberto(void);
int app_import_count(void);
const char *app_import_null(int i);

#define OLHO_PX 2048
#define DEZ_MIN (600ull * 1000000)

static void aviso(const char *texto)
{
    static struct { char pad[45]; char msg[3075]; } n;
    memset(&n, 0, sizeof n);
    snprintf(n.msg, sizeof n.msg, "%s", texto);
    sceKernelSendNotificationRequest(0, &n, sizeof n, 0);
    eng_boot_log("aviso: %s", texto);
}

static void parar(const char *motivo)
{
    aviso(motivo);
    eng_boot_log_flush();
    for (;;)
        usleep(1000 * 1000);         /* o usuario fecha pelo menu do PS5 */
}

/* Um quarto: cada lado de uma cor, com quadriculado e linhas. 0xAABBGGRR. */
static void quarto(void)
{
    static const uint8_t cor[ENG_VR_SKY_FACES][3] = {   /* r, g, b */
        [ENG_VR_SKY_PX] = {170, 60, 50},  [ENG_VR_SKY_NX] = {50, 150, 70}, [ENG_VR_SKY_PY] = {90, 120, 160},
        [ENG_VR_SKY_NY] = {70, 60, 50},   [ENG_VR_SKY_PZ] = {130, 70, 150}, [ENG_VR_SKY_NZ] = {50, 90, 180},
    };
    const int n = ENG_VR_SKY_FACE, casa = n / 8;
    const size_t bytes = (size_t)n * n * 4;
    if (!eng_agc_vr_sky_available() || !eng_agc_vr_sky_begin()) {
        eng_boot_log("quarto: sem o desenho de fundo; fica o degrade");
        return;
    }
    uint32_t *px = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (px == MAP_FAILED) {
        eng_boot_log("quarto: sem memoria");
        eng_agc_vr_sky_free();
        return;
    }
    int rc = 0;
    for (int f = 0; f < ENG_VR_SKY_FACES; f++) {
        for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++) {
                const int linha = x % casa < 6 || y % casa < 6;
                const int escuro = ((x / casa) + (y / casa)) & 1;
                uint32_t c = 0xff000000u;
                for (int k = 0; k < 3; k++)
                    c |= (uint32_t)(linha ? 230 : cor[f][k] * (escuro ? 6 : 10) / 10) << (8 * k);
                px[y * n + x] = c;
            }
        rc |= eng_agc_vr_sky_face(f, px, n, n);
    }
    munmap(px, bytes);
    if (rc == 0)
        eng_agc_vr_sky_show();
    eng_boot_log("quarto: pronto (%d)", rc);
}

/* Tres alvos parados no quarto, em distancias diferentes. Andar ou inclinar o
 * corpo muda o lugar deles; so girar a cabeca nao separa um do outro. */
static float s_alvo[3][3];           /* no espaco do rastreador */
static const float s_largura[3] = {0.22f, 0.30f, 0.80f};
static uint64_t s_some[3];           /* ate quando o alvo acertado fica escondido */

static void por_alvos(void)          /* em volta de onde a cabeca esta agora */
{
    static const float lugar[3][3] = {{-0.25f, 0.0f, -0.8f}, {0.0f, 0.45f, -1.5f}, {0.8f, 0.0f, -3.0f}};
    fan_pose p;
    fan_pose_at(0, &p);
    float g[4] = {0, p.quat[1], 0, p.quat[3]};       /* so o giro para os lados */
    const float n = sqrtf(g[1] * g[1] + g[3] * g[3]);
    if (n < 1e-3f)
        g[1] = 0, g[3] = 1;
    else
        g[1] /= n, g[3] /= n;
    for (int k = 0; k < 3; k++) {
        fan_qrot(g, lugar[k], s_alvo[k]);
        for (int i = 0; i < 3; i++)
            s_alvo[k][i] += p.pos[i];
    }
}

static void paineis(int enviar)
{
    enum { W = 512, H = 512 };
    static uint32_t px[3][W * H];
    static const uint32_t borda[3] = {0xff00d7ffu, 0xff60e060u, 0xffffffffu};   /* amarelo, verde, branco */
    if (enviar)
        for (int p = 0; p < 3; p++)
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++) {
                    const int d = (x - W / 2) * (x - W / 2) + (y - H / 2) * (y - H / 2);
                    const int b = x < 24 || y < 24 || x >= W - 24 || y >= H - 24;
                    const int alvo = (d / 6400) & 1;
                    px[p][y * W + x] = b ? borda[p] : alvo ? 0xff202020u : borda[p];
                }
    for (int p = 0; p < 3; p++) {
        float v[3];
        app_vr_to_view(s_alvo[p], v);
        const float d = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        const int ver = d > 0.15f && s_some[p] <= fan_host_now_us();
        eng_agc_vr_panel_at(p, px[p], W, H, enviar, ver, atan2f(v[0], -v[2]) * 57.29578f,
                            ver ? asinf(v[1] / d) * 57.29578f : 0.0f, ver ? d : 1.0f, s_largura[p], 1.0f, 0.0f, 0.0f);
    }
}

/* -- as maos: uma caixa por controle, com o que esta apertado, e uma mira ---- */
typedef struct { float p[3], q[4]; } lugar_t;
static uint64_t s_acertos;

static void ponto(const lugar_t *l, float x, float y, float z, float o[3])
{
    const float v[3] = {x, y, z};
    fan_qrot(l->q, v, o);
    for (int i = 0; i < 3; i++)
        o[i] += l->p[i];
}

static uint32_t escurecer(uint32_t c, int por256)
{
    uint32_t o = 0xff000000u;
    for (int k = 0; k < 24; k += 8)
        o |= ((c >> k & 255u) * (unsigned)por256 >> 8) << k;
    return o;
}

/* centro e meio tamanho, no espaco do controle */
static void caixa(const lugar_t *l, const float c[3], const float m[3], uint32_t cor)
{
    static const int luz[6] = {170, 170, 256, 110, 220, 140};
    for (int frente = 0; frente < 2; frente++)       /* as faces de tras primeiro */
        for (int f = 0; f < 6; f++) {
            const int e = f / 2, a = (e + 1) % 3, b = (e + 2) % 3;
            const float sinal = f & 1 ? -1.0f : 1.0f;
            float q[4][3], normal[3], n[3] = {0, 0, 0}, meio[3];
            for (int k = 0; k < 4; k++) {
                float v[3];
                v[e] = c[e] + sinal * m[e];
                v[a] = c[a] + (k == 1 || k == 2 ? m[a] : -m[a]);
                v[b] = c[b] + (k >= 2 ? m[b] : -m[b]);
                ponto(l, v[0], v[1], v[2], q[k]);
            }
            n[e] = sinal;
            fan_qrot(l->q, n, normal);
            for (int i = 0; i < 3; i++)
                meio[i] = (q[0][i] + q[2][i]) * 0.5f;
            const int ve = normal[0] * meio[0] + normal[1] * meio[1] + normal[2] * meio[2] < 0;
            if (ve != frente)
                continue;
            const uint32_t k = escurecer(cor, luz[f]), ks[4] = {k, k, k, k};
            eng_agc_vr_overlay_quad((const float (*)[3])q, ks);
        }
}

/* Onde a mira encontra o alvo k: distancia, ou 0. u e v de 0 a 1 no painel. */
static float mira_no_alvo(int k, const float o[3], const float d[3], float *u, float *v)
{
    float c[3];
    app_vr_to_view(s_alvo[k], c);
    const float r = sqrtf(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]), h = sqrtf(c[0] * c[0] + c[2] * c[2]);
    if (r < 0.15f || h < 0.01f)
        return 0;
    /* o painel olha para a cabeca: eixos para a direita e para cima dele */
    const float n[3] = {c[0] / r, c[1] / r, c[2] / r}, dir[3] = {-c[2] / h, 0, c[0] / h};
    const float cima[3] = {dir[1] * n[2] - dir[2] * n[1], dir[2] * n[0] - dir[0] * n[2], dir[0] * n[1] - dir[1] * n[0]};
    const float frente = d[0] * n[0] + d[1] * n[1] + d[2] * n[2];
    if (frente < 0.05f)
        return 0;
    const float t = ((c[0] - o[0]) * n[0] + (c[1] - o[1]) * n[1] + (c[2] - o[2]) * n[2]) / frente;
    float x = 0, y = 0;
    for (int i = 0; i < 3; i++) {
        const float p = o[i] + d[i] * t - c[i];
        x += p * dir[i];
        y += p * cima[i];
    }
    *u = 0.5f + x / s_largura[k];
    *v = 0.5f - y / s_largura[k];
    return t > 0 && *u >= 0 && *u <= 1 && *v >= 0 && *v <= 1 ? t : 0;
}

static void maos(void)
{
    static uint32_t antes[2];
    static int anotados;
    const uint64_t agora = fan_host_now_us();
    int cursor[3] = {0, 0, 0};
    eng_agc_vr_overlay_clear();
    for (int lado = 0; lado < 2; lado++) {
        lugar_t l;
        float q[4], st[2];
        uint32_t bt = 0;
        const int ve = app_vr_controller(lado, l.p, q, &bt, st);
        const uint32_t novos = bt & ~antes[lado];
        if (bt != antes[lado] && anotados < 400) {
            anotados++;
            eng_boot_log("controle %s: botoes %04x, analogico %.2f %.2f", lado ? "direito" : "esquerdo", bt,
                         (double)st[0], (double)st[1]);
        }
        antes[lado] = bt;
        if (!ve)
            continue;
        const float a = FAN_SENSE_GRAUS * 3.14159265f / 360.0f, sobe[4] = {sinf(a), 0, 0, cosf(a)};
        fan_qmul(q, sobe, l.q);      /* de volta do Sense para a mira */
        fan_controle c;
        fan_controle_at(lado, 0, &c);

        const float tras[3] = {0, 0, -1};
        float d[3], fim[3], alcance = 4.0f, u = 0, v = 0;
        fan_qrot(l.q, tras, d);
        int qual = -1;
        for (int k = 0; k < 3; k++) {
            float ku, kv;
            const float t = s_some[k] > agora ? 0 : mira_no_alvo(k, l.p, d, &ku, &kv);
            if (t > 0 && t < alcance)
                alcance = t, qual = k, u = ku, v = kv;
        }
        const int atirou = (novos & (FAN_BT_L2 | FAN_BT_R2)) != 0;
        if (qual >= 0) {
            cursor[qual] = 1;
            eng_agc_vr_panel_cursor_ex(qual, 1, u, v, c.gatilho > 25);
            if (atirou) {            /* acertou: vibra e o alvo some por um instante */
                s_some[qual] = agora + 600000;
                s_acertos++;
                app_vr_controller_pulse(lado, 0.8f, 0.10f);
            }
        }
        /* a mira, uma fita virada para os olhos */
        float lado_fita[3];
        for (int i = 0; i < 3; i++)
            fim[i] = l.p[i] + d[i] * alcance;
        lado_fita[0] = d[1] * l.p[2] - d[2] * l.p[1];
        lado_fita[1] = d[2] * l.p[0] - d[0] * l.p[2];
        lado_fita[2] = d[0] * l.p[1] - d[1] * l.p[0];
        const float n = sqrtf(lado_fita[0] * lado_fita[0] + lado_fita[1] * lado_fita[1] + lado_fita[2] * lado_fita[2]);
        if (n > 1e-4f) {
            float f[4][3];
            for (int i = 0; i < 3; i++) {
                const float g = lado_fita[i] / n * 0.002f;
                f[0][i] = l.p[i] + d[i] * 0.07f - g, f[1][i] = l.p[i] + d[i] * 0.07f + g;
                f[2][i] = fim[i] + g, f[3][i] = fim[i] - g;
            }
            const uint32_t k = c.gatilho > 25 ? 0xffff9030u : 0xffe0e0e0u, ks[4] = {k, k, escurecer(k, 120), escurecer(k, 120)};
            eng_agc_vr_overlay_quad((const float (*)[3])f, ks);
        }
        /* o corpo: azul a esquerda, laranja a direita; claro com o aperto; roxo com o menu */
        const uint32_t cor = bt & (FAN_BT_CREATE | FAN_BT_OPTIONS) ? 0xffff40c0u : lado ? 0xff2080f0u : 0xffe09020u;
        caixa(&l, (float[3]){0, 0, 0}, (float[3]){0.02f, 0.015f, 0.06f},
              bt & (FAN_BT_L1 | FAN_BT_R1) ? 0xfff0f0f0u : cor);
        /* o gatilho: uma barra embaixo, que cresce com a forca */
        caixa(&l, (float[3]){0, -0.025f, -0.04f}, (float[3]){0.008f, 0.010f, 0.004f + 0.026f * (float)c.gatilho / 255.0f},
              c.gatilho > 25 ? 0xff30f030u : 0xff606060u);
        /* em cima: o analogico anda, os dois botoes acendem */
        const int l3 = (bt & (FAN_BT_L3 | FAN_BT_R3)) != 0;
        caixa(&l, (float[3]){st[0] * 0.010f, l3 ? 0.018f : 0.024f, -0.035f + st[1] * 0.010f},
              (float[3]){0.007f, 0.006f, 0.007f}, l3 ? 0xff30f030u : 0xff303030u);
        caixa(&l, (float[3]){0, 0.018f, 0.010f}, (float[3]){0.006f, 0.003f, 0.006f},
              bt & (FAN_BT_TRIANGULO | FAN_BT_CIRCULO) ? 0xff30f030u : 0xff303030u);
        caixa(&l, (float[3]){0, 0.018f, 0.032f}, (float[3]){0.006f, 0.003f, 0.006f},
              bt & (FAN_BT_QUADRADO | FAN_BT_XIS) ? 0xff30f030u : 0xff303030u);
    }
    for (int k = 0; k < 3; k++)
        if (!cursor[k])
            eng_agc_vr_panel_cursor_ex(k, 0, 0, 0, 0);
}

int main(void)
{
    eng_boot_log("headset fantasma, cabeca e controles do Quest, " __DATE__ " " __TIME__);
    eng_boot_log_flush();
    int faltam = 0;
    for (int i = 0; i < app_import_count(); i++)
        if (app_import_null(i)) {
            faltam++;
            eng_boot_log("o console nao tem: %s", app_import_null(i));
        }
    eng_boot_log("funcoes do sistema: %d pedidas, %d faltando", app_import_count(), faltam);
    if (eng_agc_runtime_init(1920, 1080, 0) != 0)
        parar("Fantasma: a tela nao abriu");
    eng_agc_runtime_set_player_mode(1);     /* sem limpar a tela pela CPU a cada quadro */
    eng_agc_runtime_frame_begin();
    eng_agc_runtime_clear_black();
    eng_agc_runtime_present();
    sceSystemServiceHideSplashScreen();
    eng_boot_log_flush();

    sceUserServiceInitialize(NULL);
    int users[4] = {0};
    sceUserServiceGetLoginUserIdList(users);

    app_vr_options o;
    app_vr_get_options(&o);
    o.bits = 8;
    o.eye_px = OLHO_PX;
    o.sharpen = 0;
    app_vr_set_options(&o);
    if (app_vr_preload() != 0 || app_vr_start(NULL, users[0]) != 0)
        parar("Fantasma: a sessao VR nao abriu (veja o log)");
    quarto();
    fan_set_cabeca(cab_pose);
    fan_set_controles(cab_controle_at);
    if (cab_rede_iniciar("/data/fantasma/pc.txt") != 0)
        aviso("Fantasma: sem rede, a cabeca do Quest nao vai chegar");
    por_alvos();
    cab_estado cab = {0}, antes_cab = {0};
    aviso(fan_log_aberto() ? "Fantasma: headset falso ligado" : "Fantasma: ligado, mas sem gravar o log");

    const uint64_t inicio = fan_host_now_us();
    uint64_t relato = inicio + 5000000, sem_envio = 0;
    uint64_t tv_ok = 0, tv_erro = 0, falhas = 0;
    fan_stats antes = {0};
    int avisou = 0, enviar = 1;
    for (;;) {
        app_vr_wait_slot();
        const cab_estado era = cab;
        cab_ler(&cab);
        static uint32_t vao;                 /* o maior vao do relato */
        if (cab.maior_vao_us > vao)
            vao = cab.maior_vao_us;
        if (cab.sessao != era.sessao || cab.centralizar != era.centralizar) {
            app_vr_recenter();
            por_alvos();
            if (cab.sessao != era.sessao)
                aviso("Fantasma: Quest ligado");
        } else if (era.viva && !cab.viva) {
            aviso("Fantasma: o Quest parou de responder");
        } else if (!era.viva && cab.viva) {
            aviso("Fantasma: o Quest voltou");
        }
        if (app_vr_begin_frame() != 0) {
            falhas++;
            if (++sem_envio > 600)
                parar("Fantasma: parou de receber quadros");
            usleep(2000);
        } else {
            paineis(enviar);
            enviar = 0;
            maos();
            const int rc = eng_agc_vr_draw();
            eng_agc_runtime_present();
            fan_stats st;
            fan_get_stats(&st);
            if (rc != 0 || st.last_buffer < 0)
                falhas++;
            sem_envio = 0;
            fan_quadro q;
            fan_ultimo_quadro(&q);
            const int tv = st.last_buffer < 0 ? -9 : eng_agc_vr_tv_espelho(st.last_buffer, (unsigned)(q.quadro & 255));
            if (cab.sessao && q.imagem >= 0)
                cab_quadro(&q);
            if (tv == 0)
                tv_ok++;
            else if (tv_erro++ < 5)
                eng_boot_log("tv: erro %d", tv);
        }
        const uint64_t agora = fan_host_now_us();
        if (agora >= relato) {
            fan_stats st;
            fan_get_stats(&st);
            fan_pose p;
            fan_pose_at(agora, &p);
            const float dt = (float)(agora - relato + 5000000) / 1e6f;
            eng_boot_log("%4llu s: %llu quadros (%.1f por s), TV %llu, giro %.1f graus, fila cheia %llu, "
                         "recusas %llu, falhas %llu, erros TV %llu",
                         (unsigned long long)((agora - inicio) / 1000000), (unsigned long long)st.submitted,
                         (double)((float)(st.submitted - antes.submitted) / dt), (unsigned long long)tv_ok,
                         (double)(2.0f * atan2f(p.quat[1], p.quat[3]) * 57.29578f),
                         (unsigned long long)st.queue_full, (unsigned long long)st.errors,
                         (unsigned long long)falhas, (unsigned long long)tv_erro);
            if (cab.sessao)
                eng_boot_log("       cabeca: %.1f por s, perdidos %llu, recusados %llu, maior vao %.1f ms, "
                             "posicao %.2f %.2f %.2f m",
                             (double)((float)(cab.recebidos - (cab.sessao == antes_cab.sessao ? antes_cab.recebidos : 0)) / dt),
                             (unsigned long long)cab.perdidos, (unsigned long long)cab.recusados,
                             (double)((float)vao / 1000.0f), (double)p.pos[0], (double)p.pos[1], (double)p.pos[2]);
            if (cab.sessao)
                for (int m = 0; m < 2; m++) {
                    fan_controle c;
                    fan_controle_at(m, agora, &c);
                    eng_boot_log("       controle %s: ligado %d, rastreado %d, posicao %.2f %.2f %.2f m, acertos %llu",
                                 m ? "direito" : "esquerdo", c.conectado, c.rastreado, (double)c.pos[0],
                                 (double)c.pos[1], (double)c.pos[2], (unsigned long long)s_acertos);
                }
            antes_cab = cab;
            vao = 0;
            eng_boot_log_flush();
            antes = st;
            relato = agora + 5000000;
        }
        if (!avisou && agora - inicio >= DEZ_MIN) {
            avisou = 1;
            fan_stats st;
            fan_get_stats(&st);
            /* 60 por segundo; aceita ate 1% de perda */
            aviso(falhas == 0 && tv_erro == 0 && st.submitted >= 35640 ? "Fantasma: 10 minutos, tudo certo"
                                                                       : "Fantasma: 10 minutos, com falhas (veja o log)");
        }
    }
}
