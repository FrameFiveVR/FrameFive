#ifndef ENG_VR_SKY_INCLUDED
#define ENG_VR_SKY_INCLUDED
/*
 * The headset's sky (SKYBOX.md): a cube map kept as one 3 x 2 atlas and looked
 * up for every pixel of the library's background by the vr_skybox pass
 * (tools/shaders/gen_skybox_pipes.py). These functions are the reference for
 * that pass's fragment stage - its GLSL is this, line for line - and
 * tests/test_vr_sky.c checks them against the faces' own conventions (the
 * cubemaps' README: the OpenGL / D3D face layout, world +X right, +Y up and
 * -Z forward, the space vr_grid_init uses too: longitude 0 is (0, 0, -1)).
 *
 * Pure C, no SDK: the runtime, the loader (src/vr_sky.c) and the test share it.
 */
#include <math.h>

#define ENG_VR_SKY_FACE 2048                   /* a face's side, texels */
#define ENG_VR_SKY_W    (3 * ENG_VR_SKY_FACE)  /* the atlas, faces in this order: px nx py */
#define ENG_VR_SKY_H    (2 * ENG_VR_SKY_FACE)  /*                                 ny pz nz */

/* The faces, in atlas order (column face % 3, row face / 3). */
enum {
    ENG_VR_SKY_PX,      /* +X, right */
    ENG_VR_SKY_NX,      /* -X, left */
    ENG_VR_SKY_PY,      /* +Y, up */
    ENG_VR_SKY_NY,      /* -Y, down */
    ENG_VR_SKY_PZ,      /* +Z, behind the viewer */
    ENG_VR_SKY_NZ,      /* -Z, ahead: the middle of the original panorama */
    ENG_VR_SKY_FACES
};

/* The eye's ray through a pixel, in the world (not normalised): the inverse of
 * vr_to_ndc. nx, ny: the pixel in the eye's viewport, -1 .. 1, y up; t: the
 * eye's tangents left, right, up, down; c: its rows (vr_rows: world -> eye). */
static inline void eng_vr_sky_ray(const float c[3][3], const float t[4], float nx, float ny, float d[3])
{
    const float tx = (nx + 1.0f) * 0.5f * (t[0] + t[1]) - t[0];   /* right of the eye's axis, 1 m out */
    const float ty = (ny + 1.0f) * 0.5f * (t[2] + t[3]) - t[3];   /* above it */
    /* the eye's (tx, ty, -1) into the world: the rows' transpose */
    d[0] = tx * c[0][0] + ty * c[1][0] - c[2][0];
    d[1] = tx * c[0][1] + ty * c[1][1] - c[2][1];
    d[2] = tx * c[0][2] + ty * c[1][2] - c[2][2];
}

/* The face a direction (not zero) lands on, by its largest axis, and where on
 * that face: s across (0 its left edge .. 1 its right), t down (0 its top ..
 * 1 its bottom), as the face's image is stored - OpenGL's cube-map rules. */
static inline int eng_vr_sky_face(const float d[3], float *s, float *t)
{
    const float ax = fabsf(d[0]), ay = fabsf(d[1]), az = fabsf(d[2]);
    int face;
    float ma, sc, tc;
    if (ax >= ay && ax >= az) {
        face = d[0] >= 0.0f ? ENG_VR_SKY_PX : ENG_VR_SKY_NX; ma = ax; sc = d[0] >= 0.0f ? -d[2] : d[2]; tc = -d[1];
    } else if (ay >= az) {
        face = d[1] >= 0.0f ? ENG_VR_SKY_PY : ENG_VR_SKY_NY; ma = ay; sc = d[0]; tc = d[1] >= 0.0f ? d[2] : -d[2];
    } else {
        face = d[2] >= 0.0f ? ENG_VR_SKY_PZ : ENG_VR_SKY_NZ; ma = az; sc = d[2] >= 0.0f ? d[0] : -d[0]; tc = -d[1];
    }
    ma = fmaxf(ma, 1e-30f);
    *s = 0.5f * (sc / ma + 1.0f);
    *t = 0.5f * (tc / ma + 1.0f);
    return face;
}

/* Where (s, t) on a face is in the atlas (0 .. 1 across and down), kept half a
 * texel inside the face: the bilinear filter then never reads the next face. */
static inline void eng_vr_sky_atlas_uv(int face, float s, float t, float *u, float *v)
{
    const float n = (float)ENG_VR_SKY_FACE;
    const float x = fminf(fmaxf(s * n, 0.5f), n - 0.5f);   /* texels into the face */
    const float y = fminf(fmaxf(t * n, 0.5f), n - 0.5f);
    *u = ((float)(face % 3) * n + x) / (float)ENG_VR_SKY_W;
    *v = ((float)(face / 3) * n + y) / (float)ENG_VR_SKY_H;
}

#endif /* ENG_VR_SKY_INCLUDED */
