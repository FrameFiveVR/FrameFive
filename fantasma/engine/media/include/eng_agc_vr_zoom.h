#pragma once
/*
 * Centred immersive magnification. The legacy dome_shift preference remains
 * the input amount (+ closer, - further), but never translates a ray/sphere.
 * Scaling a centred sphere's radius alone cancels in perspective projection.
 * Instead scale both axes of the eye frustum by the same factor.
 */
static inline float eng_agc_vr_zoom_inverse(float amount)
{
    if (!(amount == amount)) amount = 0; /* invalid persisted NaN -> neutral */
    if (amount < -0.3f) amount = -0.3f;
    if (amount > 0.6f) amount = 0.6f;
    return 1.0f - amount;
}
/* Shared controller response for every virtual view. A reciprocal step
 * approximates exponential zoom for small frame deltas, and pushing then
 * pulling by the same amount exactly reverses it (before comfort limits). */
static inline float eng_agc_vr_zoom_step(float push)
{
    if (!(push == push)) return 1.0f;
    if (push < -2.0f) push = -2.0f;
    if (push > 2.0f) push = 2.0f;
    const float x = push * 0.325f;
    return (1.0f + x) / (1.0f - x);
}
static inline float eng_agc_vr_zoom_distance(float distance, float push, float near, float far)
{
    if (!(distance > 0)) distance = near;
    const float d = distance * eng_agc_vr_zoom_step(push);
    return d < near ? near : d > far ? far : d;
}
/* Keep legacy distance preferences as inverse magnification controls, not
 * translations. Planar geometry scales uniformly at its nominal depth. */
static inline float eng_agc_vr_zoom_plane_scale(float inverse_distance, float nominal_depth)
{
    if (!(inverse_distance > 0)) return 1.0f;
    return nominal_depth / inverse_distance;
}
static inline float eng_agc_vr_zoom_adjust(float amount, float push)
{
    float inverse = eng_agc_vr_zoom_inverse(amount) * eng_agc_vr_zoom_step(push);
    if (inverse < 0.4f) inverse = 0.4f;
    if (inverse > 1.3f) inverse = 1.3f;
    return 1.0f - inverse;
}
static inline void eng_agc_vr_zoom_frustum(const float view[4], float amount, float out[4])
{
    const float inverse = eng_agc_vr_zoom_inverse(amount);
    for (int i = 0; i < 4; i++) out[i] = view[i] * inverse;
}
