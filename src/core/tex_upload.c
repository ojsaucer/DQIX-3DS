/* Linear RGBA8 -> PICA200 GPU_RGBA8 texture memory (CTR-173).
 *
 * The mapping is measured, not assumed: a 32x32 image in which every pixel was
 * distinct was converted by devkitPro's `tex3ds`, and the position of each
 * pixel in that output gives the two properties implemented here — the A,B,G,R
 * byte order and the 8x8 Morton block order. The previous upload copied rows
 * linearly, which is why the sprite rendered as noise at 8x.
 */
#include "dqix3ds/tex_upload.h"

#include <string.h>

/* Morton (Z) order inside one 8x8 block: x in the even bits, y in the odd. */
static uint32_t morton8(uint32_t x, uint32_t y) {
    uint32_t bits = 0;
    for (uint32_t bit = 0; bit < 3u; ++bit) {
        bits |= ((x >> bit) & 1u) << (2u * bit);
        bits |= ((y >> bit) & 1u) << (2u * bit + 1u);
    }
    return bits;
}

size_t dq_tex_rgba8_bytes(uint32_t tex_width, uint32_t tex_height) {
    return (size_t)tex_width * (size_t)tex_height * 4u;
}

void dq_tex_rgba8_tiled(const uint8_t *rgba, uint32_t width, uint32_t height,
                        uint32_t tex_width, uint32_t tex_height, uint8_t *out) {
    memset(out, 0, dq_tex_rgba8_bytes(tex_width, tex_height));
    const uint32_t blocks_per_row = tex_width >> 3u;
    for (uint32_t y = 0; y < height && y < tex_height; ++y) {
        for (uint32_t x = 0; x < width && x < tex_width; ++x) {
            const uint32_t block = (y >> 3u) * blocks_per_row + (x >> 3u);
            const uint32_t inside = morton8(x & 7u, y & 7u);
            uint8_t *dst = out + ((size_t)block * 64u + (size_t)inside) * 4u;
            const uint8_t *src = rgba + ((size_t)y * width + x) * 4u;
            dst[0] = src[3]; /* A */
            dst[1] = src[2]; /* B */
            dst[2] = src[1]; /* G */
            dst[3] = src[0]; /* R */
        }
    }
}
