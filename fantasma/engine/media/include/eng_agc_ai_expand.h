#pragma once
#include <stddef.h>
#include <stdint.h>

/* Packed MSB-first mask -> R8, nearest downsampling. The common native grid
 * has no per-pixel division; oversized grids compute x coordinates once. */
static inline int eng_agc_ai_expand(uint8_t *dst, const uint8_t *bits,
                                   uint32_t sw, uint32_t sh, uint32_t stride,
                                   uint32_t w, uint32_t h)
{
    if (!dst || !bits || !sw || !sh || !w || !h || w > 2048 || h > 1024 ||
        stride < ((uint64_t)sw + 7) / 8)
        return -1;
    uint32_t xs[2048];
    if (sw != w)
        for (uint32_t x = 0; x < w; x++)
            xs[x] = (uint32_t)((uint64_t)x * sw / w);
    for (uint32_t y = 0; y < h; y++) {
        uint32_t sy = sh == h ? y : (uint32_t)((uint64_t)y * sh / h);
        const uint8_t *row = bits + (size_t)sy * stride;
        uint8_t *out = dst + (size_t)y * w;
        if (sw == w) {
            uint32_t x = 0;
            for (; x + 8 <= w; x += 8) {
                uint8_t b = row[x >> 3];
                for (unsigned k = 0; k < 8; k++)
                    out[x + k] = (uint8_t)(0u - ((b >> (7 - k)) & 1u));
            }
            for (; x < w; x++)
                out[x] = (uint8_t)(0u - ((row[x >> 3] >> (7 - (x & 7))) & 1u));
        } else {
            for (uint32_t x = 0; x < w; x++) {
                uint32_t sx = xs[x];
                out[x] = (uint8_t)(0u - ((row[sx >> 3] >> (7 - (sx & 7))) & 1u));
            }
        }
    }
    return 0;
}
