#include "dqix3ds/framebuffer.h"

uint32_t dq_fb_offset(uint32_t x, uint32_t y, uint32_t landscape_height) {
    if (landscape_height == 0) {
        return 0;
    }
    return x * landscape_height + (landscape_height - 1u - y);
}

uint32_t dq_fb_pixel_count(uint32_t landscape_width, uint32_t landscape_height) {
    return landscape_width * landscape_height;
}
