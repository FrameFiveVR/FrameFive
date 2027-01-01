/*
 * vr_hdr - HDR in the headset, only while an HDR video plays.
 *
 * Float (RGBA16F) eye buffers keep an HDR10 / HLG picture's light above SDR
 * white. They cost a restart of the headset session (the view blinks) and
 * screenshots, so the headset switches to them as an HDR video starts and
 * back as it ends, when the HDR setting allows it - never in the library or
 * for an SDR video. Pure: no engine, so the host tests take it as is.
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

enum { VR_HDR_BITS = 16, VR_SDR_BITS = 10 };

/* An HDR picture the float path keeps: 10-bit PQ (16) or HLG (18). Dolby
 * Vision profile 5 is rebuilt into HDR10 by its own pass, which stays SDR. */
static inline int vr_hdr_video(int ten_bit, int color_trc, int dv_profile)
{
    return ten_bit && (color_trc == 16 || color_trc == 18) && dv_profile != 5;
}

/* The eye-buffer bits for now: float only for an HDR video with the setting
 * on; otherwise the session's own (10, or 8 when asked) - float never stays. */
static inline int vr_hdr_bits(int allowed, int video_hdr, int bits)
{
    if (allowed && video_hdr)
        return VR_HDR_BITS;
    return bits == VR_HDR_BITS ? VR_SDR_BITS : bits;
}

/* The HDR10 master's peak, nits, for the SDR tone map (validation F12):
 * MaxCLL when it is sane, else the mastering display's peak, else 1000 -
 * the order MPC Video Renderer uses. */
static inline int vr_hdr_source_peak(int max_cll, double mastering_max)
{
    if (max_cll >= 100 && max_cll <= 10000)
        return max_cll;
    if (mastering_max >= 100.0 && mastering_max <= 10000.0)
        return (int)(mastering_max + 0.5);
    return 1000;
}

/* ... the tone-map pipe for it: 1000, 4000 or 10000 nits (the nearest, on a
 * log scale: 2000 and 6300 are the midpoints) */
static inline int vr_hdr_peak_bucket(int peak)
{
    return peak > 6300 ? 10000 : peak > 2000 ? 4000 : 1000;
}

/* The tag shown as it starts. */
static inline const char *vr_hdr_label(int color_trc)
{
    return color_trc == 18 ? "HLG" : "HDR10";
}

#ifdef __cplusplus
}
#endif
