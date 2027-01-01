#pragma once
/* Capture-to-capture alignment and per-camera texture coordinates for the
 * passthrough filter. Calibrated pixel centres are integers 0..639. */
#include "eng_agc_vr_camera_math.h"
#include <math.h>
#include <stdint.h>

static inline int eng_agc_camera_filter_rotation(const float q[4], double r[9])
{
    double n = 0;
    for (int i = 0; i < 4; i++) {
        if (!isfinite(q[i])) return 0;
        n += (double)q[i] * q[i];
    }
    if (n < .9 || n > 1.1) return 0;
    const double s = 1 / sqrt(n);
    const double x = q[0]*s, y = q[1]*s, z = q[2]*s, w = q[3]*s;
    r[0] = 1-2*(y*y+z*z); r[1] = 2*(x*y-z*w);   r[2] = 2*(x*z+y*w);
    r[3] = 2*(x*y+z*w);   r[4] = 1-2*(x*x+z*z); r[5] = 2*(y*z-x*w);
    r[6] = 2*(x*z-y*w);   r[7] = 2*(y*z+x*w);   r[8] = 1-2*(x*x+y*y);
    return 1;
}
static inline void eng_agc_camera_filter_mul(const double a[9], const double b[9], double out[9])
{
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++)
            out[r*3+c] = a[r*3]*b[c] + a[r*3+1]*b[3+c] + a[r*3+2]*b[6+c];
}
static inline void eng_agc_camera_filter_transpose(const double a[9], double out[9])
{
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++)
            out[r*3+c] = a[c*3+r];
}
/* H maps current rectified camera pixels into previous ones, rotation only:
 * K * transpose(Rprev) * Rcurr * inverse(K), with R = Q * transpose(A) and A
 * the eye -> camera rotation. 0 on malformed calibration or orientation. */
static inline int eng_agc_camera_filter_homography(const eng_agc_camera_calibration *cal,
                                                   const float previous_eye_q[4],
                                                   const float current_eye_q[4],
                                                   int camera, float h[9])
{
    double qp[9], qc[9], a[9], at[9], rp[9], rc[9], rpt[9], rel[9], tmp[9], out[9];
    if (camera < 0 || camera > 1 || !cal->valid ||
        !eng_agc_camera_filter_rotation(previous_eye_q, qp) ||
        !eng_agc_camera_filter_rotation(current_eye_q, qc))
        return 0;
    const double fx = cal->k[0], fy = cal->k[4], cx = cal->k[2], cy = cal->k[5];
    if (!isfinite(fx) || !isfinite(fy) || !isfinite(cx) || !isfinite(cy) || fx < 1 || fy < 1)
        return 0;
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) {
            a[r*3+c] = cal->eye[camera][r*4+c];
            if (!isfinite(a[r*3+c])) return 0;
        }
    eng_agc_camera_filter_transpose(a, at);
    eng_agc_camera_filter_mul(qp, at, rp);
    eng_agc_camera_filter_mul(qc, at, rc);
    eng_agc_camera_filter_transpose(rp, rpt);
    eng_agc_camera_filter_mul(rpt, rc, rel);
    const double k[9] = {fx, 0, cx, 0, fy, cy, 0, 0, 1};
    const double ki[9] = {1/fx, 0, -cx/fx, 0, 1/fy, -cy/fy, 0, 0, 1};
    eng_agc_camera_filter_mul(k, rel, tmp);
    eng_agc_camera_filter_mul(tmp, ki, out);
    for (int i = 0; i < 9; i++) h[i] = (float)out[i];
    return 1;
}
/* 0 behind the previous camera or outside its pixel centres, before any
 * sampler clamp could invent history. */
static inline int eng_agc_camera_filter_map(const float h[9], float x, float y,
                                            float *previous_x, float *previous_y)
{
    const float w = h[6]*x + h[7]*y + h[8];
    if (!isfinite(w) || w <= 1e-6f) return 0;
    const float px = (h[0]*x + h[1]*y + h[2]) / w, py = (h[3]*x + h[4]*y + h[5]) / w;
    /* A hundredth of a pixel of slack: rounding must not drop border pixels. */
    if (!isfinite(px) || !isfinite(py) || px < -.01f || px > 639.01f || py < -.01f || py > 639.01f)
        return 0;
    *previous_x = px; *previous_y = py;
    return 1;
}
/* A separate per-camera texture of any size: mesh uv 0..1 to texel centres. */
static inline void eng_agc_camera_filter_local_uv(uint32_t width, uint32_t height, float u, float v,
                                                  float *out_u, float *out_v)
{
    *out_u = (0.5f + u * (float)(width - 1)) / (float)width;
    *out_v = (0.5f + v * (float)(height - 1)) / (float)height;
}

/* ---- presentation routing ------------------------------------------------
 * What the camera mesh samples. Both cameras come from one stage. */
enum { ENG_CAMERA_OUTPUT_RAW = 0,   /* the 1280x640 atlas */
       ENG_CAMERA_OUTPUT_NATIVE,    /* cleaned 640x640 per camera */
       ENG_CAMERA_OUTPUT_EASU, ENG_CAMERA_OUTPUT_RCAS };
/* *_cameras: one bit per camera whose pass was recorded. */
static inline int eng_agc_camera_filter_output(int native_cameras, int easu_cameras, int rcas_cameras)
{
    if (native_cameras != 3) return ENG_CAMERA_OUTPUT_RAW;
    if (easu_cameras != 3) return ENG_CAMERA_OUTPUT_NATIVE;
    return rcas_cameras == 3 ? ENG_CAMERA_OUTPUT_RCAS : ENG_CAMERA_OUTPUT_EASU;
}
static inline uint32_t eng_agc_camera_filter_output_size(int output, int eye_px)
{
    return output == ENG_CAMERA_OUTPUT_RAW ? 0 : output == ENG_CAMERA_OUTPUT_NATIVE ? 640u : (uint32_t)eye_px;
}
/* Which descriptor a source camera samples: the atlas, or its own texture. */
static inline int eng_agc_camera_filter_texture(int output, int camera)
{
    return output == ENG_CAMERA_OUTPUT_RAW ? 0 : camera;
}
/* u, v: 0..1 over the camera's pixel centres 0..639. A separate texture of any
 * upscaled size keeps the camera's normalised coordinates. */
static inline void eng_agc_camera_filter_mesh_uv(int output, int camera, float u, float v,
                                                 float *out_u, float *out_v)
{
    if (output == ENG_CAMERA_OUTPUT_RAW)
        eng_agc_camera_uv(camera, u, v, out_u, out_v);
    else
        eng_agc_camera_filter_local_uv(640, 640, u, v, out_u, out_v);
}
/* Room brightness as the mesh vertex tint; 0 (never set) is the 60% default,
 * which is the fixed 0x99 of the unfiltered camera. */
static inline uint32_t eng_agc_camera_filter_tint(int brightness_pct)
{
    if (brightness_pct <= 0) brightness_pct = 60;
    if (brightness_pct > 100) brightness_pct = 100;
    return 0xff000000u | (uint32_t)((brightness_pct * 255 + 50) / 100) * 0x010101u;
}
