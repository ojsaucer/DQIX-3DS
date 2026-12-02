#include "dqix3ds/framebuffer.h"

#include <stddef.h>

uint32_t dq_fb_offset(uint32_t x, uint32_t y, uint32_t landscape_height) {
    if (landscape_height == 0) {
        return 0;
    }
    return x * landscape_height + (landscape_height - 1u - y);
}

uint32_t dq_fb_pixel_count(uint32_t landscape_width, uint32_t landscape_height) {
    return landscape_width * landscape_height;
}

void dq_fb_blit_rgb565(uint16_t *dst, const uint16_t *src, uint32_t src_width,
                       uint32_t src_height, uint32_t out_width,
                       uint32_t out_height) {
    enum { MAX_ROWS = 240, TILE = 16 };
    if (!dst || !src || src_width == 0 || src_height == 0 || out_width == 0 ||
        out_height == 0 || out_height > MAX_ROWS) {
        return;
    }

    /* Row pointers once per frame: one division per output row, not per pixel. */
    const uint16_t *rows[MAX_ROWS];
    const uint64_t step_y = ((uint64_t)src_height << 16) / out_height;
    uint64_t acc_y = 0;
    for (uint32_t y = 0; y < out_height; y++) {
        rows[y] = src + (size_t)(acc_y >> 16) * src_width;
        acc_y += step_y;
    }

    const uint32_t step_x =
        (uint32_t)(((uint64_t)src_width << 16) / out_width);
    for (uint32_t ty = 0; ty < out_height; ty += TILE) {
        const uint32_t y_end =
            ty + TILE < out_height ? ty + TILE : out_height;
        for (uint32_t tx = 0; tx < out_width; tx += TILE) {
            const uint32_t x_end =
                tx + TILE < out_width ? tx + TILE : out_width;
            for (uint32_t y = ty; y < y_end; y++) {
                const uint16_t *row = rows[y];
                const uint32_t base = out_height - 1u - y;
                uint32_t sx = tx * step_x;
                for (uint32_t x = tx; x < x_end; x++) {
                    dst[(size_t)x * out_height + base] = row[sx >> 16];
                    sx += step_x;
                }
            }
        }
    }
}
