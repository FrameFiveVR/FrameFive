/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026-2027 FrameFiveVR (FrameFive). Additional terms under GPL section 7: see NOTICE.md
 * FrameFive: a steady hand. Based on NexoVR by LPZ.
 * The PS5 side shows the controllers where they will be some 67 ms later, from the speed we send. Held still, that speed is only
 * tremor and tracking noise, and looking ahead makes it several times bigger: the aim shakes. So: the slower the hand, the more
 * the pose is smoothed (the "1 euro" filter: Casiez, Roussel and Vogel, 2012), and the less speed is reported. A quick movement
 * passes as it was. */
#pragma once
#include <math.h>
#include <string.h>

typedef struct { float p[3], q[4], vp[3], vq[3]; double t; int tem; } firme_t;

static inline float firme_peso(float hz, float dt) { const float r = 6.2831853f * hz * dt; return r / (1.0f + r); }
static inline float firme_rampa(float v, float de, float ate)
{
    const float x = v <= de ? 0 : v >= ate ? 1 : (v - de) / (ate - de);
    return x * x * (3 - 2 * x);
}
/* turn from a to b, as a rotation vector (radians) */
static inline void firme_giro(const float a[4], const float b[4], float o[3])
{
    const float i[4] = {-a[0], -a[1], -a[2], a[3]};
    float d[4] = {b[3] * i[0] + b[0] * i[3] + b[1] * i[2] - b[2] * i[1], b[3] * i[1] - b[0] * i[2] + b[1] * i[3] + b[2] * i[0],
                  b[3] * i[2] + b[0] * i[1] - b[1] * i[0] + b[2] * i[3], b[3] * i[3] - b[0] * i[0] - b[1] * i[1] - b[2] * i[2]};
    if (d[3] < 0) for (int k = 0; k < 4; k++) d[k] = -d[k];
    const float s = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), k = s > 1e-7f ? 2.0f * atan2f(s, d[3]) / s : 2.0f;
    for (int n = 0; n < 3; n++) o[n] = d[n] * k;
}
/* t in ms; forca 1 = normal, 2 = strong. Changes p and q in place and gives the share of the speed to report (0..1). */
static inline void firme(firme_t *f, float p[3], float q[4], double t, int forca, float *giro, float *anda)
{
    *giro = *anda = 1;
    const float dt = (float)((t - f->t) / 1000.0);
    if (!forca || !f->tem || dt <= 0 || dt > 0.1f) {
        if (f->tem && dt == 0 && forca) {     /* the same instant again: the same answer */
            memcpy(p, f->p, 12);
            memcpy(q, f->q, 16);
            *giro = *anda = 0;
            return;
        }
        memcpy(f->p, p, 12);
        memcpy(f->q, q, 16);
        memset(f->vp, 0, 12);
        memset(f->vq, 0, 12);
        f->t = t;
        f->tem = 1;
        return;
    }
    float d[3], vq = 0, vp = 0;
    firme_giro(f->q, q, d);
    const float av = firme_peso(6.0f, dt);
    for (int i = 0; i < 3; i++) {
        f->vq[i] += av * (d[i] / dt - f->vq[i]);
        f->vp[i] += av * ((p[i] - f->p[i]) / dt - f->vp[i]);
        vq += f->vq[i] * f->vq[i];
        vp += f->vp[i] * f->vp[i];
    }
    vq = sqrtf(vq);
    vp = sqrtf(vp);
    const float calmo = forca > 1 ? 0.5f : 1.0f;
    const float aq = firme_peso(1.2f * calmo + 14.0f * calmo * vq, dt), ap = firme_peso(1.5f * calmo + 45.0f * calmo * vp, dt);
    /* a share aq of the turn that is left */
    float w = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), g[4] = {0, 0, 0, 1};
    if (w > 1e-7f) {
        const float k = sinf(w * aq * 0.5f) / w;
        g[0] = d[0] * k, g[1] = d[1] * k, g[2] = d[2] * k, g[3] = cosf(w * aq * 0.5f);
    }
    const float *a = f->q;
    float r[4] = {g[3] * a[0] + g[0] * a[3] + g[1] * a[2] - g[2] * a[1], g[3] * a[1] - g[0] * a[2] + g[1] * a[3] + g[2] * a[0],
                  g[3] * a[2] + g[0] * a[1] - g[1] * a[0] + g[2] * a[3], g[3] * a[3] - g[0] * a[0] - g[1] * a[1] - g[2] * a[2]};
    const float n = sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2] + r[3] * r[3]);
    for (int i = 0; i < 4; i++) f->q[i] = q[i] = r[i] / n;
    for (int i = 0; i < 3; i++) f->p[i] = p[i] = f->p[i] + ap * (p[i] - f->p[i]);
    f->t = t;
    *giro = firme_rampa(vq, 0.12f / calmo, 0.9f / calmo);
    *anda = firme_rampa(vp, 0.03f / calmo, 0.30f / calmo);
}
