/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR) and the authors credited below and in CREDITS.md. Additional terms: see NOTICE.md
 * Roda no PC, com relogio simulado: 10 minutos de sessao do jeito que o
 * app_vr.c do PS5VR usa o headset. */
#include "../src/fantasma.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static uint64_t now = 5000000;
static int logs, fails;
uint64_t fan_host_now_us(void) { return now; }
void fan_host_log(const char *f, ...) { logs++; (void)f; }
#define CHECK(c) do { if (!(c)) { fails++; printf("FALHOU linha %d: %s\n", __LINE__, #c); } } while (0)

static float qlen(const float *q) { return sqrtf(q[0]*q[0] + q[1]*q[1] + q[2]*q[2] + q[3]*q[3]); }

int main(void)
{
    uint8_t info[64 + 8], res[0x400], gp[0x20] = {0};
    memset(info, 0xAA, sizeof info);
    CHECK(fan_sceHmd2GetDeviceInformation(info) == 0);
    CHECK(info[20] == 1 && info[21] == 63 && info[28] == 0xAA);   /* nao passa dos 28 bytes */
    CHECK(*(float *)(info + 24) == 2.0f);   /* distancia da imagem: com 0 a area nitida do NMS vai para o canto */
    CHECK(!*(uint32_t *)info && *(uint32_t *)(info + 8) && *(uint32_t *)(info + 12));   /* o que o NMS exige */
    float fov[16] = {0};
    CHECK(fan_sceHmd2GetFieldOfViewWithoutHandle(fov) == 0 && fov[0] > 1 && fov[1] > 1 && fov[2] > 0 && fov[3] > 0);   /* o do Quest 2 com folga */
    const int hmd = fan_sceHmd2Open(1, 0, 0, NULL);
    CHECK(hmd > 0);
    CHECK(fan_sceVrTracker2RegisterDevice(0, hmd) == 0);
    CHECK(fan_sceVrTracker2RegisterDevice(1, 5) != 0);
    CHECK(fan_sceHmd2ReprojectionEnableVrMode(0x2000f) == 0);
    const int vh = fan_sceVideoOutOpen(0xff, 32, 0, NULL);
    CHECK(vh > 0 && fan_sceVideoOutOpen(0xff, 0, 0, NULL) < 0);
    void *bufs[12] = {0};
    CHECK(fan_sceVideoOutRegisterBuffers2(vh, 0, 0, bufs, 3, NULL, 0x10, NULL) == 0);
    CHECK(fan_sceHmd2ReprojectionSetRenderConfig(1, 0, 0) == 0);
    CHECK(fan_sceHmd2ReprojectionSetRenderConfig(0, 0, 0) != 0);

    /* 10 minutos no ritmo do app (intervalos de 16667 us com tremida) */
    uint64_t last_t = 0, next = now;
    float ymin = 9, ymax = -9, prev_pos[3] = {0};
    int full = 0;
    for (uint64_t f = 1; f <= 36000; f++) {
        if (now < next) now = next;
        now += (f * 7919) % 3000;                   /* atraso do desenho */
        next = next + 16667 > now ? next + 16667 : now + 16667;
        int rc = fan_sceHmd2ReprojectionBeginFrame(f), tries = 0;
        while (rc == FAN_QUEUE_FULL && tries++ < 40) { now += 1000; full++; rc = fan_sceHmd2ReprojectionBeginFrame(f); }
        CHECK(rc == 0);
        uint64_t t = 0;
        CHECK(fan_sceHmd2ReprojectionGetPredictedDisplayTime(f, &t) == 0);
        CHECK(t > now && t > last_t && t - now < 60000);
        *(uint32_t *)gp = 0x20; *(int32_t *)(gp + 4) = hmd; *(uint64_t *)(gp + 0x10) = t;
        memset(res, 0xAA, sizeof res);
        CHECK(fan_sceVrTracker2GetResult(gp, res) == 0);
        const float *r = (const float *)res;
        CHECK(*(uint32_t *)(res + 4) == 1 && res[0x100] == 0xAA);
        {   /* pedido de 0x30 (Horizon): a resposta inteira, sem lixo no fim e sem passar de 0x1a8 */
            uint8_t g3[0x30] = {0}, r3[0x200];
            memcpy(g3, gp, 0x20);
            *(uint32_t *)g3 = 0x30;
            memset(r3, 0xAA, sizeof r3);
            CHECK(fan_sceVrTracker2GetResult(g3, r3) == 0);
            CHECK(!memcmp(r3 + 0x120, r3 + 0x60, 12) && !memcmp(r3 + 0x130, r3 + 0x70, 16));
            CHECK(!memcmp(r3 + 0x160, r3 + 0x60, 12) && !memcmp(r3 + 0x170, r3 + 0x70, 16));
            CHECK(r3[0x1a7] == 0 && r3[0x1a8] == 0xAA);
        }
        CHECK(*(int32_t *)res == hmd && *(uint32_t *)(res + 0x0c) == 1 && *(uint32_t *)(res + 0x18) == 1 && *(uint64_t *)(res + 0x10) == t);
        CHECK(fabsf(qlen(r + 0x70/4) - 1) < 1e-3f && fabsf(qlen(r + 0xb0/4) - 1) < 1e-3f && fabsf(qlen(r + 0xf0/4) - 1) < 1e-3f);
        const float dx = r[0xe0/4] - r[0xa0/4], dy = r[0xe4/4] - r[0xa4/4], dz = r[0xe8/4] - r[0xa8/4];
        CHECK(fabsf(sqrtf(dx*dx + dy*dy + dz*dz) - 0.063f) < 1e-4f && dx > 0);
        if (f > 1) {                                /* sem saltos, e a velocidade bate com o movimento */
            const float dt = (float)(t - last_t) / 1e6f;
            CHECK(fabsf((r[0x60/4] - prev_pos[0]) / dt - r[0x80/4]) < 0.005f);
        }
        memcpy(prev_pos, r + 0x60/4, 12);
        const float yaw = 2 * atan2f(r[0x74/4], r[0x7c/4]) * 57.29578f;
        if (yaw < ymin) ymin = yaw;
        if (yaw > ymax) ymax = yaw;
        last_t = t;
        uint8_t camada[0x148] = {0};
        struct { void *c; int32_t n, p; void *e; } param = {camada, 1, 0, NULL};
        const float tg = 4.5f;
        memcpy(camada + 0x64, &tg, 4);
        memcpy(camada + 0x68, res + 0x60, 12);
        memcpy(camada + 0x74, res + 0x70, 16);
        CHECK(fan_sceHmd2ReprojectionSetParam(f % 3, f, &param, NULL) == 0);
        CHECK(fan_sceVideoOutSubmitFlip(vh, f % 3, 2, (int64_t)f) == 0);
        fan_quadro q;
        fan_ultimo_quadro(&q);
        CHECK(q.quadro == f && q.imagem == (int)(f % 3) && !memcmp(q.quat, res + 0x70, 16) && !memcmp(q.pos, res + 0x60, 12) && q.tan[1][3] == 4.5f);
    }
    CHECK(ymin < -18 && ymin > -22 && ymax > 18 && ymax < 22);
    fan_stats st;
    fan_get_stats(&st);
    CHECK(st.submitted == 36000 && st.begun == 36000 && st.last_buffer == 0);

    /* sem esperar, a fila enche em 3 e esvazia com o tempo */
    now += 1000000;
    uint64_t f = 40000;
    int n = 0;
    while (fan_sceHmd2ReprojectionBeginFrame(f) == 0) { f++; n++; if (n > 10) break; }
    CHECK(n == 3);
    now += 17000;
    CHECK(fan_sceHmd2ReprojectionBeginFrame(f) == 0);
    /* erros: quadro desconhecido, imagem fora, parametro errado */
    uint64_t t;
    CHECK(fan_sceHmd2ReprojectionGetPredictedDisplayTime(99999, &t) != 0);
    CHECK(fan_sceVideoOutSubmitFlip(vh, 3, 2, 1) != 0);
    gp[0] = 0x18;
    CHECK(fan_sceVrTracker2GetResult(gp, res) != 0);
    CHECK(fan_sceHmd2ReprojectionDisableVrMode() == 0 && fan_sceVideoOutClose(vh) == 0);
    fan_get_stats(&st);
    CHECK(st.last_buffer == -1 && !st.vo_open);
    {   /* a janela "ligue o PS VR2": abre e ja termina com tudo certo */
        int32_t r = 9;
        CHECK(fan_sceVrSetupDialogOpen(&r) == (int)0x8A7C0001 && fan_sceVrSetupDialogGetStatus() == 0);
        CHECK(fan_sceVrSetupDialogTerminate() == (int)0x8A7C0001);
        CHECK(fan_sceVrSetupDialogInitialize() == 0 && fan_sceVrSetupDialogInitialize() == (int)0x8A7C0002);
        CHECK(fan_sceVrSetupDialogUpdateStatus() == 1 && fan_sceVrSetupDialogOpen(NULL) == (int)0x8A7C0003);
        CHECK(fan_sceVrSetupDialogGetResult(&r) == (int)0x8A7C0005 && r == 1);
        for (int k = 0; k < 2; k++) {
            CHECK(fan_sceVrSetupDialogOpen(&r) == 0 && fan_sceVrSetupDialogUpdateStatus() == 3);
            CHECK(fan_sceVrSetupDialogGetResult(&r) == 0 && r == 0);
        }
        CHECK(fan_sceVrSetupDialogClose() == 0 && fan_sceVrSetupDialogTerminate() == 0 && fan_sceVrSetupDialogGetStatus() == 0);
        uint8_t es[0x70];
        memset(es, 0xaa, sizeof es);
        CHECK(fan_sceHmd2ReprojectionGetStatus(es) == 0 && es[0] == 0 && es[0x67] == 0 && es[0x68] == 0xaa);
        CHECK(fan_sceHmd2ReprojectionGetStatus(NULL) != 0 && fan_sceHmd2ReprojectionQuerySeeThroughBufferSizeAlign().size == 0x1106000);
    }
    {   /* Resident Evil 4: SetParam e o flip levam o instante previsto, e nao o numero do quadro */
        static uint8_t cam[0x148];
        const struct { const void *c; int32_t n; } pr = {cam, 1};
        const uint64_t base = 898;
        CHECK(fan_sceVideoOutOpen(0, 32, 0, NULL) == vh);
        void *imgs[12] = {0};
        CHECK(fan_sceVideoOutRegisterBuffers2(vh, 0, 0, imgs, 3, NULL, 0, NULL) == 0);
        cam[0] = 0x10;
        for (uint64_t f = base; f < base + 40; f++) {
            uint64_t p = 0;
            fan_quadro u;
            now += FAN_FRAME_US;
            CHECK(fan_sceHmd2ReprojectionBeginFrame(f) == 0 && fan_sceHmd2ReprojectionGetPredictedDisplayTime(f, &p) == 0 && p);
            CHECK(fan_sceHmd2ReprojectionSetParam((uint32_t)(f % 3), p, &pr, NULL) == 0);
            CHECK(fan_sceVideoOutSubmitFlip(vh, (int)(f % 3), 1, (int64_t)p) == 0);
            fan_ultimo_quadro(&u);
            CHECK(u.quadro == f && u.arg == (int64_t)p && u.previsto == p && u.imagem == (int)(f % 3));
            if (f == base + 20) {    /* um numero qualquer: o instante na camada diz o quadro */
                memcpy(cam + 0x88, &p, 8);
                CHECK(fan_sceHmd2ReprojectionSetParam(0, 0xabcdef0123ull, &pr, NULL) == 0);
                CHECK(fan_sceVideoOutSubmitFlip(vh, 0, 1, 0xabcdef0123ll) == 0);
                fan_ultimo_quadro(&u);
                CHECK(u.quadro == f && u.previsto == p && u.arg == 0xabcdef0123ll);
            }
        }
        CHECK(fan_sceHmd2ReprojectionSetParam(0, base + 45, &pr, NULL) != 0);   /* quadro que o BeginFrame nao comecou */
    }
    printf("%s: 36000 quadros, giro %.1f a %.1f graus, esperas de fila %d, %d linhas de log\n",
           fails ? "FALHOU" : "OK", ymin, ymax, full, logs);
    return fails != 0;
}
